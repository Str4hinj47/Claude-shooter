#pragma once

#include <array>
#include <cmath>
#include <glm/vec2.hpp>

namespace westgate {

// Survey geometry, not render or collision boxes. Corners wind clockwise in XZ;
// heights are relative to the flattened terrain sheet, in metres.
struct MapBuilding {
  std::array<glm::vec2, 4> corners;
  glm::vec2 center;
  float base, height, roofRise;
};

// Orthographic camera. The ground inverse is shared by picks, pan and cursor zoom.
// Bearing 0 = north up (-Z); pitch measures tilt away from a vertical view.
struct AtlasProjection {
  glm::vec2 focus, origin, right, down;
  float scale, squash, lift;
  AtlasProjection(glm::vec2 focusXZ, glm::vec2 screenCenter, float pixelsPerMeter, float bearing, float tilt)
      : focus(focusXZ),
        origin(screenCenter),
        right(std::cos(bearing), -std::sin(bearing)),
        down(std::sin(bearing), std::cos(bearing)),
        scale(pixelsPerMeter),
        squash(std::cos(tilt)),
        lift(std::sin(tilt)) {}

  glm::vec2 project(glm::vec2 xz, float height = 0) const {
    const auto d = xz - focus;
    return origin +
           scale * glm::vec2(d.x * right.x + d.y * right.y, (d.x * down.x + d.y * down.y) * squash - height * lift);
  }
  glm::vec2 unproject(glm::vec2 screen) const {
    const auto d = (screen - origin) / scale;
    return focus + right * d.x + down * (d.y / squash);
  }
};

}  // namespace westgate
