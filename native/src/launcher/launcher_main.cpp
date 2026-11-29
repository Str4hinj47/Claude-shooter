#include "westgate/GameSettings.hpp"
#include "westgate/UiTheme.hpp"
#include "westgate/WgpuContext.hpp"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_wgpu.h"
#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>
#include <stb_image.h>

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
  int storyStep = 0;
  int cashUsd = 1500;
  int stashes = 0;
  std::string difficulty = "OPERATIVE";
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

SaveSummary inspectSaveFile(const std::filesystem::path& savePath) {
  SaveSummary s;
  if (!std::filesystem::exists(savePath)) return s;
  std::ifstream in(savePath);
  if (!in.is_open()) return s;
  try {
    nlohmann::json j;
    in >> j;
    s.exists = true;
    s.storyStep = j.value("storyStep", 0);
    s.cashUsd = j.value("cash", 1500);
    const int diff = j.value("difficulty", 1);
    s.difficulty = (diff <= 0) ? "STORY" : ((diff == 1) ? "OPERATIVE" : "BLACK CONTRACT");
    if (j.contains("stashesCollected") && j["stashesCollected"].is_array()) {
      for (const auto& v : j["stashesCollected"]) {
        if (v.is_boolean() && v.get<bool>()) ++s.stashes;
      }
    }
  } catch (...) {
  }
  return s;
}

bool launchGameClient(const std::filesystem::path& binPath, const std::vector<std::string>& extraArgs) {
  if (!std::filesystem::exists(binPath)) {
    std::fprintf(stderr, "[WestgateLauncher] Game client binary not found at: %s\n", binPath.string().c_str());
    return false;
  }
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
  return false;
#else
  const pid_t pid = fork();
  if (pid < 0) return false;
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

// The artwork is a normal WebGPU texture: the launcher remains entirely native.
struct LauncherArt {
  WGPUTexture texture = nullptr;
  WGPUTextureView view = nullptr;
  int width = 0, height = 0;
  void load(westgate::WgpuContext& gpu, const std::filesystem::path& path) {
    int channels = 0;
    unsigned char* pixels = stbi_load(path.string().c_str(), &width, &height, &channels, 4);
    if (!pixels) return;
    WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
    desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    desc.dimension = WGPUTextureDimension_2D;
    desc.size = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    desc.format = WGPUTextureFormat_RGBA8Unorm;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    texture = wgpuDeviceCreateTexture(gpu.device(), &desc);
    if (texture) {
      WGPUTexelCopyTextureInfo dst{}; dst.texture = texture; dst.aspect = WGPUTextureAspect_All;
      WGPUTexelCopyBufferLayout layout{}; layout.bytesPerRow = static_cast<uint32_t>(width) * 4; layout.rowsPerImage = static_cast<uint32_t>(height);
      WGPUExtent3D size{static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
      wgpuQueueWriteTexture(gpu.queue(), &dst, pixels, static_cast<size_t>(width) * height * 4, &layout, &size);
      view = wgpuTextureCreateView(texture, nullptr);
    }
    stbi_image_free(pixels);
  }
  void release() { if (view) wgpuTextureViewRelease(view); if (texture) wgpuTextureRelease(texture); }
};

void drawBackdrop(ImDrawList* dl, ImVec2 d, const LauncherArt& art, float t) {
  dl->AddRectFilled({0, 0}, d, IM_COL32(12, 19, 21, 255));
  if (art.view) {
    // Cover the viewport, with a slow, subtle cinematic push and drift.
    const float imageAspect = static_cast<float>(art.width) / art.height;
    const float screenAspect = d.x / d.y;
    float u = 1.0f, v = 1.0f;
    if (screenAspect > imageAspect) v = imageAspect / screenAspect; else u = screenAspect / imageAspect;
    const float zoom = 0.97f - 0.012f * (0.5f + 0.5f * std::sin(t * 0.13f));
    u *= zoom; v *= zoom;
    const float x = (1.0f - u) * (0.5f + 0.10f * std::sin(t * 0.09f));
    const float y = (1.0f - v) * 0.5f;
    dl->AddImage((ImTextureID)(intptr_t)art.view, {0, 0}, d, {x, y}, {x + u, y + v});
  }
  dl->AddRectFilledMultiColor({0, 0}, d, IM_COL32(5, 11, 13, 215), IM_COL32(5, 11, 13, 60), IM_COL32(5, 11, 13, 130), IM_COL32(5, 11, 13, 225));
  dl->AddRectFilledMultiColor({0, d.y * 0.55f}, d, IM_COL32(6, 12, 14, 0), IM_COL32(6, 12, 14, 0), IM_COL32(6, 12, 14, 225), IM_COL32(6, 12, 14, 235));
  // Sparse drifting embers add movement without obscuring the art.
  for (int i = 0; i < 26; ++i) {
    float x = std::fmod(i * 137.3f + t * (2.0f + i % 3), d.x);
    float y = std::fmod(i * 83.7f - t * (3.0f + i % 4) + d.y * 10.0f, d.y);
    int alpha = 35 + static_cast<int>(25 * (0.5f + 0.5f * std::sin(t + i)));
    dl->AddCircleFilled({x, y}, i % 5 == 0 ? 1.5f : 0.8f, IM_COL32(237, 186, 116, alpha));
  }
}

} // namespace

int main(int argc, char** argv) {
  std::string headlessShotPath;
  int winW = 1100;
  int winH = 680;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--headless-shot" && i + 1 < argc) {
      headlessShotPath = argv[++i];
    } else if (arg == "--res" && i + 1 < argc) {
      int rw = 0, rh = 0;
      if (std::sscanf(argv[++i], "%dx%d", &rw, &rh) == 2 && rw >= 640 && rh >= 400) {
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
  const std::filesystem::path clientBin = findClientBinary(argv[0]);
  const std::filesystem::path rootDir = assetsRoot.parent_path();
  const std::filesystem::path settingsPath = rootDir / "westgate_settings.json";
  const std::filesystem::path savePath = rootDir / "westgate_save.json";

  westgate::GameSettings settings;
  settings.loadFromFile(settingsPath.string());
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
      "WESTGATE BAY — Desktop Launcher",
      static_cast<int>(winW * scale),
      static_cast<int>(winH * scale),
      0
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

  LauncherArt art;
  art.load(gpu, assetsRoot / "launcher" / "westgate-keyart.png");

  struct ResOpt { const char* label; int w; int h; };
  constexpr ResOpt kResOpts[] = {
    {"1280 x 720 (HD)",       1280,  720},
    {"1600 x 900 (HD+)",      1600,  900},
    {"1920 x 1080 (FHD)",     1920, 1080},
    {"2560 x 1440 (QHD)",     2560, 1440},
    {"3840 x 2160 (4K UHD)",  3840, 2160},
  };

  bool running = true;
  bool launchDevMode = false;
  std::string statusBanner = "Ready to launch.";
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
    drawBackdrop(bg, disp, art, elapsedSec);
    ImFont* fMono = fonts.mono ? fonts.mono : ImGui::GetFont();
    ImFont* fHead = fonts.heading ? fonts.heading : ImGui::GetFont();
    ImFont* fTitle = fonts.title ? fonts.title : fHead;
    const float pad = 38.0f;
    const float rightW = std::clamp(disp.x * 0.34f, 270.0f, 360.0f);
    const float rightX = disp.x - rightW;
    const ImU32 ivory = IM_COL32(240, 237, 226, 255);
    const ImU32 muted = IM_COL32(171, 185, 180, 230);
    const ImU32 accent = IM_COL32(229, 178, 110, 255);
    bg->AddLine({pad, 63}, {rightX - 25, 63}, IM_COL32(220, 230, 220, 45));
    bg->AddText(fMono, 12, {pad, 30}, accent, "W / B");
    bg->AddText(fMono, 11, {pad + 58, 31}, muted, "WESTGATE BAY     /     NATIVE LAUNCHER");
    bg->AddText(fMono, 11, {pad, disp.y * 0.29f}, accent, "AN OPEN WORLD ACTION THRILLER");
    const float titleSize = std::clamp((rightX - pad * 2) / 8.3f, 32.0f, 65.0f);
    bg->AddText(fTitle, titleSize, {pad - 2, disp.y * 0.33f}, ivory, "WESTGATE");
    bg->AddText(fTitle, titleSize, {pad - 2, disp.y * 0.33f + titleSize * 0.88f}, ivory, "BAY");
    const float subY = disp.y * 0.33f + titleSize * 1.95f;
    bg->AddRectFilled({pad, subY}, {pad + 35, subY + 2}, accent);
    bg->AddText(fMono, 12, {pad, subY + 18}, ivory, "THE CITY NEVER FORGETS.");
    bg->AddText(fMono, 11, {pad, subY + 37}, muted, "Every choice leaves a mark.");

    // Save information is intentionally quiet, so the artwork remains the hero.
    const float dossierY = disp.y - 115.0f;
    bg->AddLine({pad, dossierY}, {rightX - 28, dossierY}, IM_COL32(214, 224, 214, 60));
    bg->AddText(fMono, 10, {pad, dossierY + 14}, accent, "YOUR OPERATION");
    char dossier[160];
    if (saveInfo.exists) std::snprintf(dossier, sizeof(dossier), "CHAPTER %02d  /  %s", saveInfo.storyStep, saveInfo.difficulty.c_str());
    else std::snprintf(dossier, sizeof(dossier), "NEW OPERATIVE  /  PROLOGUE");
    bg->AddText(fHead, 17, {pad, dossierY + 32}, ivory, dossier);
    if (saveInfo.exists) std::snprintf(dossier, sizeof(dossier), "$%d  /  %d STASHES FOUND", saveInfo.cashUsd, saveInfo.stashes);
    else std::snprintf(dossier, sizeof(dossier), "YOUR STORY STARTS HERE");
    bg->AddText(fMono, 10, {pad, dossierY + 57}, muted, dossier);
    bg->AddText(fMono, 10, {pad, disp.y - 25}, muted, "WESTGATE BAY  /  PC EDITION");

    // A restrained control rail, separated from the cinematic canvas.
    bg->AddRectFilled({rightX, 0}, disp, IM_COL32(10, 17, 18, 240));
    bg->AddLine({rightX, 0}, {rightX, disp.y}, IM_COL32(210, 222, 209, 45));
    ImGui::SetNextWindowPos({rightX + 18, 18}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({rightW - 36, disp.y - 36}, ImGuiCond_Always);
    ImGui::Begin("##LauncherRightDeck", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 8});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.13f, 0.17f, 0.17f, 1));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.20f, 0.25f, 0.24f, 1));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(0.90f, 0.70f, 0.43f, 1));
    ImGui::TextColored({0.90f, 0.70f, 0.43f, 1}, "01  /  READY WHEN YOU ARE");
    ImGui::Spacing();
    ImGui::PushFont(fHead);
    ImGui::TextUnformatted("Enter Westgate.");
    ImGui::PopFont();
    ImGui::TextDisabled("Your city. Your rules.");
    ImGui::Spacing();
    auto makeArgs = [&](std::initializer_list<const char*> base) {
      std::vector<std::string> out;
      for (const char* b : base) out.emplace_back(b);
      if (launchDevMode) out.emplace_back("--dev");
      return out;
    };
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.88f, 0.68f, 0.43f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.98f, 0.79f, 0.53f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.75f, 0.55f, 0.32f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.09f, 0.09f, 1));
    if (ImGui::Button(saveInfo.exists ? "CONTINUE OPERATION  >" : "PLAY WESTGATE BAY  >", {-1, 48})) {
      settings.saveToFile(settingsPath.string());
      if (launchGameClient(clientBin, saveInfo.exists ? makeArgs({"--continue"}) : makeArgs({}))) running = false;
      else statusBanner = "Game client not found next to launcher.";
    }
    ImGui::PopStyleColor(4);
    if (ImGui::Button("OPEN MAIN MENU", {-1, 30})) {
      settings.saveToFile(settingsPath.string());
      if (launchGameClient(clientBin, makeArgs({}))) running = false;
      else statusBanner = "Game client not found next to launcher.";
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextColored({0.90f, 0.70f, 0.43f, 1}, "02  /  QUICK SETTINGS");
    ImGui::TextDisabled("Configure before you go.");
    bool dirtySettings = false;
    ImGui::SetNextItemWidth(-1);
    int modeIdx = static_cast<int>(settings.windowMode);
    if (ImGui::Combo("##Display Mode", &modeIdx, "Borderless Fullscreen\0Windowed\0Exclusive Fullscreen\0")) {
      settings.windowMode = static_cast<westgate::WindowDisplayMode>(std::clamp(modeIdx, 0, 2)); dirtySettings = true;
    }
    int resIdx = 0;
    for (int ri = 0; ri < static_cast<int>(std::size(kResOpts)); ++ri)
      if (kResOpts[ri].w == settings.resolutionWidth && kResOpts[ri].h == settings.resolutionHeight) resIdx = ri;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##Resolution", kResOpts[resIdx].label)) {
      for (int ri = 0; ri < static_cast<int>(std::size(kResOpts)); ++ri) {
        if (ImGui::Selectable(kResOpts[ri].label, ri == resIdx)) {
          settings.resolutionWidth = kResOpts[ri].w; settings.resolutionHeight = kResOpts[ri].h; dirtySettings = true;
        }
      }
      ImGui::EndCombo();
    }
    int presetIdx = static_cast<int>(settings.graphicsPreset);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##Graphics", &presetIdx, "Low\0Medium\0High\0Ultra\0Custom\0")) {
      settings.applyGraphicsPreset(static_cast<westgate::GraphicsPreset>(std::clamp(presetIdx, 0, 4))); dirtySettings = true;
    }
    if (ImGui::Checkbox("VSync", &settings.vsync)) dirtySettings = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("Show FPS", &settings.showFpsCounter)) dirtySettings = true;
    int masterPct = static_cast<int>(std::round(settings.masterVolume * 100.0f));
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##Audio", &masterPct, 0, 100, "Master audio  %d%%")) {
      settings.masterVolume = masterPct / 100.0f; dirtySettings = true;
    }
    if (ImGui::Checkbox("Developer telemetry", &launchDevMode)) {}
    if (dirtySettings) {
      settings.clampValid();
      statusBanner = settings.saveToFile(settingsPath.string()) ? "Settings saved." : "Could not save settings.";
    }
    ImGui::Separator();
    ImGui::TextWrapped("%s", statusBanner.c_str());
    if (ImGui::SmallButton("EXIT TO DESKTOP")) { settings.saveToFile(settingsPath.string()); running = false; }
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(2);
    ImGui::End();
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
    uiAtt.clearValue = {0.03, 0.05, 0.09, 1.0};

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

  art.release();
  ImGui_ImplWGPU_Shutdown();
  if (!headlessMode) ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  gpu.shutdown();
  if (window) SDL_DestroyWindow(window);
  if (!headlessMode) SDL_Quit();
  return 0;
}
