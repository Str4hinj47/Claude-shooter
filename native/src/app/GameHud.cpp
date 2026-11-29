#include "westgate/GameHud.hpp"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

namespace westgate {

namespace {

void drawChamferPlate(
  ImDrawList* dl,
  ImVec2 tl,
  ImVec2 br,
  float cut,
  ImU32 fillCol,
  ImU32 borderCol,
  float borderThick = 1.4f
) {
  const ImVec2 pts[6] = {
    {tl.x + cut, tl.y},
    {br.x,       tl.y},
    {br.x,       br.y - cut},
    {br.x - cut, br.y},
    {tl.x,       br.y},
    {tl.x,       tl.y + cut},
  };
  dl->AddConvexPolyFilled(pts, 6, fillCol);
  if ((borderCol >> 24) > 0 && borderThick > 0.0f) {
    dl->AddPolyline(pts, 6, borderCol, ImDrawFlags_Closed, borderThick);
  }
}

const char* districtLabelForPos(const glm::vec3& p, const WorldData& world) {
  if (glm::distance(glm::vec2(p.x, p.z), glm::vec2(world.fightPitPos.x, world.fightPitPos.z)) < 55.0f) {
    return "IRON PIT ARENA";
  }
  if (p.y > 220.0f) return "PENTHOUSE SKY-SUITE";
  if (p.z > 240.0f) return "SOVEREIGN HILLS";
  if (p.z < -220.0f) return "MARINA WATERFRONT";
  if (p.x > 220.0f) return "HARBOR INDUSTRIAL";
  if (std::abs(p.x) < 190.0f && std::abs(p.z) < 190.0f) return "DOWNTOWN WESTGATE";
  return "WESTGATE BAY";
}

bool drawAaaMenuBlade(
  const char* id,
  const char* label,
  const char* rightTag,
  ImFont* headingFont,
  ImFont* monoFont,
  float width,
  bool primaryAccent = false,
  bool disabled = false
) {
  const float h = 44.0f;
  ImGui::PushID(id);
  if (disabled) ImGui::BeginDisabled();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton("##blade", ImVec2(width, h));
  const bool hovered = !disabled && ImGui::IsItemHovered();
  const bool held = !disabled && ImGui::IsItemActive();
  if (disabled) ImGui::EndDisabled();
  ImGui::PopID();

  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p1(p0.x + width, p0.y + h);
  const ImU32 bgCol = disabled
    ? IM_COL32(12, 16, 24, 150)
    : (held ? IM_COL32(34, 88, 128, 242)
            : (hovered ? IM_COL32(24, 52, 78, 238)
                       : (primaryAccent ? IM_COL32(20, 38, 58, 228) : IM_COL32(13, 19, 29, 214))));
  const ImU32 borderCol = hovered
    ? IM_COL32(72, 216, 255, 245)
    : (primaryAccent ? IM_COL32(238, 192, 68, 195) : IM_COL32(52, 78, 108, 140));
  drawChamferPlate(dl, p0, p1, 8.0f, bgCol, borderCol, hovered ? 1.8f : 1.1f);

  // Glowing left tactical bar
  const ImU32 barCol = disabled
    ? IM_COL32(75, 82, 95, 120)
    : (hovered ? IM_COL32(72, 226, 255, 255)
               : (primaryAccent ? IM_COL32(248, 198, 68, 255) : IM_COL32(58, 158, 214, 210)));
  dl->AddRectFilled({p0.x, p0.y + 5.0f}, {p0.x + (hovered ? 5.5f : 4.0f), p1.y - 5.0f}, barCol, 1.5f);

  ImFont* fMain = headingFont ? headingFont : ImGui::GetFont();
  const float mainSz = headingFont ? headingFont->LegacySize : ImGui::GetFontSize();
  const ImU32 txtCol = disabled ? IM_COL32(125, 134, 148, 180)
                                : (hovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(232, 240, 250, 248));
  dl->AddText(fMain, mainSz, {p0.x + (hovered ? 20.0f : 16.0f), p0.y + (h - mainSz) * 0.5f}, txtCol, label);

  if (rightTag && rightTag[0] != '\0') {
    ImFont* fTag = monoFont ? monoFont : ImGui::GetFont();
    const float tagSz = monoFont ? monoFont->LegacySize : ImGui::GetFontSize();
    const ImVec2 ts = fTag->CalcTextSizeA(tagSz, 400.0f, 0.0f, rightTag);
    const ImU32 tagCol = primaryAccent ? IM_COL32(248, 206, 92, 240) : IM_COL32(138, 178, 212, 215);
    dl->AddText(fTag, tagSz, {p1.x - ts.x - 16.0f, p0.y + (h - tagSz) * 0.5f}, tagCol, rightTag);
  }
  return clicked && !disabled;
}

void drawSettingsModal(
  HudUiState& ui,
  GameSettings& settings,
  const WgpuContext& gpu
) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 disp = vp->Size;
  ImDrawList* bg = ImGui::GetBackgroundDrawList();
  bg->AddRectFilled({0.0f, 0.0f}, disp, IM_COL32(4, 7, 12, 212));

  const ImVec2 winSize(std::min(760.0f, disp.x - 48.0f), std::min(530.0f, disp.y - 48.0f));
  ImGui::SetNextWindowPos({(disp.x - winSize.x) * 0.5f, (disp.y - winSize.y) * 0.5f}, ImGuiCond_Always);
  ImGui::SetNextWindowSize(winSize, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.97f);
  ImGui::Begin("##WestgateSettingsModal", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);

  if (ui.fonts.heading) ImGui::PushFont(ui.fonts.heading);
  ImGui::TextColored({0.36f, 0.90f, 1.0f, 1.0f}, "SYSTEM OPTIONS & GRAPHICS CONFIGURATION");
  if (ui.fonts.heading) ImGui::PopFont();
  ImGui::SameLine(winSize.x - 280.0f);
  ImGui::TextDisabled("GPU: %s", gpu.adapterName().c_str());
  ImGui::Separator();

  const char* kTabNames[5] = {"DISPLAY", "GRAPHICS", "CONTROLS", "AUDIO", "KEYBINDINGS"};
  for (int ti = 0; ti < 5; ++ti) {
    if (ti > 0) ImGui::SameLine();
    const bool sel = (ui.settingsTab == ti);
    if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.74f, 1.0f));
    if (ImGui::Button(kTabNames[ti], {(winSize.x - 68.0f) / 5.0f, 30.0f})) {
      ui.settingsTab = ti;
    }
    if (sel) ImGui::PopStyleColor();
  }

  ImGui::Spacing();
  ImGui::BeginChild("##SettingsBody", {0.0f, winSize.y - 156.0f}, true);

  if (ui.settingsTab == 0) {
    // DISPLAY
    ImGui::TextColored({0.96f, 0.82f, 0.34f, 1.0f}, "WINDOW & PRESENTATION");
    const WindowDisplayMode modes[3] = {
      WindowDisplayMode::BorderlessFullscreen,
      WindowDisplayMode::ExclusiveFullscreen,
      WindowDisplayMode::Windowed
    };
    for (int mi = 0; mi < 3; ++mi) {
      if (mi > 0) ImGui::SameLine();
      const bool sel = (settings.windowMode == modes[mi]);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.54f, 0.76f, 1.0f));
      if (ImGui::Button(GameSettings::windowModeLabel(modes[mi]), {218.0f, 28.0f})) {
        settings.windowMode = modes[mi];
        ui.requestApplySettings = true;
      }
      if (sel) ImGui::PopStyleColor();
    }
    ImGui::TextColored({0.62f, 0.66f, 0.72f, 1.0f}, "[F11] or [Alt+Enter] toggles fullscreen at any time");

    ImGui::Spacing();
    ImGui::Text("Render Resolution (Windowed / Fullscreen):");
    struct ResPreset { int w; int h; const char* label; };
    static const ResPreset kRes[4] = {
      {1280, 720,  "1280 x 720 (HD)"},
      {1600, 900,  "1600 x 900 (HD+)"},
      {1920, 1080, "1920 x 1080 (FHD)"},
      {2560, 1440, "2560 x 1440 (QHD)"},
    };
    for (int ri = 0; ri < 4; ++ri) {
      if (ri > 0) ImGui::SameLine();
      const bool sel = (settings.resolutionWidth == kRes[ri].w && settings.resolutionHeight == kRes[ri].h);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.54f, 0.76f, 1.0f));
      if (ImGui::Button(kRes[ri].label, {162.0f, 27.0f})) {
        settings.resolutionWidth = kRes[ri].w;
        settings.resolutionHeight = kRes[ri].h;
        ui.requestApplySettings = true;
      }
      if (sel) ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    if (ImGui::Checkbox("Vertical Sync (VSync - Tear-Free Presentation)", &settings.vsync)) {
      ui.requestApplySettings = true;
    }
    if (ImGui::Checkbox("Show Minimal Corner FPS Counter", &settings.showFpsCounter)) {
      ui.requestApplySettings = true;
    }
    if (ImGui::Checkbox("Show CPU / GPU Render Pass Profiler Overlay [F3]", &settings.showPassProfiler)) {
      ui.requestApplySettings = true;
    }

    ImGui::Spacing();
    ImGui::Text("Frame Rate Limit:");
    static const int kCaps[5] = {0, 60, 120, 144, 240};
    static const char* kCapLabels[5] = {"Uncapped", "60 FPS", "120 FPS", "144 FPS", "240 FPS"};
    for (int ci = 0; ci < 5; ++ci) {
      if (ci > 0) ImGui::SameLine();
      const bool sel = (settings.frameRateLimit == kCaps[ci]);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.54f, 0.76f, 1.0f));
      if (ImGui::Button(kCapLabels[ci], {128.0f, 26.0f})) {
        settings.frameRateLimit = kCaps[ci];
        ui.requestApplySettings = true;
      }
      if (sel) ImGui::PopStyleColor();
    }
  } else if (ui.settingsTab == 1) {
    // GRAPHICS
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 5.0f));
    ImGui::PushItemWidth(390.0f);
    ImGui::TextColored({0.96f, 0.82f, 0.34f, 1.0f}, "RENDERING QUALITY & POST-PROCESSING");
    const GraphicsPreset presets[4] = {
      GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Ultra
    };
    for (int pi = 0; pi < 4; ++pi) {
      if (pi > 0) ImGui::SameLine();
      const bool sel = (settings.graphicsPreset == presets[pi]);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.54f, 0.76f, 1.0f));
      if (ImGui::Button(GameSettings::graphicsPresetLabel(presets[pi]), {162.0f, 26.0f})) {
        settings.applyGraphicsPreset(presets[pi]);
        ui.requestApplySettings = true;
      }
      if (sel) ImGui::PopStyleColor();
    }

    if (ImGui::SliderFloat("Field of View (FOV)", &settings.fieldOfViewDeg, 65.0f, 105.0f, "%.0f deg")) {
      ui.requestApplySettings = true;
    }
    float distPct = settings.drawDistanceScale * 100.0f;
    if (ImGui::SliderFloat("World Streaming Distance", &distPct, 65.0f, 140.0f, "%.0f%%")) {
      settings.drawDistanceScale = distPct * 0.01f;
      settings.graphicsPreset = GraphicsPreset::Custom;
      ui.requestApplySettings = true;
    }
    float ssaoPct = (settings.ssaoStrength / 0.72f) * 100.0f;
    if (ImGui::SliderFloat("SSAO Ambient Occlusion", &ssaoPct, 0.0f, 160.0f, "%.0f%%")) {
      settings.ssaoStrength = (ssaoPct * 0.01f) * 0.72f;
      settings.graphicsPreset = GraphicsPreset::Custom;
      ui.requestApplySettings = true;
    }
    float bloomPct = (settings.bloomIntensity / 0.34f) * 100.0f;
    if (ImGui::SliderFloat("HDR Bloom Intensity", &bloomPct, 0.0f, 180.0f, "%.0f%%")) {
      settings.bloomIntensity = (bloomPct * 0.01f) * 0.34f;
      settings.graphicsPreset = GraphicsPreset::Custom;
      ui.requestApplySettings = true;
    }
    float iblPct = settings.iblIntensity * 100.0f;
    if (ImGui::SliderFloat("HDR Split-Sum IBL & Clearcoat", &iblPct, 0.0f, 160.0f, "%.0f%%")) {
      settings.iblIntensity = iblPct * 0.01f;
      settings.graphicsPreset = GraphicsPreset::Custom;
      ui.requestApplySettings = true;
    }
    float volPct = settings.volumetricFogIntensity * 100.0f;
    if (ImGui::SliderFloat("Volumetric Fog & Light Shafts", &volPct, 0.0f, 180.0f, "%.0f%%")) {
      settings.volumetricFogIntensity = volPct * 0.01f;
      settings.graphicsPreset = GraphicsPreset::Custom;
      ui.requestApplySettings = true;
    }
    ImGui::PopItemWidth();

    ImGui::Text("Directional Cascaded Shadow Filtering:");
    static const char* kShadowLabels[4] = {
      "Low (4-Tap)", "Med (8-Tap)", "High (16-Tap Vogel)", "Ultra (16-Tap + Seam)"
    };
    for (int sq = 0; sq < 4; ++sq) {
      if (sq > 0) ImGui::SameLine();
      const bool selSq = (settings.shadowQuality == sq);
      if (selSq) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.54f, 0.76f, 1.0f));
      if (ImGui::Button(kShadowLabels[sq], {162.0f, 24.0f})) {
        settings.shadowQuality = sq;
        settings.graphicsPreset = GraphicsPreset::Custom;
        ui.requestApplySettings = true;
      }
      if (selSq) ImGui::PopStyleColor();
    }

    if (ImGui::Checkbox("1x SMAA Subpixel Morphological Anti-Aliasing", &settings.smaaEnabled)) {
      settings.graphicsPreset = GraphicsPreset::Custom;
      ui.requestApplySettings = true;
    }
    ImGui::SameLine(368.0f);
    if (ImGui::Checkbox("Live Pass Profiler [F3]", &settings.showPassProfiler)) {
      ui.requestApplySettings = true;
    }
    if (ImGui::Checkbox("3D Clustered 256-Light Forward Shading (Streetlights, Headlights & Sirens)", &settings.clusteredLightingEnabled)) {
      settings.graphicsPreset = GraphicsPreset::Custom;
      ui.requestApplySettings = true;
    }
    ImGui::PopStyleVar();
  } else if (ui.settingsTab == 2) {
    // CONTROLS & CAMERA
    ImGui::TextColored({0.96f, 0.82f, 0.34f, 1.0f}, "MOUSE AIMING & CAMERA PREFERENCES");
    if (ImGui::SliderFloat("Mouse Look Sensitivity", &settings.mouseSensitivity, 0.20f, 3.00f, "%.2fx")) {
      ui.requestApplySettings = true;
    }
    if (ImGui::SliderFloat("ADS Zoom Sensitivity Multiplier", &settings.adsSensitivityMult, 0.25f, 1.20f, "%.2fx")) {
      ui.requestApplySettings = true;
    }
    if (ImGui::Checkbox("Invert Vertical Mouse Look (Y-Axis)", &settings.invertMouseY)) {
      ui.requestApplySettings = true;
    }
    if (ImGui::Checkbox("Default On-Foot Perspective: First-Person Mode", &settings.defaultFirstPerson)) {
      ui.requestApplySettings = true;
    }
    ImGui::Checkbox("Display Voiceover & Radio Comms Subtitles", &settings.showSubtitles);
  } else if (ui.settingsTab == 3) {
    // AUDIO
    ImGui::TextColored({0.96f, 0.82f, 0.34f, 1.0f}, "3D SPATIAL AUDIO MIXER");
    float mv = settings.masterVolume * 100.0f;
    if (ImGui::SliderFloat("Master Volume", &mv, 0.0f, 100.0f, "%.0f%%")) {
      settings.masterVolume = mv * 0.01f;
      ui.requestApplySettings = true;
    }
    float sv = settings.sfxVolume * 100.0f;
    if (ImGui::SliderFloat("Weapons, Vehicles & Combat SFX", &sv, 0.0f, 100.0f, "%.0f%%")) {
      settings.sfxVolume = sv * 0.01f;
      ui.requestApplySettings = true;
    }
    float vv = settings.voiceVolume * 100.0f;
    if (ImGui::SliderFloat("Story Dialogue & Tactical Comms", &vv, 0.0f, 100.0f, "%.0f%%")) {
      settings.voiceVolume = vv * 0.01f;
      ui.requestApplySettings = true;
    }
    float muv = settings.musicVolume * 100.0f;
    if (ImGui::SliderFloat("Mission Score & Ambience", &muv, 0.0f, 100.0f, "%.0f%%")) {
      settings.musicVolume = muv * 0.01f;
      ui.requestApplySettings = true;
    }
  } else {
    // KEYBINDINGS
    ImGui::TextColored({0.96f, 0.82f, 0.34f, 1.0f}, "OPERATIVE KEYBOARD & MOUSE BINDINGS");
    struct KeyRow { const char* action; const char* key; };
    static const KeyRow kRows[] = {
      {"Move / Strafe / Drive",        "W / A / S / D"},
      {"Sprint / Tactical Crouch",     "Left Shift  /  C or Left Ctrl"},
      {"Jump / Vehicle Handbrake",     "Spacebar"},
      {"Fire Weapon / Jab-Combo",      "Left Mouse Button"},
      {"Aim Down Sights (3D Optic)",   "Right Mouse Button (Hold)"},
      {"Radial Tactical Weapon Wheel", "TAB (Hold + Mouse Direction)  or  1 - 6"},
      {"Holster Weapon / Vehicle Horn","H"},
      {"Reload Firearm",               "R"},
      {"Tactical Lean / Turn Signals", "Q (Left)  /  E (Right)"},
      {"Toggle 1st / 3rd Person View", "V  (On Foot / Driving)  or  F5"},
      {"Silent Takedown / Carry Body", "V (Takedown)  /  J (Carry & Dispose Body)"},
      {"Enter / Exit Vehicle or Door", "F  or  G"},
      {"Shops, Customs & Binoculars",  "B  (World Shops / 2x-8x Recon Binoculars)"},
      {"City Atlas & Navigation",     "M"},
      {"360 Showcase Orbit Camera",    "O"},
      {"Open iFruit 15iX Phone",       "P  or  Up Arrow"},
      {"Pause Game / Dossier Hub",     "ESC"},
    };
    if (ImGui::BeginTable("##KeybindTable", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
      ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("Binding", ImGuiTableColumnFlags_WidthFixed, 250.0f);
      for (const auto& r : kRows) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(r.action);
        ImGui::TableSetColumnIndex(1);
        ImGui::TextColored({0.42f, 0.90f, 1.0f, 1.0f}, "%s", r.key);
      }
      ImGui::EndTable();
    }
  }

  ImGui::EndChild();
  ImGui::Spacing();
  if (ImGui::Button("Restore Defaults", {165.0f, 32.0f})) {
    settings = GameSettings{};
    ui.requestApplySettings = true;
  }
  ImGui::SameLine(winSize.x - 340.0f);
  if (ImGui::Button("Apply & Save", {155.0f, 32.0f})) {
    settings.saveToFile(ui.settingsPath);
    ui.requestApplySettings = true;
  }
  ImGui::SameLine();
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.38f, 1.0f));
  if (ImGui::Button("Back [ESC]", {155.0f, 32.0f})) {
    settings.saveToFile(ui.settingsPath);
    ui.requestApplySettings = true;
    ui.showSettings = false;
  }
  ImGui::PopStyleColor();
  ImGui::End();
}

void drawMainMenuScreen(
  HudUiState& ui,
  GameSettings& settings,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  const WgpuContext& gpu,
  AudioEngine* audio
) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 disp = vp->Size;
  ImDrawList* bg = ImGui::GetBackgroundDrawList();

  // Left-side cinematic dark obsidian gradient over live 3D Westgate Bay world
  const float gradW = std::min(720.0f, disp.x * 0.62f);
  bg->AddRectFilledMultiColor(
    {0.0f, 0.0f}, {gradW, disp.y},
    IM_COL32(5, 8, 14, 240), IM_COL32(5, 8, 14, 0),
    IM_COL32(5, 8, 14, 0),   IM_COL32(5, 8, 14, 245)
  );
  bg->AddRectFilledMultiColor(
    {0.0f, disp.y - 90.0f}, disp,
    IM_COL32(5, 8, 14, 0),   IM_COL32(5, 8, 14, 0),
    IM_COL32(5, 8, 14, 215), IM_COL32(5, 8, 14, 215)
  );

  // Title Lockup (Top-Left)
  const float leftX = 56.0f;
  const float topY = std::max(44.0f, disp.y * 0.09f);
  ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
  ImFont* fHead = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();
  ImFont* fTitle = ui.fonts.title ? ui.fonts.title : fHead;

  bg->AddRectFilled({leftX, topY}, {leftX + 5.0f, topY + 78.0f}, IM_COL32(248, 196, 64, 255), 1.5f);
  bg->AddText(fMono, fMono->LegacySize, {leftX + 16.0f, topY + 2.0f}, IM_COL32(84, 214, 255, 235),
              "VANGUARD SYNDICATE  //  STANDALONE NATIVE EDITION");
  bg->AddText(fTitle, fTitle->LegacySize, {leftX + 15.0f, topY + 21.0f}, IM_COL32(246, 250, 255, 255),
              "WESTGATE BAY");
  bg->AddText(fHead, fHead->LegacySize, {leftX + 17.0f, topY + 62.0f}, IM_COL32(248, 198, 72, 245),
              "VOSS // BLACK CONTRACT");
  bg->AddLine({leftX, topY + 96.0f}, {leftX + 430.0f, topY + 96.0f}, IM_COL32(72, 188, 245, 110), 1.2f);

  // Subtle bottom footer bar
  char buildTag[160];
  std::snprintf(buildTag, sizeof(buildTag), "WESTGATE RUNTIME v1.0   |   %s   |   %ux%u",
                gpu.adapterName().c_str(), gpu.width(), gpu.height());
  const ImVec2 bts = fMono->CalcTextSizeA(fMono->LegacySize, 900.0f, 0.0f, buildTag);
  bg->AddText(fMono, fMono->LegacySize, {disp.x - bts.x - 28.0f, disp.y - 30.0f}, IM_COL32(158, 178, 202, 190), buildTag);
  bg->AddText(fMono, fMono->LegacySize, {leftX, disp.y - 30.0f}, IM_COL32(168, 192, 218, 205),
              "SELECT OPERATION TO DEPLOY   •   [ESC] OPTIONS   •   OPEN-WORLD SANDBOX");

  if (ui.showSettings) {
    drawSettingsModal(ui, settings, gpu);
    return;
  }

  // Interactive AAA Menu Blade Column
  const float menuY = topY + 118.0f;
  const float bladeW = 430.0f;
  ImGui::SetNextWindowPos({leftX, menuY}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({bladeW + 16.0f, 340.0f}, ImGuiCond_Always);
  ImGui::Begin("##MainMenuBlades", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
               ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);

  char contTag[64] = "DEPLOY PROFILE";
  if (ui.saveFileExists) {
    std::snprintf(contTag, sizeof(contTag), "STEP %d/9  •  $%d", session.storyStep(), session.playerCash());
  }
  if (drawAaaMenuBlade("mm_continue", ui.saveFileExists ? "CONTINUE OPERATION" : "DEPLOY OPERATIVE",
                       contTag, ui.fonts.heading, ui.fonts.mono, bladeW, true)) {
    ui.screen = AppScreen::InGame;
    ui.requestEngageMouseCapture = true;
  }

  if (drawAaaMenuBlade("mm_campaign", "NEW CAMPAIGN", "CH 01 PROLOGUE",
                       ui.fonts.heading, ui.fonts.mono, bladeW)) {
    ui.requestNewCampaign = true;
    ui.screen = AppScreen::InGame;
    ui.requestEngageMouseCapture = true;
  }

  if (drawAaaMenuBlade("mm_freeroam", "FREE ROAM SANDBOX", "OPEN CITY",
                       ui.fonts.heading, ui.fonts.mono, bladeW)) {
    session.abortActiveMissionOrSurveillance();
    session.teleportTo(world.spawnPos, world.spawnYawDeg, player);
    ui.screen = AppScreen::InGame;
    ui.requestEngageMouseCapture = true;
  }

  if (drawAaaMenuBlade("mm_map", "WESTGATE CITY ATLAS", "[M] ATLAS",
                       ui.fonts.heading, ui.fonts.mono, bladeW)) {
    ui.showFullMap = true;
  }

  if (drawAaaMenuBlade("mm_settings", "SETTINGS & CONTROLS", "DISPLAY / AUDIO",
                       ui.fonts.heading, ui.fonts.mono, bladeW)) {
    ui.showSettings = true;
  }

  if (drawAaaMenuBlade("mm_quit", "QUIT TO DESKTOP", "EXIT",
                       ui.fonts.heading, ui.fonts.mono, bladeW)) {
    session.saveToFile(ui.savePath);
    ui.requestQuitApp = true;
  }

  ImGui::End();
  drawMenuDossierPanel(ui, session, player, world, audio, false);
}

void drawPauseScreen(
  HudUiState& ui,
  GameSettings& settings,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  const glm::vec3& pPos,
  const WgpuContext& gpu,
  AudioEngine* audio
) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 disp = vp->Size;
  ImDrawList* bg = ImGui::GetBackgroundDrawList();

  bg->AddRectFilled({0.0f, 0.0f}, disp, IM_COL32(5, 9, 15, 178));
  bg->AddRectFilledMultiColor(
    {0.0f, 0.0f}, {580.0f, disp.y},
    IM_COL32(4, 7, 12, 235), IM_COL32(4, 7, 12, 0),
    IM_COL32(4, 7, 12, 0),   IM_COL32(4, 7, 12, 235)
  );

  if (ui.showSettings) {
    drawSettingsModal(ui, settings, gpu);
    return;
  }

  const float leftX = 60.0f;
  const float topY = std::max(44.0f, disp.y * 0.09f);
  ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
  ImFont* fHead = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();
  ImFont* fTitle = ui.fonts.title ? ui.fonts.title : fHead;

  bg->AddRectFilled({leftX, topY}, {leftX + 5.0f, topY + 66.0f}, IM_COL32(72, 214, 255, 255), 1.5f);
  bg->AddText(fMono, fMono->LegacySize, {leftX + 16.0f, topY + 2.0f}, IM_COL32(248, 198, 72, 240),
              districtLabelForPos(pPos, world));
  bg->AddText(fTitle, fTitle->LegacySize, {leftX + 15.0f, topY + 20.0f}, IM_COL32(246, 250, 255, 255),
              "OPERATION PAUSED");

  char statLine[128];
  std::snprintf(statLine, sizeof(statLine), "CASH $%d USD   •   CHAPTER STEP %d/9   •   STASHES %d/%d",
                session.playerCash(), session.storyStep(), session.stashesFound(), session.totalStashes());
  bg->AddText(fMono, fMono->LegacySize, {leftX, topY + 76.0f}, IM_COL32(168, 204, 232, 225), statLine);

  if (ui.saveStatusTimer > 0.0f && !ui.saveStatusBanner.empty()) {
    bg->AddText(fHead, fHead->LegacySize, {leftX, disp.y - 46.0f}, IM_COL32(82, 244, 152, 255), ui.saveStatusBanner.c_str());
  }

  const float bladeW = 420.0f;
  ImGui::SetNextWindowPos({leftX, topY + 106.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({bladeW + 16.0f, 380.0f}, ImGuiCond_Always);
  ImGui::Begin("##PauseBlades", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
               ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);

  if (drawAaaMenuBlade("p_resume", "RESUME GAME", "[ESC]", ui.fonts.heading, ui.fonts.mono, bladeW, true)) {
    ui.screen = AppScreen::InGame;
    ui.requestEngageMouseCapture = true;
  }
  if (drawAaaMenuBlade("p_map", "WESTGATE CITY ATLAS", "[M] GPS", ui.fonts.heading, ui.fonts.mono, bladeW)) {
    ui.showFullMap = true;
  }
  if (drawAaaMenuBlade("p_phone", "iFRUIT 15iX PHONE", "[P]", ui.fonts.heading, ui.fonts.mono, bladeW)) {
    ui.screen = AppScreen::InGame;
    ui.showPhone = true;
  }
  if (drawAaaMenuBlade("p_save", "SAVE PROGRESS", "WRITE DISK", ui.fonts.heading, ui.fonts.mono, bladeW)) {
    if (session.saveToFile(ui.savePath)) {
      ui.saveFileExists = true;
      ui.saveStatusBanner = "CHECKPOINT SAVED TO DISK";
      ui.saveStatusTimer = 3.0f;
    }
  }
  if (drawAaaMenuBlade("p_load", "LOAD LAST SAVE", "RESTORE", ui.fonts.heading, ui.fonts.mono, bladeW, false, !ui.saveFileExists)) {
    ui.requestLoadSave = true;
    ui.screen = AppScreen::InGame;
    ui.requestEngageMouseCapture = true;
  }
  if (drawAaaMenuBlade("p_settings", "SETTINGS & CONTROLS", "OPTIONS", ui.fonts.heading, ui.fonts.mono, bladeW)) {
    ui.showSettings = true;
  }
  if (drawAaaMenuBlade("p_mainmenu", "EXIT TO MAIN MENU", "TITLE SCREEN", ui.fonts.heading, ui.fonts.mono, bladeW)) {
    session.saveToFile(ui.savePath);
    ui.saveFileExists = true;
    ui.showPhone = false;
    session.setGunsmithOpen(false);
    session.setWardrobeOpen(false);
    session.setGarageOpen(false);
    session.setBookieOpen(false);
    ui.screen = AppScreen::MainMenu;
  }
  if (drawAaaMenuBlade("p_quit", "QUIT TO DESKTOP", "EXIT", ui.fonts.heading, ui.fonts.mono, bladeW)) {
    session.saveToFile(ui.savePath);
    ui.requestQuitApp = true;
  }

  ImGui::End();
  drawMenuDossierPanel(ui, session, player, world, audio, true);
}

} // namespace

void drawWestgateHud(
  HudUiState& ui,
  GameSettings& settings,
  GameSession& session,
  PlayerController& player,
  const PhysicsWorld& physics,
  const WorldData& world,
  const WgpuContext& gpu,
  const RenderTelemetry& telemetry,
  AudioEngine* audio,
  float fps,
  float elapsedSec
) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 disp = vp->Size;
  ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();
  const glm::vec3 pPos = player.position();

  // Optional minimal AAA corner FPS readout (only when toggled in Display Settings)
  if (settings.showFpsCounter) {
    ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
    char fpsTxt[32];
    std::snprintf(fpsTxt, sizeof(fpsTxt), "%.0f FPS", fps);
    bgDraw->AddRectFilled({12.0f, 10.0f}, {84.0f, 30.0f}, IM_COL32(8, 12, 18, 185), 3.0f);
    bgDraw->AddText(fMono, fMono->LegacySize, {20.0f, 13.0f}, IM_COL32(110, 242, 162, 240), fpsTxt);
  }

  // Built-in Live CPU & Hardware WebGPU Pass Profiler Overlay ([F3] or Graphics Settings)
  if (settings.showPassProfiler) {
    const auto& rt = telemetry;
    ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
    const float px = 12.0f;
    const float py = settings.showFpsCounter ? 36.0f : 12.0f;
    const float pw = 414.0f;
    const float ph = rt.gpuTimestampsSupported ? 298.0f : 196.0f;
    bgDraw->AddRectFilled({px, py}, {px + pw, py + ph}, IM_COL32(8, 12, 18, 224), 6.0f);
    bgDraw->AddRect({px, py}, {px + pw, py + ph}, IM_COL32(72, 164, 228, 165), 6.0f, 0, 1.2f);

    float cy = py + 8.0f;
    char line[160];
    const float frameMs = (fps > 0.1f) ? (1000.0f / fps) : 0.0f;
    std::snprintf(line, sizeof(line), "WESTGATE WEBGPU PASS PROFILER [F3]  %.1f FPS (%.2f ms)", fps, frameMs);
    bgDraw->AddText(fMono, fMono->LegacySize, {px + 10.0f, cy}, IM_COL32(110, 226, 255, 255), line);
    cy += 17.0f;

    std::snprintf(
      line, sizeof(line),
      "SMAA:%s  Clustered:%u/256 (Froxels:%u Max:%u)  CSM:Q%d",
      rt.smaaActive ? "ON" : "OFF",
      rt.activeClusteredLights,
      rt.populatedClusters,
      rt.maxLightsInFroxel,
      rt.shadowQuality
    );
    bgDraw->AddText(fMono, fMono->LegacySize, {px + 10.0f, cy}, IM_COL32(198, 214, 232, 235), line);
    cy += 18.0f;

    auto drawStatBar = [&](const char* label, float msVal, ImU32 barCol) {
      std::snprintf(line, sizeof(line), "%-19s %6.2f ms", label, msVal);
      bgDraw->AddText(fMono, fMono->LegacySize, {px + 10.0f, cy}, IM_COL32(228, 235, 244, 245), line);
      const float bx = px + 252.0f;
      const float bw = 148.0f;
      const float fill = std::clamp(msVal / 8.0f, 0.0f, 1.0f) * bw;
      bgDraw->AddRectFilled({bx, cy + 3.0f}, {bx + bw, cy + 11.0f}, IM_COL32(26, 34, 46, 220), 2.0f);
      if (fill > 0.5f) {
        bgDraw->AddRectFilled({bx, cy + 3.0f}, {bx + fill, cy + 11.0f}, barCol, 2.0f);
      }
      cy += 15.0f;
    };

    bgDraw->AddText(fMono, fMono->LegacySize, {px + 10.0f, cy}, IM_COL32(246, 206, 98, 245), "CPU RENDER ENCODE STAGES");
    cy += 15.0f;
    drawStatBar("Cull + Cluster3D", rt.cpuCullClusterMs, IM_COL32(92, 198, 250, 235));
    drawStatBar("CSM Shadow Pass", rt.cpuShadowEncodeMs, IM_COL32(118, 172, 250, 235));
    drawStatBar("Forward PBR+IBL", rt.cpuForwardEncodeMs, IM_COL32(94, 232, 168, 235));
    drawStatBar("VolFog+Post+SMAA", rt.cpuPostSmaaEncodeMs, IM_COL32(244, 184, 92, 235));
    drawStatBar("Submit + Total", rt.cpuRenderTotalMs, IM_COL32(248, 128, 112, 235));

    cy += 4.0f;
    if (rt.gpuTimestampsSupported) {
      bgDraw->AddText(fMono, fMono->LegacySize, {px + 10.0f, cy}, IM_COL32(132, 244, 176, 245), "GPU HARDWARE TIMESTAMP PASSES");
      cy += 15.0f;
      drawStatBar("GPU Shadow Near+Far", rt.gpuShadowMs, IM_COL32(118, 172, 250, 235));
      drawStatBar("GPU Forward PBR+IBL", rt.gpuForwardMs, IM_COL32(94, 232, 168, 235));
      drawStatBar("GPU SSAO + VolFog", rt.gpuSsaoMs + rt.gpuVolFogMs, IM_COL32(168, 142, 252, 235));
      drawStatBar("GPU Bloom + Tonemap", rt.gpuBloomMs + rt.gpuCompositeMs, IM_COL32(244, 184, 92, 235));
      drawStatBar("GPU 1x SMAA (3-Pass)", rt.gpuSmaaMs, IM_COL32(92, 224, 238, 235));
      drawStatBar("GPU Frame Total", rt.gpuTotalMs, IM_COL32(252, 124, 114, 245));
    } else {
      bgDraw->AddText(fMono, fMono->LegacySize, {px + 10.0f, cy}, IM_COL32(162, 176, 194, 215), "GPU Timestamps: Adapter CPU-only fallback");
    }
  }

  // City Atlas [M] (accessible from In-Game, Pause & Main Menu!)
  if (ui.showFullMap) {
    drawWestgateFullMapModal(ui, session, player, world, gpu, audio, elapsedSec);
    return;
  }

  // Live 3D Cinematic Main Menu & Simulation-Frozen [ESC] Pause Menu
  if (ui.screen == AppScreen::MainMenu) {
    drawMainMenuScreen(ui, settings, session, player, world, gpu, audio);
    return;
  }
  if (ui.screen == AppScreen::Paused) {
    drawPauseScreen(ui, settings, session, player, world, pPos, gpu, audio);
    return;
  }

  // Smooth post-respawn / retry black fade-in transition
  if (session.respawnFadeAlpha() > 0.01f) {
    const int fadeA = static_cast<int>(std::round(std::clamp(session.respawnFadeAlpha(), 0.0f, 1.0f) * 235.0f));
    bgDraw->AddRectFilled({0.0f, 0.0f}, disp, IM_COL32(4, 6, 10, fadeA));
  }

  // =========================================================================
  // 00. Dramatic `K.I.A.` / `WASTED` Death Screen Overlay (src/components/PauseAndEndOverlays.tsx parity)
  // =========================================================================
  if (session.isPlayerDead()) {
    const float dtFade = std::clamp(session.playerDeathTimer() / 0.65f, 0.0f, 1.0f);
    const int vigAlpha = static_cast<int>(std::round(dtFade * 212.0f));
    const int redEdge  = static_cast<int>(std::round(dtFade * 118.0f));
    bgDraw->AddRectFilled({0.0f, 0.0f}, disp, IM_COL32(6, 7, 11, vigAlpha));
    bgDraw->AddRectFilledMultiColor(
      {0.0f, 0.0f}, {disp.x, disp.y * 0.34f},
      IM_COL32(95, 10, 14, redEdge), IM_COL32(95, 10, 14, redEdge),
      IM_COL32(8, 8, 12, 0),         IM_COL32(8, 8, 12, 0)
    );
    bgDraw->AddRectFilledMultiColor(
      {0.0f, disp.y * 0.66f}, disp,
      IM_COL32(8, 8, 12, 0),         IM_COL32(8, 8, 12, 0),
      IM_COL32(85, 8, 12, redEdge),  IM_COL32(85, 8, 12, redEdge)
    );

    const float panelW = std::min(560.0f, disp.x - 48.0f);
    const float panelH = session.diedDuringMission() ? 316.0f : 268.0f;
    const ImVec2 pTl((disp.x - panelW) * 0.5f, (disp.y - panelH) * 0.5f);
    const ImVec2 pBr(pTl.x + panelW, pTl.y + panelH);
    drawChamferPlate(bgDraw, pTl, pBr, 14.0f, IM_COL32(10, 11, 16, static_cast<int>(238 * dtFade)),
                     IM_COL32(239, 68, 68, static_cast<int>(195 * dtFade)), 1.8f);
    // Top crimson hazard bar
    bgDraw->AddRectFilled({pTl.x + 16.0f, pTl.y + 3.0f}, {pBr.x - 16.0f, pTl.y + 6.5f},
                          IM_COL32(239, 68, 68, static_cast<int>(245 * dtFade)), 2.0f);

    ImFont* fTitle = ui.fonts.title ? ui.fonts.title : ImGui::GetFont();
    ImFont* fHead  = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();
    ImFont* fMono  = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();

    const char* banner = session.diedDuringMission() ? "K . I . A ." : "W A S T E D";
    const float titleSz = fTitle->LegacySize * 1.48f;
    const ImVec2 tSz = fTitle->CalcTextSizeA(titleSz, panelW, 0.0f, banner);
    bgDraw->AddText(fTitle, titleSz, {pTl.x + (panelW - tSz.x) * 0.5f, pTl.y + 26.0f},
                    IM_COL32(248, 72, 72, static_cast<int>(255 * dtFade)), banner);

    const char* subLine = session.diedDuringMission()
      ? "MISSION FAILED // BIOMETRIC VITAL SIGNS FLATLINED"
      : "CRITICAL TRAUMA // EMERGENCY EXTRACTION TO ST. JUDE'S MEDICAL";
    const ImVec2 sSz = fMono->CalcTextSizeA(fMono->LegacySize, panelW, 0.0f, subLine);
    bgDraw->AddText(fMono, fMono->LegacySize, {pTl.x + (panelW - sSz.x) * 0.5f, pTl.y + 84.0f},
                    IM_COL32(226, 178, 182, static_cast<int>(230 * dtFade)), subLine);

    // Animated flatline ECG trace across panel
    const float ecgY = pTl.y + 118.0f;
    const float ecgX0 = pTl.x + 42.0f;
    const float ecgX1 = pBr.x - 42.0f;
    bgDraw->AddLine({ecgX0, ecgY}, {ecgX1, ecgY}, IM_COL32(239, 68, 68, static_cast<int>(95 * dtFade)), 1.2f);
    const float sweepT = std::fmod(elapsedSec * 0.85f, 1.0f);
    const float dotX = ecgX0 + (ecgX1 - ecgX0) * sweepT;
    bgDraw->AddCircleFilled({dotX, ecgY}, 3.5f, IM_COL32(255, 110, 110, static_cast<int>(245 * dtFade)));

    char causeBuf[128];
    std::snprintf(causeBuf, sizeof(causeBuf), "CAUSE: %s   •   MEDICAL FEE: -$%d",
                  session.deathCause().c_str(), std::min(session.playerCash(), 100));
    const ImVec2 cSz = fMono->CalcTextSizeA(fMono->LegacySize * 0.92f, panelW, 0.0f, causeBuf);
    bgDraw->AddText(fMono, fMono->LegacySize * 0.92f, {pTl.x + (panelW - cSz.x) * 0.5f, pTl.y + 132.0f},
                    IM_COL32(168, 182, 202, static_cast<int>(220 * dtFade)), causeBuf);

    if (session.playerDeathTimer() >= 0.75f) {
      const float btnW = panelW - 84.0f;
      ImGui::SetNextWindowPos({pTl.x + 42.0f, pTl.y + 166.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowSize({btnW, panelH - 176.0f}, ImGuiCond_Always);
      ImGui::Begin("##DeathActions", nullptr,
                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
      if (session.diedDuringMission()) {
        if (drawAaaMenuBlade("death_retry", "RETRY MISSION CHECKPOINT", "[R]", fHead, fMono, btnW, true)) {
          session.retryMissionFromDeath(player, physics, world, audio);
          ui.requestEngageMouseCapture = true;
        }
        ImGui::Dummy({0.0f, 6.0f});
      }
      if (drawAaaMenuBlade("death_hosp", "DISCHARGE AT ST. JUDE'S MEDICAL", "[SPACE] -$100", fHead, fMono, btnW, !session.diedDuringMission())) {
        session.respawnAtHospital(player, physics, world, audio);
        ui.requestEngageMouseCapture = true;
      }
      ImGui::End();
    }
    return;
  }

  // =========================================================================
  // 0A. Physical Open-World Clothing Boutique & Walk-In Wardrobe [B at Boutique]
  // =========================================================================
  if (session.wardrobeOpen()) {
    bgDraw->AddRectFilledMultiColor(
      {0.0f, 0.0f}, {disp.x, 86.0f},
      IM_COL32(8, 10, 18, 205), IM_COL32(8, 10, 18, 205),
      IM_COL32(8, 10, 18, 0),   IM_COL32(8, 10, 18, 0)
    );

    ImGui::SetNextWindowPos({20.0f, 16.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({disp.x - 458.0f, 82.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.88f);
    ImGui::Begin("##WardrobeHeader", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::TextColored({0.95f, 0.48f, 0.86f, 1.0f}, "WESTGATE BOUTIQUE & TAILOR // 3D FITTING ROOM");
    ImGui::SameLine(ImGui::GetWindowWidth() - 210.0f);
    ImGui::TextColored({0.42f, 0.96f, 0.62f, 1.0f}, "CASH: $%d USD", session.playerCash());
    ImGui::TextDisabled("Left-Drag: 360 Character Orbit  |  Mouse Wheel: Zoom  |  [ESC] Step Out to Open World");
    const char* curSuitName = "Outfit";
    GameSession::suitTintColor(session.playerSuit(), &curSuitName);
    ImGui::Text("Currently Wearing: %s   •   Location: %s", curSuitName, districtLabelForPos(pPos, world));
    ImGui::End();

    ImGui::SetNextWindowPos({disp.x - 422.0f, 16.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({404.0f, disp.y - 32.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("##WardrobeInspector", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::TextColored({0.96f, 0.56f, 0.88f, 1.0f}, "BESPOKE APPAREL & TAILORED LININGS");
    ImGui::Separator();

    ImGui::BeginChild("##WardrobeScroll", {0.0f, disp.y - 118.0f}, false);
    ImGui::TextColored({0.98f, 0.82f, 0.36f, 1.0f}, "1. CHARACTER OUTFITS ($USD)");
    for (size_t si = 0; si < kPlayerSuitCount; ++si) {
      const auto preset = static_cast<PlayerSuitPreset>(si);
      const char* sName = "Outfit";
      const glm::vec4 tint = GameSession::suitTintColor(preset, &sName);
      const bool owned = session.ownsSuit(preset);
      const bool equipped = (session.playerSuit() == preset);
      const int price = GameSession::suitPriceUsd(preset);

      ImGui::PushID(static_cast<int>(8400 + si));
      ImGui::ColorButton("##SuitSwatch",
                         ImVec4(std::min(1.0f, tint.r * 0.78f), std::min(1.0f, tint.g * 0.78f), std::min(1.0f, tint.b * 0.78f), 1.0f),
                         ImGuiColorEditFlags_NoTooltip, {24.0f, 24.0f});
      ImGui::SameLine();
      ImGui::TextColored(equipped ? ImVec4(0.42f, 0.96f, 0.62f, 1.0f) : ImVec4(0.92f, 0.95f, 1.0f, 1.0f),
                         "%s %s", sName, equipped ? "[ON]" : (owned ? "[OWNED]" : ""));
      const float rightColX = std::max(218.0f, ImGui::GetWindowContentRegionMax().x - 86.0f);
      ImGui::SameLine(rightColX);
      if (equipped) {
        ImGui::TextDisabled("Wearing");
      } else if (owned) {
        if (ImGui::Button("Wear", {82.0f, 22.0f})) {
          session.buyOrEquipSuit(preset, audio);
        }
      } else {
        char buyBtn[48];
        std::snprintf(buyBtn, sizeof(buyBtn), "Buy $%d", price);
        if (ImGui::Button(buyBtn, {82.0f, 22.0f})) {
          session.buyOrEquipSuit(preset, audio);
        }
      }
      ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.45f, 0.90f, 1.0f, 1.0f}, "2. TAILORED ARMOR & SUIT LININGS ($USD)");
    for (size_t uiIdx = 4; uiIdx < session.techUpgrades().size(); ++uiIdx) {
      const auto& up = session.techUpgrades()[uiIdx];
      const int lvl = session.upgradeLevel(up.id);
      ImGui::PushID(static_cast<int>(8500 + uiIdx));
      ImGui::Text("[%s] %s  (Tier %d/%d)", up.category.c_str(), up.name.c_str(), lvl, up.maxLevel);
      ImGui::TextDisabled("%s", up.subtitle.c_str());
      if (lvl < up.maxLevel) {
        char uBtn[96];
        std::snprintf(uBtn, sizeof(uBtn), "Tailor -> %s ($%d)",
                      up.effectLabels[static_cast<size_t>(lvl)].c_str(),
                      up.dollarCosts[static_cast<size_t>(lvl)]);
        if (ImGui::SmallButton(uBtn)) {
          session.buyTechUpgrade(uiIdx, audio);
        }
      } else {
        ImGui::TextColored({0.38f, 0.96f, 0.62f, 1.0f}, "MAX TAILORED TIER (%s)", up.effectLabels[3].c_str());
      }
      ImGui::Spacing();
      ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.38f, 1.0f));
    if (ImGui::Button("Confirm Outfit & Step Out [ESC]", {-1.0f, 30.0f})) {
      session.setWardrobeOpen(false);
      session.saveToFile(ui.savePath);
      ui.requestEngageMouseCapture = true;
    }
    ImGui::PopStyleColor();
    ImGui::End();
    return;
  }

  // =========================================================================
  // 0B. Physical Open-World Armory Gunsmith Bench [B at Armory]
  // =========================================================================
  if (session.gunsmithOpen()) {
    const int slot = session.gunsmithSlot();
    const auto& w = session.weapons()[static_cast<size_t>(slot)];

    // Subtle studio vignette framing left/bottom around the 3D weapon turntable
    bgDraw->AddRectFilledMultiColor(
      {0.0f, 0.0f}, {disp.x, 86.0f},
      IM_COL32(6, 10, 16, 210), IM_COL32(6, 10, 16, 210),
      IM_COL32(6, 10, 16, 0),   IM_COL32(6, 10, 16, 0)
    );

    // Top-Left Studio Header & Camera Preset Controls
    ImGui::SetNextWindowPos({20.0f, 16.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({disp.x - 458.0f, 118.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.86f);
    ImGui::Begin("##GunsmithHeader", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::TextColored({0.38f, 0.92f, 1.0f, 1.0f}, "WESTGATE TACTICAL ARMORY // 3D GUNSMITH WORKBENCH");
    ImGui::SameLine(ImGui::GetWindowWidth() - 235.0f);
    ImGui::TextColored({0.42f, 0.96f, 0.62f, 1.0f}, "CASH: $%d USD", session.playerCash());
    ImGui::TextDisabled("Left-Drag: 360 Orbit  |  Mouse Wheel: Precision Zoom  |  [ESC] Step Away from Bench");

    // Weapon platform selector tabs (Slots 1..5)
    for (int si = 1; si < static_cast<int>(session.weapons().size()); ++si) {
      if (si > 1) ImGui::SameLine();
      const auto& sw = session.weapons()[static_cast<size_t>(si)];
      const bool active = (si == slot);
      if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.72f, 0.98f));
      char tabLbl[64];
      std::snprintf(tabLbl, sizeof(tabLbl), "[%d] %s%s", si + 1, sw.name.c_str(), sw.unlocked ? "" : " (LOCKED)");
      if (ImGui::SmallButton(tabLbl)) {
        session.setGunsmithSlot(si);
      }
      if (active) ImGui::PopStyleColor();
    }

    // Studio Camera Angles + Spin + Test Fire
    ImGui::TextDisabled("Camera:");
    ImGui::SameLine();
    if (ImGui::SmallButton("3/4 Showcase")) session.setGunsmithCameraPreset(0);
    ImGui::SameLine();
    if (ImGui::SmallButton("Side Profile")) session.setGunsmithCameraPreset(1);
    ImGui::SameLine();
    if (ImGui::SmallButton("Optic Sight")) session.setGunsmithCameraPreset(2);
    ImGui::SameLine();
    if (ImGui::SmallButton("Muzzle & Rail")) session.setGunsmithCameraPreset(3);
    ImGui::SameLine();
    bool autoSpin = session.gunsmithAutoRotate();
    if (ImGui::Checkbox("Turntable", &autoSpin)) session.setGunsmithAutoRotate(autoSpin);
    ImGui::SameLine();
    if (ImGui::SmallButton("Test Fire Kick")) {
      session.triggerGunsmithTestFire(audio);
    }
    ImGui::End();

    // Bottom-Left Live Ballistics & Acoustic Telemetry
    ImGui::SetNextWindowPos({20.0f, disp.y - 166.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({482.0f, 148.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.86f);
    ImGui::Begin("##GunsmithTelemetry", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::TextColored({0.95f, 0.82f, 0.34f, 1.0f}, "%s // BALLISTICS TELEMETRY", w.name.c_str());
    ImGui::SameLine(ImGui::GetWindowWidth() - 122.0f);
    ImGui::TextColored(w.suppressed ? ImVec4(0.35f, 0.96f, 0.68f, 1.0f) : ImVec4(1.0f, 0.52f, 0.36f, 1.0f),
                       w.suppressed ? "[SUBSONIC SD]" : "[UNSUPPRESSED]");

    float dmgMul = 1.0f;
    if (w.muzzle == WeaponMuzzleKind::Suppressor) dmgMul = 0.94f;
    else if (w.muzzle == WeaponMuzzleKind::Osprey) dmgMul = 0.96f;
    else if (w.muzzle == WeaponMuzzleKind::Wrapped) dmgMul = 0.98f;
    const float effDmg = w.damage * dmgMul * static_cast<float>(std::max(1, w.pellets));

    float spreadMul = 1.0f;
    if (w.muzzle == WeaponMuzzleKind::Compensator) spreadMul *= 0.76f;
    if (w.muzzle == WeaponMuzzleKind::Wrapped) spreadMul *= 0.88f;
    if (w.underbarrel == WeaponUnderbarrelKind::VerticalGrip) spreadMul *= 0.78f;
    if (w.underbarrel == WeaponUnderbarrelKind::LaserSight) spreadMul *= 0.82f;
    if (w.underbarrel == WeaponUnderbarrelKind::AngledGrip) spreadMul *= 0.84f;
    if (w.optic == WeaponOpticKind::RedDot || w.optic == WeaponOpticKind::Holo) spreadMul *= 0.88f;
    if (w.optic == WeaponOpticKind::Acog) spreadMul *= 0.75f;
    if (w.optic == WeaponOpticKind::SniperScope) spreadMul *= 0.58f;
    const float effSpread = w.spread * spreadMul;
    const float acc01 = std::clamp(1.0f - effSpread / 0.065f, 0.08f, 0.99f);
    const float rpm = w.rpm;

    char buf[96];
    std::snprintf(buf, sizeof(buf), "Terminal Damage: %.0f", effDmg);
    ImGui::ProgressBar(std::clamp(effDmg / 120.0f, 0.05f, 1.0f), {-1.0f, 15.0f}, buf);
    std::snprintf(buf, sizeof(buf), "Precision & Recoil Control: %.0f%%", acc01 * 100.0f);
    ImGui::ProgressBar(acc01, {-1.0f, 15.0f}, buf);
    std::snprintf(buf, sizeof(buf), "Cyclic Rate: %.0f RPM   |   Capacity: %d + %d rnds", rpm, w.magSize, w.reserveAmmo);
    ImGui::ProgressBar(std::clamp(rpm / 900.0f, 0.08f, 1.0f), {-1.0f, 15.0f}, buf);
    ImGui::TextDisabled("PBR: CNC Anodized + Laser-Stippled Polymer + Sapphire Lens");
    ImGui::End();

    // Right-Side Modular Workbench Inspector (Scrollable so Attachments + Finishes + Internal Upgrades all fit cleanly)
    ImGui::SetNextWindowPos({disp.x - 422.0f, 16.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({404.0f, disp.y - 32.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("##GunsmithInspector", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::TextColored({0.45f, 0.92f, 1.0f, 1.0f}, "MODULAR ATTACHMENTS & CERAKOTE");
    ImGui::Separator();
    ImGui::BeginChild("##GunsmithScrollRegion", {0.0f, disp.y - 114.0f}, false);

    // Purchase / Ammo row
    if (!w.unlocked) {
      char buyLbl[80];
      std::snprintf(buyLbl, sizeof(buyLbl), "Unlock %s ($%d)", w.name.c_str(), w.price);
      if (ImGui::Button(buyLbl, {-1.0f, 28.0f})) {
        session.buyWeaponOrAmmo(slot, audio);
      }
    } else {
      char ammoLbl[80];
      std::snprintf(ammoLbl, sizeof(ammoLbl), "Refill Magazines ($%d) [%d/%d]", w.ammoPrice, w.magAmmo, w.reserveAmmo);
      if (ImGui::Button(ammoLbl, {-1.0f, 25.0f})) {
        session.buyWeaponOrAmmo(slot, audio);
      }
    }

    ImGui::Spacing();
    static const char* kOpticLabels[5] = {"Iron Sights", "Red Dot", "Holo EOTech", "4x ACOG", "8x Sniper"};
    static const char* kMuzzleLabels[5] = {"Standard", "Suppressor", "Compensator", "Osprey Box", "Thermal Wrap"};
    static const char* kUnderLabels[4] = {"Clean Rail", "Vert Grip", "PEQ Laser", "Angled Grip"};
    static const char* kMagLabels[3] = {"Standard", "Extended", "Drum Mag"};
    const float gsAvailW = ImGui::GetContentRegionAvail().x;
    const float gsBtn3 = (gsAvailW - 16.0f) / 3.0f;
    const float gsBtn2 = (gsAvailW - 8.0f) * 0.5f;
    const float gsBtn4 = (gsAvailW - 24.0f) / 4.0f;

    ImGui::TextColored({0.86f, 0.90f, 0.98f, 1.0f}, "1. OPTIC SIGHT RAIL");
    for (int oi = 0; oi < 5; ++oi) {
      if (oi > 0 && oi != 3) ImGui::SameLine();
      const bool sel = (static_cast<int>(w.optic) == oi);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.78f, 1.0f));
      if (ImGui::Button(kOpticLabels[oi], {oi < 3 ? gsBtn3 : gsBtn2, 23.0f})) {
        session.configureWeaponSlot(slot, static_cast<WeaponOpticKind>(oi), w.muzzle, w.underbarrel, w.mag, w.bodyFinish);
      }
      if (sel) ImGui::PopStyleColor();
    }

    // Illuminated Reticle Color Swatches (5 colors)
    ImGui::Text("Reticle Illumination:");
    ImGui::SameLine();
    for (int ri = 0; ri < static_cast<int>(kWeaponReticleColorCount); ++ri) {
      if (ri > 0) ImGui::SameLine();
      const char* rName = nullptr;
      const glm::vec3 rc = GameSession::weaponReticleColor(static_cast<uint8_t>(ri), &rName);
      ImGui::PushID(8100 + ri);
      const int flags = (w.reticleColorIdx == ri) ? 0 : ImGuiColorEditFlags_NoBorder;
      if (ImGui::ColorButton(rName ? rName : "Reticle", ImVec4(rc.r, rc.g, rc.b, 1.0f), flags, {22.0f, 18.0f})) {
        session.configureWeaponZones(slot, w.bodyFinish, w.accentFinish, w.hardwareFinish, w.surfaceSheen, static_cast<uint8_t>(ri));
      }
      if (w.reticleColorIdx == ri) {
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(255, 255, 255, 255), 2.0f, 0, 2.0f);
      }
      ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::TextColored({0.86f, 0.90f, 0.98f, 1.0f}, "2. MUZZLE DEVICE");
    for (int mi = 0; mi < 5; ++mi) {
      if (mi > 0 && mi != 3) ImGui::SameLine();
      const bool sel = (static_cast<int>(w.muzzle) == mi);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.78f, 1.0f));
      if (ImGui::Button(kMuzzleLabels[mi], {mi < 3 ? gsBtn3 : gsBtn2, 23.0f})) {
        session.configureWeaponSlot(slot, w.optic, static_cast<WeaponMuzzleKind>(mi), w.underbarrel, w.mag, w.bodyFinish);
      }
      if (sel) ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::TextColored({0.86f, 0.90f, 0.98f, 1.0f}, "3. UNDERBARREL ACCESSORY");
    for (int uiIdx = 0; uiIdx < 4; ++uiIdx) {
      if (uiIdx % 2 == 1) ImGui::SameLine();
      const bool sel = (static_cast<int>(w.underbarrel) == uiIdx);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.78f, 1.0f));
      if (ImGui::Button(kUnderLabels[uiIdx], {gsBtn2, 23.0f})) {
        session.configureWeaponSlot(slot, w.optic, w.muzzle, static_cast<WeaponUnderbarrelKind>(uiIdx), w.mag, w.bodyFinish);
      }
      if (sel) ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::TextColored({0.86f, 0.90f, 0.98f, 1.0f}, "4. MAGAZINE SYSTEM");
    for (int mgi = 0; mgi < 3; ++mgi) {
      if (mgi > 0) ImGui::SameLine();
      const bool sel = (static_cast<int>(w.mag) == mgi);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.78f, 1.0f));
      if (ImGui::Button(kMagLabels[mgi], {gsBtn3, 23.0f})) {
        session.configureWeaponSlot(slot, w.optic, w.muzzle, w.underbarrel, static_cast<WeaponMagKind>(mgi), w.bodyFinish);
      }
      if (sel) ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.98f, 0.82f, 0.36f, 1.0f}, "5. 3-ZONE CERAKOTE & ANODIZED FINISH");

    static int sPaintZone = 0; // 0 = All Zones, 1 = Receiver Body, 2 = Handguard/Grip, 3 = Barrel/Hardware
    const char* zoneTabs[4] = {"All Zones", "Receiver", "Handguard", "Hardware"};
    for (int zi = 0; zi < 4; ++zi) {
      if (zi > 0) ImGui::SameLine();
      const bool zSel = (sPaintZone == zi);
      if (zSel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.48f, 0.14f, 1.0f));
      if (ImGui::Button(zoneTabs[zi], {gsBtn4, 22.0f})) sPaintZone = zi;
      if (zSel) ImGui::PopStyleColor();
    }

    WeaponFinishKind activeZoneFin = w.bodyFinish;
    if (sPaintZone == 2) activeZoneFin = w.accentFinish;
    else if (sPaintZone == 3) activeZoneFin = w.hardwareFinish;

    static const char* kShortSwatchNames[8] = {
      "Obsidian", "Coyote", "Arctic", "Crimson",
      "24K Gold", "Titanium", "OD Olive", "Cobalt"
    };
    for (int fi = 0; fi < static_cast<int>(kWeaponFinishCount); ++fi) {
      if (fi % 4 != 0) ImGui::SameLine();
      const auto fk = static_cast<WeaponFinishKind>(fi);
      const char* fName = nullptr;
      glm::vec3 fc{0.2f};
      float fMet = 0.5f, fRgh = 0.5f;
      GameSession::weaponFinishPbr(fk, w.surfaceSheen, fc, fRgh, fMet, &fName);
      ImGui::PushID(8200 + fi);
      ImGui::BeginGroup();
      if (ImGui::ColorButton(fName ? fName : "Cerakote", ImVec4(fc.r, fc.g, fc.b, 1.0f), 0, {gsBtn4, 22.0f})) {
        WeaponFinishKind nb = w.bodyFinish;
        WeaponFinishKind na = w.accentFinish;
        WeaponFinishKind nh = w.hardwareFinish;
        if (sPaintZone == 0) { nb = fk; na = fk; nh = fk; }
        else if (sPaintZone == 1) { nb = fk; }
        else if (sPaintZone == 2) { na = fk; }
        else { nh = fk; }
        session.configureWeaponZones(slot, nb, na, nh, w.surfaceSheen, w.reticleColorIdx);
      }
      if (fk == activeZoneFin) {
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(255, 232, 125, 255), 3.0f, 0, 2.2f);
      }
      ImGui::TextDisabled(" %s", kShortSwatchNames[fi]);
      ImGui::EndGroup();
      ImGui::PopID();
    }

    float sheenPct = w.surfaceSheen * 100.0f;
    if (ImGui::SliderFloat("Surface Sheen", &sheenPct, 0.0f, 100.0f, "%.0f%% Polish")) {
      session.configureWeaponZones(slot, w.bodyFinish, w.accentFinish, w.hardwareFinish, sheenPct * 0.01f, w.reticleColorIdx);
    }

    char serialBuf[16] = {};
    std::snprintf(serialBuf, sizeof(serialBuf), "%s", w.serialTag.c_str());
    if (ImGui::InputText("Serial Plate", serialBuf, sizeof(serialBuf))) {
      session.setWeaponSerialTag(slot, serialBuf);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.42f, 0.94f, 0.68f, 1.0f}, "6. BALLISTIC INTERNAL MACHINING ($USD)");
    for (size_t uiIdx = 0; uiIdx < 4 && uiIdx < session.techUpgrades().size(); ++uiIdx) {
      const auto& up = session.techUpgrades()[uiIdx];
      const int lvl = session.upgradeLevel(up.id);
      ImGui::PushID(static_cast<int>(8300 + uiIdx));
      ImGui::Text("%s  (Tier %d/%d)", up.name.c_str(), lvl, up.maxLevel);
      if (lvl < up.maxLevel) {
        char uBtn[96];
        std::snprintf(uBtn, sizeof(uBtn), "Machine -> %s ($%d)",
                      up.effectLabels[static_cast<size_t>(lvl)].c_str(),
                      up.dollarCosts[static_cast<size_t>(lvl)]);
        if (ImGui::SmallButton(uBtn)) {
          session.buyTechUpgrade(uiIdx, audio);
        }
      } else {
        ImGui::TextColored({0.38f, 0.96f, 0.62f, 1.0f}, "MAX TIER (%s)", up.effectLabels[3].c_str());
      }
      ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::Separator();
    if (ImGui::Button("Factory Reset", {130.0f, 28.0f})) {
      session.resetWeaponSlotDefaults(slot);
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.54f, 0.36f, 1.0f));
    if (ImGui::Button("Save & Step Away [ESC]", {-1.0f, 28.0f})) {
      session.setGunsmithOpen(false);
      session.saveToFile(ui.savePath);
      ui.requestEngageMouseCapture = true;
    }
    ImGui::PopStyleColor();
    ImGui::End();
    return;
  }

  // =========================================================================
  // 0C. Physical Open-World Westgate Customs 3D Garage Studio & Viktor's Bookie
  // =========================================================================
  if (session.garageOpen()) {
    drawGarageStudioOverlay(ui, session, player, world, audio);
    return;
  }
  if (session.bookieOpen()) {
    drawFightPitBookieOverlay(ui, session, world, audio);
    return;
  }
  if (session.binocularsOpen()) {
    drawBinocularsHudOverlay(ui, session, player, physics);
  }

  // -------------------------------------------------------------------------
  // 1. Center Crosshair, Sniper Scope Overlay & Hitmarker
  // -------------------------------------------------------------------------
  if ((ui.mouseCaptured || session.isAiming()) && !ui.showPhone && !session.binocularsOpen() && !ui.showWeaponWheel) {
    const ImVec2 c(disp.x * 0.5f, disp.y * 0.5f);
    const auto& actW = session.activeWeapon();
    const bool armed = !actW.isMelee && !session.inVehicle();
    const bool scopeAds = armed && session.isAiming() && actW.optic == WeaponOpticKind::SniperScope;
    const bool fpOpticalAds = session.firstPersonMode() && armed && session.adsBlend() > 0.68f && !scopeAds;
    const glm::vec3 retRgb = GameSession::weaponReticleColor(actW.reticleColorIdx);
    const ImU32 retU32 = IM_COL32(
      static_cast<int>(retRgb.r * 255.0f),
      static_cast<int>(retRgb.g * 255.0f),
      static_cast<int>(retRgb.b * 255.0f),
      235
    );

    if (scopeAds) {
      const float r = std::min(disp.x, disp.y) * 0.41f;
      // Dark tactical scope surround in First-Person & 3rd-Person 8x ADS
      bgDraw->AddRectFilled({0.0f, 0.0f}, {c.x - r, disp.y}, IM_COL32(5, 8, 12, 225));
      bgDraw->AddRectFilled({c.x + r, 0.0f}, {disp.x, disp.y}, IM_COL32(5, 8, 12, 225));
      bgDraw->AddCircle(c, r + 14.0f, IM_COL32(8, 12, 18, 245), 72, 32.0f);
      bgDraw->AddCircle(c, r - 8.0f, retU32, 72, 1.6f);
      bgDraw->AddLine({c.x - r, c.y}, {c.x + r, c.y}, IM_COL32(18, 28, 38, 225), 1.4f);
      bgDraw->AddLine({c.x, c.y - r}, {c.x, c.y + r}, IM_COL32(18, 28, 38, 225), 1.4f);
      for (int md = -4; md <= 4; ++md) {
        if (md == 0) continue;
        bgDraw->AddCircleFilled({c.x + md * 24.0f, c.y}, 2.0f, retU32);
        bgDraw->AddCircleFilled({c.x, c.y + md * 24.0f}, 2.0f, retU32);
      }
      bgDraw->AddCircleFilled(c, 2.6f, retU32);
    } else if (!fpOpticalAds) {
      // Fade hip crosshair smoothly as First-Person ADS brings the true 3D iron/holo sight onto center screen
      const float fade = session.firstPersonMode() ? std::clamp(1.0f - session.adsBlend() * 1.45f, 0.0f, 1.0f) : 1.0f;
      const int alpha = static_cast<int>((armed ? 210.0f : 125.0f) * fade);
      if (alpha > 8) {
        const float spreadPx = armed ? (7.0f + (session.isAiming() ? 0.0f : 4.0f)) : 7.0f;
        const ImU32 crossCol = IM_COL32(235, 245, 255, alpha);
        bgDraw->AddLine({c.x - spreadPx - 5.0f, c.y}, {c.x - spreadPx + 1.0f, c.y}, crossCol, 1.8f);
        bgDraw->AddLine({c.x + spreadPx - 1.0f, c.y}, {c.x + spreadPx + 5.0f, c.y}, crossCol, 1.8f);
        bgDraw->AddLine({c.x, c.y - spreadPx - 5.0f}, {c.x, c.y - spreadPx + 1.0f}, crossCol, 1.8f);
        bgDraw->AddLine({c.x, c.y + spreadPx - 1.0f}, {c.x, c.y + spreadPx + 5.0f}, crossCol, 1.8f);
        bgDraw->AddCircleFilled(c, 1.7f, crossCol);
      }
    }

    if (session.hitmarkerTimer() > 0.0f) {
      const ImU32 hmCol = session.lastHitHeadshot()
        ? IM_COL32(255, 215, 55, 255)
        : IM_COL32(255, 75, 75, 240);
      bgDraw->AddLine({c.x - 11.0f, c.y - 11.0f}, {c.x - 4.0f, c.y - 4.0f}, hmCol, 2.4f);
      bgDraw->AddLine({c.x + 4.0f, c.y - 4.0f}, {c.x + 11.0f, c.y - 11.0f}, hmCol, 2.4f);
      bgDraw->AddLine({c.x - 11.0f, c.y + 11.0f}, {c.x - 4.0f, c.y + 4.0f}, hmCol, 2.4f);
      bgDraw->AddLine({c.x + 4.0f, c.y + 4.0f}, {c.x + 11.0f, c.y + 11.0f}, hmCol, 2.4f);
    }
  }

  // -------------------------------------------------------------------------
  // 2. Top-Right Rotating Heading-Up Radar + Road-Snapped Cyan GPS Route
  // -------------------------------------------------------------------------
  if (!ui.showPhone && ui.phoneOs.slideProgress < 0.15f) {
    drawRotatingRadarMinimap(ui, session, player, world, gpu, elapsedSec);
  }

  // -------------------------------------------------------------------------
  // 3. Bespoke AAA Vector Tactical HUD (Bottom-Left Vitals + Bottom-Right Arsenal/Vehicle)
  // -------------------------------------------------------------------------
  {
    ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
    ImFont* fHead = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();
    ImFont* fTitle = ui.fonts.title ? ui.fonts.title : fHead;

    // 3A. Bottom-Left Operative Vitals & Stance Plate
    const ImVec2 vTl(22.0f, disp.y - 100.0f);
    const ImVec2 vBr(326.0f, disp.y - 20.0f);
    drawChamferPlate(bgDraw, vTl, vBr, 8.0f, IM_COL32(8, 13, 21, 212), IM_COL32(54, 118, 168, 135), 1.2f);
    bgDraw->AddRectFilled({vTl.x, vTl.y + 6.0f}, {vTl.x + 4.0f, vBr.y - 6.0f}, IM_COL32(64, 212, 255, 245), 1.5f);

    const char* camModeLbl = session.showcaseOrbitOpen()
      ? "360 ORBIT [O]"
      : (session.inVehicle()
          ? (session.driveCameraMode() == 2 ? "HOOD CAM" : "CHASE CAM")
          : (session.leanSide() < 0 ? "LEAN LEFT [Q]"
              : (session.leanSide() > 0 ? "LEAN RIGHT [E]"
                  : (session.firstPersonMode() ? "1ST PERSON" : "3RD PERSON"))));
    char stanceHdr[96];
    std::snprintf(stanceHdr, sizeof(stanceHdr), "%s  •  %s",
                  districtLabelForPos(pPos, world), camModeLbl);
    bgDraw->AddText(fMono, fMono->LegacySize, {vTl.x + 14.0f, vTl.y + 7.5f}, IM_COL32(158, 198, 228, 225), stanceHdr);

    // Live street address readout: street name, civic block number & posted limit
    {
      int addrNum = 0;
      int speedMph = 25;
      const std::string street = world.nearestStreetInfoAt(pPos.x, pPos.z, &addrNum, &speedMph);
      if (!street.empty()) {
        char streetLine[128];
        std::snprintf(streetLine, sizeof(streetLine), "%s   %d   •   %d MPH",
                      street.c_str(), addrNum, speedMph);
        const ImVec2 ts = fMono->CalcTextSizeA(fMono->LegacySize * 0.92f, FLT_MAX, 0.0f, streetLine);
        const ImVec2 sTl(vTl.x, vTl.y - 30.0f);
        const ImVec2 sBr(sTl.x + ts.x + 26.0f, sTl.y + ts.y + 9.0f);
        drawChamferPlate(bgDraw, sTl, sBr, 5.0f, IM_COL32(8, 13, 21, 208),
                         IM_COL32(196, 160, 78, 150), 1.0f);
        bgDraw->AddRectFilled({sTl.x, sTl.y + 4.0f}, {sTl.x + 3.0f, sBr.y - 4.0f},
                              IM_COL32(255, 206, 112, 235), 1.0f);
        bgDraw->AddText(fMono, fMono->LegacySize * 0.92f, {sTl.x + 13.0f, sTl.y + 5.0f},
                        IM_COL32(255, 226, 150, 242), streetLine);
      }
    }

    // Health Bar
    const float hpFrac = std::clamp(session.playerHp() / std::max(1.0f, session.playerMaxHp()), 0.0f, 1.0f);
    const ImVec2 hp0(vTl.x + 14.0f, vTl.y + 30.0f);
    const ImVec2 hp1(vBr.x - 14.0f, vTl.y + 43.0f);
    bgDraw->AddRectFilled(hp0, hp1, IM_COL32(22, 30, 42, 225), 2.0f);
    const ImU32 hpCol = (hpFrac < 0.30f) ? IM_COL32(248, 68, 68, 245) : IM_COL32(72, 232, 148, 245);
    if (hpFrac > 0.005f) {
      bgDraw->AddRectFilled(hp0, {hp0.x + (hp1.x - hp0.x) * hpFrac, hp1.y}, hpCol, 2.0f);
    }

    // Armor Bar (left 62%) + Stamina Bar (right 35%)
    const float armFrac = std::clamp(session.playerArmor() / 100.0f, 0.0f, 1.0f);
    const float stmFrac = std::clamp(session.playerStamina() / 100.0f, 0.0f, 1.0f);
    const ImVec2 ar0(vTl.x + 14.0f, vTl.y + 49.0f);
    const ImVec2 ar1(vTl.x + 190.0f, vTl.y + 58.0f);
    bgDraw->AddRectFilled(ar0, ar1, IM_COL32(20, 28, 40, 225), 2.0f);
    if (armFrac > 0.005f) {
      bgDraw->AddRectFilled(ar0, {ar0.x + (ar1.x - ar0.x) * armFrac, ar1.y}, IM_COL32(68, 198, 255, 245), 2.0f);
    }

    const ImVec2 st0(vTl.x + 198.0f, vTl.y + 49.0f);
    const ImVec2 st1(vBr.x - 14.0f, vTl.y + 58.0f);
    bgDraw->AddRectFilled(st0, st1, IM_COL32(20, 28, 40, 225), 2.0f);
    if (stmFrac > 0.005f) {
      bgDraw->AddRectFilled(st0, {st0.x + (st1.x - st0.x) * stmFrac, st1.y}, IM_COL32(248, 198, 72, 235), 2.0f);
    }

    char vitSub[80];
    std::snprintf(vitSub, sizeof(vitSub), "HP %.0f   ARM %.0f   •   CASH $%d",
                  std::max(0.0f, session.playerHp()), session.playerArmor(),
                  session.playerCash());
    bgDraw->AddText(fMono, fMono->LegacySize * 0.90f, {vTl.x + 14.0f, vTl.y + 62.0f}, IM_COL32(198, 214, 232, 215), vitSub);

    // 3B. Bottom-Right Arsenal Ballistics OR Vehicle Drivetrain Cluster (hidden while Phone popup covers bottom-right)
    const bool drivingHud = session.inVehicle() && session.currentVehicle() != nullptr;
    if (!ui.showPhone && ui.phoneOs.slideProgress < 0.15f) {
      const ImVec2 wTl(disp.x - 332.0f, disp.y - 106.0f);
      const ImVec2 wBr(disp.x - 20.0f,  disp.y - 20.0f);
      drawChamferPlate(bgDraw, wTl, wBr, 8.0f, IM_COL32(8, 13, 21, 216), IM_COL32(248, 196, 68, 140), 1.2f);
      bgDraw->AddRectFilled({wBr.x - 4.0f, wTl.y + 6.0f}, {wBr.x, wBr.y - 6.0f}, IM_COL32(248, 196, 68, 245), 1.5f);

      if (drivingHud) {
        const auto* cv = session.currentVehicle();
        const auto& sp = GameSession::vehicleSpec(cv->kind);
        const float kmh = glm::length(glm::vec3(cv->speed, cv->verticalVel, 0.0f)) * 3.6f;

        char spdNum[32];
        std::snprintf(spdNum, sizeof(spdNum), "%03.0f", cv->isBoat ? (kmh * 0.54f) : std::abs(kmh));
        bgDraw->AddText(fTitle, fTitle->LegacySize * 0.86f, {wTl.x + 16.0f, wTl.y + 8.0f}, IM_COL32(250, 252, 255, 255), spdNum);
        bgDraw->AddText(fMono, fMono->LegacySize * 0.92f, {wTl.x + 94.0f, wTl.y + 11.0f}, IM_COL32(248, 198, 72, 240),
                        cv->isBoat ? "KTS" : "KM/H");

        char gearBadge[32];
        if (cv->isAircraft) {
          std::snprintf(gearBadge, sizeof(gearBadge), "ALT %.0fm", std::max(0.0f, cv->pos.y));
        } else if (cv->isBoat) {
          std::snprintf(gearBadge, sizeof(gearBadge), "MARINE");
        } else {
          const char gearCh = (cv->gear < 0) ? 'R' : static_cast<char>('0' + std::clamp(cv->gear, 1, 9));
          std::snprintf(gearBadge, sizeof(gearBadge), "[G%c]%s", gearCh, cv->engineStage > 0 ? " STG+" : "");
        }
        bgDraw->AddText(fMono, fMono->LegacySize * 0.92f, {wTl.x + 94.0f, wTl.y + 27.0f}, IM_COL32(110, 224, 255, 240), gearBadge);

        const ImVec2 nameSz = fMono->CalcTextSizeA(fMono->LegacySize * 0.94f, 200.0f, 0.0f, sp.displayName);
        bgDraw->AddText(fMono, fMono->LegacySize * 0.94f,
                        {std::max(wTl.x + 150.0f, wBr.x - nameSz.x - 14.0f), wTl.y + 12.0f},
                        IM_COL32(218, 236, 255, 245), sp.displayName);

        if ((session.leftTurnSignal() || session.rightTurnSignal()) && std::fmod(elapsedSec * 1.9f, 1.0f) < 0.52f) {
          bgDraw->AddText(fHead, fHead->LegacySize * 0.86f,
                          {wBr.x - 76.0f, wTl.y + 29.0f},
                          IM_COL32(74, 246, 134, 255),
                          session.leftTurnSignal() ? "<< L" : "R >>");
        }

        const float rpmNorm = cv->isAircraft
          ? std::clamp(kmh / 180.0f, 0.1f, 1.0f)
          : std::clamp((cv->rpm - sp.idleRpm) / std::max(500.0f, sp.redlineRpm - sp.idleRpm), 0.0f, 1.0f);
        const ImVec2 t0(wTl.x + 16.0f, wTl.y + 52.0f);
        const ImVec2 t1(wBr.x - 16.0f, wTl.y + 62.0f);
        bgDraw->AddRectFilled(t0, t1, IM_COL32(20, 28, 40, 225), 2.0f);
        const ImU32 tachCol = (rpmNorm > 0.84f) ? IM_COL32(252, 74, 68, 250) : IM_COL32(248, 196, 68, 245);
        bgDraw->AddRectFilled(t0, {t0.x + (t1.x - t0.x) * rpmNorm, t1.y}, tachCol, 2.0f);

        char chasSub[96];
        const char* aidsTag = cv->realPhys.absActive ? " [ABS]"
                            : (cv->realPhys.tcsActive ? " [TCS]"
                            : (cv->realPhys.escActive ? " [ESC]"
                            : (cv->hp < 25.0f ? " [FIRE!]" : "")));
        std::snprintf(chasSub, sizeof(chasSub), "BODY %.0f%%%s   •   [V] CAM  [G] EXIT",
                      std::clamp(cv->hp, 0.0f, 100.0f), aidsTag);
        const ImU32 chasCol = (cv->hp < 30.0f) ? IM_COL32(252, 88, 78, 245) : IM_COL32(168, 188, 210, 215);
        bgDraw->AddText(fMono, fMono->LegacySize * 0.90f, {wTl.x + 16.0f, wTl.y + 66.0f}, chasCol, chasSub);
      } else {
        const auto& w = session.activeWeapon();
        bgDraw->AddText(fHead, fHead->LegacySize * 0.88f, {wTl.x + 16.0f, wTl.y + 8.0f}, IM_COL32(242, 248, 255, 250), w.name.c_str());

        if (w.isMelee) {
          bgDraw->AddText(fMono, fMono->LegacySize * 0.90f, {wTl.x + 16.0f, wTl.y + 37.0f}, IM_COL32(248, 198, 72, 240),
                          "CQC  •  [LMB] JAB  [Q/E] HOOK");
        } else {
          char magTxt[24];
          char resTxt[32];
          std::snprintf(magTxt, sizeof(magTxt), "%02d", w.magAmmo);
          std::snprintf(resTxt, sizeof(resTxt), "/ %d", w.reserveAmmo);
          const ImU32 magCol = (w.magAmmo == 0) ? IM_COL32(252, 74, 74, 255) : IM_COL32(250, 252, 255, 255);
          bgDraw->AddText(fTitle, fTitle->LegacySize * 0.82f, {wTl.x + 16.0f, wTl.y + 27.0f}, magCol, magTxt);
          bgDraw->AddText(fHead, fHead->LegacySize * 0.90f, {wTl.x + 68.0f, wTl.y + 37.0f}, IM_COL32(158, 182, 208, 235), resTxt);

          char modeTag[48];
          std::snprintf(modeTag, sizeof(modeTag), "%s  •  %s",
                        w.automatic ? "AUTO" : "SEMI",
                        w.suppressed ? "SUBSONIC SD" : "LOUD");
          const ImU32 tagCol = w.suppressed ? IM_COL32(82, 238, 172, 245) : IM_COL32(252, 168, 78, 245);
          bgDraw->AddText(fMono, fMono->LegacySize * 0.92f, {wTl.x + 148.0f, wTl.y + 40.0f}, tagCol, modeTag);
        }

        // Quick 1..6 Weapon Slot Pip Strip along bottom of Arsenal plate
        for (int si = 0; si < static_cast<int>(session.weapons().size()) && si < 6; ++si) {
          const bool unlocked = session.weapons()[static_cast<size_t>(si)].unlocked;
          const bool active = (si == session.activeWeaponIdx());
          const float px = wTl.x + 16.0f + static_cast<float>(si) * 46.5f;
          const float py = wTl.y + 66.0f;
          const ImU32 pCol = active ? IM_COL32(72, 216, 255, 245)
                           : (unlocked ? IM_COL32(62, 86, 114, 195) : IM_COL32(26, 34, 46, 150));
          bgDraw->AddRectFilled({px, py}, {px + 41.0f, py + 12.0f}, pCol, 2.0f);
          char sNum[8];
          std::snprintf(sNum, sizeof(sNum), "%d", si + 1);
          bgDraw->AddText(fMono, fMono->LegacySize * 0.78f, {px + 17.0f, py - 0.5f},
                          active ? IM_COL32(8, 14, 22, 255) : IM_COL32(215, 228, 242, 210), sNum);
        }
      }
    }
  }

  // -------------------------------------------------------------------------
  // 4. Center Toast & Context Interaction Banner
  // -------------------------------------------------------------------------
  if (session.toastTimer() > 0.0f && !session.toastText().empty()) {
    const ImVec2 ts = ImGui::CalcTextSize(session.toastText().c_str());
    const float bx = (disp.x - ts.x) * 0.5f - 18.0f;
    bgDraw->AddRectFilled({bx, 22.0f}, {bx + ts.x + 36.0f, 52.0f}, IM_COL32(12, 22, 36, 225), 8.0f);
    bgDraw->AddRect({bx, 22.0f}, {bx + ts.x + 36.0f, 52.0f}, IM_COL32(72, 185, 255, 220), 8.0f);
    bgDraw->AddText({bx + 18.0f, 30.0f}, IM_COL32(245, 250, 255, 255), session.toastText().c_str());
  }

  if (!session.contextPrompt().empty()) {
    const ImVec2 ts = ImGui::CalcTextSize(session.contextPrompt().c_str());
    const float bx = (disp.x - ts.x) * 0.5f - 16.0f;
    const float by = disp.y - 68.0f;
    bgDraw->AddRectFilled({bx, by}, {bx + ts.x + 32.0f, by + 30.0f}, IM_COL32(14, 24, 38, 220), 6.0f);
    bgDraw->AddText({bx + 16.0f, by + 8.0f}, IM_COL32(255, 232, 120, 255), session.contextPrompt().c_str());
  }

  // 3D World-Projected Overhead NPC Speech Bubbles (< 25m, up to 3 closest live voices)
  if (settings.showSubtitles && disp.x > 64.0f && disp.y > 64.0f) {
    const glm::vec3 hudCamPos = session.cameraPosition(player);
    const glm::vec3 hudCamTgt = session.cameraTarget(player);
    const glm::mat4 hudView = glm::lookAt(hudCamPos, hudCamTgt, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 hudProj = glm::perspectiveRH_ZO(
      glm::radians(session.cameraFovDeg(session.isAiming())),
      disp.x / std::max(1.0f, disp.y),
      0.15f,
      250.0f
    );
    const glm::mat4 hudVP = hudProj * hudView;

    struct SpeakingBubble {
      float dist = 0.0f;
      const NpcEntity* npc = nullptr;
      ImVec2 screenPt{};
    };
    std::vector<SpeakingBubble> bubbles;
    bubbles.reserve(6);
    for (const auto& npc : session.npcs()) {
      if (!npc.alive || npc.barkTimer <= 0.05f || npc.barkText.empty()) continue;
      const float d = glm::distance(hudCamPos, npc.pos);
      if (d > 24.5f) continue;
      const glm::vec4 clip = hudVP * glm::vec4(npc.pos + glm::vec3(0.0f, 2.08f * npc.heightScale, 0.0f), 1.0f);
      if (clip.w <= 0.15f) continue;
      const glm::vec3 ndc = glm::vec3(clip) / clip.w;
      if (std::abs(ndc.x) > 0.92f || std::abs(ndc.y) > 0.88f) continue;
      const ImVec2 sp((ndc.x * 0.5f + 0.5f) * disp.x, (0.5f - ndc.y * 0.5f) * disp.y);
      bubbles.push_back({d, &npc, sp});
    }
    std::sort(bubbles.begin(), bubbles.end(), [](const SpeakingBubble& a, const SpeakingBubble& b) {
      return a.dist < b.dist;
    });
    const size_t maxBubbles = std::min<size_t>(bubbles.size(), 3);
    for (size_t bi = 0; bi < maxBubbles; ++bi) {
      const auto& b = bubbles[bi];
      const float fade = std::clamp(b.npc->barkTimer / 0.55f, 0.0f, 1.0f) *
                         std::clamp(1.18f - b.dist / 25.0f, 0.35f, 1.0f);
      const uint8_t aBg = static_cast<uint8_t>(210.0f * fade);
      const uint8_t aFg = static_cast<uint8_t>(252.0f * fade);
      ImU32 borderCol = IM_COL32(95, 205, 255, aFg);
      if (b.npc->brawlingPlayer || b.npc->personality == NpcPersonality::Hothead) {
        borderCol = IM_COL32(255, 92, 76, aFg);
      } else if (b.npc->personality == NpcPersonality::Tough) {
        borderCol = IM_COL32(255, 168, 66, aFg);
      } else if (b.npc->personality == NpcPersonality::Timid || b.npc->fleeing) {
        borderCol = IM_COL32(255, 214, 102, aFg);
      } else if (b.npc->personality == NpcPersonality::Friendly) {
        borderCol = IM_COL32(98, 240, 168, aFg);
      }
      const ImVec2 ts = ImGui::CalcTextSize(b.npc->barkText.c_str(), nullptr, false, 240.0f);
      const float padX = 10.0f;
      const float padY = 6.0f;
      const ImVec2 tl(b.screenPt.x - ts.x * 0.5f - padX, b.screenPt.y - ts.y - padY * 2.0f);
      const ImVec2 br(b.screenPt.x + ts.x * 0.5f + padX, b.screenPt.y);
      bgDraw->AddRectFilled(tl, br, IM_COL32(10, 16, 26, aBg), 6.0f);
      bgDraw->AddRect(tl, br, borderCol, 6.0f, 0, 1.5f);
      bgDraw->AddTriangleFilled(
        {b.screenPt.x - 5.0f, br.y},
        {b.screenPt.x + 5.0f, br.y},
        {b.screenPt.x, br.y + 6.0f},
        borderCol
      );
      bgDraw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {tl.x + padX, tl.y + padY}, IM_COL32(244, 249, 255, aFg),
                      b.npc->barkText.c_str(), nullptr, 240.0f);
    }
  }

  // Tactical Radio Comms & Voiceover Subtitle Banner (honors Subtitles toggle, placed cleanly above Vitals)
  if (settings.showSubtitles && session.commsTimer() > 0.0f && !session.commsSubtitle().empty()) {
    const float maxSubW = std::min(560.0f, disp.x - 680.0f);
    ImGui::SetNextWindowPos({(disp.x - maxSubW) * 0.5f, disp.y - 124.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({maxSubW, 54.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.88f);
    ImGui::Begin("##CommsSubtitleBox", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored({0.42f, 0.92f, 0.96f, 1.0f}, "[%s]", session.commsSpeaker().c_str());
    ImGui::SameLine();
    ImGui::TextWrapped("%s", session.commsSubtitle().c_str());
    ImGui::End();
  } else if (settings.showSubtitles && session.streetBarkTimer() > 0.0f && !session.streetBarkText().empty()) {
    const float maxSubW = std::min(560.0f, std::max(360.0f, disp.x - 680.0f));
    ImGui::SetNextWindowPos({(disp.x - maxSubW) * 0.5f, disp.y - 122.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({maxSubW, 50.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.82f);
    ImGui::Begin("##StreetBarkSubtitleBox", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored({0.98f, 0.78f, 0.36f, 1.0f}, "[%s]", session.streetBarkSpeaker().c_str());
    ImGui::SameLine();
    ImGui::TextWrapped("%s", session.streetBarkText().c_str());
    ImGui::End();
  }

  // -------------------------------------------------------------------------
  // 4b. VOSS // BLACK CONTRACT: Boss Bar, Top-Left Mission Tracker, Surveillance & Debrief
  // -------------------------------------------------------------------------
  if (const NpcEntity* boss = session.activeBossNpc()) {
    const float bossY = (ui.devMode && ui.showTelemetry) ? 162.0f : 58.0f;
    ImGui::SetNextWindowPos({disp.x * 0.5f - 215.0f, bossY}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({430.0f, 66.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.88f);
    ImGui::Begin("##CampaignBossBar", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored({1.0f, 0.34f, 0.34f, 1.0f}, "HIGH-VALUE TARGET: %s  %s",
                       boss->displayName.c_str(),
                       session.activeMission().bossPhaseTriggered ? "[PHASE 2 HAZARD ACTIVE!]" : "");
    char hpTxt[64];
    std::snprintf(hpTxt, sizeof(hpTxt), "%.0f / %.0f HP", std::max(0.0f, boss->hp), boss->maxHp);
    ImGui::ProgressBar(std::clamp(boss->hp / std::max(1.0f, boss->maxHp), 0.0f, 1.0f), {-1, 16}, hpTxt);
    ImGui::End();
  }

  const float trackerTopY = (ui.devMode && ui.showTelemetry) ? 186.0f : (settings.showFpsCounter ? 38.0f : 20.0f);
  if (session.activeMission().active) {
    const auto& am = session.activeMission();
    char headerBuf[128];
    std::snprintf(headerBuf, sizeof(headerBuf), "CH %02d // %s", am.chapter, am.codename.c_str());
    char statusBuf[128];
    std::snprintf(statusBuf, sizeof(statusBuf), "%s  |  %.0fs", am.playerAlertedAnyGuard ? "[ALERTED]" : "[GHOST BONUS INTACT]", am.elapsedSec);
    float maxLineW = std::max(ImGui::CalcTextSize(headerBuf).x, ImGui::CalcTextSize(statusBuf).x);
    for (const auto& obj : am.objectives) {
      char lineBuf[256];
      std::snprintf(lineBuf, sizeof(lineBuf), "[x] %s (%d/%d)", obj.label.c_str(), obj.current, obj.required);
      maxLineW = std::max(maxLineW, ImGui::CalcTextSize(lineBuf).x);
    }
    const float panelW = std::clamp(maxLineW + 36.0f, 336.0f, std::max(360.0f, disp.x * 0.44f));
    const float panelH = 94.0f + static_cast<float>(am.objectives.size()) * 21.5f + (session.activeAllyNpc() ? 34.0f : 0.0f);
    ImGui::SetNextWindowPos({22.0f, trackerTopY}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({panelW, panelH}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.82f);
    ImGui::Begin("##MissionChecklist", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored({0.38f, 0.88f, 1.0f, 1.0f}, "%s", headerBuf);
    ImGui::TextColored(am.playerAlertedAnyGuard ? ImVec4(1.0f, 0.48f, 0.30f, 1.0f) : ImVec4(0.32f, 0.96f, 0.62f, 1.0f),
                       "%s", statusBuf);
    ImGui::Separator();
    for (const auto& obj : am.objectives) {
      const bool done = obj.completed();
      ImGui::TextColored(done ? ImVec4(0.42f, 0.96f, 0.58f, 1.0f) : ImVec4(0.92f, 0.94f, 0.98f, 1.0f),
                         "%s %s (%d/%d)", done ? "[x]" : "[ ]", obj.label.c_str(), obj.current, obj.required);
    }
    if (const NpcEntity* ally = session.activeAllyNpc()) {
      ImGui::Separator();
      char allyBuf[64];
      std::snprintf(allyBuf, sizeof(allyBuf), "ALLY: %s (%.0f%%)", ally->displayName.c_str(), (ally->hp / std::max(1.0f, ally->maxHp)) * 100.0f);
      ImGui::ProgressBar(std::clamp(ally->hp / std::max(1.0f, ally->maxHp), 0.0f, 1.0f), {-1, 13}, allyBuf);
    }
    ImGui::End();
  } else if (session.activeSurveillance().active) {
    const auto& sv = session.activeSurveillance();
    ImGui::SetNextWindowPos({22.0f, trackerTopY}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({364.0f, 134.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.84f);
    ImGui::Begin("##SurveillanceHud", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored({0.98f, 0.72f, 0.16f, 1.0f}, "SURVEILLANCE [%s] // %s", sv.code.c_str(), sv.targetName.c_str());
    if (sv.phase == SurveillancePhase::IsolatedWindow) {
      ImGui::TextColored({0.25f, 0.98f, 0.58f, 1.0f}, "ISOLATED WINDOW OPEN! Strike Silently [V]!");
    } else if (sv.phase == SurveillancePhase::DisposeBody) {
      ImGui::TextColored({0.38f, 0.88f, 1.0f, 1.0f}, "CARRY [J] & DUMP CORPSE IN OCEAN WATER!");
    } else {
      ImGui::Text("Dist: %.0fm (Keep 18m-110m)  %s", sv.distanceToTarget, sv.unseen ? "[UNSEEN]" : "[SPOTTED]");
      ImGui::ProgressBar(sv.spookMeter, {-1, 12}, "SPOOK METER");
    }
    ImGui::TextDisabled("Vehicle: %s", sv.vehicleLabel.c_str());
    ImGui::End();
  }

  if (session.lastDebrief().visible) {
    const auto& db = session.lastDebrief();
    ImGui::SetNextWindowPos({disp.x * 0.5f - 230.0f, disp.y * 0.5f - 145.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({460.0f, db.awaitsEpilogueChoice ? 290.0f : 225.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.94f);
    ImGui::Begin("##CampaignDebriefModal", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::TextColored({0.35f, 0.94f, 0.65f, 1.0f}, "CONTRACT DEBRIEF // CH %02d: %s", db.chapter, db.codename.c_str());
    ImGui::TextColored({1.0f, 0.84f, 0.25f, 1.0f}, "OPERATIONAL RANK: [%c]   |   %s   |   Time: %.1fs",
                       db.rank, db.ghost ? "GHOST BONUS (+25%)" : "COMBAT CLEAR", db.elapsedSec);
    ImGui::Separator();
    ImGui::TextColored({0.42f, 0.96f, 0.62f, 1.0f}, "Wire Payout: +$%d USD  (Deposited to iFruit Pay)", db.cashEarned);
    ImGui::Text("Eliminations: %d   |   Precision Headshots: %d", db.kills, db.headshots);
    ImGui::TextWrapped("%s", db.narrativeNote.c_str());
    ImGui::Separator();
    if (db.awaitsEpilogueChoice) {
      ImGui::TextColored({0.82f, 0.58f, 1.0f, 1.0f}, "FINAL DIRECTIVE - THE SOVEREIGN LEDGER:");
      if (ImGui::Button("BURN THE LEDGER & VANISH (+$12,000 Clean Wire)")) {
        session.selectEpilogueChoice(EpilogueChoice::BurnLedger, audio);
      }
      if (ImGui::Button("CLAIM CONSORTIUM ESCROW (+$25,000 Offshore Wire)")) {
        session.selectEpilogueChoice(EpilogueChoice::ClaimConsortium, audio);
      }
    } else if (ImGui::Button("Close Debrief & Continue")) {
      session.dismissDebrief();
    }
    ImGui::End();
  }

  // Active Iron Pit Boss Bar or Live AI-vs-AI Spectator Cage Bout (when nearby)
  const float pitDist = glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(world.fightPitPos.x, world.fightPitPos.z));
  if (pitDist < 22.0f) {
    const auto& spec = session.spectatorBout();
    if (spec.active) {
      const auto& roster = session.pitRoster();
      const auto& rf = roster[static_cast<size_t>(spec.red.fighterIdx)];
      const auto& bf = roster[static_cast<size_t>(spec.blue.fighterIdx)];
      ImGui::SetNextWindowPos({disp.x * 0.5f - 230.0f, 64.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowSize({460.0f, 118.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowBgAlpha(0.86f);
      ImGui::Begin("##SpectatorPitBar", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
      ImGui::TextColored({1.0f, 0.78f, 0.25f, 1.0f}, "LIVE CAGE BOUT (%.1fs)  |  Ticket: %s $%d",
                         spec.elapsed, spec.betCorner == 0 ? "RED" : "BLUE", spec.betWager);
      ImGui::TextColored({1.0f, 0.35f, 0.35f, 1.0f}, "RED: %s", rf.name.c_str());
      ImGui::ProgressBar(spec.red.hp / std::max(1.0f, spec.red.maxHp), {-1, 14});
      ImGui::TextColored({0.35f, 0.65f, 1.0f, 1.0f}, "BLUE: %s", bf.name.c_str());
      ImGui::ProgressBar(spec.blue.hp / std::max(1.0f, spec.blue.maxHp), {-1, 14});
      ImGui::End();
    } else {
      const auto& pit = session.ironPit();
      ImGui::SetNextWindowPos({disp.x * 0.5f - 220.0f, 64.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowSize({440.0f, 112.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowBgAlpha(0.84f);
      ImGui::Begin("##IronPitBar", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
      ImGui::Text("IRON PIT TIER %d/5: %s  (Purse $%d | Streak %d)", pit.tier, pit.opponentName.c_str(), pit.purse, pit.winStreak);
      ImGui::ProgressBar(pit.hp / std::max(1.0f, pit.maxHp), {-1, 16}, pit.defeated ? "KO! Press [R]" : nullptr);
      if (pit.betActive) {
        ImGui::TextColored({0.3f, 0.95f, 0.45f, 1.0f}, "ACTIVE BET: $%d @ %.2fx (Net $%d)", pit.betWager, pit.betOdds, pit.betProfit);
      } else if (!pit.defeated) {
        if (ImGui::SmallButton("Bet $100")) session.placeIronPitBet(100);
        ImGui::SameLine();
        if (ImGui::SmallButton("Bet $250")) session.placeIronPitBet(250);
        ImGui::SameLine();
        if (ImGui::SmallButton("Bet $500")) session.placeIronPitBet(500);
        ImGui::SameLine();
        if (ImGui::SmallButton("Cutman +75HP ($50)")) session.buyCutmanHeal();
      } else {
        ImGui::Text("Bet Wins: %d | Net Profit: $%d", pit.betWins, pit.betProfit);
      }
      ImGui::End();
    }
  }

  // -------------------------------------------------------------------------
  // 4B. Phase B-D Live Open-World Overlays (Cinematic, Radio, Phone Call, Gym, Parachute & Heist)
  // -------------------------------------------------------------------------
  {
    ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
    ImFont* fHead = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();

    // Cinematic Flyover Letterbox Bars & Chapter Card
    if (session.cinematicCam().active) {
      const float barH = 58.0f;
      bgDraw->AddRectFilled({0.0f, 0.0f}, {disp.x, barH}, IM_COL32(2, 4, 8, 240));
      bgDraw->AddRectFilled({0.0f, disp.y - barH}, disp, IM_COL32(2, 4, 8, 240));
      bgDraw->AddText(fHead, fHead->LegacySize * 1.15f, {32.0f, disp.y - barH + 10.0f},
                      IM_COL32(251, 191, 36, 255), session.cinematicCam().header.c_str());
      bgDraw->AddText(fMono, fMono->LegacySize * 0.90f, {32.0f, disp.y - barH + 34.0f},
                      IM_COL32(214, 228, 244, 235), session.cinematicCam().subtitle.c_str());
    }

    // Car Radio Station Banner ([Z] inside vehicles)
    if (session.inVehicle() && session.radioBannerTimer() > 0.0f) {
      const float alpha01 = std::min(1.0f, session.radioBannerTimer() * 1.2f);
      const ImU32 bgCol = IM_COL32(8, 13, 22, static_cast<int>(218.0f * alpha01));
      const ImU32 accCol = IM_COL32(56, 224, 255, static_cast<int>(250.0f * alpha01));
      const ImVec2 r0(disp.x * 0.5f - 188.0f, 18.0f);
      const ImVec2 r1(disp.x * 0.5f + 188.0f, 74.0f);
      bgDraw->AddRectFilled(r0, r1, bgCol, 8.0f);
      bgDraw->AddRect(r0, r1, accCol, 8.0f, 0, 1.4f);
      const char* stName = GameSession::radioStationName(session.radioStation());
      bgDraw->AddText(fHead, fHead->LegacySize * 0.92f, {r0.x + 14.0f, r0.y + 8.0f}, accCol, stName);
      bgDraw->AddText(fMono, fMono->LegacySize * 0.78f, {r1.x - 74.0f, r0.y + 10.0f},
                      IM_COL32(190, 210, 232, static_cast<int>(220.0f * alpha01)), "[Z] TUNE");
      bgDraw->AddText(fMono, fMono->LegacySize * 0.80f, {r0.x + 14.0f, r0.y + 32.0f},
                      IM_COL32(242, 246, 252, static_cast<int>(235.0f * alpha01)), session.radioNowPlaying().c_str());
    }

    // Incoming Encrypted Story / Handler Phone Call Card ([Enter] Answer | [Backspace] Decline)
    if (session.incomingCall().ringing || session.incomingCall().connected) {
      const auto& ic = session.incomingCall();
      const ImVec2 c0(disp.x - 328.0f, disp.y - 238.0f);
      const ImVec2 c1(disp.x - 20.0f,  disp.y - 142.0f);
      bgDraw->AddRectFilled(c0, c1, IM_COL32(10, 16, 26, 236), 12.0f);
      bgDraw->AddRect(c0, c1, ic.ringing ? IM_COL32(52, 211, 153, 245) : IM_COL32(56, 189, 248, 235), 12.0f, 0, 1.8f);
      bgDraw->AddText(fMono, fMono->LegacySize * 0.78f, {c0.x + 14.0f, c0.y + 10.0f},
                      ic.ringing ? IM_COL32(74, 222, 128, 255) : IM_COL32(56, 189, 248, 255),
                      ic.ringing ? "INCOMING ENCRYPTED CALL..." : "VOICE LINE CONNECTED");
      bgDraw->AddText(fHead, fHead->LegacySize * 0.96f, {c0.x + 14.0f, c0.y + 28.0f},
                      IM_COL32(248, 250, 255, 255), ic.caller.c_str());
      bgDraw->AddText(fMono, fMono->LegacySize * 0.76f, {c0.x + 14.0f, c0.y + 50.0f},
                      IM_COL32(176, 196, 218, 235), ic.roleTitle.c_str());
      bgDraw->AddText(fMono, fMono->LegacySize * 0.76f, {c0.x + 14.0f, c0.y + 72.0f},
                      IM_COL32(251, 191, 36, 245),
                      ic.ringing ? "[ENTER] Answer   •   [BACKSPACE] Ignore" : "[BACKSPACE] Hang Up");
    }

    // Ironworks Athletic Club Power-Rep Sweet-Spot Rhythm Gauge
    if (session.gymWorkout().active && session.gymWorkout().stationIdx >= 0 &&
        static_cast<size_t>(session.gymWorkout().stationIdx) < session.gymStations().size()) {
      const auto& gw = session.gymWorkout();
      const auto& st = session.gymStations()[static_cast<size_t>(gw.stationIdx)];
      ImGui::SetNextWindowPos({disp.x * 0.5f - 220.0f, disp.y - 168.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowSize({440.0f, 94.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowBgAlpha(0.88f);
      ImGui::Begin("##IronworksRepHud", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
      ImGui::TextColored({0.98f, 0.78f, 0.28f, 1.0f}, "IRONWORKS // %s  (Reps %d • Streak %d)",
                         st.name.c_str(), gw.repsCompleted, gw.sweetStreak);
      const ImVec2 b0 = ImGui::GetCursorScreenPos();
      const float bw = 412.0f, bh = 18.0f;
      ImDrawList* wdl = ImGui::GetWindowDrawList();
      wdl->AddRectFilled(b0, {b0.x + bw, b0.y + bh}, IM_COL32(18, 24, 34, 255), 4.0f);
      const float swL = std::clamp(gw.sweetCenter01 - gw.sweetHalfWidth, 0.0f, 1.0f);
      const float swR = std::clamp(gw.sweetCenter01 + gw.sweetHalfWidth, 0.0f, 1.0f);
      wdl->AddRectFilled({b0.x + bw * swL, b0.y}, {b0.x + bw * swR, b0.y + bh}, IM_COL32(34, 197, 94, 175), 2.0f);
      const float needleX = b0.x + bw * std::clamp(gw.cursor01, 0.0f, 1.0f);
      wdl->AddRectFilled({needleX - 3.0f, b0.y - 2.0f}, {needleX + 3.0f, b0.y + bh + 2.0f}, IM_COL32(255, 244, 156, 255), 2.0f);
      ImGui::Dummy({bw, bh + 4.0f});
      ImGui::TextDisabled("[SPACE] Hit Green Sweet-Spot!   |   [G / ESC] Step Off Station");
      ImGui::End();
    }

    // Ironworks Sparring Ring Bout Bar
    if (session.gymSparring().active) {
      const auto& sp = session.gymSparring();
      ImGui::SetNextWindowPos({disp.x * 0.5f - 210.0f, 68.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowSize({420.0f, 76.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowBgAlpha(0.86f);
      ImGui::Begin("##GymSparBar", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
      ImGui::TextColored({0.38f, 0.92f, 1.0f, 1.0f}, "SPARRING TIER %d/3: %s ($%d Purse | %.0fs)",
                         sp.tier, sp.opponentName.c_str(), sp.rewardUsd, sp.roundTimer);
      float oppHpFrac = 1.0f;
      for (const auto& n : session.npcs()) {
        if (n.id == sp.opponentNpcId) { oppHpFrac = n.hp / std::max(1.0f, n.maxHp); break; }
      }
      ImGui::ProgressBar(oppHpFrac, {-1.0f, 15.0f});
      ImGui::End();
    }

    // Parachute Freefall & Canopy Altimeter Readout
    if (session.parachute().freefalling || session.parachute().deployed) {
      char altBuf[96];
      std::snprintf(altBuf, sizeof(altBuf), "%s  •  ALT %.0f m AGL",
                    session.parachute().deployed ? "RAM-AIR CANOPY ACTIVE" : "FREEFALL — [SPACE] CHUTE",
                    session.parachute().aglMeters);
      bgDraw->AddRectFilled({disp.x * 0.5f - 154.0f, disp.y - 122.0f}, {disp.x * 0.5f + 154.0f, disp.y - 92.0f},
                            IM_COL32(8, 14, 24, 218), 6.0f);
      bgDraw->AddText(fMono, fMono->LegacySize * 0.88f, {disp.x * 0.5f - 140.0f, disp.y - 114.0f},
                      IM_COL32(103, 232, 249, 255), altBuf);
    }

    // Active Grand Heist Banner & Vault Progress
    if (session.activeHeist().active) {
      const auto& ah = session.activeHeist();
      ImGui::SetNextWindowPos({disp.x * 0.5f - 235.0f, 78.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowSize({470.0f, ah.stage == 2 ? 74.0f : 52.0f}, ImGuiCond_Always);
      ImGui::SetNextWindowBgAlpha(0.86f);
      ImGui::Begin("##ActiveHeistHud", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
      ImGui::TextColored({0.98f, 0.36f, 0.40f, 1.0f}, "GRAND HEIST // %s", ah.directiveText.c_str());
      if (ah.stage == 2) {
        ImGui::ProgressBar(ah.vaultProgress01, {-1.0f, 14.0f}, "Vault Crack Progress");
      }
      ImGui::End();
    }
  }

  // -------------------------------------------------------------------------
  // 5. Developer Telemetry Panel (STRICTLY gated behind --dev mode)
  // -------------------------------------------------------------------------
  if (ui.devMode && ui.showTelemetry) {
    ImGui::SetNextWindowPos({14.0f, 14.0f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.78f);
    ImGui::Begin("Westgate Engine [F9]  |  Phone [P]", &ui.showTelemetry, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Text("GPU: %s", gpu.adapterName().c_str());
    ImGui::Text("FPS: %.1f (%.2f ms) | Pos: (%.1f, %.1f, %.1f)", fps, 1000.0f / std::max(1.0f, fps), pPos.x, pPos.y, pPos.z);
    ImGui::Text("Chunks: %u vis (%u near, %u lod) | Bldgs: %u | Props: %u | Veh: %u | NPCs: %u",
                telemetry.visibleChunks, telemetry.nearChunks, telemetry.lodChunks,
                telemetry.drawnBuildings, telemetry.drawnProps, telemetry.drawnVehicles, telemetry.drawnCharacters);
    ImGui::Text("Jolt Static: %u | Dyn Rigid: %u | Lights: %u | GLB Types: %u | Sky: %s | Wx: %s",
                physics.staticBodyCount(), physics.dynamicBodyCount(), telemetry.activePointLights,
                telemetry.glbPropTypesLoaded, session.timeOfDayLabel().c_str(), session.weatherLabel().c_str());
    ImGui::Separator();
    ImGui::Text("[TAB] Mouse: %s | [V] %s | [1-6] Weapons | [G] Vehicle | [P] iFruit Phone | [B] World Shops",
                ui.mouseCaptured ? "ON" : "OFF",
                session.firstPersonMode() ? "1ST-PERSON" : "3RD-PERSON");
    if (ImGui::Button("Toggle Phone [P]")) ui.showPhone = !ui.showPhone;
    ImGui::SameLine();
    if (session.firstPersonMode()) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.56f, 0.78f, 1.0f));
    if (ImGui::Button(session.firstPersonMode() ? "1st-Person [V]" : "3rd-Person [V]")) session.toggleFirstPersonMode();
    if (session.firstPersonMode()) ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("Cycle Sky [T]")) session.cycleTimeOfDay();
    ImGui::SameLine();
    if (ImGui::Button("Weather [Y]")) session.cycleWeather();
    ImGui::SameLine();
    if (ImGui::Button("Iron Pit [F1]")) session.teleportTo({world.fightPitPos.x, world.fightPitPos.y + 1.0f, world.fightPitPos.z - 2.6f}, 0.0f, player);
    ImGui::End();
  }

  // -------------------------------------------------------------------------
  // 6. Popup iFruit Phone 15iX (PearOS 15) — Screen-Space Only, Fixed Layout
  // -------------------------------------------------------------------------
  const float uiDt = 1.0f / std::max(15.0f, fps);
  updateAndDrawPhoneOs(
    ui.phoneOs,
    ui.showPhone,
    ui.fonts,
    session,
    player,
    world,
    audio,
    ui.savePath,
    uiDt,
    elapsedSec,
    ui.instantPhoneSlide
  );

  if (ui.showWeaponWheel) {
    drawWeaponWheelOverlay(ui, session);
  }
}

} // namespace westgate
