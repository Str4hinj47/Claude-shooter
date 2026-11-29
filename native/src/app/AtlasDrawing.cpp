#include "AtlasDrawing.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace westgate {
namespace {
// Only the continuous hydrography/contours are raster. Roads, extrusions,
// symbols and the route remain vector-sharp all the way down to a single lot.
struct RoadStroke {
  std::vector<glm::vec2> path;
  glm::vec2 lo{1e8f}, hi{-1e8f};
  float width = 0;
  bool freeway = false, bridge = false;
};
// Simplify only the ink, never the navigation network. Maximum error is
// 25 cm in world space, including at the closest lot-level zoom.
RoadStroke surveyStroke(const RoadSegmentData& road) {
  RoadStroke out;
  out.width = road.width;
  out.freeway = road.tier == "freeway";
  out.bridge = road.isBridge;
  std::vector<glm::vec2> pts;
  for (const auto& s : road.samples) {
    glm::vec2 p(s.pos.x, s.pos.z);
    pts.push_back(p);
    out.lo = glm::min(out.lo, p);
    out.hi = glm::max(out.hi, p);
  }
  out.lo -= road.width;
  out.hi += road.width;
  if (pts.size() < 2) return out;
  std::vector<std::pair<size_t, size_t>> stack{{0, pts.size() - 1}};
  std::vector<bool> keep(pts.size());
  keep.front() = keep.back() = true;
  while (!stack.empty()) {
    auto [a, b] = stack.back();
    stack.pop_back();
    auto d = pts[b] - pts[a];
    float d2 = std::max(.0001f, glm::dot(d, d));
    float error = .25f * .25f;
    size_t split = a;
    for (size_t i = a + 1; i < b; ++i) {
      auto v = pts[i] - pts[a];
      auto off = v - d * std::clamp(glm::dot(v, d) / d2, 0.f, 1.f);
      float sq = glm::dot(off, off);
      if (sq > error) {
        error = sq;
        split = i;
      }
    }
    if (split != a) {
      keep[split] = true;
      stack.emplace_back(a, split);
      stack.emplace_back(split, b);
    }
  }
  for (size_t i = 0; i < pts.size(); ++i)
    if (keep[i]) out.path.push_back(pts[i]);
  return out;
}
struct SurveyTexture {
  const WgpuContext* gpu{};
  const WorldData* world{};
  WGPUTexture texture{};
  WGPUTextureView view{};
  std::vector<RoadStroke> strokes;
} sheet;

void ensureSheet(const WorldData& w, const WgpuContext& gpu) {
  if (sheet.gpu == &gpu && sheet.world == &w) return;
  shutdownWestgateMapAtlas();
  sheet.world = &w;
  sheet.gpu = &gpu;
  for (const auto& r : w.surveyRoads) sheet.strokes.push_back(surveyStroke(r));
  if (!gpu.device()) return;
  constexpr unsigned n = 1024;
  const float step = (w.worldMax - w.worldMin) / n;
  std::vector<float> h((n + 1) * (n + 1));
  for (unsigned y = 0; y <= n; ++y)
    for (unsigned x = 0; x <= n; ++x)
      h[y * (n + 1) + x] = w.heightfield.sampleHeight(w.worldMin + x * step, w.worldMin + y * step);
  std::vector<uint8_t> rgba(n * n * 4, 255);
  for (unsigned y = 0; y < n; ++y)
    for (unsigned x = 0; x < n; ++x) {
      const auto i = y * (n + 1) + x;
      float v = h[i], dx = h[i + 1] - v, dz = h[i + n + 1] - v;
      glm::vec3 color;
      if (v <= .06f) {
        color = glm::mix(glm::vec3(196, 217, 208), glm::vec3(160, 195, 195), std::clamp(-v / 9.f, 0.f, 1.f));
        if (std::floor(v / 3) != std::floor((v + dx) / 3) || std::floor(v / 3) != std::floor((v + dz) / 3)) color -= 5;
      } else {
        color = glm::mix(glm::vec3(225, 228, 215), glm::vec3(197, 209, 189), std::clamp(v / 82.f, 0.f, 1.f));
        color += std::clamp((-dx - .8f * dz) / step * 9.f, -9.f, 8.f);
        if (std::floor(v / 6) != std::floor((v + dx) / 6) || std::floor(v / 6) != std::floor((v + dz) / 6)) color -= 9;
        if (v < 1.55f) color = glm::vec3(233, 228, 207);
      }
      auto k = 4 * (y * n + x);
      for (int c = 0; c < 3; ++c) rgba[k + c] = uint8_t(color[c]);
    }
  WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
  desc.dimension = WGPUTextureDimension_2D;
  desc.size = {n, n, 1};
  desc.mipLevelCount = 1;
  desc.sampleCount = 1;
  desc.format = WGPUTextureFormat_RGBA8Unorm;
  desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
  sheet.texture = wgpuDeviceCreateTexture(gpu.device(), &desc);
  if (!sheet.texture) return;
  WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  dst.texture = sheet.texture;
  WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
  layout.bytesPerRow = n * 4;
  layout.rowsPerImage = n;
  wgpuQueueWriteTexture(gpu.queue(), &dst, rgba.data(), rgba.size(), &layout, &desc.size);
  sheet.view = wgpuTextureCreateView(sheet.texture, nullptr);
}
}  // namespace
void shutdownWestgateMapAtlas() {
  if (sheet.view) wgpuTextureViewRelease(sheet.view);
  if (sheet.texture) wgpuTextureRelease(sheet.texture);
  sheet = {};
}

namespace atlas {
void drawSheet(ImDrawList* dl, const WorldData& w, const WgpuContext& gpu, const AtlasProjection& cam, Rect clip) {
  ensureSheet(w, gpu);
  auto p = [&](glm::vec2 pos, float y = 0) { return im(cam.project(pos, y)); };
  dl->AddRectFilled(clip.lo, clip.hi, IM_COL32(204, 215, 207, 255));
  float a = w.worldMin, b = w.worldMax;
  if (sheet.view) dl->AddImageQuad((ImTextureID)(intptr_t)sheet.view, p({a, a}), p({b, a}), p({b, b}), p({a, b}));
  for (float k = std::ceil(a / 200) * 200; k <= b; k += 200) {
    dl->AddLine(p({k, a}), p({k, b}), IM_COL32(57, 87, 82, 19));
    dl->AddLine(p({a, k}), p({b, k}), IM_COL32(57, 87, 82, 19));
  }
  // A street casing under a continuous light carriageway keeps at-grade
  // intersections open. Bridge decks are painted last in both passes.
  glm::vec2 lo = cam.unproject(xy(clip.lo)), hi = lo;
  for (ImVec2 corner : {clip.hi, ImVec2(clip.lo.x, clip.hi.y), ImVec2(clip.hi.x, clip.lo.y)}) {
    auto v = cam.unproject(xy(corner));
    lo = glm::min(lo, v);
    hi = glm::max(hi, v);
  }
  std::vector<ImVec2> pts;
  for (int bridge = 0; bridge <= 1; ++bridge)
    for (int pass = 0; pass < 2; ++pass)
      for (const auto& r : sheet.strokes) {
        if (r.bridge != bool(bridge) || r.path.size() < 2 || r.hi.x < lo.x || r.hi.y < lo.y || r.lo.x > hi.x ||
            r.lo.y > hi.y)
          continue;
        float width = std::max(1.3f, r.width * cam.scale * (.5f + .5f * cam.squash));
        pts.clear();
        for (auto xz : r.path) pts.push_back(p(xz));
        ImU32 col = pass == 0 ? IM_COL32(155, 167, 157, 255)
                              : (r.freeway ? IM_COL32(251, 239, 205, 255) : IM_COL32(252, 251, 243, 255));
        dl->AddPolyline(pts.data(), int(pts.size()), col, ImDrawFlags_None, width + (pass ? 0.f : 1.5f));
      }
  struct Visible {
    const MapBuilding* building;
    float depth;
  };
  std::vector<Visible> visible;
  for (const auto& m : w.mapBuildings) {
    const auto mid = cam.project(m.center, m.base);
    const float radius = cam.scale * glm::distance(m.corners[0], m.center) + 1;
    if (mid.x + radius < clip.lo.x || mid.x - radius > clip.hi.x || mid.y + radius < clip.lo.y ||
        mid.y - radius - (m.height + m.roofRise) * cam.lift * cam.scale > clip.hi.y)
      continue;
    visible.push_back({&m, glm::dot(m.center, cam.down)});
  }
  const bool relief = cam.lift > .001f;
  if (relief)
    std::sort(visible.begin(), visible.end(), [](const Visible& a, const Visible& b) {
      return a.depth == b.depth ? a.building->base < b.building->base : a.depth < b.depth;
    });
  constexpr auto roof = IM_COL32(155, 173, 174, 255);  // one mineral-slate material throughout the city
  for (const auto& v : visible) {
    const auto& m = *v.building;
    ImVec2 foot[4], top[4];
    for (int i = 0; i < 4; ++i) {
      foot[i] = p(m.corners[i], m.base);
      top[i] = p(m.corners[i], m.base + m.height);
    }
    if (relief)
      for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        if (top[j].x >= top[i].x) continue;
        const auto edge = glm::normalize(m.corners[j] - m.corners[i]);
        const float l = std::clamp(.5f + .45f * edge.y - .24f * edge.x, 0.f, 1.f);
        dl->AddQuadFilled(top[j], top[i], foot[i], foot[j],
                          IM_COL32(int(90 + 35 * l), int(111 + 32 * l), int(116 + 30 * l), 255));
      }
    if (!relief || m.roofRise == 0) {
      dl->AddConvexPolyFilled(top, 4, roof);
      if (cam.scale > .48f) dl->AddPolyline(top, 4, IM_COL32(87, 111, 114, 125), ImDrawFlags_Closed, .75f);
    } else {
      const ImVec2 left = p((m.corners[0] + m.corners[3]) * .5f, m.base + m.height + m.roofRise);
      const ImVec2 right = p((m.corners[1] + m.corners[2]) * .5f, m.base + m.height + m.roofRise);
      auto face = [&](const ImVec2* vs, int n, ImU32 c) {
        if ((vs[1].x - vs[0].x) * (vs[2].y - vs[0].y) > (vs[1].y - vs[0].y) * (vs[2].x - vs[0].x))
          dl->AddConvexPolyFilled(vs, n, c);
      };
      const ImVec2 front[] = {left, right, top[2], top[3]}, back[] = {top[0], top[1], right, left};
      const ImVec2 endA[] = {top[0], left, top[3]}, endB[] = {top[1], top[2], right};
      face(endA, 3, IM_COL32(122, 143, 147, 255));
      face(endB, 3, IM_COL32(122, 143, 147, 255));
      face(front, 4, roof);
      face(back, 4, IM_COL32(141, 160, 164, 255));
    }
  }
}
void drawRoute(ImDrawList* dl, const GpsRoute& route, const AtlasProjection& cam, float weight) {
  // Solid streets, dashed off-network legs: never imply a through road across a building or bay.
  std::vector<ImVec2> line;
  for (size_t i = 0; i < route.streets.size();) {
    const bool road = route.streets[i] >= 0;
    line.clear();
    line.push_back(im(cam.project(route.points[i])));
    do {
      line.push_back(im(cam.project(route.points[++i])));
    } while (i < route.streets.size() && (route.streets[i] >= 0) == road);
    if (road) {
      dl->AddPolyline(line.data(), int(line.size()), paper, ImDrawFlags_None, weight + 2.6f);
      dl->AddPolyline(line.data(), int(line.size()), orange, ImDrawFlags_None, weight);
    } else
      for (size_t j = 1; j < line.size(); ++j) {
        auto a = xy(line[j - 1]), b = xy(line[j]);
        float len = glm::distance(a, b);
        for (float t = 0; t < len; t += weight * 3) {
          auto l = im(glm::mix(a, b, t / len)), r = im(glm::mix(a, b, std::min(len, t + weight * 1.65f) / len));
          dl->AddLine(l, r, paper, weight + 1.6f);
          dl->AddLine(l, r, orange, weight * .8f);
        }
      }
  }
}
ImU32 placeColor(const AtlasPlace& p) {
  if (p.group == PlaceGroup::Story) return IM_COL32(108, 80, 116, 255);
  if (p.group == PlaceGroup::Activities) return IM_COL32(145, 91, 46, 255);
  return p.id.source == PlaceSource::Shop ? IM_COL32(65, 91, 108, 255) : teal;
}
void badge(ImDrawList* dl, const UiFontSet& f, ImVec2 c, float r, const AtlasPlace& p, bool selected) {
  dl->AddCircleFilled({c.x, c.y + 1.5f}, r + 1, IM_COL32(28, 52, 55, 53), 20);
  dl->AddCircleFilled(c, r + 1.2f, paper, 20);
  dl->AddCircleFilled(c, r, selected ? orange : placeColor(p), 20);
  if (selected) dl->AddCircle(c, r + 3.4f, orange, 24, 1.7f);
  float size = r * 1.53f;
  if (f.atlasSymbols)
    dl->AddText(f.atlasSymbols, size, {c.x - size * .5f, c.y - size * .5f}, paper, p.symbol);
  else
    dl->AddCircle(c, r * .45f, paper, 12, 1.5f);
}
void pin(ImDrawList* dl, ImVec2 p, float r) {
  const ImVec2 c(p.x, p.y - r * 1.75f);
  dl->AddCircleFilled(p, r * .46f, paper);
  dl->AddCircleFilled(p, r * .26f, orange);
  dl->AddTriangleFilled({c.x - r * .85f, c.y + r * .35f}, {c.x + r * .85f, c.y + r * .35f}, p, orange);
  dl->AddCircleFilled(c, r, orange, 20);
  dl->AddCircleFilled(c, r * .40f, paper, 16);
}
void arrow(ImDrawList* dl, const AtlasProjection& cam, glm::vec2 pos, float yaw, float size) {
  auto c = cam.project(pos);
  auto d = glm::normalize(cam.project(pos + glm::vec2(std::sin(yaw), std::cos(yaw)) * 16.f) - c);
  glm::vec2 right(-d.y, d.x);
  dl->AddCircleFilled(im(c), size * 1.45f, IM_COL32(36, 95, 151, 34), 24);
  auto a = im(c + d * size), b = im(c - d * size * .65f + right * size * .64f),
       e = im(c - d * size * .65f - right * size * .64f);
  dl->AddTriangleFilled(a, b, e, IM_COL32(34, 86, 146, 255));
  dl->AddTriangle(a, b, e, paper, 1.8f);
}
std::string distanceText(float m) {
  char b[32];
  if (m >= 1000)
    std::snprintf(b, sizeof b, "%.2f km", m / 1000.f);
  else
    std::snprintf(b, sizeof b, "%.0f m", m);
  return b;
}
std::string guidance(const GpsRoute& r, const WorldData& w) {
  if (!r.onNetwork) return "Direct bearing";
  int street = -1;
  float traveled = 0;
  for (size_t i = 0; i < r.streets.size(); ++i) {
    const int next = r.streets[i];
    if (next >= 0 && next != street) {
      const auto& name = w.surveyRoads[next].name;
      if (street == -1 && traveled > 9) return "Join " + name + " in " + distanceText(traveled);
      if (street != -1 && i > 0) {
        // Look a few samples back (junction transfer legs can be centimetres long).
        size_t j = i - 1;
        while (j > 0 && glm::distance(r.points[i], r.points[j]) < 7) --j;
        const auto a = glm::normalize(r.points[i] - r.points[j]), b = glm::normalize(r.points[i + 1] - r.points[i]);
        const float turn = a.x * b.y - a.y * b.x;
        return std::string(turn > .32f    ? "Right onto "
                           : turn < -.32f ? "Left onto "
                                          : "Continue onto ") +
               name + " in " + distanceText(traveled);
      }
      street = next;
    }
    traveled += glm::distance(r.points[i], r.points[i + 1]);
  }
  return street >= 0 ? "Follow " + w.surveyRoads[street].name : "Direct bearing";
}
}  // namespace atlas
}  // namespace westgate
