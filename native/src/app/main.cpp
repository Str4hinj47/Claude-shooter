#include "westgate/AudioEngine.hpp"
#include "westgate/CharacterAnimator.hpp"
#include "westgate/CharacterTailor.hpp"
#include "westgate/EngineTypes.hpp"
#include "westgate/GameHud.hpp"
#include "westgate/GameSession.hpp"
#include "westgate/GameSettings.hpp"
#include "westgate/GltfAssetLoader.hpp"
#include "westgate/PhysicsWorld.hpp"
#include "westgate/PlayerController.hpp"
#include "westgate/UiTheme.hpp"
#include "westgate/WeaponSystem3D.hpp"
#include "westgate/WgpuContext.hpp"
#include "westgate/WorldData.hpp"
#include "westgate/WorldRenderer.hpp"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_wgpu.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

std::filesystem::path findAssetsRoot(const char* argv0) {
  std::filesystem::path exeDir = argv0 ? std::filesystem::path(argv0).parent_path() : std::filesystem::current_path();
  const std::filesystem::path candidates[] = {
    exeDir / "assets",
    std::filesystem::current_path() / "assets",
    std::filesystem::current_path() / "native" / "assets",
    std::filesystem::current_path().parent_path() / "assets",
  };
  for (const auto& c : candidates) {
    if (std::filesystem::exists(c / "world" / "westgate_world.json")) return c;
  }
  return exeDir / "assets";
}

// Central display-mode application. Uses SDL3's window fullscreen-mode API instead of the old
// "border off + resize to the desktop" trick, which silently did nothing on some Windows drivers
// and left the window borderless-but-windowed. In windowed mode, keep the selected render size
// exact: clamping it to the desktop's usable bounds silently changed the framebuffer resolution.
void applyDisplayMode(SDL_Window* window, const westgate::GameSettings& settings) {
  if (!window) return;
  SDL_DisplayID display = SDL_GetDisplayForWindow(window);
  if (!display) display = SDL_GetPrimaryDisplay();

  switch (settings.windowMode) {
    case westgate::WindowDisplayMode::BorderlessFullscreen: {
      // Desktop fullscreen: no mode switch, the window covers the display at its native size.
      SDL_SetWindowFullscreenMode(window, nullptr);
      if (!SDL_SetWindowFullscreen(window, true)) {
        std::fprintf(stderr, "SDL_SetWindowFullscreen(borderless) failed: %s\n", SDL_GetError());
        SDL_SetWindowBordered(window, false);
        SDL_Rect b{};
        if (SDL_GetDisplayBounds(display, &b) && b.w > 0 && b.h > 0) {
          SDL_SetWindowPosition(window, b.x, b.y);
          SDL_SetWindowSize(window, b.w, b.h);
        }
        SDL_RaiseWindow(window);
      }
      break;
    }
    case westgate::WindowDisplayMode::ExclusiveFullscreen: {
      SDL_DisplayMode closest{};
      const SDL_DisplayMode* modePtr = nullptr;
      if (SDL_GetClosestFullscreenDisplayMode(display, settings.resolutionWidth,
                                              settings.resolutionHeight, 0.0f, false, &closest)) {
        modePtr = &closest;
      }
      SDL_SetWindowFullscreenMode(window, modePtr); // nullptr = desktop mode
      if (!SDL_SetWindowFullscreen(window, true)) {
        std::fprintf(stderr, "SDL_SetWindowFullscreen(exclusive) failed: %s\n", SDL_GetError());
        SDL_SetWindowFullscreenMode(window, nullptr);
        SDL_SetWindowFullscreen(window, true);
      }
      break;
    }
    case westgate::WindowDisplayMode::Windowed:
    default: {
      SDL_SetWindowFullscreen(window, false);
      SDL_SetWindowFullscreenMode(window, nullptr);
      SDL_SetWindowBordered(window, true);
      // Resolution settings are render-target dimensions, not a suggestion to fit the
      // window inside the work area. Do not clamp to SDL's usable bounds here: on a 1080p
      // desktop that reduced a selected 1920x1080 window to as little as 1920x960 (or less
      // under desktop scaling), and WgpuContext then rendered at that smaller pixel size.
      SDL_SetWindowSize(window, settings.resolutionWidth, settings.resolutionHeight);
      SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
      break;
    }
  }
}

// [F11] / [Alt+Enter]: flip between desktop fullscreen and a window, and remember the choice.
void toggleFullscreenMode(SDL_Window* window, westgate::GameSettings& settings, const std::string& settingsPath) {
  settings.windowMode = (settings.windowMode == westgate::WindowDisplayMode::Windowed)
    ? westgate::WindowDisplayMode::BorderlessFullscreen
    : westgate::WindowDisplayMode::Windowed;
  applyDisplayMode(window, settings);
  if (!settingsPath.empty()) settings.saveToFile(settingsPath);
}

void applyLiveClientSettings(
  const westgate::GameSettings& settings,
  SDL_Window* window,
  westgate::WgpuContext& gpu,
  westgate::WorldRenderer& renderer,
  westgate::ChunkStreamer& streamer,
  westgate::GameSession& session,
  westgate::AudioEngine& audio,
  bool headlessMode
) {
  gpu.setVsync(settings.vsync);
  renderer.setPostFxParams(settings.bloomIntensity, settings.ssaoStrength);
  renderer.setAdvancedGraphicsParams(
    settings.smaaEnabled,
    settings.iblIntensity,
    settings.shadowQuality,
    settings.clusteredLightingEnabled,
    settings.volumetricFogIntensity
  );
  streamer.setRadii(335.0f * settings.drawDistanceScale, 1550.0f * settings.drawDistanceScale);
  session.setBaseFovDeg(settings.fieldOfViewDeg);
  if (!headlessMode) {
    audio.setMixVolumes(settings.masterVolume, settings.sfxVolume, settings.voiceVolume, settings.musicVolume);
  }
  if (window && !headlessMode) {
    applyDisplayMode(window, settings);
  }
}

} // namespace

int main(int argc, char** argv) {
  std::string headlessShotPath;
  std::string headlessStageNpcs;   // --stage-npcs kind[:variant],...  (character review line-up)
  int headlessFrames = 20;
  bool headlessWalkForward = false;
  bool headlessShowPhone = false;
  int headlessPhoneApp = 0;
  bool headlessWardrobe = false;
  bool headlessTestReconfigure = false;
  int headlessSelectSlot = -1;
  bool headlessUnlockWeapons = false;
  bool headlessAimDown = false;
  int headlessSuitIdx = -1;
  int headlessContractIdx = -1;
  int headlessStartChapter = -1;
  int headlessEnterApartment = -1;
  int headlessSpawnVehKind = -1;
  bool headlessShowcase = false;
  float headlessShowcaseYaw = 0.0f;
  float headlessShowcaseZoom = 0.0f;
  int headlessPaintIdx = -1;
  bool headlessBoardVeh = false;
  bool hasHeadlessDrive = false;
  float headlessDriveFwd = 0.0f;
  float headlessDriveRight = 0.0f;
  bool headlessDriveJump = false;
  int headlessDriveCam = -1;
  bool hasTeleportOverride = false;
  glm::vec3 teleportOverridePos{0.0f};
  float teleportOverrideYawDeg = 0.0f;
  bool hasCamOverride = false;
  glm::vec3 camOverridePos{0.0f};
  glm::vec3 camOverrideTarget{0.0f};
  std::string todOverride;
  std::string weatherOverride;
  bool headlessFirstPerson = false;
  int headlessGunsmithSlot = -1;
  int headlessGunsmithPreset = -1;
  bool hasHeadlessGunsmithYaw = false;
  float headlessGunsmithYaw = 0.0f;
  bool hasHeadlessGunsmithTarget = false;
  float headlessGunsmithTarget[3] = {0.0f, 0.0f, 0.0f};
  bool hasHeadlessGunsmithZoom = false;
  float headlessGunsmithZoom = 0.0f;
  bool hasHeadlessGunsmithPitch = false;
  float headlessGunsmithPitch = 0.0f;
  int headlessWepOptic = -1;
  int headlessWepMuzzle = -1;
  int headlessWepUnder = -1;
  int headlessWepMag = -1;
  int headlessWepBodyFin = -1;
  int headlessWepAccFin = -1;
  int headlessWepHwFin = -1;
  int headlessWepReticle = -1;
  bool cliHasRes = false;
  bool cliContinue = false;
  bool cliNewGame = false;
  bool cliSkipMenu = false;
  bool cliDevMode = false;
  bool cliShowProfiler = false;
  std::string cliPresetOverride;
  std::string cliScreenOverride;
  int cliSettingsTab = -1;

  int headlessW = 1280;
  int headlessH = 720;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--headless-shot" && i + 1 < argc) {
      headlessShotPath = argv[++i];
    } else if (arg == "--res" && i + 1 < argc) {
      int rw = 0, rh = 0;
      if (std::sscanf(argv[++i], "%dx%d", &rw, &rh) == 2 && rw >= 160 && rh >= 120) {
        headlessW = rw;
        headlessH = rh;
        cliHasRes = true;
      }
    } else if (arg == "--continue") {
      cliContinue = true;
    } else if (arg == "--new-game") {
      cliNewGame = true;
    } else if (arg == "--skip-menu") {
      cliSkipMenu = true;
    } else if (arg == "--dev") {
      cliDevMode = true;
    } else if (arg == "--show-profiler") {
      cliShowProfiler = true;
    } else if (arg == "--preset" && i + 1 < argc) {
      cliPresetOverride = argv[++i];
    } else if (arg == "--screen" && i + 1 < argc) {
      cliScreenOverride = argv[++i];
    } else if (arg == "--settings-tab" && i + 1 < argc) {
      cliSettingsTab = std::clamp(std::atoi(argv[++i]), 0, 4);
    } else if (arg == "--frames" && i + 1 < argc) {
      headlessFrames = std::max(1, std::atoi(argv[++i]));
    } else if (arg == "--walk-forward") {
      headlessWalkForward = true;
    } else if (arg == "--show-phone") {
      headlessShowPhone = true;
    } else if ((arg == "--phone-tab" || arg == "--phone-app") && i + 1 < argc) {
      headlessShowPhone = true;
      headlessPhoneApp = std::clamp(std::atoi(argv[++i]), 0, 11);
    } else if (arg == "--wardrobe") {
      headlessWardrobe = true;
    } else if (arg == "--spawn-vehicle" && i + 1 < argc) {
      headlessSpawnVehKind = std::atoi(argv[++i]);
    } else if (arg == "--showcase") {
      headlessShowcase = true;
      if (i + 2 < argc && std::sscanf(argv[i + 1], "%f,%f", &headlessShowcaseYaw, &headlessShowcaseZoom) == 2) i += 1;
    } else if (arg == "--paint" && i + 1 < argc) {
      headlessPaintIdx = std::atoi(argv[++i]);
    } else if (arg == "--board-vehicle") {
      headlessBoardVeh = true;
    } else if (arg == "--drive" && i + 1 < argc) {
      int jmp = 0, cm = 0;
      if (std::sscanf(argv[++i], "%f,%f,%d,%d", &headlessDriveFwd, &headlessDriveRight, &jmp, &cm) >= 2) {
        hasHeadlessDrive = true;
        headlessDriveJump = (jmp != 0);
        headlessDriveCam = cm;
      }
    } else if (arg == "--test-reconfigure") {
      headlessTestReconfigure = true;
    } else if (arg == "--select-slot" && i + 1 < argc) {
      headlessSelectSlot = std::atoi(argv[++i]);
    } else if (arg == "--unlock-weapons") {
      headlessUnlockWeapons = true;
    } else if (arg == "--aim") {
      headlessAimDown = true;
    } else if (arg == "--suit" && i + 1 < argc) {
      headlessSuitIdx = std::atoi(argv[++i]);
    } else if (arg == "--accept-contract" && i + 1 < argc) {
      headlessContractIdx = std::atoi(argv[++i]);
    } else if (arg == "--start-chapter" && i + 1 < argc) {
      headlessStartChapter = std::atoi(argv[++i]);
    } else if (arg == "--enter-apartment" && i + 1 < argc) {
      headlessEnterApartment = std::atoi(argv[++i]);
    } else if (arg == "--teleport" && i + 1 < argc) {
      float tx = 0.0f, ty = 0.0f, tz = 0.0f, tyaw = 0.0f;
      if (std::sscanf(argv[++i], "%f,%f,%f,%f", &tx, &ty, &tz, &tyaw) >= 3) {
        hasTeleportOverride = true;
        teleportOverridePos = {tx, ty, tz};
        teleportOverrideYawDeg = tyaw;
      }
    } else if (arg == "--cam" && i + 1 < argc) {
      float cx = 0.0f, cy = 0.0f, cz = 0.0f, tx = 0.0f, ty = 0.0f, tz = 0.0f;
      if (std::sscanf(argv[++i], "%f,%f,%f,%f,%f,%f", &cx, &cy, &cz, &tx, &ty, &tz) == 6) {
        hasCamOverride = true;
        camOverridePos = {cx, cy, cz};
        camOverrideTarget = {tx, ty, tz};
      }
    } else if (arg == "--stage-npcs" && i + 1 < argc) {
      headlessStageNpcs = argv[++i];
    } else if (arg == "--tod" && i + 1 < argc) {
      todOverride = argv[++i];
    } else if (arg == "--weather" && i + 1 < argc) {
      weatherOverride = argv[++i];
    } else if (arg == "--first-person") {
      headlessFirstPerson = true;
    } else if (arg == "--ads") {
      headlessAimDown = true;
    } else if (arg == "--gunsmith" && i + 1 < argc) {
      headlessGunsmithSlot = std::atoi(argv[++i]);
    } else if (arg == "--gunsmith-preset" && i + 1 < argc) {
      headlessGunsmithPreset = std::atoi(argv[++i]);
    } else if (arg == "--gunsmith-yaw" && i + 1 < argc) {
      hasHeadlessGunsmithYaw = true;
      headlessGunsmithYaw = static_cast<float>(std::atof(argv[++i]));
    } else if (arg == "--gunsmith-pitch" && i + 1 < argc) {
      hasHeadlessGunsmithPitch = true;
      headlessGunsmithPitch = static_cast<float>(std::atof(argv[++i]));
    } else if (arg == "--gunsmith-target" && i + 1 < argc) {
      hasHeadlessGunsmithTarget =
        std::sscanf(argv[++i], "%f,%f,%f", &headlessGunsmithTarget[0], &headlessGunsmithTarget[1],
                    &headlessGunsmithTarget[2]) == 3;
    } else if (arg == "--gunsmith-zoom" && i + 1 < argc) {
      hasHeadlessGunsmithZoom = true;
      headlessGunsmithZoom = static_cast<float>(std::atof(argv[++i]));
    } else if (arg == "--optic" && i + 1 < argc) {
      headlessWepOptic = std::atoi(argv[++i]);
    } else if (arg == "--muzzle" && i + 1 < argc) {
      headlessWepMuzzle = std::atoi(argv[++i]);
    } else if (arg == "--underbarrel" && i + 1 < argc) {
      headlessWepUnder = std::atoi(argv[++i]);
    } else if (arg == "--mag" && i + 1 < argc) {
      headlessWepMag = std::atoi(argv[++i]);
    } else if (arg == "--finish" && i + 1 < argc) {
      headlessWepBodyFin = std::atoi(argv[++i]);
    } else if (arg == "--accent-finish" && i + 1 < argc) {
      headlessWepAccFin = std::atoi(argv[++i]);
    } else if (arg == "--hardware-finish" && i + 1 < argc) {
      headlessWepHwFin = std::atoi(argv[++i]);
    } else if (arg == "--reticle" && i + 1 < argc) {
      headlessWepReticle = std::atoi(argv[++i]);
    }
  }
  const bool headlessMode = !headlessShotPath.empty();

  if (!headlessMode) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
      std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
      return 1;
    }
  }

  const std::filesystem::path assetsRoot = findAssetsRoot(argv[0]);
  westgate::WorldData world;
  std::string err;
  if (!world.loadFromDirectory((assetsRoot / "world").string(), &err)) {
    std::fprintf(stderr, "World load failed (%s): %s\n", assetsRoot.string().c_str(), err.c_str());
    SDL_Quit();
    return 1;
  }

  std::filesystem::path publicRoot = assetsRoot;
  for (const auto& cand : {
    std::filesystem::current_path() / "public",
    std::filesystem::current_path().parent_path() / "public",
    assetsRoot.parent_path().parent_path().parent_path() / "public",
    assetsRoot.parent_path().parent_path().parent_path().parent_path() / "public",
    assetsRoot
  }) {
    if (std::filesystem::exists(cand / "textures" / "clothes") &&
        (std::filesystem::exists(cand / "models" / "ph_sofa.glb") || std::filesystem::exists(cand / "models"))) {
      publicRoot = cand;
      break;
    }
    if (std::filesystem::exists(cand / "models" / "ph_sofa.glb") || std::filesystem::exists(cand / "models")) {
      publicRoot = cand;
    }
  }
  auto resolveAsset = [&](const std::filesystem::path& rel) -> std::filesystem::path {
    if (std::filesystem::exists(assetsRoot / rel)) return assetsRoot / rel;
    if (std::filesystem::exists(publicRoot / rel)) return publicRoot / rel;
    return assetsRoot / rel;
  };

  // Load character models & animation clips (Julian Voss Bespoke Suit + Bare-Knuckle Fighter + 9 City/Tactical Archetypes & 25 Civilian PBR Presets)
  westgate::GltfModel bodyModel, shortsModel, hairModel, vossModel;
  westgate::GltfModel bizModel, civModel, polModel, secModel, milModel, conModel, sptModel, delModel, firModel;
  const bool hasBody = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/fighter/base_body.glb").string(), bodyModel, true, nullptr);
  const bool hasShorts = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/fighter/clothing_shorts.glb").string(), shortsModel, true, nullptr);
  const bool hasHair = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/fighter/hair_short02.glb").string(), hairModel, true, nullptr);
  const bool hasBiz = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/business.glb").string(), bizModel, true, nullptr);
  if (hasBiz) {
    westgate::CharacterTailor::polishBaseBusinessman(bizModel);
    westgate::CharacterTailor::applyBusinessSuitTailoring(bizModel, vossModel, publicRoot, "noir");
  }
  const bool hasVoss = hasBiz;
  const bool hasCiv = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/civilian.glb").string(), civModel, true, nullptr);
  const bool hasPol = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/police.glb").string(), polModel, true, nullptr);
  const bool hasSec = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/security.glb").string(), secModel, true, nullptr);
  const bool hasMil = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/military.glb").string(), milModel, true, nullptr);
  const bool hasCon = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/construction.glb").string(), conModel, true, nullptr);
  const bool hasSpt = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/sports.glb").string(), sptModel, true, nullptr);
  const bool hasDel = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/delivery.glb").string(), delModel, true, nullptr);
  const bool hasFir = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/firefighter.glb").string(), firModel, true, nullptr);
  if (std::getenv("WESTGATE_CHAR_STATS")) {
    {
      westgate::GltfModel probe;
      std::string perr;
      const bool ok = westgate::GltfAssetLoader::loadGlb(resolveAsset("characters/civilian.glb").string(), probe, true, &perr);
      std::fprintf(stderr, "[chars] probe path=%s ok=%d prims=%zu err=%s\n",
                   resolveAsset("characters/civilian.glb").string().c_str(), static_cast<int>(ok),
                   probe.primitives.size(), perr.c_str());
    }
    std::fprintf(stderr, "[chars] load biz=%d civ=%d pol=%d sec=%d mil=%d con=%d spt=%d del=%d fir=%d fighter=%d/%d/%d\n",
                 static_cast<int>(hasBiz), static_cast<int>(hasCiv), static_cast<int>(hasPol),
                 static_cast<int>(hasSec), static_cast<int>(hasMil), static_cast<int>(hasCon),
                 static_cast<int>(hasSpt), static_cast<int>(hasDel), static_cast<int>(hasFir),
                 static_cast<int>(hasBody), static_cast<int>(hasShorts), static_cast<int>(hasHair));
  }

  // Polish vertex normals + orthonormalize MikkTSpace-style tangents across all city/tactical character meshes
  if (hasCiv) westgate::CharacterTailor::polishCharacterModel(civModel);
  if (hasPol) westgate::CharacterTailor::polishCharacterModel(polModel);
  if (hasSec) westgate::CharacterTailor::polishCharacterModel(secModel);
  if (hasMil) westgate::CharacterTailor::polishCharacterModel(milModel);
  if (hasCon) westgate::CharacterTailor::polishCharacterModel(conModel);
  if (hasSpt) westgate::CharacterTailor::polishCharacterModel(sptModel);
  if (hasDel) westgate::CharacterTailor::polishCharacterModel(delModel);
  if (hasFir) westgate::CharacterTailor::polishCharacterModel(firModel);

  // Synthesize 25 bespoke PBR civilian outfits (Fitzpatrick I-VI skin diversity, hair melanin, photogrammetry cloth & athletic gear)
  std::vector<westgate::GltfModel> civVariantModels(6), delVariantModels(5), bizVariantModels(5),
                                   sptVariantModels(4), conVariantModels(3), firVariantModels(2);
  if (hasCiv) {
    for (uint8_t v = 0; v < 6; ++v) {
      westgate::CharacterTailor::applyCivilianTailoring(civModel, civVariantModels[v], publicRoot, westgate::CivilianArchetypeKind::UrbanCasual, v);
    }
  }
  if (hasDel) {
    for (uint8_t v = 0; v < 5; ++v) {
      westgate::CharacterTailor::applyCivilianTailoring(delModel, delVariantModels[v], publicRoot, westgate::CivilianArchetypeKind::StreetFlannel, v);
    }
  }
  if (hasBiz) {
    for (uint8_t v = 0; v < 5; ++v) {
      westgate::CharacterTailor::applyCivilianTailoring(bizModel, bizVariantModels[v], publicRoot, westgate::CivilianArchetypeKind::CorporateExec, v);
    }
  }
  if (hasSpt) {
    for (uint8_t v = 0; v < 4; ++v) {
      westgate::CharacterTailor::applyCivilianTailoring(sptModel, sptVariantModels[v], publicRoot, westgate::CivilianArchetypeKind::CoastalAthlete, v);
    }
  }
  if (hasCon) {
    for (uint8_t v = 0; v < 3; ++v) {
      westgate::CharacterTailor::applyCivilianTailoring(conModel, conVariantModels[v], publicRoot, westgate::CivilianArchetypeKind::HarborTrades, v);
    }
  }
  if (hasFir) {
    for (uint8_t v = 0; v < 2; ++v) {
      westgate::CharacterTailor::applyCivilianTailoring(firModel, firVariantModels[v], publicRoot, westgate::CivilianArchetypeKind::FireRescue, v);
    }
  }
  // Replace 2048x2048 base textures with 512x512 variant[0] textures & strip redundant variant geometry copies before WebGPU upload
  if (hasCiv) civModel.textures = civVariantModels[0].textures;
  if (hasDel) delModel.textures = delVariantModels[0].textures;
  if (hasSpt) sptModel.textures = sptVariantModels[0].textures;
  if (hasCon) conModel.textures = conVariantModels[0].textures;
  if (hasFir) firModel.textures = firVariantModels[0].textures;
  auto stripRedundantVariantGeom = [](std::vector<westgate::GltfModel>& vars) {
    for (size_t vi = 0; vi < vars.size(); ++vi) {
      for (auto& p : vars[vi].primitives) {
        p.vertices.clear(); p.vertices.shrink_to_fit();
        p.indices.clear();  p.indices.shrink_to_fit();
      }
      vars[vi].animations.clear();
      vars[vi].nodes.clear();
    }
  };
  stripRedundantVariantGeom(civVariantModels);
  stripRedundantVariantGeom(delVariantModels);
  stripRedundantVariantGeom(bizVariantModels);
  stripRedundantVariantGeom(sptVariantModels);
  stripRedundantVariantGeom(conVariantModels);
  stripRedundantVariantGeom(firVariantModels);
  westgate::GltfModel dogModel, deerModel;
  const bool hasDog = westgate::GltfAssetLoader::loadGlb(resolveAsset("models/dog_husky.glb").string(), dogModel, true, nullptr);
  const bool hasDeer = westgate::GltfAssetLoader::loadGlb(resolveAsset("models/deer.glb").string(), deerModel, true, nullptr);

  std::unordered_map<std::string, westgate::CharacterAnimator::SourceClip> clips;
  if (hasBiz) {
    for (size_t i = 0; i < bizModel.animations.size(); ++i) {
      westgate::CharacterAnimator::SourceClip sc;
      const std::string& nm = bizModel.animations[i].name;
      if (westgate::CharacterAnimator::buildSourceClip(nm, bizModel, i, true, sc)) {
        clips[nm] = std::move(sc);
      }
    }
  }
  struct CombatClipDef {
    const char* id;
    const char* file;
    bool loop;
    float tStart;
    float tEnd;
    bool pingPong;
  };
  const CombatClipDef combatDefs[] = {
    {"fight_idle", "animations/combat/fight_idle.glb", true,  0.00f, -1.00f, false},
    {"jab",        "animations/combat/jab.glb",        false, 0.22f,  1.05f, false},
    {"cross",      "animations/combat/cross.glb",      false, 0.65f,  1.55f, false},
    {"hook",       "animations/combat/hook.glb",       false, 0.72f,  1.72f, false},
    {"uppercut",   "animations/combat/uppercut.glb",   false, 0.16f,  0.96f, false},
    {"kick",       "animations/combat/kick.glb",       false, 0.22f,  1.28f, false},
    {"block",      "animations/combat/block.glb",      true,  0.44f,  0.86f, true},
    {"dodge",      "animations/combat/dodge.glb",      false, 0.04f,  0.78f, false},
    {"hit",        "animations/combat/hit.glb",        false, 0.05f,  0.78f, false},
    {"knockdown",  "animations/combat/knockdown.glb",  false, 0.05f,  2.15f, false},
  };
  for (const auto& def : combatDefs) {
    westgate::GltfModel am;
    if (westgate::GltfAssetLoader::loadGlb(resolveAsset(def.file).string(), am, false, nullptr)) {
      westgate::CharacterAnimator::SourceClip sc;
      if (westgate::CharacterAnimator::buildSourceClip(def.id, am, 0, def.loop, sc, def.tStart, def.tEnd, def.pingPong)) {
        clips[def.id] = std::move(sc);
      }
    }
  }

  westgate::CharacterAnimator bodyAnim, shortsAnim, hairAnim, vossAnim;
  westgate::CharacterAnimator bizAnim, civAnim, polAnim, secAnim, milAnim, conAnim, sptAnim, delAnim, firAnim;
  if (hasBody) bodyAnim.initForTarget(bodyModel);
  if (hasShorts) shortsAnim.initForTarget(shortsModel);
  if (hasHair) hairAnim.initForTarget(hairModel);
  if (hasVoss) vossAnim.initForTarget(vossModel);
  if (hasBiz) bizAnim.initForTarget(bizModel);
  if (hasCiv) civAnim.initForTarget(civModel);
  if (hasPol) polAnim.initForTarget(polModel);
  if (hasSec) secAnim.initForTarget(secModel);
  if (hasMil) milAnim.initForTarget(milModel);
  if (hasCon) conAnim.initForTarget(conModel);
  if (hasSpt) sptAnim.initForTarget(sptModel);
  if (hasDel) delAnim.initForTarget(delModel);
  if (hasFir) firAnim.initForTarget(firModel);
  westgate::CharacterAnimator dogAnim, deerAnim;
  if (hasDog) dogAnim.initForTarget(dogModel);
  if (hasDeer) deerAnim.initForTarget(deerModel);

  auto computeSkinnedScaleAndGround = [](const westgate::GltfModel& mdl, const westgate::CharacterAnimator& anim, float targetH, float& outScale, float& outYOff) {
    outScale = 1.0f;
    outYOff = 0.0f;
    std::array<glm::mat4, westgate::kMaxSkinBones> restPal{};
    anim.evaluateRest(restPal);
    float minY = 1e9f, maxY = -1e9f;
    for (const auto& prim : mdl.primitives) {
      for (const auto& v : prim.vertices) {
        const glm::mat4 m =
          restPal[std::min<uint32_t>(v.joints.x, westgate::kMaxSkinBones - 1)] * v.weights.x +
          restPal[std::min<uint32_t>(v.joints.y, westgate::kMaxSkinBones - 1)] * v.weights.y +
          restPal[std::min<uint32_t>(v.joints.z, westgate::kMaxSkinBones - 1)] * v.weights.z +
          restPal[std::min<uint32_t>(v.joints.w, westgate::kMaxSkinBones - 1)] * v.weights.w;
        const float py = (m * glm::vec4(v.position, 1.0f)).y;
        minY = std::min(minY, py);
        maxY = std::max(maxY, py);
      }
    }
    const float spanY = maxY - minY;
    if (spanY > 1e-4f) {
      outScale = targetH / spanY;
      outYOff = -minY * outScale;
    }
  };
  float dogScale = 1.0f, dogGroundOff = 0.0f;
  float deerScale = 1.0f, deerGroundOff = 0.0f;
  if (hasDog) computeSkinnedScaleAndGround(dogModel, dogAnim, 0.68f, dogScale, dogGroundOff);
  if (hasDeer) computeSkinnedScaleAndGround(deerModel, deerAnim, 1.28f, deerScale, deerGroundOff);

  westgate::PhysicsWorld physics;
  if (!physics.initFromWorld(world, &err)) {
    std::fprintf(stderr, "Physics init failed: %s\n", err.c_str());
    SDL_Quit();
    return 1;
  }

  westgate::PlayerController player;
  player.init(&physics, world.spawnPos, world.spawnYawDeg);

  westgate::ChunkStreamer streamer(335.0f, 1550.0f, 24.0f);
  streamer.init(world);

  westgate::AudioEngine audio;
  audio.setAssetsRoot(publicRoot.string());
  if (!headlessMode) {
    audio.init();
  }

  westgate::GameSession session;
  session.init(world, &player, &physics);

  westgate::HudUiState ui;
  ui.devMode = cliDevMode;
  ui.savePath = (assetsRoot.parent_path() / "westgate_save.json").string();
  ui.settingsPath = (assetsRoot.parent_path() / "westgate_settings.json").string();

  westgate::GameSettings settings;
  settings.loadFromFile(ui.settingsPath);
  if (!cliPresetOverride.empty()) {
    if (cliPresetOverride == "low") settings.applyGraphicsPreset(westgate::GraphicsPreset::Low);
    else if (cliPresetOverride == "medium") settings.applyGraphicsPreset(westgate::GraphicsPreset::Medium);
    else if (cliPresetOverride == "high") settings.applyGraphicsPreset(westgate::GraphicsPreset::High);
    else if (cliPresetOverride == "ultra") settings.applyGraphicsPreset(westgate::GraphicsPreset::Ultra);
  }
  if (cliShowProfiler) {
    settings.showPassProfiler = true;
  }

  ui.saveFileExists = std::filesystem::exists(ui.savePath);
  if (!headlessMode) {
    if (ui.saveFileExists && !cliNewGame) {
      session.loadFromFile(ui.savePath);
      ui.savedStoryStep = session.storyStep();
      ui.savedCashUsd = session.playerCash();
    } else {
      session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Sunset);
    }
  } else {
    if (ui.saveFileExists && (cliContinue || cliScreenOverride == "main-menu" || cliScreenOverride == "pause")) {
      session.loadFromFile(ui.savePath);
      ui.savedStoryStep = session.storyStep();
      ui.savedCashUsd = session.playerCash();
    }
    ui.showPhone = headlessShowPhone;
    ui.instantPhoneSlide = true;
    ui.phoneOs.activeApp = static_cast<westgate::PhoneAppId>(headlessPhoneApp);
  }

  // Determine initial AAA client screen state
  ui.screen = headlessMode ? westgate::AppScreen::InGame : westgate::AppScreen::MainMenu;
  if (cliContinue || cliSkipMenu) {
    ui.screen = westgate::AppScreen::InGame;
  } else if (cliNewGame) {
    session.init(world, &player, &physics);
    if (!session.storyChapters().empty()) {
      session.startStoryChapter(session.storyChapters().front().chapter, player, world, headlessMode ? nullptr : &audio, true);
    }
    ui.screen = westgate::AppScreen::InGame;
  }
  if (!cliScreenOverride.empty()) {
    if (cliScreenOverride == "main-menu") {
      ui.screen = westgate::AppScreen::MainMenu;
      if (todOverride.empty()) session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Sunset);
    } else if (cliScreenOverride == "pause") {
      ui.screen = westgate::AppScreen::Paused;
    } else if (cliScreenOverride == "settings") {
      ui.screen = westgate::AppScreen::MainMenu;
      ui.showSettings = true;
      if (todOverride.empty()) session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Sunset);
    } else if (cliScreenOverride == "atlas-2d" || cliScreenOverride == "atlas-3d") {
      ui.showFullMap = true;
      ui.mapRelief = cliScreenOverride == "atlas-3d";
    } else if (cliScreenOverride == "gameplay") {
      ui.screen = westgate::AppScreen::InGame;
    }
  }
  if (cliSettingsTab >= 0) {
    ui.showSettings = true;
    ui.settingsTab = cliSettingsTab;
  }

  if (headlessSuitIdx >= 0 && headlessSuitIdx < westgate::kPlayerSuitCount) {
    session.setPlayerSuit(static_cast<westgate::PlayerSuitPreset>(headlessSuitIdx));
  }
  if (headlessUnlockWeapons) {
    session.unlockAllWeapons();
  }
  {
    const int cfgSlot = (headlessGunsmithSlot >= 1 && headlessGunsmithSlot < static_cast<int>(session.weapons().size()))
      ? headlessGunsmithSlot
      : ((headlessSelectSlot >= 1 && headlessSelectSlot < static_cast<int>(session.weapons().size())) ? headlessSelectSlot : 2);
    const auto& cw = session.weapons()[static_cast<size_t>(cfgSlot)];
    if (headlessWepOptic >= 0 || headlessWepMuzzle >= 0 || headlessWepUnder >= 0 || headlessWepMag >= 0 || headlessWepBodyFin >= 0) {
      session.configureWeaponSlot(
        cfgSlot,
        headlessWepOptic >= 0 ? static_cast<westgate::WeaponOpticKind>(std::clamp(headlessWepOptic, 0, 4)) : cw.optic,
        headlessWepMuzzle >= 0 ? static_cast<westgate::WeaponMuzzleKind>(std::clamp(headlessWepMuzzle, 0, 4)) : cw.muzzle,
        headlessWepUnder >= 0 ? static_cast<westgate::WeaponUnderbarrelKind>(std::clamp(headlessWepUnder, 0, 3)) : cw.underbarrel,
        headlessWepMag >= 0 ? static_cast<westgate::WeaponMagKind>(std::clamp(headlessWepMag, 0, 2)) : cw.mag,
        headlessWepBodyFin >= 0 ? static_cast<westgate::WeaponFinishKind>(std::clamp(headlessWepBodyFin, 0, 7)) : cw.bodyFinish
      );
    }
    if (headlessWepAccFin >= 0 || headlessWepHwFin >= 0 || headlessWepReticle >= 0) {
      const auto& cw2 = session.weapons()[static_cast<size_t>(cfgSlot)];
      session.configureWeaponZones(
        cfgSlot,
        cw2.bodyFinish,
        headlessWepAccFin >= 0 ? static_cast<westgate::WeaponFinishKind>(std::clamp(headlessWepAccFin, 0, 7)) : cw2.accentFinish,
        headlessWepHwFin >= 0 ? static_cast<westgate::WeaponFinishKind>(std::clamp(headlessWepHwFin, 0, 7)) : cw2.hardwareFinish,
        cw2.surfaceSheen,
        headlessWepReticle >= 0 ? static_cast<uint8_t>(std::clamp(headlessWepReticle, 0, 4)) : cw2.reticleColorIdx
      );
    }
  }
  if (headlessFirstPerson) {
    session.setFirstPersonMode(true);
    player.setPitch(0.0f);
  }
  if (headlessMode && headlessGunsmithSlot >= 1 && headlessGunsmithSlot < static_cast<int>(session.weapons().size())) {
    // Headless verification: teleport player to physical Civic Armory Bench & open workbench
    session.teleportTo({74.0f, world.heightfield.sampleHeight(74.0f, -118.0f) + 1.0f, -118.0f}, 0.0f, player);
    session.setGunsmithOpen(true);
    session.setGunsmithSlot(headlessGunsmithSlot);
    session.setGunsmithAutoRotate(false);
    if (headlessGunsmithPreset >= 0) {
      session.setGunsmithCameraPreset(headlessGunsmithPreset);
    }
    if (hasHeadlessGunsmithYaw) {
      session.orbitGunsmith(headlessGunsmithYaw - session.gunsmithYaw(), 0.0f, 0.0f);
    }
    if (hasHeadlessGunsmithPitch) {
      session.orbitGunsmith(0.0f, headlessGunsmithPitch - session.gunsmithPitch(), 0.0f);
    }
    if (hasHeadlessGunsmithZoom) {
      session.orbitGunsmith(0.0f, 0.0f, headlessGunsmithZoom - session.gunsmithZoom());
    }
    if (hasHeadlessGunsmithTarget) {
      session.setGunsmithTargetOffset(
        glm::vec3(headlessGunsmithTarget[0], headlessGunsmithTarget[1], headlessGunsmithTarget[2]));
    }
  }
  if (headlessMode && headlessWardrobe) {
    // Headless verification: teleport player onto plaza in front of Vanguard Tailors Boutique & open fitting room
    session.teleportTo({52.0f, world.heightfield.sampleHeight(52.0f, -148.8f) + 1.0f, -148.8f}, 180.0f, player);
    session.setWardrobeOpen(true);
  }
  if (headlessContractIdx >= 0) {
    session.acceptContract(headlessContractIdx, world);
  }
  if (headlessStartChapter >= 0) {
    session.startStoryChapter(headlessStartChapter, player, world, nullptr, true);
  }
  if (headlessEnterApartment >= 0) {
    session.grantCurrencies(5000, 0, 0);
    session.buyApartment(headlessEnterApartment, nullptr);
    session.enterApartment(headlessEnterApartment, player, nullptr);
  }
  if (hasTeleportOverride) {
    session.teleportTo(teleportOverridePos, teleportOverrideYawDeg, player);
  }
  if (headlessPaintIdx >= 0) {
    session.setSelectedPaintIdx(headlessPaintIdx);
  }
  if (headlessSpawnVehKind >= 0 && headlessSpawnVehKind < static_cast<int>(westgate::kVehicleModelCount)) {
    const auto hk = static_cast<westgate::VehicleModelKind>(headlessSpawnVehKind);
    session.grantVehicleOwnership(hk);
    session.spawnPersonalVehicle(hk, session.selectedPaintIdx(), player, world, nullptr, headlessBoardVeh);
  }
  if (headlessShowcase) {
    // Model-review orbit: park the camera on the player's vehicle and let the showcase camera
    // frame it, so a capture can be used to judge the actual car model instead of a chase view.
    session.setShowcaseOrbitOpen(true);
    if (headlessShowcaseYaw != 0.0f) session.orbitShowcase(headlessShowcaseYaw, 0.0f, 0.0f);
    if (headlessShowcaseZoom != 0.0f) session.orbitShowcase(0.0f, 0.0f, headlessShowcaseZoom);
  }
  if (headlessDriveCam > 0) {
    for (int ci = 0; ci < headlessDriveCam; ++ci) session.cycleDriveCameraMode();
  }
  if (!todOverride.empty()) {
    if (todOverride == "sunset") session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Sunset);
    else if (todOverride == "night") session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Night);
    else if (todOverride == "dawn") session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Dawn);
    else session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Afternoon);
  }
  if (!weatherOverride.empty()) {
    if (weatherOverride == "overcast") session.setWeatherPreset(westgate::WeatherPreset::Overcast);
    else if (weatherOverride == "rain") session.setWeatherPreset(westgate::WeatherPreset::Rain);
    else if (weatherOverride == "storm" || weatherOverride == "thunderstorm") session.setWeatherPreset(westgate::WeatherPreset::Thunderstorm);
    else if (weatherOverride == "snow") session.setWeatherPreset(westgate::WeatherPreset::Snow);
    else session.setWeatherPreset(westgate::WeatherPreset::Clear);
  }

  float scale = headlessMode ? 1.0f : SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
  if (scale <= 0.0f) scale = 1.0f;
  const int initW = headlessMode ? headlessW : (cliHasRes ? headlessW : settings.resolutionWidth);
  const int initH = headlessMode ? headlessH : (cliHasRes ? headlessH : settings.resolutionHeight);

  SDL_Window* window = nullptr;
  westgate::WgpuContext gpu;
  if (headlessMode) {
    if (!gpu.initOffscreen(static_cast<uint32_t>(initW), static_cast<uint32_t>(initH), &err)) {
      std::fprintf(stderr, "WgpuContext offscreen init failed: %s\n", err.c_str());
      physics.shutdown();
      return 1;
    }
  } else {
    SDL_WindowFlags winFlags = SDL_WINDOW_RESIZABLE;
    if (settings.windowMode == westgate::WindowDisplayMode::ExclusiveFullscreen) winFlags |= SDL_WINDOW_FULLSCREEN;
    else if (settings.windowMode == westgate::WindowDisplayMode::BorderlessFullscreen) winFlags |= SDL_WINDOW_BORDERLESS;
    window = SDL_CreateWindow("WESTGATE BAY — VOSS // BLACK CONTRACT", initW, initH, winFlags);
    if (!window) {
      std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
      SDL_Quit();
      return 1;
    }
    if (!gpu.init(window, static_cast<uint32_t>(initW), static_cast<uint32_t>(initH), &err)) {
      std::fprintf(stderr, "WgpuContext init failed: %s\n", err.c_str());
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }
    // Apply the saved display mode through the shared path so a stale window flag from
    // SDL_CreateWindow can never leave the game borderless-but-windowed.
    applyDisplayMode(window, settings);
    if (ui.screen == westgate::AppScreen::InGame && !session.gunsmithOpen() && !session.wardrobeOpen() && !ui.showPhone && !ui.showSettings && !ui.showFullMap) {
      ui.mouseCaptured = true;
      SDL_SetWindowRelativeMouseMode(window, true);
    }
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.IniFilename = nullptr; // Clean standalone game client — never write debug imgui.ini
  westgate::loadWestgateUiFonts(io, assetsRoot, scale, ui.fonts);
  westgate::applyWestgateAaaTheme(scale);

  if (!headlessMode) {
    ImGui_ImplSDL3_InitForOther(window);
  }
  ImGui_ImplWGPU_InitInfo uiInfo{};
  uiInfo.Device = gpu.device();
  uiInfo.NumFramesInFlight = 3;
  uiInfo.RenderTargetFormat = gpu.surfaceFormat();
  uiInfo.DepthStencilFormat = WGPUTextureFormat_Undefined;
  ImGui_ImplWGPU_Init(&uiInfo);

  westgate::WorldRenderAssets renderAssets;
  std::string activeTailoredPresetId = westgate::GameSession::vossSuitPresetId(session.playerSuit());
  if (hasVoss && activeTailoredPresetId != "noir") {
    westgate::CharacterTailor::applyBusinessSuitTailoring(bizModel, vossModel, publicRoot, activeTailoredPresetId);
  }
  renderAssets.assetsRoot = publicRoot.string();
  renderAssets.playerBody = hasBody ? &bodyModel : nullptr;
  renderAssets.playerShorts = hasShorts ? &shortsModel : nullptr;
  renderAssets.playerHair = hasHair ? &hairModel : nullptr;
  renderAssets.vanguardSoldier = hasVoss ? &vossModel : nullptr;
  renderAssets.businessModel = hasBiz ? &bizModel : nullptr;
  renderAssets.civilianModel = hasCiv ? &civModel : nullptr;
  renderAssets.policeModel = hasPol ? &polModel : nullptr;
  renderAssets.securityModel = hasSec ? &secModel : nullptr;
  renderAssets.militaryModel = hasMil ? &milModel : nullptr;
  renderAssets.constructionModel = hasCon ? &conModel : nullptr;
  renderAssets.sportsModel = hasSpt ? &sptModel : nullptr;
  renderAssets.deliveryModel = hasDel ? &delModel : nullptr;
  renderAssets.firefighterModel = hasFir ? &firModel : nullptr;
  renderAssets.dogHuskyModel = hasDog ? &dogModel : nullptr;
  renderAssets.deerModel = hasDeer ? &deerModel : nullptr;
  if (hasCiv) for (const auto& m : civVariantModels) renderAssets.civilianVariants.push_back(&m);
  if (hasDel) for (const auto& m : delVariantModels) renderAssets.deliveryVariants.push_back(&m);
  if (hasBiz) for (const auto& m : bizVariantModels) renderAssets.businessVariants.push_back(&m);
  if (hasSpt) for (const auto& m : sptVariantModels) renderAssets.sportsVariants.push_back(&m);
  if (hasCon) for (const auto& m : conVariantModels) renderAssets.constructionVariants.push_back(&m);
  if (hasFir) for (const auto& m : firVariantModels) renderAssets.firefighterVariants.push_back(&m);

  // Engrave the player's own build codes onto the receiver plates before the
  // weapon textures are baked at renderer init.
  {
    std::array<std::string, 5> buildCodes{{"", "", "", "", ""}};
    const auto& weps = session.weapons();
    const char* ids[5] = {"pistol", "carbine", "smg", "shotgun", "dmr"};
    for (size_t i = 0; i < 5 && i + 1 < weps.size(); ++i) {
      for (size_t k = 0; k + 1 < weps.size(); ++k) {
        if (weps[k].id == ids[i]) { buildCodes[i] = weps[k].serialTag; break; }
      }
    }
    westgate::WeaponSystem3D::setSerialPlateBuildCodes(buildCodes);
  }

  westgate::WorldRenderer renderer;
  std::filesystem::path shaderPath = assetsRoot / "shaders" / "westgate.wgsl";
  if (std::filesystem::exists("native/shaders/westgate.wgsl")) {
    shaderPath = "native/shaders/westgate.wgsl";
  }
  if (!renderer.init(gpu, world, shaderPath.string(), renderAssets, &err)) {
    std::fprintf(stderr, "WorldRenderer init failed: %s\n", err.c_str());
    ImGui_ImplWGPU_Shutdown();
    if (!headlessMode) ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    gpu.shutdown();
    if (window) SDL_DestroyWindow(window);
    if (!headlessMode) SDL_Quit();
    return 1;
  }

  // Clear WestgateLauncher boot-interrupt lock now that WebGPU + WorldRenderer initialized cleanly!
  {
    std::error_code lockEc;
    std::filesystem::remove(assetsRoot.parent_path() / "westgate_boot_in_progress.lock", lockEc);
  }

  // Reclaim ~600 MB of CPU staging RAM now that all 25 civilian PBR variants & NPC meshes are uploaded to GPU!
  // (Keep bizModel + vossModel intact so live Savile Row wardrobe switching on Julian Voss remains instant.)
  civVariantModels.clear(); civVariantModels.shrink_to_fit();
  delVariantModels.clear(); delVariantModels.shrink_to_fit();
  bizVariantModels.clear(); bizVariantModels.shrink_to_fit();
  sptVariantModels.clear(); sptVariantModels.shrink_to_fit();
  conVariantModels.clear(); conVariantModels.shrink_to_fit();
  firVariantModels.clear(); firVariantModels.shrink_to_fit();
  for (westgate::GltfModel* npcMdl : {&civModel, &polModel, &secModel, &milModel, &conModel, &sptModel, &delModel, &firModel}) {
    npcMdl->textures.clear();
    npcMdl->textures.shrink_to_fit();
  }

  applyLiveClientSettings(settings, window, gpu, renderer, streamer, session, audio, headlessMode);

  std::array<glm::mat4, westgate::kMaxSkinBones> palBody{}, palShorts{}, palHair{};
  std::array<glm::mat4, westgate::kMaxSkinBones> palOppBody{}, palOppShorts{}, palOppHair{};
  std::array<glm::mat4, westgate::kMaxSkinBones> palSpecBody{}, palSpecShorts{}, palSpecHair{};
  std::vector<std::array<glm::mat4, westgate::kMaxSkinBones>> npcPalettes(westgate::kMaxSkinSlots);
  palBody.fill(glm::mat4(1.0f));
  palShorts.fill(glm::mat4(1.0f));
  palHair.fill(glm::mat4(1.0f));
  palOppBody.fill(glm::mat4(1.0f));
  palOppShorts.fill(glm::mat4(1.0f));
  palOppHair.fill(glm::mat4(1.0f));
  palSpecBody.fill(glm::mat4(1.0f));
  palSpecShorts.fill(glm::mat4(1.0f));
  palSpecHair.fill(glm::mat4(1.0f));

  bool running = true;
  westgate::FrameTimer timer;
  float physicsAccum = 0.0f;
  float elapsedSec = 0.0f;
  float prevPlayerYaw = player.yaw();
  float turnBankSmooth = 0.0f;
  float weaponHoldSmooth = 0.0f;
  float aimSmooth = 0.0f;
  float fistSmooth = 0.0f;
  float crouchSmooth = 0.0f;
  float airSmooth = 0.0f;
  westgate::CharacterAnimState playerAnimState{};
  westgate::CharacterAnimState pitOppAnimState{};
  westgate::CharacterAnimState specRedAnimState{};
  westgate::CharacterAnimState specBlueAnimState{};
  std::unordered_map<uint32_t, westgate::CharacterAnimState> npcAnimStates;
  std::vector<westgate::SkinnedRenderCharacter> renderChars;
  std::vector<westgate::DynamicPropPose> dynamicProps;
  std::vector<westgate::DynamicPropPose> civilianHeldProps;
  std::vector<westgate::WeaponPartDrawInstance> weaponPartInstances;

  int headlessStep = 0;
  float menuClockSec = 0.0f;
  while (running) {
    const auto frameStartTime = std::chrono::steady_clock::now();
    const float dt = headlessMode ? (1.0f / 60.0f) : static_cast<float>(timer.tickSeconds());
    menuClockSec += dt;
    if (ui.saveStatusTimer > 0.0f) {
      ui.saveStatusTimer = std::max(0.0f, ui.saveStatusTimer - dt);
    }

    westgate::GameInputFrame gameInput{};
    const float sensScale = (session.isAiming() && session.isRangedWeapon()) ? settings.adsSensitivityMult : 1.0f;
    gameInput.moveInput.lookSensitivity = settings.mouseSensitivity * sensScale;
    gameInput.moveInput.invertY = settings.invertMouseY;
    float lookDx = 0.0f;
    float lookDy = 0.0f;
    bool jumpPressed = false;
    glm::vec3 pHandWorld{0.0f};
    glm::quat pWeapWorldRot(1.0f, 0.0f, 0.0f, 0.0f);
    bool hasPlayerHandWorld = false;

    const std::string desiredPresetId = westgate::GameSession::vossSuitPresetId(session.playerSuit());
    if (hasVoss && desiredPresetId != activeTailoredPresetId) {
      activeTailoredPresetId = desiredPresetId;
      westgate::CharacterTailor::applyBusinessSuitTailoring(bizModel, vossModel, publicRoot, activeTailoredPresetId);
      renderer.rebuildProtagonistMesh(gpu, vossModel);
    }

    if (headlessMode) {
      if (ui.screen == westgate::AppScreen::InGame) {
        if (headlessWalkForward) {
          gameInput.moveInput.moveForward = 1.0f;
        }
        if (hasHeadlessDrive) {
          gameInput.moveInput.moveForward = headlessDriveFwd;
          gameInput.moveInput.moveRight = headlessDriveRight;
          gameInput.moveInput.jump = headlessDriveJump;
        }
        if (headlessStep == 1 && headlessSelectSlot >= 0) {
          gameInput.selectWeaponSlot = headlessSelectSlot;
        }
        if (headlessAimDown) {
          gameInput.aimDown = true;
        }
        gameInput.moveInput.firstPersonLook = session.firstPersonMode() && !session.inVehicle();
      }
      if (headlessTestReconfigure && headlessStep == 2) {
        // Simulate Windows swapchain SubOptimal depth recreation mid-movement to verify zero frozen SSAO silhouette
        gpu.reconfigureSurface(true);
      }
    } else {
      SDL_Event ev;
      while (SDL_PollEvent(&ev)) {
        ImGui_ImplSDL3_ProcessEvent(&ev);
        if (ev.type == SDL_EVENT_QUIT) running = false;
        if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && ev.window.windowID == SDL_GetWindowID(window)) running = false;
        if (ev.type == SDL_EVENT_MOUSE_MOTION && ui.screen == westgate::AppScreen::InGame && !ui.showSettings && !ui.showFullMap) {
          if (ui.showWeaponWheel) {
            ui.weaponWheelCursorOffset.x += ev.motion.xrel;
            ui.weaponWheelCursorOffset.y += ev.motion.yrel;
          } else if (session.gunsmithOpen()) {
            if (!io.WantCaptureMouse && (ev.motion.state & SDL_BUTTON_LMASK) != 0) {
              session.setGunsmithAutoRotate(false);
              session.orbitGunsmith(-ev.motion.xrel * 0.0085f, ev.motion.yrel * 0.0065f, 0.0f);
            }
          } else if (session.wardrobeOpen()) {
            if (!io.WantCaptureMouse && (ev.motion.state & SDL_BUTTON_LMASK) != 0) {
              session.orbitWardrobe(-ev.motion.xrel * 0.0085f, ev.motion.yrel * 0.0065f, 0.0f);
            }
          } else if (session.garageOpen()) {
            if (!io.WantCaptureMouse && (ev.motion.state & SDL_BUTTON_LMASK) != 0) {
              session.setGarageAutoRotate(false);
              session.orbitGarage(-ev.motion.xrel * 0.0085f, ev.motion.yrel * 0.0065f, 0.0f);
            }
          } else if (session.showcaseOrbitOpen() && ui.mouseCaptured && !ui.showPhone) {
            session.orbitShowcase(-ev.motion.xrel * 0.0065f, ev.motion.yrel * 0.0055f, 0.0f);
          } else if (ui.mouseCaptured && !ui.showPhone && !session.bookieOpen()) {
            const float zoomScale = session.binocularsOpen() ? (2.0f / std::max(2.0f, session.binocularsZoom())) : 1.0f;
            lookDx += ev.motion.xrel * zoomScale;
            lookDy += ev.motion.yrel * zoomScale;
          }
        }
        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
            ui.screen == westgate::AppScreen::InGame && !ui.showSettings && !ui.showFullMap &&
            !session.anyStudioModalOpen() && !session.isPlayerDead() && !ui.showPhone && !ui.showWeaponWheel) {
          if (!ui.mouseCaptured && !io.WantCaptureMouse && ev.button.button == SDL_BUTTON_LEFT) {
            ui.mouseCaptured = true;
            SDL_SetWindowRelativeMouseMode(window, true);
          } else if (ui.mouseCaptured && ev.button.button == SDL_BUTTON_LEFT) {
            gameInput.firePressed = true;
          }
        }
        if (ev.type == SDL_EVENT_MOUSE_WHEEL && ui.screen == westgate::AppScreen::InGame && !ui.showSettings && !ui.showFullMap) {
          if (session.gunsmithOpen()) {
            if (!io.WantCaptureMouse) {
              session.orbitGunsmith(0.0f, 0.0f, -ev.wheel.y * 0.055f);
            }
          } else if (session.wardrobeOpen()) {
            if (!io.WantCaptureMouse) {
              session.orbitWardrobe(0.0f, 0.0f, -ev.wheel.y * 0.12f);
            }
          } else if (session.garageOpen()) {
            if (!io.WantCaptureMouse) {
              session.orbitGarage(0.0f, 0.0f, -ev.wheel.y * 0.42f);
            }
          } else if (session.binocularsOpen()) {
            session.adjustBinocularsZoom(ev.wheel.y * 0.75f);
          } else if (session.showcaseOrbitOpen()) {
            session.orbitShowcase(0.0f, 0.0f, -ev.wheel.y * 0.45f);
          } else if (!ui.showPhone && !session.bookieOpen()) {
            int slot = session.activeWeaponIdx() + (ev.wheel.y > 0 ? -1 : 1);
            const int maxS = static_cast<int>(session.weapons().size()) - 1;
            if (slot < 0) slot = maxS;
            if (slot > maxS) slot = 0;
            gameInput.selectWeaponSlot = slot;
          }
        }
        if (ev.type == SDL_EVENT_KEY_UP && ev.key.scancode == SDL_SCANCODE_TAB) {
          if (ui.showWeaponWheel) {
            session.selectWeaponSlotDirect(ui.weaponWheelHoverSlot);
            ui.showWeaponWheel = false;
          }
        }
        if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
          const SDL_Scancode sc = ev.key.scancode;
          // [F11] or [Alt+Enter]: window <-> desktop fullscreen. Works from any screen, including
          // the main menu, so the display never has to be changed through the settings modal.
          const bool altEnter = (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) &&
                                ((ev.key.mod & SDL_KMOD_ALT) != 0);
          if (sc == SDL_SCANCODE_F11 || altEnter) {
            toggleFullscreenMode(window, settings, ui.settingsPath);
            if (ui.mouseCaptured) SDL_SetWindowRelativeMouseMode(window, true);
            continue;
          }
          if (ui.showFullMap && ImGui::GetIO().WantTextInput && sc != SDL_SCANCODE_ESCAPE) continue;
          if (sc == SDL_SCANCODE_M && !ui.showSettings) {
            ui.showFullMap = !ui.showFullMap;
            ui.showWeaponWheel = false;
            if (ui.showFullMap) {
              if (ui.mouseCaptured) {
                ui.mouseCaptured = false;
                SDL_SetWindowRelativeMouseMode(window, false);
              }
            } else if (ui.screen == westgate::AppScreen::InGame && !session.anyStudioModalOpen() && !ui.showPhone) {
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
            }
          } else if (ui.showFullMap && sc == SDL_SCANCODE_C) {
            ui.mapPanWorld = {player.position().x, player.position().z};
            ui.mapZoom = std::max(2.8f, ui.mapZoom);
          } else if (ui.showFullMap && sc == SDL_SCANCODE_R) {
            ui.mapPanWorld = glm::vec2((world.worldMin+world.worldMax)*.5f);
            ui.mapZoom = 1.0f;
          } else if (ui.showFullMap && sc == SDL_SCANCODE_V) {
            ui.mapRelief = !ui.mapRelief;
          } else if (sc == SDL_SCANCODE_ESCAPE) {
            if (ui.showFullMap) {
              ui.showFullMap = false;
              if (ui.screen == westgate::AppScreen::InGame && !session.anyStudioModalOpen() && !ui.showPhone) {
                ui.mouseCaptured = true;
                SDL_SetWindowRelativeMouseMode(window, true);
              }
            } else if (ui.showWeaponWheel) {
              ui.showWeaponWheel = false;
            } else if (ui.showSettings) {
              ui.showSettings = false;
            } else if (session.gunsmithOpen()) {
              session.setGunsmithOpen(false);
              session.saveToFile(ui.savePath);
              ui.saveFileExists = true;
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
            } else if (session.wardrobeOpen()) {
              session.setWardrobeOpen(false);
              session.saveToFile(ui.savePath);
              ui.saveFileExists = true;
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
            } else if (session.garageOpen()) {
              session.setGarageOpen(false);
              session.saveToFile(ui.savePath);
              ui.saveFileExists = true;
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
            } else if (session.bookieOpen()) {
              session.setBookieOpen(false);
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
            } else if (session.binocularsOpen()) {
              session.setBinocularsOpen(false);
            } else if (session.showcaseOrbitOpen()) {
              session.setShowcaseOrbitOpen(false);
            } else if (ui.showPhone) {
              ui.showPhone = false;
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
            } else if (ui.screen == westgate::AppScreen::InGame) {
              ui.screen = westgate::AppScreen::Paused;
              ui.mouseCaptured = false;
              SDL_SetWindowRelativeMouseMode(window, false);
              audio.setPaused(true);
            } else if (ui.screen == westgate::AppScreen::Paused) {
              ui.screen = westgate::AppScreen::InGame;
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
              audio.setPaused(false);
            } else if (ui.screen == westgate::AppScreen::MainMenu) {
              ui.showSettings = true;
            }
          } else if (sc == SDL_SCANCODE_F3) {
            settings.showPassProfiler = !settings.showPassProfiler;
            ui.requestApplySettings = true;
          } else if (sc == SDL_SCANCODE_F10 && ui.screen == westgate::AppScreen::InGame) {
            ui.mouseCaptured = !ui.mouseCaptured;
            SDL_SetWindowRelativeMouseMode(window, ui.mouseCaptured);
          } else if (sc == SDL_SCANCODE_TAB && ui.screen == westgate::AppScreen::InGame && !ui.showSettings && !ui.showFullMap) {
            if (ui.showPhone) {
              ui.showPhone = false;
              ui.mouseCaptured = true;
              SDL_SetWindowRelativeMouseMode(window, true);
            } else if (!session.anyStudioModalOpen() && !session.inVehicle() && !session.isPlayerDead()) {
              ui.showWeaponWheel = true;
              ui.weaponWheelCursorOffset = {0.0f, 0.0f};
              ui.weaponWheelHoverSlot = session.activeWeaponIdx();
            }
          } else if (ui.screen == westgate::AppScreen::InGame && !ui.showSettings && !ui.showFullMap) {
            if (sc == SDL_SCANCODE_F5) {
              session.toggleFirstPersonMode();
            } else if (sc == SDL_SCANCODE_O && !session.anyStudioModalOpen()) {
              session.toggleShowcaseOrbit();
            } else if (sc == SDL_SCANCODE_P || sc == SDL_SCANCODE_UP) {
              if (!session.anyStudioModalOpen()) {
                ui.showPhone = !ui.showPhone;
                ui.showWeaponWheel = false;
                if (ui.showPhone && ui.mouseCaptured) {
                  ui.mouseCaptured = false;
                  SDL_SetWindowRelativeMouseMode(window, false);
                } else if (!ui.showPhone && !ui.mouseCaptured) {
                  ui.mouseCaptured = true;
                  SDL_SetWindowRelativeMouseMode(window, true);
                }
              }
            } else if (sc == SDL_SCANCODE_F9 && ui.devMode) {
              ui.showTelemetry = !ui.showTelemetry;
            } else if (sc == SDL_SCANCODE_F1 && ui.devMode) {
              session.teleportTo({world.fightPitPos.x, world.fightPitPos.y + 1.0f, world.fightPitPos.z - 2.6f}, 0.0f, player);
            } else if (sc == SDL_SCANCODE_T) {
              session.cycleTimeOfDay();
            } else if (sc == SDL_SCANCODE_Y) {
              session.cycleWeather();
            } else if (sc == SDL_SCANCODE_SPACE) {
              jumpPressed = true;
              gameInput.powerRepPressed = true;
            } else if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) {
              gameInput.answerPhonePressed = true;
            } else if (sc == SDL_SCANCODE_BACKSPACE) {
              gameInput.declinePhonePressed = true;
            } else if (sc == SDL_SCANCODE_G || sc == SDL_SCANCODE_F) {
              gameInput.interactPressed = true;
            } else if (sc == SDL_SCANCODE_B) {
              if (!session.contextPrompt().empty() || session.inVehicle()) {
                gameInput.actionPressed = true;
              } else {
                session.toggleBinoculars();
              }
            } else if (sc == SDL_SCANCODE_H) {
              if (session.inVehicle() || !session.contextPrompt().empty()) {
                gameInput.secondaryAction = true;
              } else {
                session.toggleHolster();
              }
            } else if (sc == SDL_SCANCODE_Q) {
              if (session.inVehicle()) {
                session.toggleTurnSignal(-1);
              } else if (session.isRangedWeapon()) {
                session.toggleLean(-1);
              } else {
                gameInput.uppercutPressed = true;
              }
            } else if (sc == SDL_SCANCODE_E) {
              if (session.inVehicle()) {
                session.toggleTurnSignal(1);
              } else if (session.isRangedWeapon()) {
                session.toggleLean(1);
              } else {
                gameInput.kickPressed = true;
              }
            } else if (sc == SDL_SCANCODE_X) {
              gameInput.dodgePressed = true;
            } else if (sc == SDL_SCANCODE_V) {
              if (session.inVehicle()) {
                session.cycleDriveCameraMode();
              } else if (session.takedownReady()) {
                gameInput.takedownPressed = true;
              } else {
                session.toggleFirstPersonMode();
              }
            } else if (sc == SDL_SCANCODE_Z) {
              if (session.inVehicle()) {
                gameInput.cycleRadioPressed = true;
              } else {
                gameInput.grapplePressed = true;
              }
            } else if (sc == SDL_SCANCODE_U) {
              gameInput.takedownShootPressed = true;
            } else if (sc == SDL_SCANCODE_J) {
              gameInput.carryBodyPressed = true;
            } else if (sc == SDL_SCANCODE_R) {
              gameInput.reloadPressed = true;
              gameInput.rematchPressed = true;
            } else if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_6) {
              const int chosen = static_cast<int>(sc - SDL_SCANCODE_1);
              if (session.gunsmithOpen() && chosen >= 1) {
                session.setGunsmithSlot(chosen);
              } else {
                gameInput.selectWeaponSlot = chosen;
              }
            }
          }
        }
      }

      int pixW = 0, pixH = 0;
      SDL_GetWindowSizeInPixels(window, &pixW, &pixH);
      if (pixW <= 0 || pixH <= 0) {
        SDL_Delay(16);
        continue;
      }
      gpu.resize(static_cast<uint32_t>(pixW), static_cast<uint32_t>(pixH));

      const bool* keys = SDL_GetKeyboardState(nullptr);
      const SDL_MouseButtonFlags mouseButtons = SDL_GetMouseState(nullptr, nullptr);
      if (ui.screen == westgate::AppScreen::InGame && !ui.showSettings && !ui.showFullMap && !ui.showPhone && !session.anyStudioModalOpen()) {
        if (keys[SDL_SCANCODE_W]) gameInput.moveInput.moveForward += 1.0f;
        if (keys[SDL_SCANCODE_S]) gameInput.moveInput.moveForward -= 1.0f;
        if (keys[SDL_SCANCODE_D]) gameInput.moveInput.moveRight += 1.0f;
        if (keys[SDL_SCANCODE_A]) gameInput.moveInput.moveRight -= 1.0f;
        gameInput.moveInput.sprint = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
        gameInput.moveInput.crouch = keys[SDL_SCANCODE_C] || keys[SDL_SCANCODE_LCTRL];
        gameInput.moveInput.jump = jumpPressed || (session.inVehicle() && keys[SDL_SCANCODE_SPACE]);
        gameInput.moveInput.lookDeltaX = lookDx;
        gameInput.moveInput.lookDeltaY = lookDy;
        gameInput.moveInput.firstPersonLook = session.firstPersonMode() && !session.inVehicle();
        gameInput.fireDown = ui.mouseCaptured && !ui.showWeaponWheel && !session.binocularsOpen() && ((mouseButtons & SDL_BUTTON_LMASK) != 0);
        gameInput.aimDown = ui.mouseCaptured && !ui.showWeaponWheel && ((mouseButtons & SDL_BUTTON_RMASK) != 0);
        gameInput.useHeld = keys[SDL_SCANCODE_E] || keys[SDL_SCANCODE_F] || keys[SDL_SCANCODE_B];
      }
    }

    const bool simFrozen = (ui.screen == westgate::AppScreen::Paused || ui.showFullMap) && (!headlessMode || headlessStep > 4);
    if (!headlessMode) {
      audio.setPaused(simFrozen);
    }
    const float slowMoFactor = ui.showWeaponWheel ? 0.25f : 1.0f;
    const float simDt = simFrozen ? 0.0f : (dt * slowMoFactor);
    elapsedSec += simDt;
    if (!simFrozen) {
      const bool wasDead = session.isPlayerDead();
      session.update(simDt, gameInput, player, physics, world, headlessMode ? nullptr : &audio);
      if (!headlessMode && window && (session.anyStudioModalOpen() || session.isPlayerDead())) {
        ui.showPhone = false;
        ui.showWeaponWheel = false;
        if (ui.mouseCaptured) {
          ui.mouseCaptured = false;
          SDL_SetWindowRelativeMouseMode(window, false);
        }
      } else if (!headlessMode && window && wasDead && !session.isPlayerDead() && !ui.mouseCaptured) {
        ui.mouseCaptured = true;
        SDL_SetWindowRelativeMouseMode(window, true);
      }

      physicsAccum += simDt;
      constexpr float kFixedStep = 1.0f / 60.0f;
      while (physicsAccum >= kFixedStep) {
        physics.step(kFixedStep);
        physicsAccum -= kFixedStep;
      }
    }

    // Evaluate player skeletal parts with smooth crossfades, upper/lower combat layering, and procedural aiming/recoil
    const glm::vec3 pPos = player.position();
    const float rawYawDelta = player.yaw() - prevPlayerYaw;
    prevPlayerYaw = player.yaw();
    const float yawRate = std::clamp(rawYawDelta / std::max(0.004f, dt), -4.0f, 4.0f);
    turnBankSmooth += (yawRate * 0.25f - turnBankSmooth) * std::min(1.0f, dt * 10.0f);

    renderChars.clear();
    const auto mapNormalizedTime = [&](const std::string& clipId, float norm01) -> float {
      auto it = clips.find(clipId);
      if (it == clips.end()) return 0.0f;
      return std::clamp(norm01, 0.0f, 1.0f) * it->second.duration;
    };

    if (!session.inVehicle()) {
      const bool blocking = gameInput.aimDown && session.activeWeapon().isMelee && clips.count("block");
      const std::string atk = session.playerAttackClip();
      const bool moving = player.speed() > 0.35f;
      const std::string locoClip = session.playerAnimClip(player, false);
      const bool hasAtk = !atk.empty() && clips.count(atk);
      const float atkTime = hasAtk ? mapNormalizedTime(atk, session.playerAttackProgress()) : 0.0f;
      const float locoTime = (locoClip == "hit")
                               ? mapNormalizedTime("hit", session.playerHitAnimProgress())
                               : session.playerLocomotionTime();
      const std::string desiredBase = session.wardrobeOpen() && clips.count("Idle") ? std::string("Idle")
                                    : (!moving && hasAtk) ? atk
                                    : (moving && atk == "dodge" && hasAtk) ? atk
                                    : locoClip;
      const float desiredBaseTime = session.wardrobeOpen() ? elapsedSec
                                    : ((!moving && hasAtk) || (moving && atk == "dodge" && hasAtk))
                                      ? atkTime
                                      : locoTime;
      const std::string desiredUpper = session.wardrobeOpen() ? std::string()
                                       : (moving && hasAtk && atk != "dodge")
                                         ? atk
                                         : (moving && blocking ? std::string("block") : std::string());
      const float desiredUpperTime = (hasAtk && atk != "dodge") ? atkTime : elapsedSec;
      const float crossfadeSec = (hasAtk || blocking) ? 0.10f : 0.20f;

      westgate::CharacterAnimator::advanceAnimState(
        playerAnimState, desiredBase, desiredBaseTime, desiredUpper, desiredUpperTime, dt, crossfadeSec
      );

      const float targetWeaponHold = (!session.wardrobeOpen() && session.isRangedWeapon() && !hasAtk) ? 1.0f : 0.0f;
      const float targetAim = (!session.wardrobeOpen() && session.isRangedWeapon() && session.isAiming() && !hasAtk) ? 1.0f : 0.0f;
      const float targetFist = session.wardrobeOpen() ? 0.12f
                               : (session.activeWeapon().isMelee && (hasAtk || blocking || session.inMeleeCombatStance()))
                                 ? 1.0f
                                 : (session.activeWeapon().isMelee ? 0.18f : 0.28f);
      const float targetCrouch = player.crouching() ? 1.0f : 0.0f;
      const float targetAir = player.grounded() ? 0.0f : 1.0f;
      const float smoothAlpha = std::min(1.0f, dt * 14.0f);
      weaponHoldSmooth += (targetWeaponHold - weaponHoldSmooth) * smoothAlpha;
      aimSmooth += (targetAim - aimSmooth) * smoothAlpha;
      fistSmooth += (targetFist - fistSmooth) * smoothAlpha;
      crouchSmooth += (targetCrouch - crouchSmooth) * std::min(1.0f, dt * 12.0f);
      airSmooth += (targetAir - airSmooth) * std::min(1.0f, dt * 16.0f);

      westgate::CharacterPoseOverlay playerOverlay{};
      playerOverlay.timeSec = elapsedSec;
      playerOverlay.seed = 1.0f;
      playerOverlay.idleWeight = moving ? 0.15f : 1.0f;
      playerOverlay.sprintLean = player.sprinting() ? std::clamp(player.speed() / 8.6f, 0.0f, 1.0f) : 0.0f;
      playerOverlay.turnBank = moving ? turnBankSmooth : 0.0f;
      playerOverlay.headLookPitch = std::clamp(player.pitch(), -0.55f, 0.55f);
      playerOverlay.weaponHoldWeight = weaponHoldSmooth;
      playerOverlay.twoHandedWeapon = session.isTwoHandedWeapon();
      playerOverlay.aimWeight = aimSmooth;
      playerOverlay.recoilKick = session.recoilImpulse();
      playerOverlay.reloadProgress = session.reloadProgress();
      playerOverlay.fistWeight = fistSmooth;
      playerOverlay.crouchWeight = crouchSmooth;
      playerOverlay.airWeight = airSmooth;

      const auto weapMount = westgate::WeaponSystem3D::mountSpecForWeapon(session.activeWeapon().id);
      playerOverlay.hasVerticalForegrip = (session.activeWeapon().underbarrel == westgate::WeaponUnderbarrelKind::VerticalGrip);
      playerOverlay.weaponId = session.activeWeapon().id;
      playerOverlay.weaponMagKind = static_cast<int>(session.activeWeapon().mag);
      playerOverlay.weaponForegripLocal = weapMount.underPos;
      playerOverlay.weaponMagLocal = weapMount.magPos;
      glm::vec3 localWeapPos{0.20f, 1.15f, -0.26f};
      glm::quat localWeapRot(1.0f, 0.0f, 0.0f, 0.0f);
      bool hasIkWeapSocket = false;
      playerOverlay.outWeaponGripLocalPos = &localWeapPos;
      playerOverlay.outWeaponLocalRot = &localWeapRot;

      const glm::vec4 hitFlashCol(1.55f, 0.42f, 0.42f, 1.0f);
      const bool bareKnuckle = session.shouldUseBareKnuckleRig(world, pPos);
      const bool hidePlayerBody = !hasCamOverride && !session.wardrobeOpen() && !session.showcaseOrbitOpen() && (
        session.gunsmithOpen() ||
        session.garageOpen() ||
        session.binocularsOpen() ||
        session.firstPersonMode() ||
        (session.isAiming() && session.isRangedWeapon() &&
         session.activeWeapon().optic == westgate::WeaponOpticKind::SniperScope)
      );
      glm::vec3 playerRightHandWorld = pPos + glm::vec3(0.0f, 1.15f, 0.0f);

      if (!bareKnuckle && hasVoss) {
        vossAnim.evaluateState(playerAnimState, clips, palBody, &playerOverlay);
        hasIkWeapSocket = (weaponHoldSmooth > 0.01f);
        if (!hidePlayerBody) {
          const glm::vec4 vossTint = glm::mix(glm::vec4(1.0f), hitFlashCol, session.playerHitFlash());
          renderChars.push_back({pPos, player.yaw(), vossTint, westgate::SkinnedPartKind::VanguardSoldier, &palBody});
        }
        const float modelYaw = player.yaw() + 3.14159265f;
        const glm::quat charRot = glm::angleAxis(modelYaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 charWorld = glm::translate(glm::mat4(1.0f), pPos) * glm::mat4_cast(charRot);
        if (hasIkWeapSocket) {
          playerRightHandWorld = glm::vec3(charWorld * glm::vec4(localWeapPos, 1.0f));
          pWeapWorldRot = glm::normalize(charRot * localWeapRot);
        } else {
          const glm::vec3 localHand = vossAnim.animatedBonePos("RightHand", palBody, {0.22f, 1.10f, -0.25f});
          playerRightHandWorld = glm::vec3(charWorld * glm::vec4(localHand, 1.0f));
        }
      } else {
        const glm::vec4 playerTint = glm::mix(glm::vec4(1.0f), hitFlashCol, session.playerHitFlash());
        if (hasBody) {
          bodyAnim.evaluateState(playerAnimState, clips, palBody, &playerOverlay);
          hasIkWeapSocket = (weaponHoldSmooth > 0.01f);
          if (!hidePlayerBody) {
            renderChars.push_back({pPos, player.yaw(), playerTint, westgate::SkinnedPartKind::PlayerBody, &palBody});
          }
          const glm::quat charRot = glm::angleAxis(player.yaw(), glm::vec3(0.0f, 1.0f, 0.0f));
          const glm::mat4 charWorld = glm::translate(glm::mat4(1.0f), pPos) * glm::mat4_cast(charRot);
          if (hasIkWeapSocket) {
            playerRightHandWorld = glm::vec3(charWorld * glm::vec4(localWeapPos, 1.0f));
            pWeapWorldRot = glm::normalize(charRot * localWeapRot);
          } else {
            const glm::vec3 localHand = bodyAnim.animatedBonePos("RightHand", palBody, {0.22f, 1.10f, 0.25f});
            playerRightHandWorld = glm::vec3(charWorld * glm::vec4(localHand, 1.0f));
          }
        }
        if (hasShorts && !hidePlayerBody) {
          playerOverlay.outWeaponGripLocalPos = nullptr;
          playerOverlay.outWeaponLocalRot = nullptr;
          shortsAnim.evaluateState(playerAnimState, clips, palShorts, &playerOverlay);
          renderChars.push_back({pPos, player.yaw(), glm::vec4(0.84f, 0.22f, 0.22f, 1.0f), westgate::SkinnedPartKind::PlayerShorts, &palShorts});
        }
        if (hasHair && !hidePlayerBody) {
          playerOverlay.outWeaponGripLocalPos = nullptr;
          playerOverlay.outWeaponLocalRot = nullptr;
          hairAnim.evaluateState(playerAnimState, clips, palHair, &playerOverlay);
          renderChars.push_back({pPos, player.yaw(), glm::vec4(1.0f), westgate::SkinnedPartKind::PlayerHair, &palHair});
        }
      }
      // Cache playerRightHandWorld on a frame local for 3rd-person 3D modular weapon rendering below!
      pHandWorld = playerRightHandWorld;
      if (!hasIkWeapSocket) {
        const float aimPitch = -player.pitch() * (session.isAiming() ? 0.85f : 0.35f);
        pWeapWorldRot = glm::angleAxis(player.yaw(), glm::vec3(0.0f, 1.0f, 0.0f)) *
                        glm::angleAxis(aimPitch, glm::vec3(1.0f, 0.0f, 0.0f));
      }
      hasPlayerHandWorld = session.isRangedWeapon() && !session.isCarryingBody() && !hidePlayerBody;
    }

    auto mapPitClipTime = [&](const std::string& clipId, float stateTime) -> float {
      if (clipId == "hit") return mapNormalizedTime(clipId, stateTime / 0.55f);
      if (clipId == "uppercut" || clipId == "kick") return mapNormalizedTime(clipId, stateTime / 0.82f);
      if (clipId == "jab" || clipId == "cross" || clipId == "hook") return mapNormalizedTime(clipId, stateTime / 0.64f);
      if (clipId == "Walk") return stateTime * 1.45f;
      return stateTime;
    };

    // Iron Pit: Either Live AI-vs-AI Spectator Bout OR Player's Shirtless Championship Opponent (smooth crossfades!)
    const auto& spec = session.spectatorBout();
    if (spec.active && hasBody) {
      const auto& roster = session.pitRoster();
      const auto emitShirtlessFighter = [&](const westgate::SpectatorFighterState& fs,
                                            westgate::CharacterAnimState& animSt,
                                            float seed,
                                            std::array<glm::mat4, westgate::kMaxSkinBones>& pb,
                                            std::array<glm::mat4, westgate::kMaxSkinBones>& ps,
                                            std::array<glm::mat4, westgate::kMaxSkinBones>& ph) {
        const auto& def = roster[static_cast<size_t>(fs.fighterIdx)];
        const float xf = (fs.animClip == "Walk" || fs.animClip == "fight_idle") ? 0.18f : 0.10f;
        const float mappedT = mapPitClipTime(fs.animClip, fs.animTime);
        westgate::CharacterAnimator::advanceAnimState(animSt, fs.animClip, mappedT, "", 0.0f, dt, xf);
        westgate::CharacterPoseOverlay ov{};
        ov.timeSec = elapsedSec;
        ov.seed = seed;
        ov.idleWeight = (fs.animClip == "fight_idle") ? 1.0f : 0.15f;
        ov.fistWeight = (fs.animClip == "knockdown") ? 0.25f : 0.95f;
        ov.koProgress = fs.downed ? std::clamp(fs.animTime / 0.55f, 0.0f, 1.0f) : 0.0f;
        bodyAnim.evaluateState(animSt, clips, pb, &ov);
        const glm::vec4 bodyTint = glm::mix(glm::vec4(def.skinTint, 1.0f), glm::vec4(1.6f, 0.4f, 0.4f, 1.0f), fs.hitFlash);
        renderChars.push_back({fs.pos, fs.yawRad, bodyTint, westgate::SkinnedPartKind::PlayerBody, &pb});
        if (hasShorts) {
          shortsAnim.evaluateState(animSt, clips, ps, &ov);
          renderChars.push_back({fs.pos, fs.yawRad, glm::vec4(def.shortsTint, 1.0f), westgate::SkinnedPartKind::PlayerShorts, &ps});
        }
        if (hasHair) {
          hairAnim.evaluateState(animSt, clips, ph, &ov);
          renderChars.push_back({fs.pos, fs.yawRad, glm::vec4(def.hairTint, 1.0f), westgate::SkinnedPartKind::PlayerHair, &ph});
        }
      };
      emitShirtlessFighter(spec.red, specRedAnimState, 11.0f, palOppBody, palOppShorts, palOppHair);
      emitShirtlessFighter(spec.blue, specBlueAnimState, 23.0f, palSpecBody, palSpecShorts, palSpecHair);
    } else if (hasBody) {
      const auto& pit = session.ironPit();
      const float xf = (pit.animClip == "Walk" || pit.animClip == "fight_idle") ? 0.18f : 0.10f;
      const float mappedT = mapPitClipTime(pit.animClip, pit.animTime);
      westgate::CharacterAnimator::advanceAnimState(pitOppAnimState, pit.animClip, mappedT, "", 0.0f, dt, xf);
      westgate::CharacterPoseOverlay ov{};
      ov.timeSec = elapsedSec;
      ov.seed = 7.0f;
      ov.idleWeight = (pit.animClip == "fight_idle") ? 1.0f : 0.15f;
      ov.fistWeight = (pit.animClip == "knockdown") ? 0.25f : 0.95f;
      ov.koProgress = pit.defeated ? std::clamp(pit.animTime / 0.55f, 0.0f, 1.0f) : 0.0f;
      bodyAnim.evaluateState(pitOppAnimState, clips, palOppBody, &ov);
      const glm::vec4 oppTint = glm::mix(glm::vec4(pit.skinTint, 1.0f), glm::vec4(1.6f, 0.4f, 0.4f, 1.0f), pit.hitFlash);
      renderChars.push_back({pit.pos, pit.yawRad, oppTint, westgate::SkinnedPartKind::PlayerBody, &palOppBody});
      if (hasShorts) {
        shortsAnim.evaluateState(pitOppAnimState, clips, palOppShorts, &ov);
        renderChars.push_back({pit.pos, pit.yawRad, glm::vec4(pit.shortsTint, 1.0f), westgate::SkinnedPartKind::PlayerShorts, &palOppShorts});
      }
      if (hasHair) {
        hairAnim.evaluateState(pitOppAnimState, clips, palOppHair, &ov);
        renderChars.push_back({pit.pos, pit.yawRad, glm::vec4(pit.hairTint, 1.0f), westgate::SkinnedPartKind::PlayerHair, &palOppHair});
      }
    } else if (hasSpt) {
      const auto& pit = session.ironPit();
      westgate::CharacterAnimator::advanceAnimState(pitOppAnimState, pit.animClip, pit.animTime, "", 0.0f, dt, 0.14f);
      sptAnim.evaluateState(pitOppAnimState, clips, palOppBody);
      const glm::vec4 oppTint = glm::mix(glm::vec4(1.0f), glm::vec4(1.6f, 0.4f, 0.4f, 1.0f), pit.hitFlash);
      renderChars.push_back({pit.pos, pit.yawRad, oppTint, westgate::SkinnedPartKind::Sports, &palOppBody});
    }

    weaponPartInstances.clear();
    if (session.gunsmithOpen()) {
      const int gSlot = session.gunsmithSlot();
      const auto& gw = session.weapons()[static_cast<size_t>(gSlot)];
      const glm::vec3 gAnchor = session.gunsmithAnchorPos(player) -
                                glm::vec3(0.0f, 0.0f, session.recoilImpulse() * 0.028f);
      const glm::quat gRot = glm::angleAxis(-session.recoilImpulse() * 0.085f, glm::vec3(1.0f, 0.0f, 0.0f));
      westgate::WeaponSystem3D::appendAssembledWeapon(
        gAnchor,
        gRot,
        gw,
        session.recoilImpulse(),
        0.0f,
        1.0f,
        true,
        weaponPartInstances
      );
      session.setWeaponLaserSocketWorld(glm::vec3(0.0f), false);
    } else if (hasPlayerHandWorld && !session.inVehicle()) {
      westgate::WeaponSystem3D::appendAssembledWeapon(
        pHandWorld,
        pWeapWorldRot,
        session.activeWeapon(),
        session.recoilImpulse(),
        session.reloadProgress01(),
        1.0f,
        true,
        weaponPartInstances
      );
      const auto activeMount = westgate::WeaponSystem3D::mountSpecForWeapon(session.activeWeapon().id);
      const glm::vec3 laserSocketWorld = pHandWorld + pWeapWorldRot * (activeMount.underPos + glm::vec3(0.0f, -0.010f, 0.055f));
      session.setWeaponLaserSocketWorld(laserSocketWorld, true);
    } else {
      session.setWeaponLaserSocketWorld(glm::vec3(0.0f), false);
    }

    // Closest NPCs / Police / Contract Targets / Snipers / Heavies / Carried Corpses up to kMaxSkinSlots
    const float menuSweep = menuClockSec * 0.085f;
    const glm::vec3 menuCamPos(
      34.0f + std::sin(menuSweep) * 14.0f,
      21.0f + std::cos(menuSweep * 0.7f) * 2.4f,
      -52.0f + std::cos(menuSweep) * 12.0f
    );
    if (!headlessStageNpcs.empty()) {
      // Re-staged every frame: session start/reset rebuilds the NPC list, so a one-shot stage
      // silently disappears before the frame is drawn.
      session.clearReviewStagedNpcs();
      // Character review line-up: place each requested NPC kind/variant in a row in front of the
      // review camera, facing it, so every character asset can be judged on its own.
      glm::vec3 eye = hasCamOverride ? camOverridePos
                                     : (hasTeleportOverride ? teleportOverridePos + glm::vec3(0.0f, 1.7f, 0.0f)
                                                            : glm::vec3(0.0f, 6.0f, 0.0f));
      glm::vec3 fwd(0.0f, 0.0f, 1.0f);
      float lineDist = 4.5f;
      if (hasCamOverride) {
        const glm::vec3 d = camOverrideTarget - camOverridePos;
        const float len = glm::length(d);
        if (len > 0.001f) {
          fwd = d / len;
          lineDist = std::clamp(len * 0.55f, 2.6f, 13.0f);
        }
      }
      const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.0f, 1.0f, 0.0f)) + glm::vec3(1e-5f, 0.0f, 0.0f));
      struct StageEntry { westgate::NpcModelKind kind; uint8_t variant; };
      std::vector<StageEntry> entries;
      {
        std::string token;
        std::istringstream ss(headlessStageNpcs);
        while (std::getline(ss, token, ',')) {
          if (token.empty()) continue;
          std::string kindName = token;
          int variant = 0;
          const size_t colon = token.find(':');
          if (colon != std::string::npos) {
            kindName = token.substr(0, colon);
            variant = std::atoi(token.substr(colon + 1).c_str());
          }
          westgate::NpcModelKind kind = westgate::NpcModelKind::Civilian;
          if (kindName == "business") kind = westgate::NpcModelKind::Business;
          else if (kindName == "police") kind = westgate::NpcModelKind::Police;
          else if (kindName == "security") kind = westgate::NpcModelKind::Security;
          else if (kindName == "military" || kindName == "soldier") kind = westgate::NpcModelKind::Military;
          else if (kindName == "construction") kind = westgate::NpcModelKind::Construction;
          else if (kindName == "sports") kind = westgate::NpcModelKind::Sports;
          else if (kindName == "delivery") kind = westgate::NpcModelKind::Delivery;
          else if (kindName == "firefighter") kind = westgate::NpcModelKind::Firefighter;
          entries.push_back({kind, static_cast<uint8_t>(std::clamp(variant, 0, 15))});
        }
      }
      // NPC render culling is anchored on the player, so stand the player under the review camera
      // (the camera itself is overridden, this only affects which characters stream in).
      session.teleportTo(glm::vec3(eye.x, world.heightfield.sampleHeight(eye.x, eye.z) + 0.25f, eye.z),
                         0.0f, player);
      const float count = static_cast<float>(entries.size());
      for (size_t si = 0; si < entries.size(); ++si) {
        const float lateral = (static_cast<float>(si) - (count - 1.0f) * 0.5f) * 1.15f;
        glm::vec3 pos = eye + fwd * lineDist + right * lateral;
        // The rendered street surface sits ~1.72 m above the sampled heightfield (the same offset
      // the review cameras use), so place feet on the drawn pavement rather than in the terrain.
      pos.y = world.heightfield.sampleHeight(pos.x, pos.z) + 1.72f;
        const float faceYaw = std::atan2(eye.x - pos.x, eye.z - pos.z);
        session.stageReviewNpc(entries[si].kind, entries[si].variant, pos, faceYaw);
      }
      if (std::getenv("WESTGATE_CHAR_STATS")) {
      std::fprintf(stderr, "[stage-npcs] staged %zu characters\n", entries.size());
    }
    }

    const glm::vec3 cullOrigin = (ui.screen == westgate::AppScreen::MainMenu) ? glm::vec3(menuCamPos.x, 4.5f, menuCamPos.z - 40.0f) : pPos;
    if (std::getenv("WESTGATE_CHAR_STATS") && headlessStep < 3) {
      std::fprintf(stderr, "[chars] frame pPos=(%.1f,%.1f,%.1f)\n", cullOrigin.x, cullOrigin.y, cullOrigin.z);
      for (const auto& nq : session.npcs()) {
        if (nq.id > 1400) {
          std::fprintf(stderr, "[chars] staged id=%d kind=%d pos=(%.1f,%.1f,%.1f) dist=%.1f\n",
                       nq.id, static_cast<int>(nq.kind), nq.pos.x, nq.pos.y, nq.pos.z,
                       glm::distance(cullOrigin, nq.pos));
        }
      }
    }
    std::vector<std::pair<float, size_t>> sortedNpcs;
    sortedNpcs.reserve(session.npcs().size());
    for (size_t i = 0; i < session.npcs().size(); ++i) {
      if (session.npcs()[i].bodyHidden) continue;
      if (session.npcs()[i].reviewStaged) { sortedNpcs.emplace_back(0.0f, i); continue; }
      const float d = glm::distance(cullOrigin, session.npcs()[i].pos);
      if (d < 168.0f) sortedNpcs.emplace_back(d, i);
    }
    std::sort(sortedNpcs.begin(), sortedNpcs.end());

    // Pre-build standard NPC rifle/pistol templates for armed hostiles
    westgate::WeaponSlotState npcRifleTemplate{};
    npcRifleTemplate.id = "carbine";
    npcRifleTemplate.isMelee = false;
    npcRifleTemplate.optic = westgate::WeaponOpticKind::RedDot;
    npcRifleTemplate.muzzle = westgate::WeaponMuzzleKind::Compensator;
    npcRifleTemplate.underbarrel = westgate::WeaponUnderbarrelKind::VerticalGrip;
    npcRifleTemplate.mag = westgate::WeaponMagKind::Standard;
    npcRifleTemplate.finish = westgate::WeaponFinishKind::Obsidian;
    npcRifleTemplate.bodyFinish = westgate::WeaponFinishKind::Obsidian;
    npcRifleTemplate.accentFinish = westgate::WeaponFinishKind::Titanium;
    npcRifleTemplate.hardwareFinish = westgate::WeaponFinishKind::Obsidian;

    westgate::WeaponSlotState npcSniperTemplate = npcRifleTemplate;
    npcSniperTemplate.id = "dmr";
    npcSniperTemplate.optic = westgate::WeaponOpticKind::SniperScope;
    npcSniperTemplate.underbarrel = westgate::WeaponUnderbarrelKind::LaserSight;
    npcSniperTemplate.finish = westgate::WeaponFinishKind::Coyote;
    npcSniperTemplate.bodyFinish = westgate::WeaponFinishKind::Coyote;
    npcSniperTemplate.accentFinish = westgate::WeaponFinishKind::Olive;

    westgate::WeaponSlotState npcBossTemplate = npcSniperTemplate;
    npcBossTemplate.optic = westgate::WeaponOpticKind::Acog;
    npcBossTemplate.muzzle = westgate::WeaponMuzzleKind::Osprey;
    npcBossTemplate.mag = westgate::WeaponMagKind::Drum;
    npcBossTemplate.finish = westgate::WeaponFinishKind::Gold;
    npcBossTemplate.bodyFinish = westgate::WeaponFinishKind::Gold;
    npcBossTemplate.accentFinish = westgate::WeaponFinishKind::Obsidian;
    civilianHeldProps.clear();

    for (const auto& [dist, idx] : sortedNpcs) {
      if (renderChars.size() >= westgate::kMaxSkinSlots) break;
      const auto& npc = session.npcs()[idx];
      const size_t palIdx = renderChars.size();
      westgate::SkinnedPartKind part = westgate::SkinnedPartKind::Civilian;
      const westgate::CharacterAnimator* anim = &civAnim;
      bool ok = hasCiv;
      if (npc.kind == westgate::NpcModelKind::Business) {
        // Never render businessman (Julian Voss lookalike) for any NPC — remap cleanly to Civilian!
        part = westgate::SkinnedPartKind::Civilian;
        anim = &civAnim;
        ok = hasCiv;
      } else if (npc.kind == westgate::NpcModelKind::Police) {
        part = westgate::SkinnedPartKind::Police;
        anim = &polAnim;
        ok = hasPol;
      } else if (npc.kind == westgate::NpcModelKind::Security) {
        part = westgate::SkinnedPartKind::Security;
        anim = &secAnim;
        ok = hasSec;
      } else if (npc.kind == westgate::NpcModelKind::Military) {
        part = westgate::SkinnedPartKind::Military;
        anim = &milAnim;
        ok = hasMil;
      } else if (npc.kind == westgate::NpcModelKind::Construction) {
        part = westgate::SkinnedPartKind::Construction;
        anim = &conAnim;
        ok = hasCon;
      } else if (npc.kind == westgate::NpcModelKind::Sports) {
        part = westgate::SkinnedPartKind::Sports;
        anim = &sptAnim;
        ok = hasSpt;
      } else if (npc.kind == westgate::NpcModelKind::Delivery) {
        part = westgate::SkinnedPartKind::Delivery;
        anim = &delAnim;
        ok = hasDel;
      } else if (npc.kind == westgate::NpcModelKind::Firefighter) {
        part = westgate::SkinnedPartKind::Firefighter;
        anim = &firAnim;
        ok = hasFir;
      }
      if (!ok) continue;

      const bool isCarried = (!npc.alive && npc.id == session.carriedNpcId());
      auto& npcSt = npcAnimStates[static_cast<uint32_t>(npc.id)];
      const std::string clipUse = isCarried ? std::string("Idle") : npc.animClip;
      const bool isBrawlMove = (clipUse == "jab" || clipUse == "cross" || clipUse == "hook" ||
                                clipUse == "uppercut" || clipUse == "kick" || clipUse == "fight_idle");
      const float xf = (clipUse == "knockdown" || clipUse == "hit" || isBrawlMove) ? 0.11f : 0.22f;
      westgate::CharacterAnimator::advanceAnimState(npcSt, clipUse, npc.animTime, "", 0.0f, dt, xf);
      westgate::CharacterPoseOverlay npcOv{};
      npcOv.timeSec = elapsedSec;
      npcOv.seed = static_cast<float>(npc.id) * 1.73f;
      npcOv.idleWeight = (clipUse == "Idle") ? 1.0f : 0.1f;
      npcOv.koProgress = (!npc.alive && !isCarried) ? std::clamp(npc.deadTimer / 0.50f, 0.0f, 1.0f) : 0.0f;

      const bool npcArmed = (npc.isPolice || npc.isContractGuard ||
                             npc.role == westgate::EnemyRole::Ally ||
                             npc.role == westgate::EnemyRole::Boss) && npc.alive;
      if (npc.alive && npc.brawlingPlayer && dist < 52.0f) {
        npcOv.fistWeight = (clipUse == "fight_idle" || clipUse == "Walk" || clipUse == "Run") ? 0.90f : 0.35f;
      } else if (npcArmed && dist < 56.0f) {
        npcOv.weaponHoldWeight = 1.0f;
        npcOv.twoHandedWeapon = true;
        npcOv.aimWeight = (npc.alerted || session.wantedStars() > 0 || npc.sniperTracking || npc.role == westgate::EnemyRole::Ally) ? 0.85f : 0.30f;
      } else if (npc.alive && !npcArmed && dist < 52.0f) {
        if (npc.activity == westgate::CivilianActivity::Cowering) {
          npcOv.cowerWeight = 1.0f;
        } else if (!npc.fleeing) {
          if (npc.activity == westgate::CivilianActivity::CheckingPhone) {
            npcOv.phoneLookWeight = 1.0f;
          } else if (npc.carriedProp == westgate::CivilianPropKind::Phone) {
            npcOv.phoneLookWeight = (clipUse == "Idle") ? 0.90f : 0.62f;
          } else if (npc.carriedProp == westgate::CivilianPropKind::Coffee) {
            npcOv.carryCupWeight = 0.88f;
          } else if (npc.carriedProp == westgate::CivilianPropKind::Parcel) {
            npcOv.carryParcelWeight = 0.95f;
          } else if (npc.carriedProp == westgate::CivilianPropKind::Briefcase ||
                     npc.carriedProp == westgate::CivilianPropKind::ShoppingBag) {
            npcOv.carrySideWeight = 0.85f;
          }
          if (npc.activity == westgate::CivilianActivity::Conversing) {
            npcOv.talkGestureWeight = 0.85f;
          }
        }
      }
      anim->evaluateState(npcSt, clips, npcPalettes[palIdx], &npcOv);
      const glm::vec4 tint = glm::mix(glm::vec4(npc.colorTint, 1.0f), glm::vec4(1.6f, 0.4f, 0.4f, 1.0f), npc.hitFlash);
      const float npcScale = (npc.heightScale > 0.5f) ? npc.heightScale : 1.0f;

      if (isCarried) {
        // Drape carried corpse horizontally across Voss's right shoulder with walk sway
        const float sway = std::sin(session.playerLocomotionTime() * 6.0f) * 0.04f;
        const glm::vec3 fwd(std::sin(player.yaw()), 0.0f, std::cos(player.yaw()));
        const glm::vec3 right(fwd.z, 0.0f, -fwd.x);
        const glm::vec3 carryPos = pPos + glm::vec3(0.0f, 1.38f, 0.0f) + right * 0.16f - fwd * 0.12f;
        const glm::quat carryRot = glm::angleAxis(1.52f + sway, glm::vec3(0.0f, 0.0f, 1.0f)) *
                                   glm::angleAxis(0.28f, glm::vec3(1.0f, 0.0f, 0.0f));
        renderChars.push_back({carryPos, player.yaw(), tint, part, &npcPalettes[palIdx], carryRot, npcScale, npc.variantIdx});
      } else {
        renderChars.push_back({npc.pos, npc.yawRad, tint, part, &npcPalettes[palIdx], glm::quat(1.0f, 0.0f, 0.0f, 0.0f), npcScale, npc.variantIdx});
        const glm::mat4 npcWorld = glm::translate(glm::mat4(1.0f), npc.pos) *
                                   glm::rotate(glm::mat4(1.0f), npc.yawRad + 3.14159265f, glm::vec3(0.0f, 1.0f, 0.0f)) *
                                   glm::scale(glm::mat4(1.0f), glm::vec3(npcScale));
        if (!session.gunsmithOpen() && npcArmed && dist < 55.0f) {
          const glm::vec3 localHand = anim->animatedBonePos("RightHand", npcPalettes[palIdx], {0.20f, 1.08f, -0.24f});
          const glm::vec3 handW = glm::vec3(npcWorld * glm::vec4(localHand, 1.0f));
          const auto& wpl = (npc.role == westgate::EnemyRole::Boss) ? npcBossTemplate
                          : ((npc.role == westgate::EnemyRole::Sniper) ? npcSniperTemplate : npcRifleTemplate);
          const glm::quat npcGunRot = glm::angleAxis(npc.yawRad, glm::vec3(0.0f, 1.0f, 0.0f));
          westgate::WeaponSystem3D::appendAssembledWeapon(
            handW,
            npcGunRot,
            wpl,
            0.0f,
            0.0f,
            1.0f,
            dist < 28.0f,
            weaponPartInstances
          );
        } else if (!session.gunsmithOpen() && npc.alive && !npc.fleeing &&
                   npc.activity != westgate::CivilianActivity::Cowering &&
                   npc.carriedProp != westgate::CivilianPropKind::None && dist < 44.0f) {
          const glm::vec3 localRHand = anim->animatedBonePos("RightHand", npcPalettes[palIdx], {0.20f, 1.00f, -0.18f});
          const glm::vec3 handRW = glm::vec3(npcWorld * glm::vec4(localRHand, 1.0f));
          const glm::quat yawQ = glm::angleAxis(npc.yawRad, glm::vec3(0.0f, 1.0f, 0.0f));
          const glm::vec3 fwd(std::sin(npc.yawRad), 0.0f, std::cos(npc.yawRad));

          if (npc.carriedProp == westgate::CivilianPropKind::Phone) {
            // Sleek titanium PearPhone chassis + glowing OLED display
            const glm::quat phoneRot = yawQ * glm::angleAxis(-0.62f, glm::vec3(1.0f, 0.0f, 0.0f));
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, handRW + fwd * 0.03f + glm::vec3(0.0f, 0.02f, 0.0f),
                                         phoneRot, glm::vec3(0.038f, 0.005f, 0.076f), glm::vec3(0.14f, 0.15f, 0.18f), 0.0f, 0.22f});
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, handRW + fwd * 0.03f + glm::vec3(0.0f, 0.026f, 0.0f),
                                         phoneRot, glm::vec3(0.033f, 0.002f, 0.068f), glm::vec3(0.55f, 0.78f, 1.00f), 0.72f, 0.12f});
          } else if (npc.carriedProp == westgate::CivilianPropKind::Coffee) {
            // Takeout craft espresso cup + kraft sleeve + white sip lid
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, handRW + fwd * 0.03f + glm::vec3(0.0f, 0.045f, 0.0f),
                                         yawQ, glm::vec3(0.038f, 0.056f, 0.038f), glm::vec3(0.92f, 0.90f, 0.86f), 0.0f, 0.76f});
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, handRW + fwd * 0.03f + glm::vec3(0.0f, 0.045f, 0.0f),
                                         yawQ, glm::vec3(0.041f, 0.026f, 0.041f), glm::vec3(0.58f, 0.40f, 0.24f), 0.0f, 0.84f});
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, handRW + fwd * 0.03f + glm::vec3(0.0f, 0.106f, 0.0f),
                                         yawQ, glm::vec3(0.042f, 0.008f, 0.042f), glm::vec3(0.96f, 0.96f, 0.96f), 0.0f, 0.42f});
          } else if (npc.carriedProp == westgate::CivilianPropKind::Briefcase) {
            // Structured saddle/espresso leather executive attaché case
            const glm::vec3 caseCol = ((npc.id & 1) == 0) ? glm::vec3(0.24f, 0.13f, 0.07f) : glm::vec3(0.10f, 0.10f, 0.12f);
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, handRW - glm::vec3(0.0f, 0.16f, 0.0f),
                                         yawQ, glm::vec3(0.046f, 0.145f, 0.205f), caseCol, 0.0f, 0.34f});
          } else if (npc.carriedProp == westgate::CivilianPropKind::ShoppingBag) {
            // Luxury Sovereign Hills boutique shopping bag (cream, burgundy, emerald, or navy)
            static const glm::vec3 kBagPalette[4] = {
              {0.90f, 0.86f, 0.78f}, {0.48f, 0.12f, 0.16f}, {0.10f, 0.28f, 0.20f}, {0.12f, 0.16f, 0.28f}
            };
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, handRW - glm::vec3(0.0f, 0.18f, 0.0f),
                                         yawQ, glm::vec3(0.068f, 0.165f, 0.145f), kBagPalette[npc.id & 3], 0.0f, 0.56f});
          } else if (npc.carriedProp == westgate::CivilianPropKind::Parcel) {
            // Corrugated Westgate Express shipping box + packing tape strip held between both hands
            const glm::vec3 localLHand = anim->animatedBonePos("LeftHand", npcPalettes[palIdx], {-0.20f, 1.00f, -0.18f});
            const glm::vec3 handLW = glm::vec3(npcWorld * glm::vec4(localLHand, 1.0f));
            const glm::vec3 boxCenter = 0.5f * (handRW + handLW) + fwd * 0.06f + glm::vec3(0.0f, 0.04f, 0.0f);
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, boxCenter,
                                         yawQ, glm::vec3(0.165f, 0.125f, 0.145f), glm::vec3(0.68f, 0.50f, 0.31f), 0.0f, 0.82f});
            civilianHeldProps.push_back({westgate::DynamicPropKind::Crate, boxCenter + glm::vec3(0.0f, 0.127f, 0.0f),
                                         yawQ, glm::vec3(0.026f, 0.003f, 0.146f), glm::vec3(0.84f, 0.78f, 0.64f), 0.0f, 0.45f});
          }
        }
      }
    }

    // Living-World Quadruped Wildlife (Siberian Huskies & Alpine Deer with direct embedded clip skinning)
    for (const auto& w : session.wildlife()) {
      if (renderChars.size() >= westgate::kMaxSkinSlots) break;
      if (glm::distance(pPos, w.pos) > 150.0f) continue;
      const size_t palIdx = renderChars.size();
      if (w.kind == westgate::WildlifeKind::DogHusky && hasDog) {
        dogAnim.evaluateDirectEmbeddedClip(w.activeClip, w.animClock, npcPalettes[palIdx]);
        renderChars.push_back({
          w.pos + glm::vec3(0.0f, dogGroundOff, 0.0f),
          w.yawRad,
          glm::vec4(1.42f, 1.42f, 1.46f, 1.0f),
          westgate::SkinnedPartKind::DogHusky,
          &npcPalettes[palIdx],
          glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
          dogScale
        });
      } else if (w.kind == westgate::WildlifeKind::Deer && hasDeer) {
        deerAnim.evaluateDirectEmbeddedClip(w.activeClip, w.animClock, npcPalettes[palIdx]);
        renderChars.push_back({
          w.pos + glm::vec3(0.0f, deerGroundOff, 0.0f),
          w.yawRad,
          glm::vec4(1.32f, 1.28f, 1.24f, 1.0f),
          westgate::SkinnedPartKind::Deer,
          &npcPalettes[palIdx],
          glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
          deerScale
        });
      }
    }

    const bool shouldRenderFrame = !headlessMode || (headlessTestReconfigure && headlessStep == 1) || (headlessStep + 2 >= headlessFrames);
    if (shouldRenderFrame) {
      ImGui_ImplWGPU_NewFrame();
      if (headlessMode) {
        io.DisplaySize = ImVec2(static_cast<float>(gpu.width()), static_cast<float>(gpu.height()));
        io.DeltaTime = dt;
      } else {
        ImGui_ImplSDL3_NewFrame();
      }
      ImGui::NewFrame();

      westgate::drawWestgateHud(
        ui,
        settings,
        session,
        player,
        physics,
        world,
        gpu,
        renderer.telemetry(),
        headlessMode ? nullptr : &audio,
        headlessMode ? 60.0f : io.Framerate,
        elapsedSec
      );

      // Dispatch one-shot AAA UI actions emitted by Main Menu / Pause Menu / Settings Modal
      if (ui.requestApplySettings) {
        ui.requestApplySettings = false;
        applyLiveClientSettings(settings, window, gpu, renderer, streamer, session, audio, headlessMode);
      }
      if (ui.requestNewCampaign) {
        ui.requestNewCampaign = false;
        session.init(world, &player, &physics);
        session.setBaseFovDeg(settings.fieldOfViewDeg);
        session.setFirstPersonMode(settings.defaultFirstPerson);
        if (!session.storyChapters().empty()) {
          session.startStoryChapter(session.storyChapters().front().chapter, player, world, headlessMode ? nullptr : &audio, true);
        }
      }
      if (ui.requestLoadSave) {
        ui.requestLoadSave = false;
        session.loadFromFile(ui.savePath);
      }
      if (ui.requestEngageMouseCapture) {
        ui.requestEngageMouseCapture = false;
        if (window && !headlessMode) {
          ui.mouseCaptured = true;
          SDL_SetWindowRelativeMouseMode(window, true);
          audio.setPaused(false);
        }
      }
      if (ui.requestQuitApp) {
        ui.requestQuitApp = false;
        running = false;
      }

      ImGui::Render();
      if (ui.showFullMap) {
        // The opaque survey needs one UI pass, not a hidden frame of the PBR city.
        gpu.renderUiOnly(ImGui::GetDrawData());
      } else {
        physics.gatherDynamicProps(dynamicProps);
        dynamicProps.insert(dynamicProps.end(), civilianHeldProps.begin(), civilianHeldProps.end());

        // Live 3D Cinematic Skyline Camera on Main Menu vs Gameplay/Pause Camera
        glm::vec3 camPos;
        glm::vec3 camTgt;
        glm::vec3 focus;
        float activeFov = session.cameraFovDeg(gameInput.aimDown);
        if (hasCamOverride) {
          camPos = camOverridePos;
          camTgt = camOverrideTarget;
          focus = camOverrideTarget;
        } else if (ui.screen == westgate::AppScreen::MainMenu) {
          camPos = menuCamPos;
          camTgt = glm::vec3(42.0f + std::cos(menuSweep * 0.5f) * 10.0f, 13.5f, -168.0f);
          focus = camPos;
          activeFov = 58.0f;
        } else {
          camPos = session.cameraPosition(player);
          camTgt = session.cameraTarget(player);
          focus = session.gunsmithOpen() ? session.gunsmithAnchorPos(player)
                : (session.garageOpen() ? camTgt : pPos);
        }

        // Assemble First-Person 3D Viewmodel + Gloves locked to the exact eye camera
        const bool inSniperGlass = session.isAiming() && session.isRangedWeapon() &&
                                   session.activeWeapon().optic == westgate::WeaponOpticKind::SniperScope;
        if (!hasCamOverride && ui.screen != westgate::AppScreen::MainMenu &&
            !session.anyStudioModalOpen() && !session.binocularsOpen() && !session.showcaseOrbitOpen() &&
            !session.weaponHolstered() && !session.inVehicle() && session.firstPersonMode() && !inSniperGlass) {
          const bool meleeBlocking = gameInput.aimDown && session.activeWeapon().isMelee;
          westgate::WeaponSystem3D::appendFirstPersonViewmodel(
            camPos,
            camTgt,
            session.activeWeapon(),
            session.playerSuit(),
            session.adsBlend(),
            session.recoilImpulse(),
            session.reloadProgress01(),
            player.speed(),
            player.sprinting(),
            session.playerLocomotionTime(),
            turnBankSmooth,
            session.playerAttackClip(),
            session.playerAttackProgress(),
            meleeBlocking,
            weaponPartInstances
          );
        }

        auto worldMarkers = session.gatherWorldMarkers(elapsedSec);
        auto dynLights = session.gatherDynamicLights(world, player, elapsedSec);
        if (session.garageOpen()) {
          dynLights.push_back({camTgt + glm::vec3(0.0f, 4.2f, 0.0f), 15.0f, glm::vec3(1.0f, 0.96f, 0.90f), 3.6f});
          dynLights.push_back({camTgt + glm::vec3(3.2f, 2.0f, 2.8f), 11.0f, glm::vec3(0.45f, 0.82f, 1.0f), 2.2f});
        }

        if (std::getenv("WESTGATE_CHAR_STATS") && headlessStep < 2) {
          std::fprintf(stderr, "[chars] cam=(%.1f,%.1f,%.1f) renderChars=%zu\n",
                       camPos.x, camPos.y, camPos.z, renderChars.size());
          for (size_t ci = 0; ci < renderChars.size() && ci < 4; ++ci) {
            std::fprintf(stderr, "[chars]   rc pos=(%.1f,%.1f,%.1f) part=%d var=%d\n",
                         renderChars[ci].position.x, renderChars[ci].position.y,
                         renderChars[ci].position.z,
                         static_cast<int>(renderChars[ci].part), static_cast<int>(renderChars[ci].variantIdx));
          }
        }
        renderer.render(
          gpu,
          world,
          streamer,
          camPos,
          camTgt,
          focus,
          activeFov,
          elapsedSec,
          session.skyLighting(),
          renderChars,
          session.vehicles(),
          worldMarkers,
          dynLights,
          dynamicProps,
          true,
          session.gatherDynamicGlbProps(elapsedSec),
          weaponPartInstances,
          &session.vfx()
        );
      }
    }

    if (headlessMode) {
      ++headlessStep;
      if (headlessStep >= headlessFrames) {
        if (!gpu.saveOffscreenPng(headlessShotPath, &err)) {
          std::fprintf(stderr, "saveOffscreenPng failed: %s\n", err.c_str());
          running = false;
        } else {
          std::printf("[headless-shot] renderChars=%zu npcs=%zu\n", renderChars.size(), session.npcs().size());
        std::printf("[headless-shot] Wrote %ux%u PNG -> %s (GPU: %s, visChunks=%u, bldgs=%u, props=%u, veh=%u, chars=%u, sessionVeh=%zu)\n",
                      gpu.width(), gpu.height(), headlessShotPath.c_str(), gpu.adapterName().c_str(),
                      renderer.telemetry().visibleChunks, renderer.telemetry().drawnBuildings,
                      renderer.telemetry().drawnProps, renderer.telemetry().drawnVehicles,
                      renderer.telemetry().drawnCharacters, session.vehicles().size());
          running = false;
        }
      }
    } else if (!settings.vsync && settings.frameRateLimit > 0) {
      const auto targetDur = std::chrono::microseconds(1000000 / std::max(30, settings.frameRateLimit));
      const auto elapsedDur = std::chrono::steady_clock::now() - frameStartTime;
      if (elapsedDur < targetDur) {
        std::this_thread::sleep_for(targetDur - elapsedDur);
      }
    }
    (void)simDt;
  }

  if (!headlessMode) {
    session.saveToFile(ui.savePath);
  }
  westgate::shutdownWestgateMapAtlas();
  renderer.shutdown();
  ImGui_ImplWGPU_Shutdown();
  if (!headlessMode) ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  gpu.shutdown();
  if (!headlessMode) audio.shutdown();
  physics.shutdown();
  if (window) SDL_DestroyWindow(window);
  if (!headlessMode) SDL_Quit();
  return 0;
}
