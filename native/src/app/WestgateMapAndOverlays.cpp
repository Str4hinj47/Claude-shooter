#include "westgate/GameHud.hpp"
#include "imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace westgate {

namespace {

constexpr float kPi = 3.14159265359f;

void drawChamferBox(
  ImDrawList* dl,
  ImVec2 tl,
  ImVec2 br,
  float cut,
  ImU32 fillCol,
  ImU32 borderCol,
  float borderThick = 1.3f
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

void drawVectorWeaponIcon(ImDrawList* dl, ImVec2 center, int slotIdx, ImU32 col, float scale = 1.0f) {
  const float s = scale;
  switch (slotIdx) {
    case 0: { // Bare-Knuckle / Unarmed Fist
      dl->AddRectFilled({center.x - 12.0f * s, center.y - 7.0f * s}, {center.x + 12.0f * s, center.y + 9.0f * s}, col, 4.0f * s);
      for (int k = -1; k <= 2; ++k) {
        dl->AddCircleFilled({center.x + (-7.5f + k * 5.0f) * s, center.y - 8.0f * s}, 2.6f * s, col);
      }
      break;
    }
    case 1: { // P226-SD Suppressed Pistol
      dl->AddRectFilled({center.x - 16.0f * s, center.y - 6.0f * s}, {center.x + 6.0f * s, center.y - 0.5f * s}, col, 1.5f * s);
      dl->AddRectFilled({center.x + 6.0f * s, center.y - 5.0f * s}, {center.x + 21.0f * s, center.y - 1.2f * s}, col, 1.0f * s); // suppressor
      dl->AddQuadFilled(
        {center.x - 12.0f * s, center.y - 1.0f * s}, {center.x - 5.0f * s, center.y - 1.0f * s},
        {center.x - 8.0f * s, center.y + 11.0f * s}, {center.x - 15.0f * s, center.y + 11.0f * s}, col);
      break;
    }
    case 2: { // M4A1-S Suppressed Carbine
      dl->AddRectFilled({center.x - 24.0f * s, center.y - 4.0f * s}, {center.x - 13.0f * s, center.y + 2.0f * s}, col, 1.0f * s); // stock
      dl->AddRectFilled({center.x - 13.0f * s, center.y - 5.5f * s}, {center.x + 11.0f * s, center.y + 1.0f * s}, col, 1.5f * s); // receiver+rail
      dl->AddRectFilled({center.x + 11.0f * s, center.y - 4.2f * s}, {center.x + 25.0f * s, center.y - 0.8f * s}, col, 1.0f * s); // suppressor
      dl->AddRectFilled({center.x - 3.0f * s, center.y + 1.0f * s}, {center.x + 2.5f * s, center.y + 12.0f * s}, col, 1.0f * s); // mag
      dl->AddRectFilled({center.x - 11.0f * s, center.y + 1.0f * s}, {center.x - 7.0f * s, center.y + 9.5f * s}, col, 1.0f * s); // grip
      break;
    }
    case 3: { // MP-9 SD Tactical SMG
      dl->AddRectFilled({center.x - 16.0f * s, center.y - 5.5f * s}, {center.x + 8.0f * s, center.y + 1.0f * s}, col, 1.5f * s);
      dl->AddRectFilled({center.x + 8.0f * s, center.y - 4.5f * s}, {center.x + 21.0f * s, center.y - 0.5f * s}, col, 1.5f * s);
      dl->AddRectFilled({center.x - 2.0f * s, center.y + 1.0f * s}, {center.x + 2.0f * s, center.y + 13.0f * s}, col, 1.0f * s);
      dl->AddRectFilled({center.x - 11.0f * s, center.y + 1.0f * s}, {center.x - 7.0f * s, center.y + 9.0f * s}, col, 1.0f * s);
      break;
    }
    case 4: { // M870-S Tactical Breacher Shotgun
      dl->AddRectFilled({center.x - 25.0f * s, center.y - 2.5f * s}, {center.x - 12.0f * s, center.y + 3.5f * s}, col, 1.5f * s);
      dl->AddRectFilled({center.x - 12.0f * s, center.y - 4.5f * s}, {center.x + 23.0f * s, center.y - 1.2f * s}, col, 1.0f * s);
      dl->AddRectFilled({center.x - 4.0f * s, center.y - 1.0f * s}, {center.x + 14.0f * s, center.y + 2.5f * s}, col, 1.0f * s); // pump tube
      break;
    }
    default: { // MK14-SD Marksman Rifle + Scope
      dl->AddRectFilled({center.x - 26.0f * s, center.y - 3.0f * s}, {center.x + 14.0f * s, center.y + 1.5f * s}, col, 1.2f * s);
      dl->AddRectFilled({center.x + 14.0f * s, center.y - 2.5f * s}, {center.x + 27.0f * s, center.y + 0.2f * s}, col, 1.0f * s);
      dl->AddRectFilled({center.x - 9.0f * s, center.y - 8.5f * s}, {center.x + 5.0f * s, center.y - 4.5f * s}, col, 1.5f * s); // 8x optic
      dl->AddRectFilled({center.x - 4.0f * s, center.y + 1.5f * s}, {center.x + 1.5f * s, center.y + 10.0f * s}, col, 1.0f * s);
      break;
    }
  }
}

} // namespace

// 3. HOLD [TAB] 6-SECTOR RADIAL TACTICAL WEAPON WHEEL
//    (src/components/WeaponWheel.tsx 1:1 parity)
// ===========================================================================
void drawWeaponWheelOverlay(
  HudUiState& ui,
  const GameSession& session
) {
  const ImVec2 disp = ImGui::GetMainViewport()->Size;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  dl->AddRectFilled({0.0f, 0.0f}, disp, IM_COL32(4, 8, 14, 152));

  ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
  ImFont* fHead = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();
  ImFont* fTitle = ui.fonts.title ? ui.fonts.title : fHead;

  const ImVec2 center(disp.x * 0.5f, disp.y * 0.5f);
  const float rInner = 86.0f;
  const float rOuter = 208.0f;
  const int count = std::min(6, static_cast<int>(session.weapons().size()));
  const float stepRad = (2.0f * kPi) / static_cast<float>(count);
  const float startOffset = -kPi * 0.5f - stepRad * 0.5f; // Slot 0 centered at TOP (-90 deg)

  // Determine hovered slot from relative mouse vector
  const float mLen = glm::length(ui.weaponWheelCursorOffset);
  if (mLen > 24.0f) {
    float ang = std::atan2(ui.weaponWheelCursorOffset.y, ui.weaponWheelCursorOffset.x) - startOffset;
    while (ang < 0.0f) ang += 2.0f * kPi;
    while (ang >= 2.0f * kPi) ang -= 2.0f * kPi;
    ui.weaponWheelHoverSlot = std::clamp(static_cast<int>(ang / stepRad), 0, count - 1);
  } else if (ui.weaponWheelHoverSlot < 0) {
    ui.weaponWheelHoverSlot = session.activeWeaponIdx();
  }

  for (int si = 0; si < count; ++si) {
    const auto& w = session.weapons()[static_cast<size_t>(si)];
    const bool active = (si == session.activeWeaponIdx());
    const bool hovered = (si == ui.weaponWheelHoverSlot);
    const float a0 = startOffset + static_cast<float>(si) * stepRad + 0.028f;
    const float a1 = startOffset + static_cast<float>(si + 1) * stepRad - 0.028f;
    const float rOut = hovered ? (rOuter + 10.0f) : rOuter;

    const int arcSegs = 14;
    std::vector<ImVec2> poly;
    poly.reserve((arcSegs + 1) * 2);
    for (int k = 0; k <= arcSegs; ++k) {
      const float a = a0 + (a1 - a0) * (static_cast<float>(k) / static_cast<float>(arcSegs));
      poly.push_back({center.x + std::cos(a) * rOut, center.y + std::sin(a) * rOut});
    }
    for (int k = arcSegs; k >= 0; --k) {
      const float a = a0 + (a1 - a0) * (static_cast<float>(k) / static_cast<float>(arcSegs));
      poly.push_back({center.x + std::cos(a) * rInner, center.y + std::sin(a) * rInner});
    }

    const ImU32 fillCol = !w.unlocked
      ? IM_COL32(12, 16, 24, 175)
      : (hovered ? IM_COL32(22, 68, 98, 238)
                 : (active ? IM_COL32(18, 44, 68, 224) : IM_COL32(11, 17, 27, 212)));
    const ImU32 brdCol = hovered
      ? IM_COL32(72, 224, 255, 255)
      : (active ? IM_COL32(251, 191, 36, 220) : IM_COL32(64, 92, 124, 135));
    dl->AddConvexPolyFilled(poly.data(), static_cast<int>(poly.size()), fillCol);
    dl->AddPolyline(poly.data(), static_cast<int>(poly.size()), brdCol, ImDrawFlags_Closed, hovered ? 2.2f : 1.2f);

    const float midA = (a0 + a1) * 0.5f;
    const ImVec2 slotC(center.x + std::cos(midA) * ((rInner + rOut) * 0.5f),
                       center.y + std::sin(midA) * ((rInner + rOut) * 0.5f));

    drawVectorWeaponIcon(dl, {slotC.x, slotC.y - 10.0f}, si,
                         !w.unlocked ? IM_COL32(90, 102, 118, 150)
                                     : (hovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(214, 228, 244, 235)),
                         1.15f);

    const ImVec2 ns = fMono->CalcTextSizeA(fMono->LegacySize * 0.82f, 130.0f, 0.0f, w.shortName.c_str());
    dl->AddText(fMono, fMono->LegacySize * 0.82f, {slotC.x - ns.x * 0.5f, slotC.y + 8.0f},
                w.unlocked ? IM_COL32(238, 244, 252, 245) : IM_COL32(124, 136, 152, 180), w.shortName.c_str());

    char ammoTag[32];
    if (!w.unlocked) std::snprintf(ammoTag, sizeof(ammoTag), "LOCKED");
    else if (w.isMelee) std::snprintf(ammoTag, sizeof(ammoTag), "UNARMED");
    else std::snprintf(ammoTag, sizeof(ammoTag), "%d / %d", w.magAmmo, w.reserveAmmo);
    const ImVec2 as = fMono->CalcTextSizeA(fMono->LegacySize * 0.74f, 120.0f, 0.0f, ammoTag);
    dl->AddText(fMono, fMono->LegacySize * 0.74f, {slotC.x - as.x * 0.5f, slotC.y + 23.0f},
                hovered ? IM_COL32(103, 232, 249, 245) : IM_COL32(156, 178, 202, 210), ammoTag);
  }

  // Center Hub Ballistics Readout
  dl->AddCircleFilled(center, rInner - 6.0f, IM_COL32(8, 13, 21, 244), 48);
  dl->AddCircle(center, rInner - 6.0f, IM_COL32(72, 198, 248, 195), 48, 1.8f);

  const int dispSlot = std::clamp(ui.weaponWheelHoverSlot, 0, count - 1);
  const auto& hw = session.weapons()[static_cast<size_t>(dispSlot)];
  const ImVec2 ts = fHead->CalcTextSizeA(fHead->LegacySize * 0.86f, 150.0f, 0.0f, hw.name.c_str());
  dl->AddText(fHead, fHead->LegacySize * 0.86f, {center.x - ts.x * 0.5f, center.y - 26.0f}, IM_COL32(248, 250, 255, 255), hw.name.c_str());

  char subLine[64];
  if (hw.isMelee) {
    std::snprintf(subLine, sizeof(subLine), "CQC BRAWLER");
  } else {
    std::snprintf(subLine, sizeof(subLine), "DMG %.0f • %.0f RPM", hw.damage * std::max(1, hw.pellets), hw.rpm);
  }
  const ImVec2 ss = fMono->CalcTextSizeA(fMono->LegacySize * 0.76f, 150.0f, 0.0f, subLine);
  dl->AddText(fMono, fMono->LegacySize * 0.76f, {center.x - ss.x * 0.5f, center.y - 3.0f}, IM_COL32(251, 191, 36, 240), subLine);

  const char* sdTag = hw.isMelee ? "[H] HOLSTER" : (hw.suppressed ? "[SUBSONIC SD]" : "[UNSUPPRESSED]");
  const ImVec2 ds = fMono->CalcTextSizeA(fMono->LegacySize * 0.74f, 150.0f, 0.0f, sdTag);
  dl->AddText(fMono, fMono->LegacySize * 0.74f, {center.x - ds.x * 0.5f, center.y + 15.0f},
              hw.suppressed ? IM_COL32(52, 211, 153, 245) : IM_COL32(251, 146, 60, 240), sdTag);

  // Subtle Mouse Vector Cursor Dot
  const glm::vec2 clampedOff = (mLen > rOuter * 0.75f)
    ? (ui.weaponWheelCursorOffset / mLen) * (rOuter * 0.75f)
    : ui.weaponWheelCursorOffset;
  dl->AddCircleFilled({center.x + clampedOff.x, center.y + clampedOff.y}, 4.5f, IM_COL32(72, 224, 255, 235));
  (void)fTitle;
}

// ===========================================================================
// 4. 3D WESTGATE CUSTOMS GARAGE STUDIO OVERLAY
//    (src/components/InteriorModals.tsx `garage_mod` 1:1 parity)
// ===========================================================================
void drawGarageStudioOverlay(
  HudUiState& ui,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  AudioEngine* audio
) {
  const ImVec2 disp = ImGui::GetMainViewport()->Size;
  ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();
  bgDraw->AddRectFilledMultiColor(
    {0.0f, 0.0f}, {disp.x, 86.0f},
    IM_COL32(6, 10, 18, 212), IM_COL32(6, 10, 18, 212),
    IM_COL32(6, 10, 18, 0),   IM_COL32(6, 10, 18, 0)
  );

  const VehicleEntity* curVeh = session.currentVehicle();
  if (!curVeh && session.activePersonalVehicleId() > 0) {
    for (const auto& v : session.vehicles()) {
      if (v.id == session.activePersonalVehicleId()) { curVeh = &v; break; }
    }
  }
  const VehicleModelKind vKind = curVeh ? curVeh->kind : VehicleModelKind::Golf;
  const VehicleSpec& sp = GameSession::vehicleSpec(vKind);

  // Top-Left Studio Header
  ImGui::SetNextWindowPos({20.0f, 16.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({disp.x - 462.0f, 92.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.88f);
  ImGui::Begin("##GarageStudioHeader", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
  ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "OVERTAKE CUSTOMS // 3D POWERTRAIN & COACHWORK STUDIO");
  ImGui::SameLine(ImGui::GetWindowWidth() - 215.0f);
  ImGui::TextColored({0.42f, 0.96f, 0.62f, 1.0f}, "CASH: $%d USD", session.playerCash());
  ImGui::TextDisabled("Left-Drag: 360 Vehicle Orbit  |  Mouse Wheel: Zoom  |  [ESC] Drive Out to Westgate Bay");
  bool spin = session.garageAutoRotate();
  if (ImGui::Checkbox("Auto-Rotate Turntable", &spin)) session.setGarageAutoRotate(spin);
  ImGui::SameLine();
  ImGui::Text("Active Chassis: %s (%s)", sp.displayName, sp.category);
  ImGui::End();

  // Bottom-Left Live Pacejka Drivetrain Telemetry
  ImGui::SetNextWindowPos({20.0f, disp.y - 168.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({468.0f, 148.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.88f);
  ImGui::Begin("##GarageTelemetry", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
  ImGui::TextColored({0.98f, 0.80f, 0.32f, 1.0f}, "%s // PACEJKA 960HZ TELEMETRY", sp.displayName);
  const float topKmh = (curVeh ? curVeh->maxSpeed : sp.maxSpeed) * 3.6f;
  const float accelScore = std::clamp(((curVeh ? curVeh->accel : sp.accel) / 34.0f), 0.1f, 1.0f);
  const float gripScore = std::clamp((sp.grip + (curVeh ? curVeh->handlingStage * 0.09f : 0.0f)) / 1.45f, 0.1f, 1.0f);
  const float hpFrac = curVeh ? std::clamp(curVeh->hp / 100.0f, 0.0f, 1.0f) : 1.0f;

  char tBuf[96];
  std::snprintf(tBuf, sizeof(tBuf), "Top Speed: %.0f km/h", topKmh);
  ImGui::ProgressBar(std::clamp(topKmh / 340.0f, 0.1f, 1.0f), {-1.0f, 15.0f}, tBuf);
  std::snprintf(tBuf, sizeof(tBuf), "Twin-Turbo Launch & Torque: %.0f%%", accelScore * 100.0f);
  ImGui::ProgressBar(accelScore, {-1.0f, 15.0f}, tBuf);
  std::snprintf(tBuf, sizeof(tBuf), "Lateral Pacejka Tire Grip: %.2f G", gripScore * 1.32f);
  ImGui::ProgressBar(gripScore, {-1.0f, 15.0f}, tBuf);
  std::snprintf(tBuf, sizeof(tBuf), "Chassis & Glass Integrity: %.0f%%", hpFrac * 100.0f);
  ImGui::ProgressBar(hpFrac, {-1.0f, 15.0f}, tBuf);
  ImGui::End();

  // Right-Side Customizer Inspector
  ImGui::SetNextWindowPos({disp.x - 426.0f, 16.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({408.0f, disp.y - 32.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.93f);
  ImGui::Begin("##GarageInspector", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
  ImGui::TextColored({0.42f, 0.92f, 1.0f, 1.0f}, "WESTGATE CUSTOMS // BESPOKE SPEC");
  ImGui::Separator();

  const char* gTabs[3] = {"PAINT & FINISH", "TUNING & REPAIR", "FLEET"};
  const float tabW = (ImGui::GetContentRegionAvail().x - 16.0f) / 3.0f;
  for (int ti = 0; ti < 3; ++ti) {
    if (ti > 0) ImGui::SameLine();
    if (ui.garageTab == ti) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.78f, 1.0f));
    if (ImGui::Button(gTabs[ti], {tabW, 28.0f})) ui.garageTab = ti;
    if (ui.garageTab == ti) ImGui::PopStyleColor();
  }
  ImGui::Spacing();
  ImGui::BeginChild("##GarageBodyScroll", {0.0f, disp.y - 152.0f}, false);

  // Instant Repair Banner at top of every tab if damaged!
  if (curVeh && (curVeh->hp < 99.5f || curVeh->damage.hasAnyVisualDamage())) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.24f, 0.18f, 1.0f));
    if (ImGui::Button("RESTORE CHASSIS, DENTS & SHATTERED GLASS ($150)", {-1.0f, 32.0f})) {
      session.repairCurrentVehicle(audio);
    }
    ImGui::PopStyleColor();
    ImGui::Spacing();
  }

  if (ui.garageTab == 0) {
    ImGui::TextColored({0.98f, 0.82f, 0.34f, 1.0f}, "1. CLEARCOAT & SURFACE FINISH");
    const float finW = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;
    for (int fi = 0; fi < kCarPaintFinishCount; ++fi) {
      if (fi % 2 == 1) ImGui::SameLine();
      const auto fin = static_cast<CarPaintFinish>(fi);
      const bool sel = (session.selectedPaintFinish() == fin);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.78f, 1.0f));
      if (ImGui::Button(GameSession::carPaintFinishName(fin), {finW, 26.0f})) {
        session.setVehiclePaintAndFinish(session.selectedPaintIdx(), fin);
      }
      if (sel) ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.88f, 0.92f, 0.98f, 1.0f}, "2. BESPOKE FACTORY & CUSTOM COLORS");
    for (int pi = 0; pi < GameSession::kCustomPaintCount; ++pi) {
      const char* pName = nullptr;
      const glm::vec3 rgb = GameSession::customPaintColor(pi, &pName);
      ImGui::PushID(9400 + pi);
      ImGui::ColorButton("##CarSwatch", ImVec4(rgb.r, rgb.g, rgb.b, 1.0f), ImGuiColorEditFlags_NoTooltip, {26.0f, 24.0f});
      ImGui::SameLine();
      const bool sel = (session.selectedPaintIdx() == pi);
      ImGui::TextColored(sel ? ImVec4(0.42f, 0.96f, 0.62f, 1.0f) : ImVec4(0.90f, 0.94f, 1.0f, 1.0f),
                         "%s %s", pName ? pName : "Paint", sel ? "[APPLIED]" : "");
      ImGui::SameLine(std::max(240.0f, ImGui::GetWindowContentRegionMax().x - 86.0f));
      if (ImGui::Button(sel ? "Active" : "Respray", {82.0f, 23.0f})) {
        session.setVehiclePaintAndFinish(pi, session.selectedPaintFinish());
        if (audio) audio->playCashChime();
      }
      ImGui::PopID();
    }
  } else if (ui.garageTab == 1) {
    ImGui::TextColored({0.42f, 0.96f, 0.64f, 1.0f}, "CHASSIS RESTORATION & STAGE TUNING");
    if (ImGui::Button("Full Bodywork, Glass & Engine Overhaul ($150)", {-1.0f, 30.0f})) {
      session.repairCurrentVehicle(audio);
    }
    ImGui::Spacing();
    ImGui::Separator();

    const int engLvl = curVeh ? curVeh->engineStage : 0;
    const int hndLvl = curVeh ? curVeh->handlingStage : 0;
    const int brkLvl = curVeh ? curVeh->brakeStage : 0;
    struct StatRow { const char* title; const char* desc; int lvl; int kind; };
    const StatRow rows[3] = {
      {"ECU & Twin-Turbo Package",      "+16% Peak Power kW & Top Speed per stage",      engLvl, 0},
      {"Race Coilovers & Semi-Slicks",  "+8.5% Lateral Pacejka Tire Friction per stage", hndLvl, 1},
      {"Carbon-Ceramic 6-Piston Brakes","+14% Braking Torque & Zero Fade per stage",     brkLvl, 2},
    };
    for (int ri = 0; ri < 3; ++ri) {
      ImGui::PushID(9500 + ri);
      ImGui::TextColored({0.96f, 0.84f, 0.36f, 1.0f}, "%s  (Stage %d / 3)", rows[ri].title, rows[ri].lvl);
      ImGui::TextDisabled("%s", rows[ri].desc);
      ImGui::ProgressBar(static_cast<float>(rows[ri].lvl) / 3.0f, {-1.0f, 12.0f});
      if (rows[ri].lvl < 3) {
        const int cost = 450 + rows[ri].lvl * 350;
        char bLbl[96];
        std::snprintf(bLbl, sizeof(bLbl), "Install Stage %d Upgrade ($%d)", rows[ri].lvl + 1, cost);
        if (ImGui::Button(bLbl, {-1.0f, 27.0f})) {
          session.upgradeVehicleTuningStat(rows[ri].kind, audio);
        }
      } else {
        ImGui::TextColored({0.38f, 0.96f, 0.62f, 1.0f}, "MAX STAGE 3 COMPETITION SPEC INSTALLED");
      }
      ImGui::Spacing();
      ImGui::PopID();
    }
  } else {
    ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "PERSONAL GARAGE & LUXURY CATALOG");
    for (size_t ki = 0; ki < kVehicleModelCount; ++ki) {
      const auto kind = static_cast<VehicleModelKind>(ki);
      const auto& vsp = GameSession::vehicleSpec(kind);
      if (!vsp.purchasable && !session.ownsVehicle(kind)) continue;
      const bool owned = session.ownsVehicle(kind);
      ImGui::PushID(static_cast<int>(9600 + ki));
      ImGui::TextColored(owned ? ImVec4(0.42f, 0.96f, 0.64f, 1.0f) : ImVec4(0.88f, 0.92f, 0.98f, 1.0f),
                         "%s  [%s]", vsp.displayName, vsp.category);
      ImGui::SameLine(std::max(235.0f, ImGui::GetWindowContentRegionMax().x - 108.0f));
      if (owned) {
        if (ImGui::Button("Bring Into Bay", {104.0f, 23.0f})) {
          session.spawnPersonalVehicle(kind, session.selectedPaintIdx(), player, world, audio, true);
        }
      } else {
        char buyTxt[48];
        std::snprintf(buyTxt, sizeof(buyTxt), "Buy $%d", vsp.dealershipPrice);
        if (ImGui::Button(buyTxt, {104.0f, 23.0f})) {
          if (session.buyDealershipVehicle(kind, audio)) {
            session.spawnPersonalVehicle(kind, session.selectedPaintIdx(), player, world, audio, true);
          }
        }
      }
      ImGui::PopID();
    }
  }
  ImGui::EndChild();

  ImGui::Separator();
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.56f, 0.38f, 1.0f));
  if (ImGui::Button("Save Spec & Drive Out to Westgate Bay [ESC]", {-1.0f, 32.0f})) {
    session.setGarageOpen(false);
    session.saveToFile(ui.savePath);
    ui.saveFileExists = true;
    ui.requestEngageMouseCapture = true;
  }
  ImGui::PopStyleColor();
  ImGui::End();
}

// ===========================================================================
// 5. VIKTOR'S UNDERGROUND FIGHT PIT BOOKIE & FIGHT CARD MODAL
//    (src/components/FightPitBookieModal.tsx 1:1 parity)
// ===========================================================================
void drawFightPitBookieOverlay(
  HudUiState& ui,
  GameSession& session,
  const WorldData& world,
  AudioEngine* audio
) {
  const ImVec2 disp = ImGui::GetMainViewport()->Size;
  ImDrawList* bg = ImGui::GetBackgroundDrawList();
  bg->AddRectFilled({0.0f, 0.0f}, disp, IM_COL32(5, 7, 12, 205));

  const ImVec2 winSz(std::min(740.0f, disp.x - 48.0f), std::min(520.0f, disp.y - 48.0f));
  ImGui::SetNextWindowPos({(disp.x - winSz.x) * 0.5f, (disp.y - winSz.y) * 0.5f}, ImGuiCond_Always);
  ImGui::SetNextWindowSize(winSz, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.96f);
  ImGui::Begin("##FightPitBookieModal", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);

  const auto& pit = session.ironPit();
  ImGui::TextColored({0.98f, 0.72f, 0.16f, 1.0f}, "WESTGATE UNDERGROUND // VIKTOR'S SPORTSBOOK");
  ImGui::SameLine(winSz.x - 210.0f);
  ImGui::TextColored({0.38f, 0.96f, 0.58f, 1.0f}, "BANKROLL: $%d USD", session.playerCash());
  ImGui::Text("IRON PIT FIGHT CARD & CAGE CHALLENGES  •  Tier %d/5  •  Streak %d  •  Net Bet Profit $%d",
              pit.tier, pit.winStreak, pit.betProfit);
  ImGui::Separator();

  const float halfTab = (winSz.x - 160.0f) * 0.5f;
  if (ui.bookieTab == 0) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.48f, 0.12f, 1.0f));
  if (ImGui::Button("LIVE AI-VS-AI FIGHT CARD", {halfTab, 30.0f})) ui.bookieTab = 0;
  if (ui.bookieTab == 0) ImGui::PopStyleColor();
  ImGui::SameLine();
  if (ui.bookieTab == 1) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.18f, 0.20f, 1.0f));
  if (ImGui::Button("STEP INTO THE CAGE (TIER 1-5)", {halfTab, 30.0f})) ui.bookieTab = 1;
  if (ui.bookieTab == 1) ImGui::PopStyleColor();
  ImGui::SameLine();
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.46f, 0.34f, 1.0f));
  if (ImGui::Button("Cutman ($50)", {124.0f, 30.0f})) {
    session.buyCutmanHeal();
  }
  ImGui::PopStyleColor();

  ImGui::Spacing();
  ImGui::BeginChild("##BookieContent", {0.0f, winSz.y - 166.0f}, true);

  if (ui.bookieTab == 0) {
    const auto& card = session.pitCard();
    const auto& roster = session.pitRoster();
    if (ImGui::SmallButton("Refresh Fight Card Matchups")) {
      session.refreshFightCard();
      ui.bookieMatchIdx = 0;
    }
    ImGui::Spacing();
    for (size_t mi = 0; mi < card.size(); ++mi) {
      const auto& m = card[mi];
      const auto& rf = roster[static_cast<size_t>(m.redIdx)];
      const auto& bf = roster[static_cast<size_t>(m.blueIdx)];
      const bool sel = (ui.bookieMatchIdx == static_cast<int>(mi));
      ImGui::PushID(static_cast<int>(9700 + mi));
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.36f, 0.54f, 1.0f));
      char boutLbl[160];
      std::snprintf(boutLbl, sizeof(boutLbl), "BOUT %zu:  [RED] %s (%.2fx)   vs   [BLUE] %s (%.2fx)%s",
                    mi + 1, rf.name.c_str(), m.redOdds, bf.name.c_str(), m.blueOdds, m.settled ? "  [SETTLED]" : "");
      if (ImGui::Button(boutLbl, {-1.0f, 32.0f})) ui.bookieMatchIdx = static_cast<int>(mi);
      if (sel) ImGui::PopStyleColor();
      ImGui::TextDisabled("   Red: %s (%s)   |   Blue: %s (%s)", rf.style.c_str(), rf.record.c_str(), bf.style.c_str(), bf.record.c_str());
      ImGui::PopID();
    }

    if (!card.empty()) {
      ui.bookieMatchIdx = std::clamp(ui.bookieMatchIdx, 0, static_cast<int>(card.size()) - 1);
      const auto& am = card[static_cast<size_t>(ui.bookieMatchIdx)];
      ImGui::Separator();
      ImGui::Text("Corner Pick:");
      ImGui::SameLine();
      if (ui.bookiePickCorner == 0) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.18f, 0.18f, 1.0f));
      if (ImGui::SmallButton("RED CORNER")) ui.bookiePickCorner = 0;
      if (ui.bookiePickCorner == 0) ImGui::PopStyleColor();
      ImGui::SameLine();
      if (ui.bookiePickCorner == 1) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.42f, 0.82f, 1.0f));
      if (ImGui::SmallButton("BLUE CORNER")) ui.bookiePickCorner = 1;
      if (ui.bookiePickCorner == 1) ImGui::PopStyleColor();
      ImGui::SameLine(340.0f);
      ImGui::Checkbox("Quick-KO Under 22s (+45% Bonus)", &ui.bookieQuickKo);

      ImGui::SliderInt("Ticket Wager ($USD)", &ui.bookieWager, 0, std::max(100, session.playerCash()));
      const float odds = (ui.bookiePickCorner == 0 ? am.redOdds : am.blueOdds) * (ui.bookieQuickKo ? 1.45f : 1.0f);
      ImGui::TextColored({0.42f, 0.96f, 0.62f, 1.0f}, "Projected Payout: $%d USD  (%.2fx Total Odds)",
                         static_cast<int>(std::round(ui.bookieWager * odds)), odds);

      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.84f, 0.56f, 0.12f, 1.0f));
      if (ImGui::Button("LOCK TICKET & START LIVE CAGE BOUT", {-1.0f, 34.0f})) {
        if (session.startSpectatorBout(ui.bookieMatchIdx, ui.bookiePickCorner, ui.bookieWager, ui.bookieQuickKo, world, audio)) {
          session.setBookieOpen(false);
          ui.requestEngageMouseCapture = true;
        }
      }
      ImGui::PopStyleColor();
    }
  } else {
    ImGui::TextColored({0.98f, 0.80f, 0.32f, 1.0f}, "SELECT CHALLENGER TIER & SELF-WAGER");
    static const char* kTierNames[5] = {
      "Tier 1: \"Scrapyard\" Rico  ($500 Purse)",
      "Tier 2: \"Dockside\" Viktor ($900 Purse)",
      "Tier 3: \"Razor\" Kowalski  ($1,450 Purse)",
      "Tier 4: \"Sledge\" Navarro  ($2,200 Purse)",
      "Tier 5: \"Iron\" Drago      ($3,500 Championship Purse)",
    };
    for (int ti = 1; ti <= 5; ++ti) {
      const bool sel = (ui.bookieSelfTier == ti);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.22f, 1.0f));
      if (ImGui::Button(kTierNames[ti - 1], {-1.0f, 29.0f})) ui.bookieSelfTier = ti;
      if (sel) ImGui::PopStyleColor();
    }
    ImGui::Spacing();
    ImGui::SliderInt("Optional Side-Bet on Yourself ($USD)", &ui.bookieSelfWager, 0, std::min(2000, std::max(0, session.playerCash())));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.20f, 0.20f, 1.0f));
    if (ImGui::Button("STEP INTO THE IRON PIT CAGE", {-1.0f, 36.0f})) {
      session.startSelfCageTier(ui.bookieSelfTier, ui.bookieSelfWager, world, audio);
      ui.requestEngageMouseCapture = true;
    }
    ImGui::PopStyleColor();
  }

  ImGui::EndChild();
  if (ImGui::Button("Close Sportsbook [ESC]", {-1.0f, 30.0f})) {
    session.setBookieOpen(false);
    ui.requestEngageMouseCapture = true;
  }
  ImGui::End();
}

// ===========================================================================
// 6. TACTICAL RECON BINOCULARS HUD OVERLAY [B]
//    (src/components/GameHud.tsx `hud.binoculars` 1:1 parity)
// ===========================================================================
void drawBinocularsHudOverlay(
  const HudUiState& ui,
  const GameSession& session,
  const PlayerController& player,
  const PhysicsWorld& physics
) {
  const ImVec2 disp = ImGui::GetMainViewport()->Size;
  ImDrawList* bg = ImGui::GetBackgroundDrawList();
  ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
  ImFont* fHead = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();

  const ImVec2 c(disp.x * 0.5f, disp.y * 0.5f);
  const float r = std::min(disp.x, disp.y) * 0.43f;

  // Tactical Electro-Optical Surround Mask + Cyan Rangefinder Stadia
  bg->AddRectFilled({0.0f, 0.0f}, {c.x - r * 1.18f, disp.y}, IM_COL32(4, 8, 12, 228));
  bg->AddRectFilled({c.x + r * 1.18f, 0.0f}, disp, IM_COL32(4, 8, 12, 228));
  bg->AddRectFilled({c.x - r * 1.18f, 0.0f}, {c.x + r * 1.18f, c.y - r * 0.86f}, IM_COL32(4, 8, 12, 228));
  bg->AddRectFilled({c.x - r * 1.18f, c.y + r * 0.86f}, {c.x + r * 1.18f, disp.y}, IM_COL32(4, 8, 12, 228));

  const ImU32 retCol = IM_COL32(72, 232, 255, 215);
  bg->AddRect({c.x - r * 1.18f, c.y - r * 0.86f}, {c.x + r * 1.18f, c.y + r * 0.86f}, retCol, 18.0f, 0, 1.8f);
  bg->AddLine({c.x - 54.0f, c.y}, {c.x - 10.0f, c.y}, retCol, 1.4f);
  bg->AddLine({c.x + 10.0f, c.y}, {c.x + 54.0f, c.y}, retCol, 1.4f);
  bg->AddLine({c.x, c.y - 42.0f}, {c.x, c.y - 10.0f}, retCol, 1.4f);
  bg->AddLine({c.x, c.y + 10.0f}, {c.x, c.y + 42.0f}, retCol, 1.4f);
  bg->AddCircle(c, 5.0f, retCol, 16, 1.3f);

  const BinocularScanInfo scan = session.sampleBinocularScan(player, physics);
  int hdgDeg = static_cast<int>(std::round(glm::degrees(player.yaw()))) % 360;
  if (hdgDeg < 0) hdgDeg += 360;

  char topBar[128];
  std::snprintf(topBar, sizeof(topBar), "VANGUARD EO-RECON  •  ZOOM %.1fX [WHEEL]  •  HDG %03d°  •  RANGE %.1f m",
                session.binocularsZoom(), hdgDeg, scan.distanceM);
  const ImVec2 ts = fMono->CalcTextSizeA(fMono->LegacySize, 700.0f, 0.0f, topBar);
  bg->AddRectFilled({c.x - ts.x * 0.5f - 14.0f, c.y - r * 0.80f}, {c.x + ts.x * 0.5f + 14.0f, c.y - r * 0.80f + 26.0f},
                    IM_COL32(6, 14, 22, 220), 5.0f);
  bg->AddText(fMono, fMono->LegacySize, {c.x - ts.x * 0.5f, c.y - r * 0.80f + 5.0f}, retCol, topBar);

  if (scan.npcId > 0) {
    const ImVec2 boxTl(c.x - 165.0f, c.y + r * 0.48f);
    const ImVec2 boxBr(c.x + 165.0f, c.y + r * 0.48f + 74.0f);
    const ImU32 tagCol = scan.hostile ? IM_COL32(252, 82, 82, 245) : IM_COL32(72, 238, 162, 245);
    drawChamferBox(bg, boxTl, boxBr, 7.0f, IM_COL32(7, 13, 21, 228), tagCol, 1.6f);
    bg->AddText(fHead, fHead->LegacySize * 0.84f, {boxTl.x + 14.0f, boxTl.y + 8.0f}, tagCol, scan.name.c_str());
    char bioLine[128];
    std::snprintf(bioLine, sizeof(bioLine), "%s  •  HP %.0f/%.0f  •  %s",
                  scan.roleLabel.c_str(), scan.hp, scan.maxHp, scan.alerted ? "ALERTED" : "UNAWARE");
    bg->AddText(fMono, fMono->LegacySize * 0.84f, {boxTl.x + 14.0f, boxTl.y + 32.0f}, IM_COL32(204, 224, 242, 240), bioLine);
    bg->AddText(fMono, fMono->LegacySize * 0.78f, {boxTl.x + 14.0f, boxTl.y + 52.0f}, IM_COL32(148, 178, 206, 215),
                "[B] Lower Optics   •   Mouse Wheel: Adjust 2x-8x Zoom");
  }
}

// ===========================================================================
// 7. BROWSER-PARITY DOSSIER PANEL FOR MAIN MENU & PAUSE MENU
//    (src/components/MenuShell.tsx + PauseAndEndOverlays.tsx parity)
// ===========================================================================
void drawMenuDossierPanel(
  HudUiState& ui,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  AudioEngine* audio,
  bool isPauseMenu
) {
  const ImVec2 disp = ImGui::GetMainViewport()->Size;
  const float leftColRight = 508.0f;
  const float panelW = disp.x - leftColRight - 36.0f;
  if (panelW < 340.0f) return;
  const float topY = std::max(44.0f, disp.y * 0.08f);
  const float panelH = disp.y - topY - 52.0f;

  ImGui::SetNextWindowPos({leftColRight, topY}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({panelW, panelH}, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.90f);
  ImGui::Begin("##MenuDossierHub", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);

  // Top Sub-Screen Navigation Tabs (Matches MenuShell.tsx)
  static const char* kDossierTabs[5] = {
    "OPERATIVE DOSSIER",
    "CONTRACTS (CH 00-09)",
    "UPGRADES & STATS",
    "SUITS & FLEET",
    "WORLD INTEL"
  };
  const float tabW = (ImGui::GetContentRegionAvail().x - 32.0f) / 5.0f;
  for (int ti = 0; ti < 5; ++ti) {
    if (ti > 0) ImGui::SameLine();
    const bool sel = (ui.menuDossierTab == ti);
    if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.84f, 0.58f, 0.14f, 1.0f));
    if (ImGui::Button(kDossierTabs[ti], {tabW, 29.0f})) ui.menuDossierTab = ti;
    if (sel) ImGui::PopStyleColor();
  }
  ImGui::Separator();

  ImGui::BeginChild("##MenuDossierScroll", {0.0f, panelH - 58.0f}, false);

  if (ui.menuDossierTab == 0) {
    ImGui::TextColored({0.98f, 0.80f, 0.30f, 1.0f}, "JULIAN VOSS // BLACK CONTRACT OPERATIVE PROFILE");
    ImGui::Text("Bank Balance: $%d USD   •   Campaign Step: %d / 9   •   Stealth Takedowns: %d",
                session.playerCash(), session.storyStep(), session.stealthKills());
    ImGui::Spacing();

    // Threat / Difficulty Tier Selector (MenuShell.tsx parity)
    ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "COMBAT THREAT TIER (DIFFICULTY):");
    const DifficultyMode modes[3] = {DifficultyMode::Operative, DifficultyMode::Veteran, DifficultyMode::Shadow};
    const char* modeDesc[3] = {"OPERATIVE (1.0x Standard)", "VETERAN (1.2x Payout)", "SHADOW (1.38x Elite)"};
    for (int di = 0; di < 3; ++di) {
      if (di > 0) ImGui::SameLine();
      const bool sel = (session.difficulty() == modes[di]);
      if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.78f, 1.0f));
      if (ImGui::Button(modeDesc[di], {(ImGui::GetContentRegionAvail().x + (di > 0 ? 180.0f : 0.0f)) > 0 ? 205.0f : 180.0f, 27.0f})) {
        session.setDifficulty(modes[di]);
      }
      if (sel) ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.42f, 0.96f, 0.64f, 1.0f}, "QUICK TACTICAL TOOLS & STUDIOS");
    if (ImGui::Button("Open City Atlas [M]", {250.0f, 30.0f})) {
      ui.showFullMap = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Open 3D Gunsmith Workbench", {250.0f, 30.0f})) {
      ui.screen = AppScreen::InGame;
      session.setGunsmithOpen(true);
    }
    if (ImGui::Button("Open 3D Savile Row Wardrobe", {250.0f, 30.0f})) {
      ui.screen = AppScreen::InGame;
      session.setWardrobeOpen(true);
    }
    ImGui::SameLine();
    if (ImGui::Button("Open 3D Westgate Customs Garage", {250.0f, 30.0f})) {
      ui.screen = AppScreen::InGame;
      session.setGarageOpen(true, &player, &world, audio);
    }

    if (isPauseMenu && (session.activeMission().active || session.activeSurveillance().active)) {
      ImGui::Spacing();
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.0f));
      if (ImGui::Button("Abort Current Active Contract & Return to Free Roam", {-1.0f, 30.0f})) {
        session.abortActiveMissionOrSurveillance();
      }
      ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.88f, 0.92f, 0.98f, 1.0f}, "BROWSER-PARITY CONTROLS SUMMARY");
    ImGui::BulletText("[WASD] Move/Drive  |  [Shift] Sprint  |  [C] Crouch  |  [Space] Jump / Handbrake");
    ImGui::BulletText("[LMB] Fire / Punch  |  [RMB] 3D Optic ADS  |  [Hold TAB] 6-Slot Radial Weapon Wheel");
    ImGui::BulletText("[H] Holster / Draw Gun  |  [Q / E] Tactical Corner Lean (Foot) & Turn Signals (Car)");
    ImGui::BulletText("[F / G] Enter & Exit Vehicle / Safehouse  |  [B] World Shops & Recon Binoculars (2x-8x)");
    ImGui::BulletText("[M] Full Topographic Map & Fast Travel  |  [P] iFruit Phone  |  [V] Takedown / 1st-Person  |  [O] Orbit Cam");
  } else if (ui.menuDossierTab == 1) {
    ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "VOSS // BLACK CONTRACT — 10-CHAPTER CAMPAIGN DOSSIER");
    for (const auto& ch : session.storyChapters()) {
      const bool unlocked = session.isChapterUnlocked(ch.chapter);
      ImGui::PushID(9800 + ch.chapter);
      ImGui::BeginGroup();
      ImGui::TextColored(ch.completed ? ImVec4(0.42f, 0.96f, 0.62f, 1.0f)
                                      : (unlocked ? ImVec4(0.98f, 0.82f, 0.34f, 1.0f) : ImVec4(0.55f, 0.60f, 0.68f, 1.0f)),
                         "CH %02d [%s] // %s — %s  %s",
                         ch.chapter, ch.act.c_str(), ch.codename.c_str(), ch.title.c_str(),
                         ch.completed ? (std::string("[RANK ") + ch.bestRank + (ch.ghostCleared ? " · GHOST]" : "]")).c_str()
                                      : (unlocked ? "[AVAILABLE]" : "[LOCKED]"));
      ImGui::TextDisabled("Client: %s  •  District: %s  •  Focus: %s",
                          ch.client.c_str(), ch.district.c_str(), ch.tacticalFocus.c_str());
      ImGui::TextWrapped("%s", ch.summary.c_str());
      if (unlocked) {
        if (ImGui::SmallButton(ch.completed ? "Replay Chapter" : "Deploy Chapter Now")) {
          session.startStoryChapter(ch.chapter, player, world, audio, true);
          ui.screen = AppScreen::InGame;
          ui.requestEngageMouseCapture = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Set GPS Beacon")) {
          session.placeMapPin(ch.beaconPos, "CH " + std::to_string(ch.chapter) + ": " + ch.codename);
          ui.screen = AppScreen::InGame;
          ui.requestEngageMouseCapture = true;
        }
      }
      ImGui::Separator();
      ImGui::EndGroup();
      ImGui::PopID();
    }
  } else if (ui.menuDossierTab == 2) {
    ImGui::TextColored({0.98f, 0.82f, 0.34f, 1.0f}, "OPERATIVE BIOMETRICS & BODY STATS");
    for (size_t bi = 0; bi < kBodyStatCount; ++bi) {
      const auto kind = static_cast<BodyStatKind>(bi);
      const float val = session.bodyStatValue(kind);
      char sLbl[64];
      std::snprintf(sLbl, sizeof(sLbl), "%s: %.0f / 100", GameSession::bodyStatName(kind), val);
      ImGui::ProgressBar(std::clamp(val / 100.0f, 0.02f, 1.0f), {-1.0f, 15.0f}, sLbl);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.42f, 0.94f, 0.68f, 1.0f}, "SYNDICATE TECH & ARMOUR UPGRADES ($%d USD Available)", session.playerCash());
    for (size_t uiIdx = 0; uiIdx < session.techUpgrades().size(); ++uiIdx) {
      const auto& up = session.techUpgrades()[uiIdx];
      const int lvl = session.upgradeLevel(up.id);
      ImGui::PushID(static_cast<int>(9900 + uiIdx));
      ImGui::Text("[%s] %s  (Tier %d / %d)", up.category.c_str(), up.name.c_str(), lvl, up.maxLevel);
      ImGui::TextDisabled("%s", up.subtitle.c_str());
      if (lvl < up.maxLevel) {
        char bTxt[96];
        std::snprintf(bTxt, sizeof(bTxt), "Purchase Tier %d: %s ($%d)",
                      lvl + 1, up.effectLabels[static_cast<size_t>(lvl)].c_str(), up.dollarCosts[static_cast<size_t>(lvl)]);
        if (ImGui::SmallButton(bTxt)) {
          session.buyTechUpgrade(uiIdx, audio);
        }
      } else {
        ImGui::TextColored({0.38f, 0.96f, 0.62f, 1.0f}, "MAX TIER UNLOCKED");
      }
      ImGui::Spacing();
      ImGui::PopID();
    }
  } else if (ui.menuDossierTab == 3) {
    ImGui::TextColored({0.95f, 0.56f, 0.88f, 1.0f}, "SAVILE ROW BESPOKE TAILORING");
    for (size_t si = 0; si < kPlayerSuitCount; ++si) {
      const auto preset = static_cast<PlayerSuitPreset>(si);
      const char* sName = nullptr;
      const glm::vec4 tint = GameSession::suitTintColor(preset, &sName);
      const bool owned = session.ownsSuit(preset);
      const bool equipped = (session.playerSuit() == preset);
      ImGui::PushID(static_cast<int>(10100 + si));
      ImGui::ColorButton("##MenuSuitSw", ImVec4(tint.r * 0.8f, tint.g * 0.8f, tint.b * 0.8f, 1.0f), ImGuiColorEditFlags_NoTooltip, {20.0f, 20.0f});
      ImGui::SameLine();
      ImGui::Text("%s %s", sName ? sName : "Suit", equipped ? "[WEARING]" : (owned ? "[OWNED]" : ""));
      ImGui::SameLine(310.0f);
      if (!equipped) {
        char btn[48];
        if (owned) std::snprintf(btn, sizeof(btn), "Equip");
        else std::snprintf(btn, sizeof(btn), "Buy $%d", GameSession::suitPriceUsd(preset));
        if (ImGui::SmallButton(btn)) session.buyOrEquipSuit(preset, audio);
      }
      ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "PERSONAL VEHICLE VALET DISPATCH");
    for (size_t ki = 0; ki < kVehicleModelCount; ++ki) {
      const auto kind = static_cast<VehicleModelKind>(ki);
      const auto& vsp = GameSession::vehicleSpec(kind);
      if (!vsp.purchasable && !session.ownsVehicle(kind)) continue;
      const bool owned = session.ownsVehicle(kind);
      ImGui::PushID(static_cast<int>(10200 + ki));
      ImGui::Text("%s (%s)", vsp.displayName, vsp.category);
      ImGui::SameLine(310.0f);
      if (owned) {
        if (ImGui::SmallButton("Valet Spawn & Drive")) {
          session.spawnPersonalVehicle(kind, session.selectedPaintIdx(), player, world, audio, true);
          ui.screen = AppScreen::InGame;
          ui.requestEngageMouseCapture = true;
        }
      } else {
        char bTxt[48];
        std::snprintf(bTxt, sizeof(bTxt), "Buy $%d", vsp.dealershipPrice);
        if (ImGui::SmallButton(bTxt)) session.buyDealershipVehicle(kind, audio);
      }
      ImGui::PopID();
    }
  } else {
    ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "WESTGATE WORLD COMPLETION & EVIDENCE WALL");
    ImGui::BulletText("Story Chapters Completed: %d / 10", std::min(10, session.storyStep()));
    ImGui::BulletText("Hidden Syndicate Cash Stashes: %d / %d", session.stashesFound(), session.totalStashes());
    ImGui::BulletText("Speed Camera Traps Beaten: %d / %zu", session.speedTrapsBeatenCount(), session.speedTraps().size());
    ImGui::BulletText("Random Street Events Resolved: %d", session.randomEventsResolved());
    ImGui::BulletText("Bodies Concealed / Ocean Disposals: %d (%d Ocean)", session.bodiesDisposedCount(), session.oceanDisposalsCount());
    ImGui::BulletText("Precision Headshots: %d  (Shots Hit %d / %d)", session.totalHeadshots(), session.shotsHit(), session.shotsFired());
    if (session.epilogueChoice() != EpilogueChoice::None) {
      ImGui::TextColored({0.84f, 0.62f, 1.0f, 1.0f}, "SOVEREIGN LEDGER OUTCOME: %s",
                         session.epilogueChoice() == EpilogueChoice::BurnLedger
                           ? "BURNED THE LEDGER (GHOST ENDING)"
                           : "CLAIMED CONSORTIUM ESCROW (SYNDICATE ENDING)");
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored({0.98f, 0.80f, 0.30f, 1.0f}, "ENVIRONMENT & ATMOSPHERE OVERRIDE");
    if (ImGui::Button("Cycle Time of Day [T]")) session.cycleTimeOfDay();
    ImGui::SameLine();
    if (ImGui::Button("Cycle Weather [Y]")) session.cycleWeather();
    if (ImGui::Button("Clear")) session.setWeatherPreset(WeatherPreset::Clear);
    ImGui::SameLine();
    if (ImGui::Button("Overcast")) session.setWeatherPreset(WeatherPreset::Overcast);
    ImGui::SameLine();
    if (ImGui::Button("Rain")) session.setWeatherPreset(WeatherPreset::Rain);
    ImGui::SameLine();
    if (ImGui::Button("Thunderstorm")) session.setWeatherPreset(WeatherPreset::Thunderstorm);
    ImGui::SameLine();
    if (ImGui::Button("Snow")) session.setWeatherPreset(WeatherPreset::Snow);
    ImGui::TextDisabled("Current Sky: %s   •   Weather: %s", session.timeOfDayLabel().c_str(), session.weatherLabel().c_str());
  }

  ImGui::EndChild();
  ImGui::End();
}

} // namespace westgate
