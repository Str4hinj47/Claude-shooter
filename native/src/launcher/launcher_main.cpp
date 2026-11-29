#include "westgate/GameSettings.hpp"
#include "westgate/UiTheme.hpp"
#include "westgate/WgpuContext.hpp"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_wgpu.h"
#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

struct SaveSummary {
  bool exists = false;
  int storyStep = 1;
  int cashUsd = 650;
  int stashes = 0;
  std::string difficulty = "OPERATIVE";
};

struct HardwareReport {
  std::string gpuName = "WebGPU Hardware Adapter";
  int systemRamGb = 16;
  int cpuThreads = 8;
  uint32_t maxTexture2D = 8192;
  int autoRecommendedTier = 1; // 0 = SAFE, 1 = BALANCED, 2 = ULTRA
};

std::filesystem::path findAssetsRoot(const char* argv0) {
  std::filesystem::path exeDir = argv0 ? std::filesystem::path(argv0).parent_path() : std::filesystem::current_path();
  const std::filesystem::path candidates[] = {
    exeDir / "assets",
    std::filesystem::current_path() / "assets",
    std::filesystem::current_path() / "native" / "assets",
    std::filesystem::current_path().parent_path() / "assets",
  };
  for (const auto& c : candidates) {
    if (std::filesystem::exists(c / "world" / "westgate_world.json") ||
        std::filesystem::exists(c / "fonts" / "Roboto-Medium.ttf")) {
      return c;
    }
  }
  return exeDir / "assets";
}

std::filesystem::path findPublicRoot(const std::filesystem::path& assetsRoot) {
  for (const auto& cand : {
    std::filesystem::current_path() / "public",
    std::filesystem::current_path().parent_path() / "public",
    assetsRoot.parent_path().parent_path().parent_path() / "public",
    assetsRoot
  }) {
    if (std::filesystem::exists(cand / "models") || std::filesystem::exists(cand / "characters")) {
      return cand;
    }
  }
  return assetsRoot;
}

std::filesystem::path findClientBinary(const char* argv0) {
  std::filesystem::path exeDir = argv0 ? std::filesystem::path(argv0).parent_path() : std::filesystem::current_path();
#if defined(_WIN32)
  const char* names[] = {"WestgateBay.exe", "westgate_engine.exe"};
#else
  const char* names[] = {"WestgateBay", "westgate_engine"};
#endif
  for (const char* nm : names) {
    if (std::filesystem::exists(exeDir / nm)) return exeDir / nm;
    if (std::filesystem::exists(std::filesystem::current_path() / nm)) return std::filesystem::current_path() / nm;
  }
  return exeDir / names[0];
}

HardwareReport probeHardware(const westgate::WgpuContext& gpu) {
  HardwareReport hw;
  hw.gpuName = gpu.adapterName().empty() ? "WebGPU Native Adapter" : gpu.adapterName();
  hw.cpuThreads = std::max(2, static_cast<int>(std::thread::hardware_concurrency()));

#if defined(_WIN32)
  MEMORYSTATUSEX ms{};
  ms.dwLength = sizeof(ms);
  if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) {
    hw.systemRamGb = std::max(4, static_cast<int>(std::llround(static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0))));
  }
#else
  const long pages = sysconf(_SC_PHYS_PAGES);
  const long pageSz = sysconf(_SC_PAGE_SIZE);
  if (pages > 0 && pageSz > 0) {
    const double bytes = static_cast<double>(pages) * static_cast<double>(pageSz);
    hw.systemRamGb = std::max(4, static_cast<int>(std::llround(bytes / (1024.0 * 1024.0 * 1024.0))));
  }
#endif

  WGPULimits lim = WGPU_LIMITS_INIT;
  if (gpu.device() && wgpuDeviceGetLimits(gpu.device(), &lim) == WGPUStatus_Success && lim.maxTextureDimension2D > 0) {
    hw.maxTexture2D = lim.maxTextureDimension2D;
  }

  std::string lowerGpu = hw.gpuName;
  std::transform(lowerGpu.begin(), lowerGpu.end(), lowerGpu.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  const bool swOrIntegrated =
    lowerGpu.find("llvmpipe") != std::string::npos ||
    lowerGpu.find("swiftshader") != std::string::npos ||
    lowerGpu.find("basic render") != std::string::npos ||
    lowerGpu.find("uhd graphics") != std::string::npos;
  const bool highEndDiscrete =
    lowerGpu.find("rtx") != std::string::npos ||
    lowerGpu.find("radeon rx") != std::string::npos ||
    lowerGpu.find("apple m2") != std::string::npos ||
    lowerGpu.find("apple m3") != std::string::npos ||
    lowerGpu.find("apple m4") != std::string::npos;

  if (swOrIntegrated || hw.systemRamGb < 8) {
    hw.autoRecommendedTier = 0; // SAFE
  } else if (highEndDiscrete && hw.systemRamGb >= 16 && hw.cpuThreads >= 8) {
    hw.autoRecommendedTier = 2; // ULTRA
  } else {
    hw.autoRecommendedTier = 1; // BALANCED
  }
  return hw;
}

SaveSummary inspectSaveFile(const std::filesystem::path& savePath) {
  SaveSummary s;
  if (!std::filesystem::exists(savePath)) return s;
  std::ifstream in(savePath);
  if (!in.is_open()) return s;
  try {
    nlohmann::json j;
    in >> j;
    s.exists = true;
    s.storyStep = j.value("storyStep", 1);
    s.cashUsd = j.value("cash", 650);
    const int diff = j.value("difficulty", 0);
    s.difficulty = (diff <= 0) ? "OPERATIVE" : ((diff == 1) ? "VETERAN" : "SHADOW");
    if (j.contains("stashesCollected") && j["stashesCollected"].is_array()) {
      for (const auto& v : j["stashesCollected"]) {
        if (v.is_boolean() && v.get<bool>()) ++s.stashes;
      }
    } else {
      s.stashes = j.value("stashesFound", 0);
    }
  } catch (...) {
  }
  return s;
}

void writeBootInProgressLock(const std::filesystem::path& lockPath) {
  std::ofstream out(lockPath, std::ios::trunc);
  if (out.is_open()) {
    out << "booting\n";
  }
}

bool launchGameClient(
  const std::filesystem::path& binPath,
  const std::filesystem::path& bootLockPath,
  const std::vector<std::string>& extraArgs
) {
  if (!std::filesystem::exists(binPath)) {
    std::fprintf(stderr, "[WestgateLauncher] Game client binary not found at: %s\n", binPath.string().c_str());
    return false;
  }
  writeBootInProgressLock(bootLockPath);

  std::vector<std::string> fullArgs;
  fullArgs.push_back(binPath.string());
  for (const auto& a : extraArgs) fullArgs.push_back(a);

#if defined(_WIN32)
  std::string cmdLine = "\"" + binPath.string() + "\"";
  for (const auto& a : extraArgs) {
    if (a.find(' ') != std::string::npos) cmdLine += " \"" + a + "\"";
    else cmdLine += " " + a;
  }
  const std::string workDir = binPath.parent_path().string();
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::vector<char> mutableCmd(cmdLine.begin(), cmdLine.end());
  mutableCmd.push_back('\0');
  const BOOL ok = CreateProcessA(
    binPath.string().c_str(),
    mutableCmd.data(),
    nullptr,
    nullptr,
    FALSE,
    0,
    nullptr,
    workDir.empty() ? nullptr : workDir.c_str(),
    &si,
    &pi
  );
  if (ok) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
  }
  std::error_code ec;
  std::filesystem::remove(bootLockPath, ec);
  return false;
#else
  const pid_t pid = fork();
  if (pid < 0) {
    std::error_code ec;
    std::filesystem::remove(bootLockPath, ec);
    return false;
  }
  if (pid == 0) {
    const std::filesystem::path workDir = binPath.parent_path();
    if (!workDir.empty()) {
      (void)chdir(workDir.c_str());
    }
    std::vector<char*> cargs;
    for (auto& a : fullArgs) cargs.push_back(a.data());
    cargs.push_back(nullptr);
    execv(binPath.c_str(), cargs.data());
    _exit(127);
  }
  return true;
#endif
}

int tierFromSettings(const westgate::GameSettings& s) {
  if (s.graphicsPreset == westgate::GraphicsPreset::Low) return 0;
  if (s.graphicsPreset == westgate::GraphicsPreset::Ultra) return 2;
  return 1;
}

void applyTierToSettings(westgate::GameSettings& s, int tier) {
  if (tier <= 0) {
    s.applyGraphicsPreset(westgate::GraphicsPreset::Low);
    s.ssaoStrength = 0.0f;
    s.bloomIntensity = 0.0f;
    s.drawDistanceScale = 0.72f;
  } else if (tier == 1) {
    s.applyGraphicsPreset(westgate::GraphicsPreset::High);
    s.ssaoStrength = 0.72f;
    s.bloomIntensity = 0.34f;
    s.drawDistanceScale = 1.00f;
  } else {
    s.applyGraphicsPreset(westgate::GraphicsPreset::Ultra);
    s.ssaoStrength = 1.05f;
    s.bloomIntensity = 0.44f;
    s.drawDistanceScale = 1.35f;
  }
}

void drawLauncherAtmosphere(ImDrawList* bg, ImVec2 disp, float timeSec) {
  // 1. Deep Obsidian Studio Canvas (#07090d -> #0b111c)
  bg->AddRectFilledMultiColor(
    {0.0f, 0.0f}, disp,
    IM_COL32(7, 9, 14, 255),   IM_COL32(10, 15, 24, 255),
    IM_COL32(11, 18, 29, 255), IM_COL32(6, 9, 15, 255)
  );

  // 2. Subtle Amber Top-Left & Cyan Bottom-Right Radial Studio Luminescence (matches GameLauncher.tsx)
  const ImVec2 amberGlow(disp.x * 0.14f, disp.y * 0.08f);
  for (int i = 6; i >= 1; --i) {
    const float r = static_cast<float>(i) * (disp.x * 0.075f);
    bg->AddCircleFilled(amberGlow, r, IM_COL32(245, 158, 11, 7), 56);
  }
  const ImVec2 cyanGlow(disp.x * 0.88f, disp.y * 0.90f);
  for (int i = 6; i >= 1; --i) {
    const float r = static_cast<float>(i) * (disp.x * 0.075f);
    bg->AddCircleFilled(cyanGlow, r, IM_COL32(56, 189, 248, 6), 56);
  }

  // 3. Subtle Westgate Bay Twilight Skyline & Bridge Silhouette along Lower Horizon
  const float horizonY = disp.y * 0.84f;
  struct Tower { float xf; float wf; float h; bool beacon; };
  constexpr Tower kTowers[] = {
    {0.02f, 0.032f, 118.0f, false}, {0.06f, 0.038f, 168.0f, true},
    {0.11f, 0.030f, 128.0f, false}, {0.15f, 0.044f, 210.0f, true},
    {0.21f, 0.034f, 146.0f, false}, {0.77f, 0.036f, 152.0f, true},
    {0.82f, 0.042f, 188.0f, true},  {0.88f, 0.034f, 134.0f, false},
    {0.93f, 0.040f, 162.0f, false},
  };
  for (size_t ti = 0; ti < std::size(kTowers); ++ti) {
    const auto& t = kTowers[ti];
    const float x0 = disp.x * t.xf;
    const float x1 = x0 + disp.x * t.wf;
    const float y0 = horizonY - t.h;
    bg->AddRectFilled({x0, y0}, {x1, horizonY}, IM_COL32(12, 18, 28, 185));
    bg->AddLine({x0, y0}, {x0, horizonY}, IM_COL32(245, 168, 56, 48), 1.0f);
    if (t.beacon) {
      const float cx = (x0 + x1) * 0.5f;
      bg->AddLine({cx, y0}, {cx, y0 - 18.0f}, IM_COL32(94, 142, 186, 110), 1.2f);
      const int pulse = 110 + static_cast<int>(110.0f * (0.5f + 0.5f * std::sin(timeSec * 2.8f + static_cast<float>(ti))));
      bg->AddCircleFilled({cx, y0 - 19.0f}, 2.2f, IM_COL32(248, 82, 72, pulse));
    }
    for (float wy = y0 + 10.0f; wy < horizonY - 10.0f; wy += 12.0f) {
      for (float wx = x0 + 6.0f; wx < x1 - 7.0f; wx += 9.5f) {
        const uint32_t h = static_cast<uint32_t>(wx * 13.0f + wy * 29.0f + static_cast<float>(ti * 19));
        if ((h % 6u) < 2u) {
          bg->AddRectFilled({wx, wy}, {wx + 4.0f, wy + 3.2f},
                            (h % 5u == 0u) ? IM_COL32(56, 189, 248, 72) : IM_COL32(251, 191, 36, 68));
        }
      }
    }
  }
  bg->AddRectFilledMultiColor(
    {0.0f, horizonY}, disp,
    IM_COL32(8, 13, 22, 235), IM_COL32(8, 13, 22, 235),
    IM_COL32(5, 7, 12, 255),  IM_COL32(5, 7, 12, 255)
  );
  bg->AddLine({0.0f, horizonY}, {disp.x, horizonY}, IM_COL32(56, 189, 248, 42), 1.0f);
}

bool drawGlassButton(
  ImDrawList* dl,
  const char* id,
  ImVec2 tl,
  ImVec2 br,
  const char* label,
  ImFont* font,
  float fontSize,
  ImU32 fillIdle,
  ImU32 fillHover,
  ImU32 borderCol,
  ImU32 textCol,
  float rounding = 9.0f
) {
  ImGui::SetCursorScreenPos(tl);
  const ImVec2 sz(std::max(1.0f, br.x - tl.x), std::max(1.0f, br.y - tl.y));
  const bool clicked = ImGui::InvisibleButton(id, sz);
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

  const ImU32 fill = active ? fillHover : (hovered ? fillHover : fillIdle);
  dl->AddRectFilled(tl, br, fill, rounding);
  dl->AddRect(tl, br, borderCol, rounding, 0, hovered ? 1.6f : 1.1f);
  const ImVec2 ts = font->CalcTextSizeA(fontSize, sz.x, 0.0f, label);
  dl->AddText(font, fontSize, {tl.x + (sz.x - ts.x) * 0.5f, tl.y + (sz.y - ts.y) * 0.5f}, textCol, label);
  return clicked;
}

} // namespace

int main(int argc, char** argv) {
  std::string headlessShotPath;
  bool simulateCrashRecovery = false;
  int winW = 1140;
  int winH = 700;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--headless-shot" && i + 1 < argc) {
      headlessShotPath = argv[++i];
    } else if (arg == "--simulate-crash-recovery") {
      simulateCrashRecovery = true;
    } else if (arg == "--res" && i + 1 < argc) {
      int rw = 0, rh = 0;
      if (std::sscanf(argv[++i], "%dx%d", &rw, &rh) == 2 && rw >= 640 && rh >= 420) {
        winW = rw;
        winH = rh;
      }
    }
  }
  const bool headlessMode = !headlessShotPath.empty();

  if (!headlessMode) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
      return 1;
    }
  }

  const std::filesystem::path assetsRoot = findAssetsRoot(argv[0]);
  const std::filesystem::path publicRoot = findPublicRoot(assetsRoot);
  const std::filesystem::path clientBin = findClientBinary(argv[0]);
  const std::filesystem::path rootDir = assetsRoot.parent_path();
  const std::filesystem::path settingsPath = rootDir / "westgate_settings.json";
  const std::filesystem::path savePath = rootDir / "westgate_save.json";
  const std::filesystem::path bootLockPath = rootDir / "westgate_boot_in_progress.lock";

  const bool hadBootCrash = simulateCrashRecovery || std::filesystem::exists(bootLockPath);
  if (std::filesystem::exists(bootLockPath)) {
    std::error_code ec;
    std::filesystem::remove(bootLockPath, ec);
  }

  westgate::GameSettings settings;
  const bool hadSettingsFile = settings.loadFromFile(settingsPath.string());
  SaveSummary saveInfo = inspectSaveFile(savePath);

  float scale = headlessMode ? 1.0f : SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
  if (scale <= 0.0f) scale = 1.0f;

  SDL_Window* window = nullptr;
  westgate::WgpuContext gpu;
  std::string err;
  if (headlessMode) {
    if (!gpu.initOffscreen(static_cast<uint32_t>(winW), static_cast<uint32_t>(winH), &err)) {
      std::fprintf(stderr, "WgpuContext offscreen init failed: %s\n", err.c_str());
      return 1;
    }
  } else {
    window = SDL_CreateWindow(
      "WESTGATE GAMES LAUNCHER — BLACKOUT · WESTGATE BAY",
      static_cast<int>(winW * scale),
      static_cast<int>(winH * scale),
      SDL_WINDOW_RESIZABLE
    );
    if (!window) {
      std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
      SDL_Quit();
      return 1;
    }
    if (!gpu.init(window, static_cast<uint32_t>(winW * scale), static_cast<uint32_t>(winH * scale), &err)) {
      std::fprintf(stderr, "WgpuContext init failed: %s\n", err.c_str());
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }
  }

  const HardwareReport hw = probeHardware(gpu);
  int selectedTier = hadSettingsFile ? tierFromSettings(settings) : hw.autoRecommendedTier;
  if (hadBootCrash) {
    selectedTier = 0; // Safe Mode auto-selected after boot interruption
    applyTierToSettings(settings, 0);
  } else if (!hadSettingsFile) {
    applyTierToSettings(settings, selectedTier);
  }

  // Build sequential Core Asset Verifier list (browser GameLauncher.tsx parity)
  struct CoreAssetItem { const char* label; std::filesystem::path rel; bool verified = false; };
  std::vector<CoreAssetItem> coreAssets = {
    {"world/westgate_world.json",          "world/westgate_world.json", false},
    {"world/westgate_meshes.bin",          "world/westgate_meshes.bin", false},
    {"shaders/westgate.wgsl",              "shaders/westgate.wgsl", false},
    {"characters/business.glb",            "characters/business.glb", false},
    {"characters/civilian.glb",            "characters/civilian.glb", false},
    {"characters/police.glb",              "characters/police.glb", false},
    {"characters/security.glb",            "characters/security.glb", false},
    {"characters/fighter/base_body.glb",   "characters/fighter/base_body.glb", false},
    {"animations/combat/fight_idle.glb",   "animations/combat/fight_idle.glb", false},
    {"animations/combat/jab.glb",          "animations/combat/jab.glb", false},
    {"models/golf.glb",                    "models/golf.glb", false},
    {"models/ferrari.glb",                 "models/ferrari.glb", false},
    {"models/police_cruiser.glb",          "models/police_cruiser.glb", false},
    {"vfx/Explosion01.efkefc",             "vfx/Explosion01.efkefc", false},
  };
  size_t verifyCursor = 0;
  int verifiedFoundCount = 0;
  float verifyAccumSec = 0.0f;

  auto verifyNextAsset = [&]() {
    if (verifyCursor >= coreAssets.size()) return;
    auto& item = coreAssets[verifyCursor];
    const bool ok =
      std::filesystem::exists(assetsRoot / item.rel) ||
      std::filesystem::exists(publicRoot / item.rel) ||
      std::filesystem::exists(std::filesystem::path("native") / item.rel);
    item.verified = ok;
    if (ok) ++verifiedFoundCount;
    ++verifyCursor;
  };
  if (headlessMode) {
    while (verifyCursor < coreAssets.size()) verifyNextAsset();
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.IniFilename = nullptr;
  westgate::UiFontSet fonts{};
  westgate::loadWestgateUiFonts(io, assetsRoot, scale, fonts);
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

  struct ResOpt { const char* label; int w; int h; };
  constexpr ResOpt kResOpts[] = {
    {"1280×720",  1280,  720},
    {"1600×900",  1600,  900},
    {"1920×1080", 1920, 1080},
    {"2560×1440", 2560, 1440},
    {"3840×2160", 3840, 2160},
  };

  struct ProfileCardDef {
    const char* name;
    const char* badge;
    const char* summary;
    const char* specLine;
  };
  constexpr ProfileCardDef kProfiles[3] = {
    {
      "SAFE MODE",
      "LOW VRAM",
      "Direct swapchain, shadows off, lightweight streaming for integrated GPUs & laptops.",
      "Shadows OFF  •  720m Horizon  •  Zero Post-FX Overhead"
    },
    {
      "BALANCED",
      "RECOMMENDED",
      "GTAO contact shadows + ACES HDR bloom + 2048px cascades tuned for locked 120 FPS.",
      "2048px Shadows  •  GTAO + ACES Bloom  •  1180m Skyline"
    },
    {
      "ULTRA",
      "MAX FIDELITY",
      "Full 1550m skyline streaming, high-density traffic & 25-archetype PBR city crowd.",
      "Dual-Cascade Shadows  •  Full PBR Fleet  •  1550m Horizon"
    }
  };

  bool running = true;
  bool showCrashBanner = hadBootCrash;
  std::string statusMsg;
  float elapsedSec = 0.0f;
  int headlessStep = 0;
  auto prevTick = std::chrono::steady_clock::now();

  while (running) {
    const auto nowTick = std::chrono::steady_clock::now();
    const float dt = headlessMode
      ? (1.0f / 60.0f)
      : std::clamp(std::chrono::duration<float>(nowTick - prevTick).count(), 0.001f, 0.1f);
    prevTick = nowTick;
    elapsedSec += dt;

    if (verifyCursor < coreAssets.size()) {
      verifyAccumSec += dt;
      while (verifyAccumSec >= 0.032f && verifyCursor < coreAssets.size()) {
        verifyAccumSec -= 0.032f;
        verifyNextAsset();
      }
    }

    if (!headlessMode) {
      SDL_Event ev;
      while (SDL_PollEvent(&ev)) {
        ImGui_ImplSDL3_ProcessEvent(&ev);
        if (ev.type == SDL_EVENT_QUIT) running = false;
        if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && ev.window.windowID == SDL_GetWindowID(window)) running = false;
        if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode == SDL_SCANCODE_ESCAPE) {
          running = false;
        }
      }
      int pixW = 0, pixH = 0;
      SDL_GetWindowSizeInPixels(window, &pixW, &pixH);
      if (pixW <= 0 || pixH <= 0) {
        SDL_Delay(16);
        continue;
      }
      gpu.resize(static_cast<uint32_t>(pixW), static_cast<uint32_t>(pixH));
    }

    ImGui_ImplWGPU_NewFrame();
    if (headlessMode) {
      io.DisplaySize = ImVec2(static_cast<float>(gpu.width()), static_cast<float>(gpu.height()));
      io.DeltaTime = dt;
    } else {
      ImGui_ImplSDL3_NewFrame();
    }
    ImGui::NewFrame();

    const ImVec2 disp = ImGui::GetMainViewport()->Size;
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    drawLauncherAtmosphere(bg, disp, elapsedSec);

    ImFont* fMono = fonts.mono ? fonts.mono : ImGui::GetFont();
    ImFont* fBody = fonts.body ? fonts.body : ImGui::GetFont();
    ImFont* fHead = fonts.heading ? fonts.heading : ImGui::GetFont();
    ImFont* fTitle = fonts.title ? fonts.title : fHead;

    // Centered Glassmorphism Launcher Card (matches GameLauncher.tsx max-w-4xl rounded-2xl card)
    const float cardW = std::clamp(disp.x - 56.0f, 620.0f, 1028.0f);
    const float cardH = std::clamp(disp.y - 44.0f, 540.0f, 652.0f);
    const ImVec2 cTl((disp.x - cardW) * 0.5f, (disp.y - cardH) * 0.5f);
    const ImVec2 cBr(cTl.x + cardW, cTl.y + cardH);

    // Outer soft drop-shadow + translucent dark slate shell
    bg->AddRectFilled({cTl.x - 4.0f, cTl.y + 6.0f}, {cBr.x + 4.0f, cBr.y + 10.0f}, IM_COL32(0, 0, 0, 145), 18.0f);
    bg->AddRectFilled(cTl, cBr, IM_COL32(12, 16, 24, 240), 16.0f);
    bg->AddRect(cTl, cBr, IM_COL32(255, 255, 255, 34), 16.0f, 0, 1.2f);

    // Full-card invisible ImGui host window for crisp interactive buttons & cards
    ImGui::SetNextWindowPos(cTl, ImGuiCond_Always);
    ImGui::SetNextWindowSize({cardW, cardH}, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##WestgateLauncherCard", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float padX = 28.0f;
    const float innerW = cardW - padX * 2.0f;
    float curY = cTl.y;

    // =========================================================================
    // 1. HEADER BAR (Title + GPU Adapter Chip + Operative Save Chip)
    // =========================================================================
    const float hdrH = 82.0f;
    dl->AddRectFilledMultiColor(
      cTl, {cBr.x, cTl.y + hdrH},
      IM_COL32(36, 26, 14, 155), IM_COL32(15, 22, 34, 185),
      IM_COL32(13, 18, 28, 195), IM_COL32(16, 20, 30, 195)
    );
    dl->AddLine({cTl.x, cTl.y + hdrH}, {cBr.x, cTl.y + hdrH}, IM_COL32(255, 255, 255, 24), 1.0f);

    // Amber lightning/shield emblem box
    const ImVec2 embTl(cTl.x + padX, cTl.y + 18.0f);
    const ImVec2 embBr(embTl.x + 44.0f, embTl.y + 44.0f);
    dl->AddRectFilled(embTl, embBr, IM_COL32(245, 158, 11, 36), 10.0f);
    dl->AddRect(embTl, embBr, IM_COL32(245, 158, 11, 128), 10.0f, 0, 1.2f);
    dl->AddText(fTitle, fTitle->LegacySize * 0.68f, {embTl.x + 11.0f, embTl.y + 8.0f}, IM_COL32(251, 191, 36, 255), "W");

    dl->AddText(fMono, fMono->LegacySize * 0.86f, {embBr.x + 14.0f, cTl.y + 17.0f}, IM_COL32(251, 191, 36, 225),
                "WESTGATE GAMES LAUNCHER  •  PRE-BOOT ENGINE GATE");
    dl->AddText(fTitle, fTitle->LegacySize * 0.78f, {embBr.x + 13.0f, cTl.y + 35.0f}, IM_COL32(248, 250, 255, 255),
                "BLACKOUT  ·  WESTGATE BAY");

    // Top-Right GPU Adapter Badge + Save Dossier Chip
    std::string gpuShort = hw.gpuName;
    if (gpuShort.size() > 32) gpuShort = gpuShort.substr(0, 29) + "...";
    char gpuChipTxt[96];
    std::snprintf(gpuChipTxt, sizeof(gpuChipTxt), "GPU: %s", gpuShort.c_str());
    const float gpuTxtW = fMono->CalcTextSizeA(fMono->LegacySize * 0.86f, 340.0f, 0.0f, gpuChipTxt).x;
    const ImVec2 gpuBr(cBr.x - padX, cTl.y + 38.0f);
    const ImVec2 gpuTl(gpuBr.x - gpuTxtW - 24.0f, cTl.y + 14.0f);
    dl->AddRectFilled(gpuTl, gpuBr, IM_COL32(5, 8, 14, 175), 7.0f);
    dl->AddRect(gpuTl, gpuBr, IM_COL32(56, 189, 248, 85), 7.0f);
    dl->AddCircleFilled({gpuTl.x + 10.0f, (gpuTl.y + gpuBr.y) * 0.5f}, 3.2f, IM_COL32(56, 189, 248, 245));
    dl->AddText(fMono, fMono->LegacySize * 0.86f, {gpuTl.x + 18.0f, gpuTl.y + 5.0f}, IM_COL32(203, 213, 225, 240), gpuChipTxt);

    char saveChipTxt[128];
    if (saveInfo.exists) {
      std::snprintf(saveChipTxt, sizeof(saveChipTxt), "SAVE: CH %02d  ·  $%d USD  ·  %s",
                    saveInfo.storyStep, saveInfo.cashUsd, saveInfo.difficulty.c_str());
    } else {
      std::snprintf(saveChipTxt, sizeof(saveChipTxt), "NEW OPERATIVE  ·  420 CRESCENT SAFEHOUSE");
    }
    const float savTxtW = fMono->CalcTextSizeA(fMono->LegacySize * 0.84f, 360.0f, 0.0f, saveChipTxt).x;
    const ImVec2 savBr(cBr.x - padX, cTl.y + 67.0f);
    const ImVec2 savTl(savBr.x - savTxtW - 22.0f, cTl.y + 44.0f);
    dl->AddRectFilled(savTl, savBr, IM_COL32(6, 22, 16, 175), 7.0f);
    dl->AddRect(savTl, savBr, saveInfo.exists ? IM_COL32(52, 211, 153, 105) : IM_COL32(251, 191, 36, 95), 7.0f);
    dl->AddText(fMono, fMono->LegacySize * 0.84f, {savTl.x + 11.0f, savTl.y + 4.5f},
                saveInfo.exists ? IM_COL32(110, 231, 183, 245) : IM_COL32(253, 224, 71, 240), saveChipTxt);

    curY += hdrH + 14.0f;

    auto triggerLaunch = [&](bool forceSafe, bool skipMenu) {
      if (forceSafe) {
        selectedTier = 0;
        applyTierToSettings(settings, 0);
      }
      settings.clampValid();
      settings.saveToFile(settingsPath.string());
      std::vector<std::string> args;
      if (skipMenu) {
        if (saveInfo.exists) args.emplace_back("--continue");
        else args.emplace_back("--skip-menu");
      }
      if (launchGameClient(clientBin, bootLockPath, args)) {
        running = false;
      } else {
        statusMsg = "WestgateBay executable not found next to WestgateLauncher.";
      }
    };

    // =========================================================================
    // 2. OPTIONAL CRASH / SAFE-MODE RECOVERY GATE (GameLauncher.tsx parity)
    // =========================================================================
    if (showCrashBanner) {
      const float recH = 54.0f;
      const ImVec2 rTl(cTl.x + padX, curY);
      const ImVec2 rBr(cBr.x - padX, curY + recH);
      dl->AddRectFilled(rTl, rBr, IM_COL32(88, 18, 22, 165), 10.0f);
      dl->AddRect(rTl, rBr, IM_COL32(248, 113, 113, 145), 10.0f, 0, 1.2f);
      dl->AddText(fHead, fHead->LegacySize * 0.82f, {rTl.x + 14.0f, rTl.y + 8.0f}, IM_COL32(254, 202, 202, 255),
                  "PREVIOUS SPAWN INTERRUPTED  —  SAFE MODE PRE-SELECTED");
      dl->AddText(fBody, fBody->LegacySize * 0.88f, {rTl.x + 14.0f, rTl.y + 28.0f}, IM_COL32(252, 165, 165, 225),
                  "Lightweight VRAM profile enabled automatically so Westgate Bay boots cleanly.");
      if (drawGlassButton(dl, "##CrashSafeBtn", {rBr.x - 178.0f, rTl.y + 11.0f}, {rBr.x - 12.0f, rBr.y - 11.0f},
                          "LAUNCH SAFE MODE", fHead, fHead->LegacySize * 0.78f,
                          IM_COL32(220, 38, 38, 230), IM_COL32(239, 68, 68, 250),
                          IM_COL32(254, 202, 202, 160), IM_COL32(255, 255, 255, 255), 7.0f)) {
        triggerLaunch(true, true);
      }
      curY += recH + 12.0f;
    }

    // =========================================================================
    // 3. 4-COLUMN HARDWARE PREFLIGHT TELEMETRY BAR
    // =========================================================================
    {
      const float pfH = 58.0f;
      const float gap = 10.0f;
      const float colW = (innerW - gap * 3.0f) / 4.0f;
      char memVal[64];
      std::snprintf(memVal, sizeof(memVal), "%d GB RAM · %d Threads", hw.systemRamGb, hw.cpuThreads);
      char texVal[64];
      std::snprintf(texVal, sizeof(texVal), "%u×%u · HDR", hw.maxTexture2D, hw.maxTexture2D);
      const char* autoNames[3] = {"SAFE MODE", "BALANCED", "ULTRA"};

      struct PfCell { const char* label; const char* val; ImU32 valCol; };
      const PfCell cells[4] = {
        {"GRAPHICS API",        "WebGPU Native (GPU)",          IM_COL32(52, 211, 153, 255)},
        {"SYSTEM MEMORY",       memVal,                         IM_COL32(226, 232, 240, 255)},
        {"MAX TEXTURE LIMIT",   texVal,                         IM_COL32(226, 232, 240, 255)},
        {"AUTO RECOMMENDATION", autoNames[hw.autoRecommendedTier], IM_COL32(251, 191, 36, 255)},
      };
      for (int ci = 0; ci < 4; ++ci) {
        const ImVec2 bTl(cTl.x + padX + static_cast<float>(ci) * (colW + gap), curY);
        const ImVec2 bBr(bTl.x + colW, curY + pfH);
        dl->AddRectFilled(bTl, bBr, IM_COL32(6, 9, 15, 175), 10.0f);
        dl->AddRect(bTl, bBr, IM_COL32(255, 255, 255, 22), 10.0f);
        dl->AddText(fMono, fMono->LegacySize * 0.78f, {bTl.x + 13.0f, bTl.y + 10.0f}, IM_COL32(148, 163, 184, 225), cells[ci].label);
        dl->AddText(fHead, fHead->LegacySize * 0.84f, {bTl.x + 13.0f, bTl.y + 30.0f}, cells[ci].valCol, cells[ci].val);
      }
      curY += pfH + 16.0f;
    }

    // =========================================================================
    // 4. 3 INTERACTIVE ENGINE & MEMORY PROFILE CARDS (SAFE / BALANCED / ULTRA)
    // =========================================================================
    dl->AddText(fMono, fMono->LegacySize * 0.84f, {cTl.x + padX, curY}, IM_COL32(148, 163, 184, 235),
                "SELECT ENGINE & MEMORY PROFILE");
    curY += 20.0f;
    {
      const float cardGap = 12.0f;
      const float pW = (innerW - cardGap * 2.0f) / 3.0f;
      const float pH = showCrashBanner ? 132.0f : 150.0f;

      for (int ti = 0; ti < 3; ++ti) {
        const ImVec2 pTl(cTl.x + padX + static_cast<float>(ti) * (pW + cardGap), curY);
        const ImVec2 pBr(pTl.x + pW, curY + pH);
        char btnId[32];
        std::snprintf(btnId, sizeof(btnId), "##ProfileCard%d", ti);
        ImGui::SetCursorScreenPos(pTl);
        if (ImGui::InvisibleButton(btnId, {pW, pH})) {
          selectedTier = ti;
          applyTierToSettings(settings, selectedTier);
          settings.clampValid();
          settings.saveToFile(settingsPath.string());
          statusMsg = std::string("Applied ") + kProfiles[ti].name + " profile -> westgate_settings.json";
        }
        const bool hov = ImGui::IsItemHovered();
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool sel = (selectedTier == ti);

        const ImU32 bgCol = sel
          ? IM_COL32(38, 28, 14, 205)
          : (hov ? IM_COL32(22, 28, 40, 210) : IM_COL32(14, 19, 29, 185));
        const ImU32 brdCol = sel
          ? IM_COL32(251, 191, 36, 225)
          : (hov ? IM_COL32(148, 163, 184, 110) : IM_COL32(255, 255, 255, 26));
        dl->AddRectFilled(pTl, pBr, bgCol, 12.0f);
        dl->AddRect(pTl, pBr, brdCol, 12.0f, 0, sel ? 1.8f : 1.1f);

        // Title + Badge + Selection Dot
        dl->AddText(fHead, fHead->LegacySize * 0.94f, {pTl.x + 15.0f, pTl.y + 13.0f},
                    sel ? IM_COL32(254, 243, 199, 255) : IM_COL32(241, 245, 249, 245), kProfiles[ti].name);

        const bool isAutoRec = (ti == hw.autoRecommendedTier);
        const char* badgeTxt = isAutoRec ? "RECOMMENDED" : kProfiles[ti].badge;
        const ImU32 badgeBg = isAutoRec ? IM_COL32(14, 58, 78, 210) : IM_COL32(30, 41, 59, 185);
        const ImU32 badgeFg = isAutoRec ? IM_COL32(103, 232, 249, 250) : IM_COL32(186, 198, 214, 225);
        const float bw = fMono->CalcTextSizeA(fMono->LegacySize * 0.72f, 140.0f, 0.0f, badgeTxt).x + 12.0f;
        dl->AddRectFilled({pBr.x - bw - 34.0f, pTl.y + 13.0f}, {pBr.x - 34.0f, pTl.y + 31.0f}, badgeBg, 5.0f);
        dl->AddText(fMono, fMono->LegacySize * 0.72f, {pBr.x - bw - 28.0f, pTl.y + 16.0f}, badgeFg, badgeTxt);

        // Radio indicator circle
        const ImVec2 radC(pBr.x - 18.0f, pTl.y + 22.0f);
        dl->AddCircle(radC, 7.5f, sel ? IM_COL32(251, 191, 36, 255) : IM_COL32(100, 116, 139, 180), 20, 1.5f);
        if (sel) dl->AddCircleFilled(radC, 4.2f, IM_COL32(251, 191, 36, 255), 16);

        // Wrapped description
        dl->AddText(fBody, fBody->LegacySize * 0.88f, {pTl.x + 15.0f, pTl.y + 42.0f},
                    IM_COL32(176, 190, 208, 235), kProfiles[ti].summary, nullptr, pW - 30.0f);

        // Bottom technical spec line
        dl->AddLine({pTl.x + 14.0f, pBr.y - 30.0f}, {pBr.x - 14.0f, pBr.y - 30.0f}, IM_COL32(255, 255, 255, 18), 1.0f);
        dl->AddText(fMono, fMono->LegacySize * 0.74f, {pTl.x + 15.0f, pBr.y - 22.0f},
                    sel ? IM_COL32(251, 191, 36, 225) : IM_COL32(128, 146, 168, 215), kProfiles[ti].specLine);
      }
      curY += pH + 14.0f;
    }

    // =========================================================================
    // 5. DISPLAY, RESOLUTION, VSYNC & AUDIO QUICK BAR (Custom Sleek Pills)
    // =========================================================================
    {
      const float barH = 44.0f;
      const ImVec2 bTl(cTl.x + padX, curY);
      const ImVec2 bBr(cBr.x - padX, curY + barH);
      dl->AddRectFilled(bTl, bBr, IM_COL32(7, 10, 17, 180), 10.0f);
      dl->AddRect(bTl, bBr, IM_COL32(255, 255, 255, 20), 10.0f);

      float xCursor = bTl.x + 14.0f;
      dl->AddText(fMono, fMono->LegacySize * 0.80f, {xCursor, bTl.y + 14.0f}, IM_COL32(148, 163, 184, 230), "DISPLAY:");
      xCursor += 66.0f;

      const char* modeShort[3] = {"Borderless", "Windowed", "Fullscreen"};
      for (int mi = 0; mi < 3; ++mi) {
        const bool active = (static_cast<int>(settings.windowMode) == mi);
        char mId[24];
        std::snprintf(mId, sizeof(mId), "##DispM%d", mi);
        if (drawGlassButton(dl, mId, {xCursor, bTl.y + 8.0f}, {xCursor + 86.0f, bBr.y - 8.0f},
                            modeShort[mi], fMono, fMono->LegacySize * 0.80f,
                            active ? IM_COL32(16, 62, 86, 225) : IM_COL32(18, 24, 36, 180),
                            IM_COL32(24, 78, 108, 235),
                            active ? IM_COL32(56, 189, 248, 210) : IM_COL32(255, 255, 255, 28),
                            active ? IM_COL32(224, 242, 254, 255) : IM_COL32(176, 190, 208, 225), 6.0f)) {
          settings.windowMode = static_cast<westgate::WindowDisplayMode>(mi);
          settings.saveToFile(settingsPath.string());
        }
        xCursor += 92.0f;
      }

      // Resolution cycle button
      int curResIdx = 1;
      for (int ri = 0; ri < static_cast<int>(std::size(kResOpts)); ++ri) {
        if (kResOpts[ri].w == settings.resolutionWidth && kResOpts[ri].h == settings.resolutionHeight) {
          curResIdx = ri;
          break;
        }
      }
      char resLbl[48];
      std::snprintf(resLbl, sizeof(resLbl), "RES: %s", kResOpts[curResIdx].label);
      xCursor += 8.0f;
      if (drawGlassButton(dl, "##CycleResBtn", {xCursor, bTl.y + 8.0f}, {xCursor + 136.0f, bBr.y - 8.0f},
                          resLbl, fMono, fMono->LegacySize * 0.80f,
                          IM_COL32(18, 24, 36, 195), IM_COL32(30, 41, 59, 230),
                          IM_COL32(255, 255, 255, 36), IM_COL32(226, 232, 240, 245), 6.0f)) {
        curResIdx = (curResIdx + 1) % static_cast<int>(std::size(kResOpts));
        settings.resolutionWidth = kResOpts[curResIdx].w;
        settings.resolutionHeight = kResOpts[curResIdx].h;
        settings.saveToFile(settingsPath.string());
      }
      xCursor += 144.0f;

      // VSync pill
      if (drawGlassButton(dl, "##VsyncBtn", {xCursor, bTl.y + 8.0f}, {xCursor + 88.0f, bBr.y - 8.0f},
                          settings.vsync ? "VSYNC: ON" : "VSYNC: OFF", fMono, fMono->LegacySize * 0.80f,
                          settings.vsync ? IM_COL32(12, 58, 44, 210) : IM_COL32(18, 24, 36, 180),
                          IM_COL32(18, 78, 58, 230),
                          settings.vsync ? IM_COL32(52, 211, 153, 185) : IM_COL32(255, 255, 255, 28),
                          settings.vsync ? IM_COL32(167, 243, 208, 255) : IM_COL32(176, 190, 208, 225), 6.0f)) {
        settings.vsync = !settings.vsync;
        settings.saveToFile(settingsPath.string());
      }
      xCursor += 96.0f;

      // FPS HUD pill
      if (drawGlassButton(dl, "##FpsHudBtn", {xCursor, bTl.y + 8.0f}, {xCursor + 86.0f, bBr.y - 8.0f},
                          settings.showFpsCounter ? "FPS: ON" : "FPS: OFF", fMono, fMono->LegacySize * 0.80f,
                          settings.showFpsCounter ? IM_COL32(12, 58, 44, 210) : IM_COL32(18, 24, 36, 180),
                          IM_COL32(18, 78, 58, 230),
                          settings.showFpsCounter ? IM_COL32(52, 211, 153, 185) : IM_COL32(255, 255, 255, 28),
                          settings.showFpsCounter ? IM_COL32(167, 243, 208, 255) : IM_COL32(176, 190, 208, 225), 6.0f)) {
        settings.showFpsCounter = !settings.showFpsCounter;
        settings.saveToFile(settingsPath.string());
      }
      xCursor += 94.0f;

      // Audio volume step pill on right
      const int volPct = static_cast<int>(std::round(settings.masterVolume * 100.0f));
      char volLbl[32];
      std::snprintf(volLbl, sizeof(volLbl), "VOL %d%%", volPct);
      const float volW = std::max(84.0f, bBr.x - 12.0f - xCursor);
      if (volW >= 68.0f && drawGlassButton(dl, "##VolStepBtn", {bBr.x - volW - 12.0f, bTl.y + 8.0f}, {bBr.x - 12.0f, bBr.y - 8.0f},
                          volLbl, fMono, fMono->LegacySize * 0.80f,
                          IM_COL32(18, 24, 36, 195), IM_COL32(30, 41, 59, 230),
                          IM_COL32(251, 191, 36, 110), IM_COL32(253, 230, 138, 245), 6.0f)) {
        const int nextPct = (volPct >= 100) ? 0 : std::min(100, volPct + 25);
        settings.masterVolume = static_cast<float>(nextPct) / 100.0f;
        settings.saveToFile(settingsPath.string());
      }
      curY += barH + 12.0f;
    }

    // =========================================================================
    // 6. SEQUENTIAL CORE ASSET VERIFIER & PRE-CACHE PROGRESS BAR
    // =========================================================================
    {
      const float verH = 54.0f;
      const ImVec2 vTl(cTl.x + padX, curY);
      const ImVec2 vBr(cBr.x - padX, curY + verH);
      dl->AddRectFilled(vTl, vBr, IM_COL32(6, 9, 15, 185), 10.0f);
      dl->AddRect(vTl, vBr, IM_COL32(255, 255, 255, 20), 10.0f);

      const float frac = coreAssets.empty()
        ? 1.0f
        : static_cast<float>(verifyCursor) / static_cast<float>(coreAssets.size());
      const bool done = (verifyCursor >= coreAssets.size());

      char verTxt[180];
      if (!done) {
        std::snprintf(verTxt, sizeof(verTxt), "Verifying & pre-caching core asset %zu/%zu: %s",
                      verifyCursor + 1, coreAssets.size(), coreAssets[verifyCursor].label);
      } else if (!statusMsg.empty()) {
        std::snprintf(verTxt, sizeof(verTxt), "%s", statusMsg.c_str());
      } else {
        std::snprintf(verTxt, sizeof(verTxt),
                      "Core engine assets verified & cached (%d/%zu)  —  Direct WebGPU swapchain ready for instant boot",
                      verifiedFoundCount, coreAssets.size());
      }
      dl->AddText(fMono, fMono->LegacySize * 0.80f, {vTl.x + 14.0f, vTl.y + 9.0f},
                  done ? IM_COL32(110, 231, 183, 245) : IM_COL32(186, 230, 253, 240), verTxt);

      char pctTxt[16];
      std::snprintf(pctTxt, sizeof(pctTxt), "%d%%", static_cast<int>(std::round(frac * 100.0f)));
      dl->AddText(fMono, fMono->LegacySize * 0.82f, {vBr.x - 46.0f, vTl.y + 9.0f},
                  done ? IM_COL32(52, 211, 153, 255) : IM_COL32(56, 189, 248, 255), pctTxt);

      const ImVec2 bar0(vTl.x + 14.0f, vTl.y + 34.0f);
      const ImVec2 bar1(vBr.x - 14.0f, vTl.y + 42.0f);
      dl->AddRectFilled(bar0, bar1, IM_COL32(30, 41, 59, 210), 4.0f);
      if (frac > 0.01f) {
        dl->AddRectFilledMultiColor(
          bar0, {bar0.x + (bar1.x - bar0.x) * frac, bar1.y},
          IM_COL32(14, 165, 233, 255),
          done ? IM_COL32(16, 185, 129, 255) : IM_COL32(56, 189, 248, 255),
          done ? IM_COL32(16, 185, 129, 255) : IM_COL32(56, 189, 248, 255),
          IM_COL32(14, 165, 233, 255)
        );
      }
    }

    // =========================================================================
    // 7. BOTTOM LAUNCH ACTION DECK (Exact GameLauncher.tsx 3-Action Parity!)
    // =========================================================================
    const float footY = cBr.y - 68.0f;
    dl->AddLine({cTl.x + padX, footY - 10.0f}, {cBr.x - padX, footY - 10.0f}, IM_COL32(255, 255, 255, 20), 1.0f);

    // Left: 1-CLICK SAFE SPAWN (LOW VRAM)
    if (drawGlassButton(
          dl, "##SafeSpawnBtn",
          {cTl.x + padX, footY}, {cTl.x + padX + 266.0f, cBr.y - 20.0f},
          "1-CLICK SAFE SPAWN (LOW VRAM)",
          fHead, fHead->LegacySize * 0.80f,
          IM_COL32(8, 48, 36, 195), IM_COL32(12, 74, 54, 235),
          IM_COL32(52, 211, 153, 155), IM_COL32(167, 243, 208, 255), 10.0f)) {
      triggerLaunch(true, true);
    }

    // Right Secondary: MAIN MENU & DOSSIER
    const float mainBtnW = 248.0f;
    const float menuBtnW = 212.0f;
    const ImVec2 mainTl(cBr.x - padX - mainBtnW, footY);
    const ImVec2 mainBr(cBr.x - padX, cBr.y - 20.0f);
    const ImVec2 menuTl(mainTl.x - 12.0f - menuBtnW, footY);
    const ImVec2 menuBr(mainTl.x - 12.0f, cBr.y - 20.0f);

    if (drawGlassButton(
          dl, "##MainMenuArmoryBtn",
          menuTl, menuBr,
          "MAIN MENU & ARMORY",
          fHead, fHead->LegacySize * 0.80f,
          IM_COL32(22, 29, 42, 215), IM_COL32(34, 45, 64, 240),
          IM_COL32(255, 255, 255, 48), IM_COL32(226, 232, 240, 255), 10.0f)) {
      triggerLaunch(false, false);
    }

    // Right Primary Amber CTA: LAUNCH WESTGATE BAY
    if (drawGlassButton(
          dl, "##PrimaryLaunchBtn",
          mainTl, mainBr,
          saveInfo.exists ? "CONTINUE WESTGATE BAY" : "LAUNCH WESTGATE BAY",
          fHead, fHead->LegacySize * 0.86f,
          IM_COL32(234, 152, 16, 245), IM_COL32(251, 182, 36, 255),
          IM_COL32(254, 240, 138, 225), IM_COL32(8, 10, 16, 255), 10.0f)) {
      triggerLaunch(false, true);
    }

    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::Render();

    // WebGPU Swapchain / Offscreen Render Pass
    WGPUSurfaceTexture surfTex{};
    WGPUTextureView backView = nullptr;
    bool ownsBackView = false;
    if (gpu.isOffscreen()) {
      backView = gpu.offscreenView();
    } else {
      wgpuSurfaceGetCurrentTexture(gpu.surface(), &surfTex);
      if (ImGui_ImplWGPU_IsSurfaceStatusError(surfTex.status) || ImGui_ImplWGPU_IsSurfaceStatusSubOptimal(surfTex.status)) {
        if (surfTex.texture) {
          wgpuTextureRelease(surfTex.texture);
          surfTex.texture = nullptr;
        }
        gpu.reconfigureSurface();
        wgpuSurfaceGetCurrentTexture(gpu.surface(), &surfTex);
        if (ImGui_ImplWGPU_IsSurfaceStatusError(surfTex.status) || !surfTex.texture) {
          if (surfTex.texture) wgpuTextureRelease(surfTex.texture);
          continue;
        }
      }
      WGPUTextureViewDescriptor tvd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
      tvd.format = gpu.surfaceFormat();
      tvd.dimension = WGPUTextureViewDimension_2D;
      tvd.mipLevelCount = 1;
      tvd.arrayLayerCount = 1;
      tvd.aspect = WGPUTextureAspect_All;
      backView = wgpuTextureCreateView(surfTex.texture, &tvd);
      ownsBackView = true;
    }

    WGPUCommandEncoderDescriptor encDesc = {};
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu.device(), &encDesc);

    WGPURenderPassColorAttachment uiAtt = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    uiAtt.view = backView;
    uiAtt.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    uiAtt.loadOp = WGPULoadOp_Clear;
    uiAtt.storeOp = WGPUStoreOp_Store;
    uiAtt.clearValue = {0.027, 0.035, 0.055, 1.0};

    WGPURenderPassDescriptor uiRp = {};
    uiRp.colorAttachmentCount = 1;
    uiRp.colorAttachments = &uiAtt;

    WGPURenderPassEncoder uiPass = wgpuCommandEncoderBeginRenderPass(enc, &uiRp);
    ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), uiPass);
    wgpuRenderPassEncoderEnd(uiPass);
    wgpuRenderPassEncoderRelease(uiPass);

    WGPUCommandBufferDescriptor cmdDesc = {};
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, &cmdDesc);
    wgpuQueueSubmit(gpu.queue(), 1, &cmd);
    if (!gpu.isOffscreen() && gpu.surface()) {
      wgpuSurfacePresent(gpu.surface());
    }

    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    if (ownsBackView && backView) wgpuTextureViewRelease(backView);
    if (surfTex.texture) wgpuTextureRelease(surfTex.texture);

    if (headlessMode) {
      ++headlessStep;
      if (headlessStep >= 4) {
        if (!gpu.saveOffscreenPng(headlessShotPath, &err)) {
          std::fprintf(stderr, "saveOffscreenPng failed: %s\n", err.c_str());
          return 1;
        }
        std::printf("[WestgateLauncher] Wrote %ux%u PNG -> %s (GPU: %s)\n",
                    gpu.width(), gpu.height(), headlessShotPath.c_str(), gpu.adapterName().c_str());
        running = false;
      }
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
  }

  ImGui_ImplWGPU_Shutdown();
  if (!headlessMode) ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  gpu.shutdown();
  if (window) SDL_DestroyWindow(window);
  if (!headlessMode) SDL_Quit();
  return 0;
}
