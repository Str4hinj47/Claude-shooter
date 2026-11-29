#pragma once
#include "westgate/GameHud.hpp"

namespace westgate::atlas {
inline constexpr ImU32 ink = IM_COL32(27, 48, 52, 255), muted = IM_COL32(82, 102, 103, 255),
                       paper = IM_COL32(249, 248, 241, 255), teal = IM_COL32(27, 103, 99, 255),
                       orange = IM_COL32(194, 72, 36, 255), rule = IM_COL32(197, 204, 196, 255);
inline ImVec2 im(glm::vec2 p) { return {p.x, p.y}; }
inline glm::vec2 xy(ImVec2 p) { return {p.x, p.y}; }
inline glm::vec2 xz(glm::vec3 p) { return {p.x, p.z}; }
struct Rect {
  ImVec2 lo, hi;
  bool contains(ImVec2 p, float inset = 0) const {
    return p.x >= lo.x + inset && p.y >= lo.y + inset && p.x <= hi.x - inset && p.y <= hi.y - inset;
  }
};
void drawSheet(ImDrawList*, const WorldData&, const WgpuContext&, const AtlasProjection&, Rect);
void drawRoute(ImDrawList*, const GpsRoute&, const AtlasProjection&, float weight);
ImU32 placeColor(const AtlasPlace& p);
void badge(ImDrawList*, const UiFontSet&, ImVec2 center, float radius, const AtlasPlace&, bool selected = false);
void arrow(ImDrawList*, const AtlasProjection&, glm::vec2 pos, float yaw, float size);
void pin(ImDrawList*, ImVec2 pos, float size);
std::string distanceText(float meters);
std::string guidance(const GpsRoute&, const WorldData&);
}  // namespace westgate::atlas
