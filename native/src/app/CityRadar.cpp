#include "AtlasDrawing.hpp"
#include <algorithm>
#include <cmath>

namespace westgate {
using namespace atlas;
void drawRotatingRadarMinimap(HudUiState& ui, const GameSession& session, const PlayerController& player,
                              const WorldData& world, const WgpuContext& gpu, float elapsedSec) {
  const auto display = ImGui::GetMainViewport()->Size;
  auto* bgDraw = ImGui::GetBackgroundDrawList();
  const auto pPos = player.position();
  const auto* vehicle = session.currentVehicle();
  float yaw = vehicle ? vehicle->yawRad : player.yaw();
  float metersToPx = .5f - (vehicle ? .14f * std::clamp(std::abs(vehicle->speed) / 48.f, 0.f, 1.f) : 0.f);
  constexpr float width = 186.f;
  ImVec2 tl(display.x - width - 18, 16), br(tl.x + width, tl.y + width), center(tl.x + width * .5f, tl.y + width * .5f);
  Rect clip{tl, br};
  AtlasProjection cam(xz(pPos), xy(center), metersToPx, yaw + 3.14159265f, 0);
  auto worldToRadar = [&](float x, float z) { return im(cam.project({x, z})); };
  bgDraw->PushClipRect(tl, br, true);
  drawSheet(bgDraw, world, gpu, cam, clip);
  const auto& route = session.navigationRoute(world, pPos);
  drawRoute(bgDraw, route, cam, 2.7f);
  std::vector<ImVec2> placed;
  for (const auto& place : atlasPlaces(world, session)) {
    auto c = im(cam.project(xz(place.position)));
    c.y -= 8;
    if (!clip.contains(c, 2)) continue;
    if (std::any_of(placed.begin(), placed.end(), [&](ImVec2 q) { return glm::distance(xy(q), xy(c)) < 17; })) continue;
    badge(bgDraw, ui.fonts, c, 8, place);
    placed.push_back(c);
  }
  // Personal Vehicle & Active Police Cruisers
  for (const auto& v : session.vehicles()) {
    if (v.destroyed) continue;
    if (v.id == session.activePersonalVehicleId() && !v.occupiedByPlayer) {
      const ImVec2 vp = worldToRadar(v.pos.x, v.pos.z);
      bgDraw->AddCircleFilled(vp, 4.4f, IM_COL32(72, 215, 255, 255));
      bgDraw->AddCircle(vp, 6.4f, IM_COL32(255, 255, 255, 215), 12, 1.3f);
    } else if (v.isPolicePursuit) {
      const ImVec2 vp = worldToRadar(v.pos.x, v.pos.z);
      const bool flash = std::fmod(elapsedSec * 6.0f, 1.0f) < 0.5f;
      bgDraw->AddCircleFilled(vp, 4.2f, flash ? IM_COL32(255, 52, 52, 255) : IM_COL32(56, 148, 255, 255));
    }
  }

  // Hostile Guards (with Stealth Vision Cones!), Police & Contract Targets
  for (const auto& n : session.npcs()) {
    if (!n.alive) continue;
    if (glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(pPos.x, pPos.z)) > 175.0f && !n.isContractTarget) continue;
    const ImVec2 np = worldToRadar(n.pos.x, n.pos.z);
    if (n.isContractTarget || n.role == EnemyRole::Boss || n.role == EnemyRole::Target) {
      bgDraw->AddCircleFilled(np, 5.2f, IM_COL32(255, 58, 58, 255));
      bgDraw->AddCircle(np, 7.6f, IM_COL32(255, 218, 84, 235), 12, 1.5f);
    } else if (n.isPolice) {
      const bool flash = std::fmod(elapsedSec * 5.0f, 1.0f) < 0.5f;
      bgDraw->AddCircleFilled(np, 3.8f, flash ? IM_COL32(248, 56, 56, 255) : IM_COL32(60, 148, 255, 255));
    } else if (n.isContractGuard || n.role == EnemyRole::Guard || n.role == EnemyRole::Sniper ||
               n.role == EnemyRole::Heavy) {
      const glm::vec2 gFwd(std::sin(n.yawRad), std::cos(n.yawRad));
      const ImVec2 tipL = worldToRadar(n.pos.x + (gFwd.x * 0.88f - gFwd.y * 0.46f) * 16.0f,
                                       n.pos.z + (gFwd.y * 0.88f + gFwd.x * 0.46f) * 16.0f);
      const ImVec2 tipR = worldToRadar(n.pos.x + (gFwd.x * 0.88f + gFwd.y * 0.46f) * 16.0f,
                                       n.pos.z + (gFwd.y * 0.88f - gFwd.x * 0.46f) * 16.0f);
      const ImU32 coneCol = n.alerted
                                ? IM_COL32(248, 64, 64, 72)
                                : (n.suspicion > 0.18f ? IM_COL32(251, 191, 36, 68) : IM_COL32(255, 255, 255, 38));
      bgDraw->AddTriangleFilled(np, tipL, tipR, coneCol);
      bgDraw->AddCircleFilled(np, 3.3f, n.alerted ? IM_COL32(248, 68, 68, 245) : IM_COL32(251, 168, 48, 235));
    }
  }

  if (!route.points.empty()) {
    auto delta = cam.project(route.points.back()) - xy(center);
    // Intersect the bezel along the bearing, rather than independently clamping x/y.
    delta *= std::min(1.f, (width * .5f - 13) / std::max(1.f, std::max(std::abs(delta.x), std::abs(delta.y))));
    pin(bgDraw, im(xy(center) + delta), 4.7f);
  }
  arrow(bgDraw, cam, xz(pPos), yaw, 8);
  bgDraw->PopClipRect();
  bgDraw->AddRect(tl, br, ink, 0.f, 2.f);
  auto* mono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
  auto north = glm::normalize(cam.project(xz(pPos) + glm::vec2(0, -10)) - xy(center));
  auto n = im(xy(center) + north * ((width * .5f - 8) / std::max(std::abs(north.x), std::abs(north.y))));
  bgDraw->AddCircleFilled(n, 8, ink);
  bgDraw->AddText(mono, 12, {n.x - 3.6f, n.y - 6}, paper, "N");
  float y = br.y + 2;
  if (session.wantedStars() > 0) {
    bgDraw->AddRectFilled({tl.x, y}, {br.x, y + 20}, IM_COL32(139, 48, 48, 250));
    std::string wanted = "WANTED   " + std::string(session.wantedStars(), '*');
    bgDraw->AddText(mono, 13, {tl.x + 8, y + 3}, paper, wanted.c_str());
    y += 20;
  }
  bgDraw->AddRectFilled({tl.x, y}, {br.x, y + 22}, ink);
  bgDraw->AddText(mono, 11.5f, {tl.x + 8, y + 5}, paper, "[M] CITY ATLAS");
  std::string status = route.points.empty() ? session.currentClockString() : distanceText(route.distanceM);
  float tw = mono->CalcTextSizeA(12, 300, 0, status.c_str()).x;
  bgDraw->AddText(mono, 12, {br.x - tw - 7, y + 5}, IM_COL32(191, 230, 209, 255), status.c_str());
  if (!route.points.empty()) {
    y += 22;
    bgDraw->AddRectFilled({tl.x, y}, {br.x, y + 47}, paper);
    bgDraw->AddRectFilled({tl.x, y}, {tl.x + 3, y + 47}, orange);
    bgDraw->PushClipRect({tl.x + 6, y}, {br.x - 5, y + 45}, true);
    bgDraw->AddText(ui.fonts.body, 14, {tl.x + 8, y + 3}, ink, session.gpsLabel().c_str());
    bgDraw->AddText(mono, 10.5f, {tl.x + 8, y + 20}, muted, guidance(route, world).c_str(), nullptr, width - 15);
    bgDraw->PopClipRect();
  }
}
}  // namespace westgate
