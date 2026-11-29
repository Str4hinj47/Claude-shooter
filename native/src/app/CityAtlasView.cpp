#include "AtlasDrawing.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>

namespace westgate {
namespace {
using namespace atlas;
struct Type {
  ImFont* body;
  ImFont* mono;
  ImFont* heading;
  float unit;
  void text(ImDrawList* dl, ImVec2 at, ImFont* f, float size, ImU32 color, std::string_view s) const {
    dl->AddText(f, size * unit, at, color, s.data(), s.data() + s.size());
  }
  void centered(ImDrawList* dl, ImVec2 mid, ImFont* f, float size, ImU32 color, std::string_view s) const {
    const auto ts = f->CalcTextSizeA(size * unit, 1e5f, 0, s.data(), s.data() + s.size());
    text(dl, {mid.x - ts.x * .5f, mid.y - ts.y * .5f}, f, size, color, s);
  }
};
bool control(const Type& t, const char* id, Rect r, std::string_view label, bool active, bool dark = false) {
  ImGui::SetCursorScreenPos(r.lo);
  bool clicked = ImGui::InvisibleButton(id, im(xy(r.hi) - xy(r.lo)), ImGuiButtonFlags_EnableNav);
  bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(r.lo, r.hi,
                    active ? paper
                    : hot  ? (dark ? IM_COL32(63, 84, 85, 255) : IM_COL32(210, 221, 212, 255))
                           : (dark ? IM_COL32(45, 66, 68, 255) : IM_COL32(232, 235, 226, 255)),
                    5 * t.unit);
  t.centered(dl, im((xy(r.lo) + xy(r.hi)) * .5f), t.body, 14, active || !dark ? ink : paper, label);
  if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  return clicked;
}
bool matches(const AtlasPlace& p, const HudUiState& ui) {
  if (ui.mapFilter != PlaceGroup::All && p.group != ui.mapFilter) return false;
  std::string_view q(ui.mapSearch);
  auto contains = [&](std::string_view s) {
    return std::search(s.begin(), s.end(), q.begin(), q.end(),
                       [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) != s.end();
  };
  return q.empty() || contains(p.name) || contains(p.type) || contains(districtLabelAt(p.position.x, p.position.z));
}
void closeMap(HudUiState& ui, const GameSession& session) {
  ui.showFullMap = false;
  if (ui.screen == AppScreen::InGame && !ui.showPhone && !session.anyStudioModalOpen())
    ui.requestEngageMouseCapture = true;
}
void travel(HudUiState& ui, GameSession& s, PlayerController& player, glm::vec3 pos, float yawDegrees) {
  s.teleportTo(pos, yawDegrees, player);
  ui.screen = AppScreen::InGame;
  ui.showPhone = false;
  closeMap(ui, s);
}
void placeDetails(const AtlasPlace& place, HudUiState& ui, GameSession& s, PlayerController& player, const WorldData& w,
                  AudioEngine* audio, float u) {
  using S = PlaceSource;
  int i = place.id.index;
  ImGui::TextWrapped("%.*s", int(place.name.size()), place.name.data());
  ImGui::TextDisabled("%s  /  %.*s", districtLabelAt(place.position.x, place.position.z), int(place.type.size()),
                      place.type.data());
  switch (place.id.source) {
    case S::Apartment: {
      const auto& a = s.apartments()[i];
      if (a.owned)
        ImGui::TextUnformatted("Owned property");
      else
        ImGui::Text("Property price: $%d", a.price);
      ImGui::TextWrapped("%s", a.vibe.c_str());
      break;
    }
    case S::Chapter: {
      const auto& ch = s.storyChapters()[i];
      ImGui::TextWrapped("Ch. %02d / %s", ch.chapter, ch.title.c_str());
      if (ImGui::TreeNode("Chapter brief")) {
        ImGui::TextWrapped("%s", ch.summary.c_str());
        ImGui::TreePop();
      }
      break;
    }
    case S::Business: {
      const auto& b = s.businesses()[i];
      ImGui::Text("%s  /  $%d", b.owned ? "Owned" : "For sale", b.purchasePriceUsd);
      break;
    }
    case S::SpeedTrap:
      ImGui::Text("Target: %d km/h", s.speedTraps()[i].targetKmh);
      break;
    default:
      break;
  }
  ImGui::PushStyleColor(ImGuiCol_Button, ImGui::ColorConvertU32ToFloat4(teal));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(.15f, .48f, .45f, 1));
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(paper));
  if (ImGui::Button("Route here", {-1, 31 * u})) s.placeMapPin(place.position, std::string(place.name));
  ImGui::PopStyleColor(3);
  if (place.id.source == S::Chapter) {
    if (ImGui::Button("Deploy chapter", {-1, 27 * u}) &&
        s.startStoryChapter(s.storyChapters()[i].chapter, player, w, audio, true)) {
      if (s.hasMapPin()) s.clearMapPin();
      ui.screen = AppScreen::InGame;
      closeMap(ui, s);
    }
    return;
  }
  glm::vec3 pos = place.position;
  float yaw = 0;
  switch (place.id.source) {
    case S::Sector:
      yaw = w.teleports[i].yawDeg;
      break;
    case S::Gym:
      pos.x -= 23;
      pos.y = w.heightfield.sampleHeight(pos.x, pos.z) + .6f;
      yaw = 90;
      break;
    case S::Pit: {  // Preserve the authored, safe sector arrival point outside the arena.
      auto it = std::find_if(w.teleports.begin(), w.teleports.end(), [](const auto& t) { return t.id == "fight_pit"; });
      if (it == w.teleports.end()) return;
      pos = it->pos;
      yaw = it->yawDeg;
      break;
    }
    case S::Runway:
      pos.y += .6f;
      yaw = 90;
      break;
    case S::Shop:
      pos += glm::vec3(0, .6f, 4);
      break;
    case S::Apartment:
      if (!s.apartments()[i].owned) return;
      pos += glm::vec3(0, .5f, 2.2f);
      yaw = glm::degrees(s.apartments()[i].doorYaw);
      break;
    default:
      return;
  }
  if (ImGui::Button("Fast travel", {-1, 27 * u})) travel(ui, s, player, pos, yaw);
}
struct Symbol {
  const AtlasPlace* place;
  ImVec2 pos;
  bool destination;
};
bool overlaps(Rect a, Rect b) { return a.lo.x < b.hi.x && b.lo.x < a.hi.x && a.lo.y < b.hi.y && b.lo.y < a.hi.y; }

AtlasProjection atlasCamera(const HudUiState& ui, const WorldData& w, Rect box) {
  auto extent = xy(box.hi) - xy(box.lo);
  float tilt = ui.mapRelief ? .77f : 0.f, bearing = ui.mapRelief ? ui.mapBearing : 0.f;
  // Zoom 1 fits all four corners of the survey, including in relief.
  float span = (w.worldMax - w.worldMin) * (std::abs(std::cos(bearing)) + std::abs(std::sin(bearing)));
  float scale = std::min(extent.x, extent.y / std::cos(tilt)) / span;
  return {ui.mapPanWorld, (xy(box.hi) + xy(box.lo)) * .5f, ui.mapZoom * scale, bearing, tilt};
}
void fitRoute(HudUiState& ui, const WorldData& w, Rect canvas, const GpsRoute& route, float u) {
  if (route.points.empty()) return;
  auto cam = atlasCamera(ui, w, canvas);
  auto lo = cam.project(route.points.front()), hi = lo;
  for (auto p : route.points) {
    lo = glm::min(lo, cam.project(p));
    hi = glm::max(hi, cam.project(p));
  }
  ui.mapPanWorld = cam.unproject((lo + hi) * .5f);
  auto scale = (xy(canvas.hi) - xy(canvas.lo) - glm::vec2(96 * u, 108 * u)) / glm::max(hi - lo, glm::vec2(1));
  ui.mapZoom = std::clamp(ui.mapZoom * std::min(scale.x, scale.y), 1.f, 14.f);
}
void mapCanvas(const Type& t, HudUiState& ui, GameSession& s, PlayerController& player, const WorldData& w,
               const WgpuContext& gpu, Rect box, const std::vector<AtlasPlace>& places) {
  auto* dl = ImGui::GetWindowDrawList();
  auto& io = ImGui::GetIO();
  const float u = t.unit;
  auto center = (xy(box.hi) + xy(box.lo)) * .5f, extent = xy(box.hi) - xy(box.lo);
  auto camera = [&] { return atlasCamera(ui, w, box); };
  auto cam = camera();
  ImGui::SetCursorScreenPos(box.lo);
  ImGui::InvisibleButton("##atlas-canvas", im(extent),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  auto mouse = xy(io.MousePos);
  bool pick = hovered && ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(0) && io.MouseDragMaxDistanceSqr[0] < 16;
  bool drop = hovered && ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(1) && io.MouseDragMaxDistanceSqr[1] < 16;
  if (held && ImGui::IsMouseDragging(0, 4)) {
    ui.mapPanWorld += cam.unproject(mouse - xy(io.MouseDelta)) - cam.unproject(mouse);
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  }
  if (held && ui.mapRelief && ImGui::IsMouseDragging(1, 4))
    ui.mapBearing = std::remainder(ui.mapBearing + io.MouseDelta.x * .007f, 6.2831853f);
  if (hovered && io.MouseWheel != 0) {
    auto anchor = cam.unproject(mouse);
    ui.mapZoom = std::clamp(ui.mapZoom * std::pow(1.22f, io.MouseWheel), 1.f, 14.f);
    ui.mapPanWorld += anchor - camera().unproject(mouse);
  }
  ui.mapPanWorld = glm::clamp(ui.mapPanWorld, glm::vec2(w.worldMin), glm::vec2(w.worldMax));
  cam = camera();
  dl->PushClipRect(box.lo, box.hi, true);
  drawSheet(dl, w, gpu, cam, box);
  const auto& route = s.navigationRoute(w, player.position());
  drawRoute(dl, route, cam, 3.8f * u);
  const float radius = 10.3f * u;
  std::vector<Symbol> symbols;
  std::vector<Rect> occupied;
  // Reserve the compass and survey stamp before placing symbols.
  occupied.push_back({box.lo, {box.lo.x + 167 * u, box.lo.y + 46 * u}});
  occupied.push_back({{box.hi.x - 76 * u, box.lo.y}, {box.hi.x, box.lo.y + 79 * u}});
  auto add = [&](const AtlasPlace& p) {
    auto sp = im(cam.project(xz(p.position)));
    sp.y -= radius * 1.45f;
    if (!box.contains(sp, radius + 1)) return;
    Rect hit{{sp.x - radius - 2 * u, sp.y - radius - 2 * u}, {sp.x + radius + 2 * u, sp.y + radius + 2 * u}};
    if (std::any_of(occupied.begin(), occupied.end(), [&](Rect other) { return overlaps(hit, other); })) return;
    symbols.push_back({&p, sp, !route.points.empty() && glm::distance(route.points.back(), xz(p.position)) < 1.f});
    occupied.push_back(hit);
  };
  // Selected and navigated destinations win collisions. Others are always available in the index.
  for (int pass = 0; pass < 3; ++pass)
    for (const auto& p : places) {
      if (!matches(p, ui)) continue;
      int priority = p.id == ui.mapSelection                                                             ? 0
                     : !route.points.empty() && glm::distance(route.points.back(), xz(p.position)) < 1.f ? 1
                                                                                                         : 2;
      if (pass == priority) add(p);
    }
  const auto playerMark = cam.project(xz(player.position()));
  occupied.push_back({im(playerMark - 9.f * u), im(playerMark + 9.f * u)});
  // Keep lettering off the itinerary, particularly the corners where the next turn is.
  for (size_t i = 1; i < route.points.size(); ++i) {
    auto a = cam.project(route.points[i - 1]), b = cam.project(route.points[i]);
    if (glm::distance(a, b) < 30 * u) occupied.push_back({im(glm::min(a, b) - 3.f * u), im(glm::max(a, b) + 3.f * u)});
  }
  auto freeRect = [&](Rect r) {
    return box.contains(r.lo, 3) && box.contains(r.hi, 3) &&
           std::none_of(occupied.begin(), occupied.end(), [&](Rect o) { return overlaps(r, o); });
  };
  for (const auto& sym : symbols)
    if (sym.destination || sym.place->id == ui.mapSelection) {
      auto name = sym.place->name;
      auto ts = t.body->CalcTextSizeA(13 * u, 1e5f, 0, name.data(), name.data() + name.size());
      for (int side : {1, -1}) {
        float x = sym.pos.x + (side > 0 ? radius + 5 * u : -radius - 15 * u - ts.x);
        Rect r{{x, sym.pos.y - 10 * u}, {x + ts.x + 10 * u, sym.pos.y + 10 * u}};
        if (!freeRect(r)) continue;
        dl->AddRectFilled(r.lo, r.hi, paper, 4 * u);
        t.centered(dl, im((xy(r.lo) + xy(r.hi)) * .5f), t.body, 13, orange, name);
        occupied.push_back(r);
        break;
      }
    }
  auto label = [&](glm::vec2 at, const char* name, bool major) {
    ImVec2 sp = im(cam.project(at));
    float size = (major ? 13 : 11) * u;
    ImFont* f = major ? t.heading : t.mono;
    auto ts = f->CalcTextSizeA(size, 1e5f, 0, name);
    for (float dy : {0.f, -20.f, 20.f, -38.f, 38.f}) {
      if (dy != 0 && !major) break;
      ImVec2 c(sp.x, sp.y + dy * u);
      Rect r{{c.x - ts.x * .5f - 3 * u, c.y - size * .5f - 2 * u},
             {c.x + ts.x * .5f + 3 * u, c.y + size * .5f + 2 * u}};
      if (!freeRect(r)) continue;
      occupied.push_back(r);
      dl->AddRectFilled(r.lo, r.hi, major ? IM_COL32(236, 239, 224, 210) : IM_COL32(250, 250, 239, 205), 2 * u);
      t.centered(dl, c, f, size / u, major ? ink : muted, name);
      break;
    }
  };
  static constexpr struct {
    float x, z;
    const char* name;
  } districts[] = {{-140, -760, "VINEWOOD FOOTHILLS"},
                   {365, -605, "NORTH GORGE"},
                   {90, -220, "DOWNTOWN"},
                   {-310, -252, "MIDTOWN"},
                   {-665, 315, "WEST COAST"},
                   {-145, 391, "OLD QUARTER"},
                   {640, 331, "EAST INDUSTRIAL"},
                   {-100, 760, "SOUTH AIRPORT"},
                   {-921, 55, "PACIFIC OCEAN"}};
  for (auto d : districts) label({d.x, d.z}, d.name, true);
  if (ui.mapZoom > 2.1f)
    for (const auto& r : w.surveyRoads)
      if (!r.name.empty() && !r.samples.empty()) label(xz(r.samples[r.samples.size() / 2].pos), r.name.c_str(), false);
  const AtlasPlace* hot = nullptr;
  bool namedPin = false;
  for (const auto& sym : symbols) {
    auto anchor = im(cam.project(xz(sym.place->position)));
    dl->AddLine(sym.pos, anchor, sym.destination ? orange : placeColor(*sym.place), 1.6f * u);
    badge(dl, ui.fonts, sym.pos, radius, *sym.place, sym.destination || sym.place->id == ui.mapSelection);
    namedPin |= sym.destination;
    if (hovered && glm::distance(mouse, xy(sym.pos)) <= radius + 3 * u) hot = sym.place;
  }
  if (!route.points.empty() && !namedPin) pin(dl, im(cam.project(route.points.back())), 8 * u);
  const auto* veh = s.currentVehicle();
  arrow(dl, cam, xz(player.position()), veh ? veh->yawRad : player.yaw(), 9 * u);
  if (pick) ui.mapSelection = hot ? hot->id : PlaceId{};
  if (drop) {
    if (hot) {
      ui.mapSelection = hot->id;
      s.placeMapPin(hot->position, std::string(hot->name));
    } else {
      auto at = cam.unproject(mouse);
      if (at.x >= w.worldMin && at.x <= w.worldMax && at.y >= w.worldMin && at.y <= w.worldMax) {
        int street = -1;
        auto pos = w.atlasGroundAt(at, &street);
        std::string area = street < 0 ? districtLabelAt(at.x, at.y) : w.surveyRoads[street].name;
        s.placeMapPin(pos, area.empty() ? "Dropped pin" : "Pin / " + area);
        ui.mapSelection = {};
      }
    }
  }
  if (hot && !ImGui::IsMouseDragging(0, 4) && !ImGui::IsMouseDragging(1, 4)) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGui::BeginTooltip();
    ImGui::TextUnformatted(hot->name.data(), hot->name.data() + hot->name.size());
    ImGui::TextDisabled("%.*s  /  %s", int(hot->type.size()), hot->type.data(),
                        distanceText(glm::distance(xz(player.position()), xz(hot->position))).c_str());
    ImGui::EndTooltip();
  }
  // Compass and graphic scale are derived from this camera (not a fixed north badge).
  ImVec2 nc(box.hi.x - 37 * u, box.lo.y + 42 * u);
  auto n = glm::normalize(cam.project(ui.mapPanWorld + glm::vec2(0, -10)) - center);
  dl->AddCircleFilled(nc, 23 * u, IM_COL32(250, 249, 242, 235), 40);
  dl->AddCircle(nc, 23 * u, rule, 40, u);
  glm::vec2 side(-n.y, n.x), c = xy(nc);
  dl->AddTriangleFilled(im(c + n * 13.f * u), im(c + side * 4.f * u), im(c - side * 4.f * u), orange);
  dl->AddTriangleFilled(im(c - n * 13.f * u), im(c + side * 4.f * u), im(c - side * 4.f * u), muted);
  t.centered(dl, im(c + n * 29.f * u), t.mono, 11, ink, "N");
  float meters = 1;
  for (float v : {5, 10, 20, 50, 100, 200, 500, 1000})
    if (v * cam.scale < 100 * u) meters = v;
  float sx = box.lo.x + 20 * u, sy = box.hi.y - 17 * u, width = meters * cam.scale;
  dl->AddRectFilled({sx - 6 * u, sy - 20 * u}, {sx + std::max(45 * u, width) + 6 * u, sy + 7 * u},
                    IM_COL32(251, 250, 241, 225), 3 * u);
  t.text(dl, {sx, sy - 18 * u}, t.mono, 11, ink, distanceText(meters));
  dl->AddLine({sx, sy}, {sx + width, sy}, ink, 1.7f * u);
  dl->AddLine({sx, sy - 4 * u}, {sx, sy + 1 * u}, ink, 1.7f * u);
  dl->AddLine({sx + width, sy - 4 * u}, {sx + width, sy + 1 * u}, ink, 1.7f * u);
  if (!route.points.empty() && extent.x > 420 * u) {
    float lx = sx + std::max(45 * u, width) + 22 * u;
    dl->AddRectFilled({lx - 6 * u, sy - 20 * u}, {lx + (route.onNetwork ? 130 : 113) * u, sy + 7 * u},
                      IM_COL32(251, 250, 241, 230), 3 * u);
    auto key = [&](float x, bool dash, const char* label) {
      dl->AddLine({x, sy - 6 * u}, {x + (dash ? 5 : 14) * u, sy - 6 * u}, orange, 2.6f * u);
      if (dash) dl->AddLine({x + 9 * u, sy - 6 * u}, {x + 14 * u, sy - 6 * u}, orange, 2.6f * u);
      t.text(dl, {x + 18 * u, sy - 12 * u}, t.mono, 10.5f, ink, label);
    };
    if (route.onNetwork) {
      key(lx, false, "Road");
      key(lx + 59 * u, true, "Approach");
    } else
      key(lx, true, "Direct bearing");
  }
  ImVec2 stamp(box.lo.x + 15 * u, box.lo.y + 15 * u);
  dl->AddRectFilled(stamp, {stamp.x + 146 * u, stamp.y + 25 * u}, IM_COL32(249, 248, 241, 234), 4 * u);
  dl->AddCircleFilled({stamp.x + 12 * u, stamp.y + 12.5f * u}, 3 * u, teal);
  t.text(dl, {stamp.x + 21 * u, stamp.y + 6 * u}, t.mono, 11, ink,
         ui.mapRelief ? "SURVEY  /  RELIEF" : "SURVEY  /  PLAN");
  dl->PopClipRect();
}

void directory(const Type& t, HudUiState& ui, GameSession& s, PlayerController& player, const WorldData& w,
               AudioEngine* audio, Rect box, Rect canvas, const std::vector<AtlasPlace>& places) {
  const float u = t.unit;
  ImGui::SetCursorScreenPos(box.lo);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(17 * u, 14 * u));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(5 * u, 6 * u));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8 * u, 6 * u));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, paper);
  ImGui::PushStyleColor(ImGuiCol_Text, ink);
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, muted);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(230, 234, 225, 255));
  ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(224, 231, 222, 255));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(202, 218, 208, 255));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(182, 204, 194, 255));
  ImGui::PushStyleColor(ImGuiCol_Separator, rule);
  ImGui::BeginChild("##AtlasDirectory", im(xy(box.hi) - xy(box.lo)), ImGuiChildFlags_AlwaysUseWindowPadding);
  auto micro = [&](const char* s) {
    ImGui::PushFont(t.mono, 10.5f * u);
    ImGui::TextDisabled("%s", s);
    ImGui::PopFont();
  };
  ImGui::PushFont(t.body, 14 * u);
  micro("01   /   NAVIGATION");
  auto& route = s.navigationRoute(w, player.position());
  ImGui::PushFont(t.heading, 20 * u);
  if (s.hasGpsWaypoint())
    ImGui::TextWrapped("%s", s.gpsLabel().c_str());
  else
    ImGui::TextUnformatted("No destination");
  ImGui::PopFont();
  if (s.hasGpsWaypoint()) {
    ImGui::PushFont(t.mono, 12 * u);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(orange), "%s   /   %s", distanceText(route.distanceM).c_str(),
                       route.onNetwork ? "ROAD ROUTE" : "DIRECT");
    ImGui::PopFont();
    ImGui::TextWrapped("%s", guidance(route, w).c_str());
    if (ImGui::SmallButton("Fit route")) fitRoute(ui, w, canvas, route, u);
    ImGui::SameLine();
    if (s.hasMapPin() || !s.objectiveNavigation()) {
      if (ImGui::SmallButton("Clear waypoint")) s.clearMapPin();
    } else
      ImGui::TextDisabled("Objective");
  } else
    ImGui::TextWrapped("Right-click the chart to drop a pin, or choose a place below.");
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  auto sel = std::find_if(places.begin(), places.end(), [&](const auto& p) { return p.id == ui.mapSelection; });
  if (sel != places.end() && matches(*sel, ui)) {
    micro("SELECTED PLACE");
    placeDetails(*sel, ui, s, player, w, audio, u);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
  }
  micro("02   /   LOCATION INDEX");
  ImGui::PushFont(t.heading, 27 * u);
  ImGui::TextUnformatted("Places");
  ImGui::PopFont();
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##PlaceSearch", "Find a place or district...", ui.mapSearch, sizeof ui.mapSearch);
  const char* filters[] = {"All", "Places", "Activity", "Story"};
  for (int i = 0; i < 4; ++i) {
    if (i) ImGui::SameLine(0, 3 * u);
    bool active = ui.mapFilter == PlaceGroup(i);
    if (active) {
      ImGui::PushStyleColor(ImGuiCol_Button, teal);
      ImGui::PushStyleColor(ImGuiCol_Text, paper);
    }
    if (ImGui::SmallButton(filters[i])) ui.mapFilter = PlaceGroup(i);
    if (active) ImGui::PopStyleColor(2);
  }
  size_t count = std::count_if(places.begin(), places.end(), [&](const auto& p) { return matches(p, ui); });
  ImGui::PushFont(t.mono, 10 * u);
  ImGui::TextDisabled("%02zu MATCHING PLACES", count);
  ImGui::PopFont();
  ImGui::BeginChild("##PlaceList", {0, std::max(114 * u, ImGui::GetContentRegionAvail().y)});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
  for (const auto& place : places) {
    if (!matches(place, ui)) continue;
    ImGui::PushID(int(place.id.source));
    ImGui::PushID(place.id.index);
    auto tl = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    bool clicked = ImGui::InvisibleButton("Place", {width, 46 * u}, ImGuiButtonFlags_EnableNav);
    if (ImGui::IsItemVisible()) {
      auto* dl = ImGui::GetWindowDrawList();
      bool active = ui.mapSelection == place.id;
      if (ImGui::IsItemHovered() || ImGui::IsItemFocused() || active)
        dl->AddRectFilled(tl, {tl.x + width, tl.y + 46 * u}, IM_COL32(227, 234, 223, 255), 4 * u);
      badge(dl, ui.fonts, {tl.x + 15 * u, tl.y + 22 * u}, 11 * u, place, active);
      dl->PushClipRect({tl.x + 34 * u, tl.y}, {tl.x + width - 1, tl.y + 46 * u}, true);
      t.text(dl, {tl.x + 34 * u, tl.y + 6 * u}, t.body, 15, ink, place.name);
      t.text(dl, {tl.x + 34 * u, tl.y + 25 * u}, t.mono, 10.5f, muted, place.type);
      dl->PopClipRect();
      dl->AddLine({tl.x + 34 * u, tl.y + 45 * u}, {tl.x + width, tl.y + 45 * u}, rule);
    }
    if (clicked) {
      ui.mapSelection = place.id;
      ui.mapPanWorld = xz(place.position);
      ui.mapZoom = std::max(2.8f, ui.mapZoom);
    }
    ImGui::PopID();
    ImGui::PopID();
  }
  if (!count) ImGui::TextWrapped("No places match. Try another name or choose All.");
  ImGui::PopStyleVar();
  ImGui::EndChild();
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::PopStyleColor(8);
  ImGui::PopStyleVar(3);
}
}  // namespace

void drawWestgateFullMapModal(HudUiState& ui, GameSession& session, PlayerController& player, const WorldData& w,
                              const WgpuContext& gpu, AudioEngine* audio, float) {
  using namespace atlas;
  auto vp = ImGui::GetMainViewport();
  auto o = vp->Pos, sz = vp->Size;
  float u = std::clamp(std::min(sz.x / 1180.f, sz.y / 740.f), .74f, 1.5f);
  Type t{ui.fonts.body, ui.fonts.mono, ui.fonts.heading, u};
  ImGui::SetNextWindowPos(o);
  ImGui::SetNextWindowSize(sz);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ink);
  ImGui::Begin("Westgate city atlas###WestgateAtlas", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoScrollWithMouse);
  auto* dl = ImGui::GetWindowDrawList();
  float right = o.x + sz.x, bottom = o.y + sz.y;
  float top = o.y + 72 * u, foot = bottom - 38 * u, aside = right - std::clamp(sz.x * .255f, 264 * u, 345 * u);
  ImVec2 c(o.x + 36 * u, o.y + 36 * u);
  dl->AddRectFilled({c.x - 19 * u, c.y - 19 * u}, {c.x + 19 * u, c.y + 19 * u}, IM_COL32(188, 222, 191, 255), 8 * u);
  dl->AddTriangleFilled({c.x + 10 * u, c.y - 11 * u}, {c.x + 3 * u, c.y + 11 * u}, {c.x - 1 * u, c.y + 1 * u}, ink);
  dl->AddTriangleFilled({c.x + 10 * u, c.y - 11 * u}, {c.x - 1 * u, c.y + 1 * u}, {c.x - 12 * u, c.y - 2 * u}, teal);
  t.text(dl, {o.x + 66 * u, o.y + 13 * u}, t.mono, 10, IM_COL32(187, 217, 203, 255), "FIELD ATLAS    /    WB-01");
  t.text(dl, {o.x + 65 * u, o.y + 26 * u}, t.heading, 30, paper, "Westgate Bay");
  float bx = right - 264 * u, by = o.y + 20 * u;
  if (control(t, "2D plan", {{bx, by}, {bx + 70 * u, by + 32 * u}}, "2D  Plan", !ui.mapRelief, true))
    ui.mapRelief = false;
  if (control(t, "3D relief", {{bx + 73 * u, by}, {bx + 152 * u, by + 32 * u}}, "3D  Relief", ui.mapRelief, true))
    ui.mapRelief = true;
  if (control(t, "Close atlas", {{right - 95 * u, by}, {right - 15 * u, by + 32 * u}}, "Close  [M]", false, true))
    closeMap(ui, session);
  Rect canvas{{o.x, top}, {aside, foot}};
  auto places = atlasPlaces(w, session);
  mapCanvas(t, ui, session, player, w, gpu, canvas, places);
  directory(t, ui, session, player, w, audio, {{aside, top}, {right, bottom}}, canvas, places);
  dl->AddLine({aside, top}, {aside, bottom}, rule, 1.3f * u);
  // Navigation tools live outside the pickable canvas.
  float fy = foot + 5 * u;
  auto tool = [&](const char* id, float x, float width, std::string_view text) {
    return control(t, id, {{x, fy}, {x + width * u, fy + 27 * u}}, text, false, true);
  };
  if (tool("Zoom out", o.x + 8 * u, 29, "-")) ui.mapZoom = std::max(1.f, ui.mapZoom / 1.3f);
  if (tool("Zoom in", o.x + 40 * u, 29, "+")) ui.mapZoom = std::min(14.f, ui.mapZoom * 1.3f);
  if (tool("Center", o.x + 76 * u, 76, "Center  C")) {
    ui.mapPanWorld = xz(player.position());
    ui.mapZoom = std::max(2.8f, ui.mapZoom);
  }
  if (tool("Fit", o.x + 155 * u, 56, "Fit  R")) {
    ui.mapPanWorld = glm::vec2((w.worldMin + w.worldMax) * .5f);
    ui.mapZoom = 1;
  }
  dl->PushClipRect({o.x + 220 * u, foot}, {aside - 5 * u, bottom}, true);
  t.text(dl, {o.x + 222 * u, foot + 12 * u}, t.mono, 10.5f, IM_COL32(192, 211, 207, 255),
         ui.mapRelief ? "DRAG  Pan    WHEEL  Zoom    RMB  Pin    RMB+DRAG  Orbit"
                      : "DRAG  Pan    WHEEL  Zoom    CLICK  Inspect    RMB  Pin");
  dl->PopClipRect();
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
}
}  // namespace westgate
