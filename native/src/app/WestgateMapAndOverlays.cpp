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

constexpr float kAtlasWorldMin = -1300.0f;
constexpr float kAtlasWorldMax = 1300.0f;
constexpr float kAtlasWorldSpan = kAtlasWorldMax - kAtlasWorldMin; // 2600m
constexpr uint32_t kAtlasTexSize = 1024;
constexpr float kPi = 3.14159265359f;

struct MapAtlasGpu {
  WGPUTexture texture = nullptr;
  WGPUTextureView view = nullptr;
  WgpuContext const* ownerCtx = nullptr;
  bool ready = false;
};

MapAtlasGpu gMapAtlas{};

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

void stampDiscRgba(std::vector<uint8_t>& px, int sz, int cx, int cy, int rad, uint8_t r, uint8_t g, uint8_t b, float alpha = 1.0f) {
  const int r2 = rad * rad;
  const int y0 = std::max(0, cy - rad);
  const int y1 = std::min(sz - 1, cy + rad);
  const int x0 = std::max(0, cx - rad);
  const int x1 = std::min(sz - 1, cx + rad);
  for (int y = y0; y <= y1; ++y) {
    const int dy = y - cy;
    for (int x = x0; x <= x1; ++x) {
      const int dx = x - cx;
      if (dx * dx + dy * dy > r2) continue;
      const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(sz) + static_cast<size_t>(x)) * 4u;
      px[idx + 0] = static_cast<uint8_t>(px[idx + 0] * (1.0f - alpha) + r * alpha);
      px[idx + 1] = static_cast<uint8_t>(px[idx + 1] * (1.0f - alpha) + g * alpha);
      px[idx + 2] = static_cast<uint8_t>(px[idx + 2] * (1.0f - alpha) + b * alpha);
    }
  }
}

void ensureMapAtlas(const WgpuContext& gpu, const WorldData& world) {
  if (gMapAtlas.ready && gMapAtlas.ownerCtx == &gpu && gMapAtlas.view != nullptr) return;
  shutdownWestgateMapAtlas();
  if (!gpu.device() || !gpu.queue()) return;

  const int sz = static_cast<int>(kAtlasTexSize);
  const float step = kAtlasWorldSpan / static_cast<float>(sz);
  std::vector<float> hGrid(static_cast<size_t>(sz + 1) * static_cast<size_t>(sz + 1), 0.0f);
  for (int py = 0; py <= sz; ++py) {
    const float wz = kAtlasWorldMin + static_cast<float>(py) * step;
    const size_t row = static_cast<size_t>(py) * static_cast<size_t>(sz + 1);
    for (int pxI = 0; pxI <= sz; ++pxI) {
      const float wx = kAtlasWorldMin + static_cast<float>(pxI) * step;
      hGrid[row + static_cast<size_t>(pxI)] = world.heightfield.sampleHeight(wx, wz);
    }
  }

  std::vector<uint8_t> rgba(static_cast<size_t>(sz) * static_cast<size_t>(sz) * 4u, 255u);
  for (int py = 0; py < sz; ++py) {
    const float wz = kAtlasWorldMin + (static_cast<float>(py) + 0.5f) * step;
    const size_t row = static_cast<size_t>(py) * static_cast<size_t>(sz + 1);
    const size_t nextRow = static_cast<size_t>(py + 1) * static_cast<size_t>(sz + 1);
    for (int pxI = 0; pxI < sz; ++pxI) {
      const float wx = kAtlasWorldMin + (static_cast<float>(pxI) + 0.5f) * step;
      const float h = hGrid[row + static_cast<size_t>(pxI)];
      const float hx = hGrid[row + static_cast<size_t>(pxI + 1)];
      const float hz = hGrid[nextRow + static_cast<size_t>(pxI)];

      int r = 28, g = 34, b = 29;
      if (h <= 0.04f) {
        // Bathymetric ocean / harbor / river / canal depth shading (WestgateFullMap.tsx exact formula)
        const float depth = std::clamp(-h / 8.5f, 0.0f, 1.0f);
        const float shelf = std::exp(-std::max(0.0f, -h) * 0.55f);
        r = static_cast<int>(std::round(11.0f + shelf * 14.0f - depth * 4.0f));
        g = static_cast<int>(std::round(28.0f + shelf * 28.0f - depth * 12.0f));
        b = static_cast<int>(std::round(44.0f + shelf * 30.0f - depth * 12.0f));
        if (h > -0.45f) {
          r += 14; g += 24; b += 26;
        }
      } else {
        const float dhdx = (hx - h) / step;
        const float dhdz = (hz - h) / step;
        const float shade = std::clamp((-dhdx * 0.65f - dhdz * 0.65f) * 1.45f, -0.32f, 0.36f);

        if (h < 1.85f && (wx < -610.0f || wz > 960.0f)) {
          r = 96; g = 90; b = 72; // Del Sol coastal sandy beach
        } else if (wz > 650.0f && wx > -440.0f && wx < 220.0f) {
          r = 38; g = 42; b = 48; // South Airport tarmac
        } else if (wx > 380.0f && wz > -360.0f && wz < 960.0f) {
          r = 43; g = 46; b = 50; // East Industrial & Seaport yards
        } else if (wx > -450.0f && wx < 310.0f && wz > -440.0f && wz < 170.0f) {
          r = 40; g = 44; b = 49; // Downtown & Midtown urban core
        } else if (wx > -220.0f && wx < 20.0f && wz > 280.0f && wz < 460.0f) {
          r = 34; g = 56; b = 36; // Old Quarter Central Park
        } else {
          const float elevT = std::clamp((h - 2.0f) / 68.0f, 0.0f, 1.0f);
          r = static_cast<int>(31.0f + elevT * 26.0f);
          g = static_cast<int>(47.0f + elevT * 18.0f);
          b = static_cast<int>(34.0f + elevT * 14.0f);
        }

        r = static_cast<int>(std::round(static_cast<float>(r) * (1.0f + shade)));
        g = static_cast<int>(std::round(static_cast<float>(g) * (1.0f + shade)));
        b = static_cast<int>(std::round(static_cast<float>(b) * (1.0f + shade)));

        // Crisp topographic contour lines every 8m (major every 32m)
        const int band8 = static_cast<int>(std::floor(h / 8.0f));
        if (band8 != static_cast<int>(std::floor(hx / 8.0f)) || band8 != static_cast<int>(std::floor(hz / 8.0f))) {
          const bool major32 = (band8 % 4 == 0);
          const float boost = major32 ? 22.0f : 10.0f;
          r += static_cast<int>(boost); g += static_cast<int>(boost); b += static_cast<int>(boost * 0.85f);
        }
      }

      const size_t outIdx = (static_cast<size_t>(py) * static_cast<size_t>(sz) + static_cast<size_t>(pxI)) * 4u;
      rgba[outIdx + 0] = static_cast<uint8_t>(std::clamp(r, 0, 255));
      rgba[outIdx + 1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
      rgba[outIdx + 2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
      rgba[outIdx + 3] = 255u;
    }
  }

  // Bake rotated building footprints onto satellite atlas
  for (const auto& gb : world.grammarBuildings) {
    const float cosY = std::cos(gb.yaw);
    const float sinY = std::sin(gb.yaw);
    const float hw = gb.w * 0.5f;
    const float hd = gb.d * 0.5f;
    const float boundR = std::sqrt(hw * hw + hd * hd);
    const int x0 = std::max(0, static_cast<int>((gb.pos.x - boundR - kAtlasWorldMin) / step));
    const int x1 = std::min(sz - 1, static_cast<int>((gb.pos.x + boundR - kAtlasWorldMin) / step));
    const int y0 = std::max(0, static_cast<int>((gb.pos.z - boundR - kAtlasWorldMin) / step));
    const int y1 = std::min(sz - 1, static_cast<int>((gb.pos.z + boundR - kAtlasWorldMin) / step));
    const bool tall = gb.h > 36.0f;
    const uint8_t br = tall ? 76 : 64;
    const uint8_t bg = tall ? 86 : 71;
    const uint8_t bb = tall ? 102 : 82;
    for (int py = y0; py <= y1; ++py) {
      const float wz = kAtlasWorldMin + (static_cast<float>(py) + 0.5f) * step - gb.pos.z;
      for (int pxI = x0; pxI <= x1; ++pxI) {
        const float wx = kAtlasWorldMin + (static_cast<float>(pxI) + 0.5f) * step - gb.pos.x;
        const float lx =  wx * cosY - wz * sinY;
        const float lz =  wx * sinY + wz * cosY;
        if (std::abs(lx) <= hw && std::abs(lz) <= hd) {
          const size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(sz) + static_cast<size_t>(pxI)) * 4u;
          const bool edge = (hw - std::abs(lx) < step * 1.1f) || (hd - std::abs(lz) < step * 1.1f);
          rgba[idx + 0] = edge ? 34 : br;
          rgba[idx + 1] = edge ? 40 : bg;
          rgba[idx + 2] = edge ? 48 : bb;
        }
      }
    }
  }

  // Bake asphalt road & highway network (curb pass + asphalt pass)
  for (int pass = 0; pass < 2; ++pass) {
    for (const auto& road : world.roads) {
      if (road.samples.size() < 2) continue;
      const bool hwy = (road.tier == "highway" || road.width >= 15.0f);
      const int pixRad = std::max(1, static_cast<int>(std::round((road.width * 0.5f) / step)) + (pass == 0 ? 1 : 0));
      const uint8_t rr = (pass == 0) ? 24 : (road.isBridge ? 114 : (hwy ? 104 : 82));
      const uint8_t rg = (pass == 0) ? 30 : (road.isBridge ? 124 : (hwy ? 112 : 92));
      const uint8_t rb = (pass == 0) ? 38 : (road.isBridge ? 138 : (hwy ? 124 : 106));
      for (size_t i = 0; i + 1 < road.samples.size(); ++i) {
        const glm::vec3 a = road.samples[i].pos;
        const glm::vec3 b = road.samples[i + 1].pos;
        const float segLen = glm::distance(glm::vec2(a.x, a.z), glm::vec2(b.x, b.z));
        const int steps = std::max(1, static_cast<int>(std::ceil(segLen / (step * 0.65f))));
        for (int s = 0; s <= steps; ++s) {
          const float t = static_cast<float>(s) / static_cast<float>(steps);
          const float wx = a.x + (b.x - a.x) * t;
          const float wz = a.z + (b.z - a.z) * t;
          const int pxI = static_cast<int>((wx - kAtlasWorldMin) / step);
          const int pyI = static_cast<int>((wz - kAtlasWorldMin) / step);
          stampDiscRgba(rgba, sz, pxI, pyI, pixRad, rr, rg, rb, pass == 0 ? 0.85f : 1.0f);
        }
      }
    }
  }

  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.dimension = WGPUTextureDimension_2D;
  td.size = {kAtlasTexSize, kAtlasTexSize, 1};
  td.mipLevelCount = 1;
  td.sampleCount = 1;
  td.format = WGPUTextureFormat_RGBA8Unorm;
  td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
  gMapAtlas.texture = wgpuDeviceCreateTexture(gpu.device(), &td);
  if (!gMapAtlas.texture) return;

  WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  dst.texture = gMapAtlas.texture;
  dst.mipLevel = 0;
  dst.origin = {0, 0, 0};
  dst.aspect = WGPUTextureAspect_All;

  WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
  layout.offset = 0;
  layout.bytesPerRow = kAtlasTexSize * 4u;
  layout.rowsPerImage = kAtlasTexSize;
  WGPUExtent3D ext{kAtlasTexSize, kAtlasTexSize, 1};
  wgpuQueueWriteTexture(gpu.queue(), &dst, rgba.data(), rgba.size(), &layout, &ext);

  WGPUTextureViewDescriptor tvd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
  tvd.format = WGPUTextureFormat_RGBA8Unorm;
  tvd.dimension = WGPUTextureViewDimension_2D;
  tvd.mipLevelCount = 1;
  tvd.arrayLayerCount = 1;
  tvd.aspect = WGPUTextureAspect_All;
  gMapAtlas.view = wgpuTextureCreateView(gMapAtlas.texture, &tvd);
  gMapAtlas.ownerCtx = &gpu;
  gMapAtlas.ready = (gMapAtlas.view != nullptr);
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

void shutdownWestgateMapAtlas() {
  if (gMapAtlas.view) {
    wgpuTextureViewRelease(gMapAtlas.view);
    gMapAtlas.view = nullptr;
  }
  if (gMapAtlas.texture) {
    wgpuTextureRelease(gMapAtlas.texture);
    gMapAtlas.texture = nullptr;
  }
  gMapAtlas.ownerCtx = nullptr;
  gMapAtlas.ready = false;
}

// ===========================================================================
// 1. ROTATING HEADING-UP RADAR MINIMAP + ROAD-SNAPPED CYAN GPS ROUTE
//    (src/components/WestgateMinimap.tsx 1:1 parity)
// ===========================================================================
void drawRotatingRadarMinimap(
  HudUiState& ui,
  const GameSession& session,
  const PlayerController& player,
  const WorldData& world,
  const WgpuContext& gpu,
  float elapsedSec
) {
  ensureMapAtlas(gpu, world);

  const ImVec2 disp = ImGui::GetMainViewport()->Size;
  ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();
  const glm::vec3 pPos = player.position();
  const float headingYaw = session.inVehicle() && session.currentVehicle()
    ? session.currentVehicle()->yawRad
    : player.yaw();

  // Forward in Westgate world is (sin(yaw), cos(yaw)).
  // Rotate world delta so Forward maps to UP (0, -1) on the radar!
  const float cosH = std::cos(headingYaw);
  const float sinH = std::sin(headingYaw);
  const float mapSize = 186.0f;
  const ImVec2 tl(disp.x - mapSize - 18.0f, 16.0f);
  const ImVec2 br(tl.x + mapSize, tl.y + mapSize);
  const ImVec2 center((tl.x + br.x) * 0.5f, (tl.y + br.y) * 0.5f);

  const float speedScale = (session.inVehicle() && session.currentVehicle())
    ? std::clamp(std::abs(session.currentVehicle()->speed) / 48.0f, 0.0f, 1.0f)
    : 0.0f;
  const float pxPerMeter = 0.50f - speedScale * 0.14f; // zooms out smoothly at high speed!

  auto worldToRadar = [&](float wx, float wz) -> ImVec2 {
    const float dx = wx - pPos.x;
    const float dz = wz - pPos.z;
    // Right of heading = (-cosH, sinH); Forward of heading = (sinH, cosH)
    const float rx = -dx * cosH + dz * sinH;
    const float fwd = dx * sinH + dz * cosH;
    return {center.x + rx * pxPerMeter, center.y - fwd * pxPerMeter};
  };

  bgDraw->PushClipRect(tl, br, true);
  bgDraw->AddRectFilled(tl, br, IM_COL32(12, 24, 38, 236), 12.0f);

  // Draw GPU Topographic + Bathymetric + Building + Road Satellite Quad rotated to player heading!
  if (gMapAtlas.ready && gMapAtlas.view) {
    const float halfVisM = (mapSize * 0.72f) / pxPerMeter;
    // Screen corners (-halfVisM..+halfVisM in radar right/fwd) mapped back into world XZ -> UV
    auto radarLocalToUv = [&](float rxM, float fwdM) -> ImVec2 {
      const float wx = pPos.x - rxM * cosH + fwdM * sinH;
      const float wz = pPos.z + rxM * sinH + fwdM * cosH;
      return {
        (wx - kAtlasWorldMin) / kAtlasWorldSpan,
        (wz - kAtlasWorldMin) / kAtlasWorldSpan
      };
    };
    const float qPx = halfVisM * pxPerMeter;
    const ImVec2 pTL(center.x - qPx, center.y - qPx);
    const ImVec2 pTR(center.x + qPx, center.y - qPx);
    const ImVec2 pBR(center.x + qPx, center.y + qPx);
    const ImVec2 pBL(center.x - qPx, center.y + qPx);
    bgDraw->AddImageQuad(
      (ImTextureID)(intptr_t)gMapAtlas.view,
      pTL, pTR, pBR, pBL,
      radarLocalToUv(-halfVisM,  halfVisM),
      radarLocalToUv( halfVisM,  halfVisM),
      radarLocalToUv( halfVisM, -halfVisM),
      radarLocalToUv(-halfVisM, -halfVisM),
      IM_COL32(255, 255, 255, 238)
    );
  }

  // Wanted Police Search Pulse Overlay
  if (session.wantedStars() > 0) {
    const bool redBeat = std::fmod(elapsedSec * 3.6f, 1.0f) < 0.5f;
    bgDraw->AddRectFilled(tl, br, redBeat ? IM_COL32(165, 20, 30, 34) : IM_COL32(24, 72, 185, 34), 12.0f);
  }

  // Live Road-Snapped Cyan GPS Route Polyline
  float gpsDistM = 0.0f;
  std::vector<glm::vec2> gpsRoute;
  session.computeGpsRouteXZ(world, pPos, gpsRoute, &gpsDistM);
  if (gpsRoute.size() >= 2) {
    std::vector<ImVec2> screenPts;
    screenPts.reserve(gpsRoute.size());
    for (const auto& rp : gpsRoute) {
      screenPts.push_back(worldToRadar(rp.x, rp.y));
    }
    bgDraw->AddPolyline(screenPts.data(), static_cast<int>(screenPts.size()), IM_COL32(8, 36, 56, 220), ImDrawFlags_None, 5.2f);
    bgDraw->AddPolyline(screenPts.data(), static_cast<int>(screenPts.size()), IM_COL32(56, 224, 255, 250), ImDrawFlags_None, 2.8f);
  }

  // Shops, Garages, Armories & Boutiques
  for (const auto& s : session.shops()) {
    const ImVec2 sp = worldToRadar(s.pos.x, s.pos.z);
    if (sp.x < tl.x - 8 || sp.x > br.x + 8 || sp.y < tl.y - 8 || sp.y > br.y + 8) continue;
    if (s.kind == ShopKind::Armory) {
      bgDraw->AddCircleFilled(sp, 3.8f, IM_COL32(252, 178, 42, 245));
    } else if (s.kind == ShopKind::Boutique) {
      bgDraw->AddCircleFilled(sp, 3.8f, IM_COL32(242, 92, 204, 245));
    } else {
      bgDraw->AddCircleFilled(sp, 3.5f, s.isGarage ? IM_COL32(175, 95, 255, 240) : IM_COL32(45, 215, 115, 235));
    }
  }

  // Luxury Apartments
  for (const auto& apt : session.apartments()) {
    const ImVec2 ap = worldToRadar(apt.doorPos.x, apt.doorPos.z);
    if (ap.x < tl.x - 8 || ap.x > br.x + 8 || ap.y < tl.y - 8 || ap.y > br.y + 8) continue;
    bgDraw->AddRectFilled({ap.x - 3.6f, ap.y - 3.6f}, {ap.x + 3.6f, ap.y + 3.6f},
                          apt.owned ? IM_COL32(52, 211, 153, 245) : IM_COL32(251, 191, 36, 225), 1.5f);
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
    } else if (n.isContractGuard || n.role == EnemyRole::Guard || n.role == EnemyRole::Sniper || n.role == EnemyRole::Heavy) {
      const glm::vec2 gFwd(std::sin(n.yawRad), std::cos(n.yawRad));
      const ImVec2 tipL = worldToRadar(n.pos.x + (gFwd.x * 0.88f - gFwd.y * 0.46f) * 16.0f,
                                       n.pos.z + (gFwd.y * 0.88f + gFwd.x * 0.46f) * 16.0f);
      const ImVec2 tipR = worldToRadar(n.pos.x + (gFwd.x * 0.88f + gFwd.y * 0.46f) * 16.0f,
                                       n.pos.z + (gFwd.y * 0.88f - gFwd.x * 0.46f) * 16.0f);
      const ImU32 coneCol = n.alerted ? IM_COL32(248, 64, 64, 72)
                          : (n.suspicion > 0.18f ? IM_COL32(251, 191, 36, 68) : IM_COL32(255, 255, 255, 38));
      bgDraw->AddTriangleFilled(np, tipL, tipR, coneCol);
      bgDraw->AddCircleFilled(np, 3.3f, n.alerted ? IM_COL32(248, 68, 68, 245) : IM_COL32(251, 168, 48, 235));
    }
  }

  // Pinned GPS Target Marker (clamped cleanly inside bezel edge if distant)
  if (!gpsRoute.empty()) {
    const glm::vec2 dst = gpsRoute.back();
    ImVec2 mp = worldToRadar(dst.x, dst.y);
    mp.x = std::clamp(mp.x, tl.x + 9.0f, br.x - 9.0f);
    mp.y = std::clamp(mp.y, tl.y + 9.0f, br.y - 9.0f);
    bgDraw->AddCircleFilled(mp, 5.2f, IM_COL32(56, 224, 255, 255));
    bgDraw->AddCircle(mp, 7.6f, IM_COL32(255, 255, 255, 220), 12, 1.5f);
  }

  // Player Heading Chevron (Always Points UP because radar rotates to player heading!)
  bgDraw->AddTriangleFilled(
    {center.x,        center.y - 8.2f},
    {center.x + 5.6f, center.y + 5.6f},
    {center.x - 5.6f, center.y + 5.6f},
    IM_COL32(255, 238, 88, 255)
  );
  bgDraw->AddTriangle(
    {center.x,        center.y - 8.2f},
    {center.x + 5.6f, center.y + 5.6f},
    {center.x - 5.6f, center.y + 5.6f},
    IM_COL32(10, 16, 24, 245), 1.4f
  );
  bgDraw->PopClipRect();

  // Crisp Outer Radar Bezel + Orbiting North Badge
  bgDraw->AddRect(tl, br, IM_COL32(106, 162, 214, 195), 12.0f, 0, 2.0f);

  // World North is (0, -1) in world XZ (negative Z = Vinewood North Hills)
  const ImVec2 northOnRadar = worldToRadar(pPos.x, pPos.z - 1000.0f);
  glm::vec2 nDir(northOnRadar.x - center.x, northOnRadar.y - center.y);
  const float nLen = glm::length(nDir);
  if (nLen > 1e-3f) nDir /= nLen;
  else nDir = {0.0f, -1.0f};
  const float edgeScale = ( mapSize * 0.5f - 8.0f ) / std::max(std::abs(nDir.x), std::max(0.001f, std::abs(nDir.y)));
  const ImVec2 nBadge(center.x + nDir.x * edgeScale, center.y + nDir.y * edgeScale);
  ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
  bgDraw->AddCircleFilled(nBadge, 9.5f, IM_COL32(8, 13, 21, 240), 16);
  bgDraw->AddCircle(nBadge, 9.5f, IM_COL32(251, 191, 36, 220), 16, 1.3f);
  bgDraw->AddText(fMono, fMono->LegacySize * 0.88f, {nBadge.x - 4.0f, nBadge.y - 6.5f}, IM_COL32(251, 191, 36, 255), "N");

  // Wanted Stars Strip
  if (session.wantedStars() > 0) {
    const bool sirenPhase = std::fmod(elapsedSec * 4.0f, 1.0f) < 0.5f;
    char starsBuf[64];
    std::snprintf(starsBuf, sizeof(starsBuf), "WANTED  %.*s%.*s",
                  session.wantedStars(), "*****",
                  5 - session.wantedStars(), ".....");
    bgDraw->AddRectFilled({tl.x, br.y + 6.0f}, {br.x, br.y + 30.0f},
                          sirenPhase ? IM_COL32(156, 24, 34, 220) : IM_COL32(24, 54, 150, 220), 5.0f);
    bgDraw->AddText(fMono, fMono->LegacySize, {tl.x + 12.0f, br.y + 10.5f}, IM_COL32(255, 255, 255, 255), starsBuf);
  }

  // Clock, Cash & GPS Distance Pill + [M] Map Hint
  const float infoY = br.y + (session.wantedStars() > 0 ? 34.0f : 6.0f);
  drawChamferBox(bgDraw, {tl.x, infoY}, {br.x, infoY + 25.0f}, 5.0f,
                 IM_COL32(9, 15, 24, 222), IM_COL32(58, 128, 178, 135), 1.0f);
  char clkBuf[64];
  if (gpsDistM > 5.0f) {
    std::snprintf(clkBuf, sizeof(clkBuf), "%02d:%02d  •  %.0fm  [M]",
                  static_cast<int>(session.timeOfDayHours()) % 24,
                  static_cast<int>((session.timeOfDayHours() - std::floor(session.timeOfDayHours())) * 60.0f),
                  gpsDistM);
  } else {
    std::snprintf(clkBuf, sizeof(clkBuf), "%02d:%02d   $%d  [M]",
                  static_cast<int>(session.timeOfDayHours()) % 24,
                  static_cast<int>((session.timeOfDayHours() - std::floor(session.timeOfDayHours())) * 60.0f),
                  session.playerCash());
  }
  bgDraw->AddText(fMono, fMono->LegacySize * 0.88f, {tl.x + 9.0f, infoY + 4.5f}, IM_COL32(186, 228, 254, 245), clkBuf);
}

// ===========================================================================
// 2. FULL-SCREEN INTERACTIVE TOPOGRAPHIC & BATHYMETRIC WESTGATE MAP [M]
//    (src/components/WestgateFullMap.tsx 1:1 parity)
// ===========================================================================
void drawWestgateFullMapModal(
  HudUiState& ui,
  GameSession& session,
  PlayerController& player,
  const WorldData& world,
  const WgpuContext& gpu,
  AudioEngine* audio,
  float elapsedSec
) {
  ensureMapAtlas(gpu, world);

  const ImVec2 disp = ImGui::GetMainViewport()->Size;
  ImDrawList* bg = ImGui::GetBackgroundDrawList();
  bg->AddRectFilled({0.0f, 0.0f}, disp, IM_COL32(5, 8, 14, 238));

  ImFont* fMono = ui.fonts.mono ? ui.fonts.mono : ImGui::GetFont();
  ImFont* fBody = ui.fonts.body ? ui.fonts.body : ImGui::GetFont();
  ImFont* fHead = ui.fonts.heading ? ui.fonts.heading : ImGui::GetFont();
  ImFont* fTitle = ui.fonts.title ? ui.fonts.title : fHead;

  const float pad = 22.0f;
  const float inspectorW = 336.0f;
  const ImVec2 mapTl(pad, 74.0f);
  const ImVec2 mapBr(disp.x - pad - inspectorW - 14.0f, disp.y - 24.0f);
  const ImVec2 mapSz(std::max(240.0f, mapBr.x - mapTl.x), std::max(240.0f, mapBr.y - mapTl.y));

  // Top Header Bar + Layer Filter Pills
  ImGui::SetNextWindowPos({pad, 16.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({disp.x - pad * 2.0f, 50.0f}, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.92f);
  ImGui::Begin("##WestgateMapHeader", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
  ImGui::PushFont(fHead);
  ImGui::TextColored({0.38f, 0.88f, 1.0f, 1.0f}, "WESTGATE BAY SATELLITE & TOPOGRAPHIC ATLAS");
  ImGui::PopFont();
  ImGui::SameLine(375.0f);
  static const char* kFilterNames[4] = {"ALL LAYERS", "CONTRACTS", "PROPERTIES & SHOPS", "ACTIVITIES & SECTORS"};
  for (int fi = 0; fi < 4; ++fi) {
    if (fi > 0) ImGui::SameLine();
    const bool sel = (ui.mapLayerFilter == fi);
    if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.78f, 1.0f));
    if (ImGui::SmallButton(kFilterNames[fi])) ui.mapLayerFilter = fi;
    if (sel) ImGui::PopStyleColor();
  }
  ImGui::SameLine(ImGui::GetWindowWidth() - 295.0f);
  if (ImGui::SmallButton("Center [C]")) {
    ui.mapPanWorld = {player.position().x, player.position().z};
    ui.mapZoom = std::max(1.8f, ui.mapZoom);
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Reset [R]")) {
    ui.mapPanWorld = {0.0f, 0.0f};
    ui.mapZoom = 1.0f;
  }
  ImGui::SameLine();
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.18f, 0.20f, 1.0f));
  if (ImGui::SmallButton("Close [M / ESC]")) {
    ui.showFullMap = false;
    if (ui.screen == AppScreen::InGame) ui.requestEngageMouseCapture = true;
  }
  ImGui::PopStyleColor();
  ImGui::End();

  // Interactive Map Viewport Canvas
  ImGui::SetNextWindowPos(mapTl, ImGuiCond_Always);
  ImGui::SetNextWindowSize(mapSz, ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::Begin("##WestgateMapViewport", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImDrawList* dl = ImGui::GetWindowDrawList();

  // Fit square world (-1300..+1300) cleanly into mapSz with zoom + pan
  const float basePxPerM = std::min(mapSz.x, mapSz.y) / kAtlasWorldSpan;
  const float pxPerM = basePxPerM * ui.mapZoom;
  const ImVec2 mapCenter((mapTl.x + mapBr.x) * 0.5f, (mapTl.y + mapBr.y) * 0.5f);

  auto worldToScreen = [&](float wx, float wz) -> ImVec2 {
    return {
      mapCenter.x + (wx - ui.mapPanWorld.x) * pxPerM,
      mapCenter.y + (wz - ui.mapPanWorld.y) * pxPerM
    };
  };
  auto screenToWorld = [&](ImVec2 sp) -> glm::vec2 {
    return {
      ui.mapPanWorld.x + (sp.x - mapCenter.x) / pxPerM,
      ui.mapPanWorld.y + (sp.y - mapCenter.y) / pxPerM
    };
  };

  ImGui::SetCursorScreenPos(mapTl);
  ImGui::InvisibleButton("##MapCanvasHit", mapSz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool canvasHovered = ImGui::IsItemHovered();
  const ImGuiIO& io = ImGui::GetIO();

  if (canvasHovered && std::abs(io.MouseWheel) > 0.001f) {
    const glm::vec2 beforeWorld = screenToWorld(io.MousePos);
    ui.mapZoom = std::clamp(ui.mapZoom * (io.MouseWheel > 0.0f ? 1.18f : (1.0f / 1.18f)), 1.0f, 5.5f);
    const float newPxPerM = basePxPerM * ui.mapZoom;
    ui.mapPanWorld.x = beforeWorld.x - (io.MousePos.x - mapCenter.x) / newPxPerM;
    ui.mapPanWorld.y = beforeWorld.y - (io.MousePos.y - mapCenter.y) / newPxPerM;
  }
  if (canvasHovered && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.5f)) {
    ui.mapPanWorld.x -= io.MouseDelta.x / pxPerM;
    ui.mapPanWorld.y -= io.MouseDelta.y / pxPerM;
  }
  ui.mapPanWorld.x = std::clamp(ui.mapPanWorld.x, -1150.0f, 1150.0f);
  ui.mapPanWorld.y = std::clamp(ui.mapPanWorld.y, -1150.0f, 1150.0f);

  dl->PushClipRect(mapTl, mapBr, true);
  dl->AddRectFilled(mapTl, mapBr, IM_COL32(11, 26, 42, 255));

  // Draw GPU Topographic + Bathymetric + Building + Road Atlas
  if (gMapAtlas.ready && gMapAtlas.view) {
    const ImVec2 aTl = worldToScreen(kAtlasWorldMin, kAtlasWorldMin);
    const ImVec2 aBr = worldToScreen(kAtlasWorldMax, kAtlasWorldMax);
    dl->AddImage((ImTextureID)(intptr_t)gMapAtlas.view, aTl, aBr);
  }

  // Subtle Coordinate Grid every 250m
  for (int gm = -1250; gm <= 1250; gm += 250) {
    const ImVec2 vx = worldToScreen(static_cast<float>(gm), 0.0f);
    const ImVec2 hz = worldToScreen(0.0f, static_cast<float>(gm));
    dl->AddLine({vx.x, mapTl.y}, {vx.x, mapBr.y}, IM_COL32(255, 255, 255, (gm == 0) ? 26 : 12), 1.0f);
    dl->AddLine({mapTl.x, hz.y}, {mapBr.x, hz.y}, IM_COL32(255, 255, 255, (gm == 0) ? 26 : 12), 1.0f);
  }

  // 8 Canonical Westgate District Labels + 4 Highway Shields (WestgateFullMap.tsx exact coordinates)
  struct DistLbl { const char* name; const char* sub; float x; float z; };
  static constexpr DistLbl kDistricts[8] = {
    {"VINEWOOD FOOTHILLS", "OBSERVATORY RIDGE",     -155.0f, -840.0f},
    {"NORTH GORGE",        "CANYON HIGHWAY",         325.0f, -615.0f},
    {"DOWNTOWN",           "FINANCIAL CORE",          95.0f, -135.0f},
    {"MIDTOWN",            "COMMERCIAL & MEDICAL",  -295.0f, -165.0f},
    {"WEST COAST",         "DEL SOL & CANALS",      -655.0f,   45.0f},
    {"OLD QUARTER",        "RESIDENTIAL & PARK",    -190.0f,  345.0f},
    {"EAST INDUSTRIAL",    "SEAPORT & DOCKS",        565.0f,  335.0f},
    {"SOUTH AIRPORT",      "WIA INT'L & ARENA",     -145.0f,  815.0f},
  };
  for (const auto& d : kDistricts) {
    const ImVec2 sp = worldToScreen(d.x, d.z);
    const ImVec2 ns = fHead->CalcTextSizeA(fHead->LegacySize * 0.80f, 280.0f, 0.0f, d.name);
    dl->AddText(fHead, fHead->LegacySize * 0.80f, {sp.x - ns.x * 0.5f + 1.0f, sp.y + 1.0f}, IM_COL32(0, 0, 0, 195), d.name);
    dl->AddText(fHead, fHead->LegacySize * 0.80f, {sp.x - ns.x * 0.5f, sp.y}, IM_COL32(226, 236, 248, 178), d.name);
    if (ui.mapZoom >= 1.35f) {
      const ImVec2 ss = fMono->CalcTextSizeA(fMono->LegacySize * 0.72f, 240.0f, 0.0f, d.sub);
      dl->AddText(fMono, fMono->LegacySize * 0.72f, {sp.x - ss.x * 0.5f, sp.y + 15.0f}, IM_COL32(148, 178, 206, 165), d.sub);
    }
  }

  struct HwyShield { const char* code; float x; float z; ImU32 col; };
  static constexpr HwyShield kShields[4] = {
    {"I-5",    255.0f, -435.0f, IM_COL32(56, 189, 248, 230)},
    {"I-5",    255.0f,  420.0f, IM_COL32(56, 189, 248, 230)},
    {"US-1",  -705.0f, -360.0f, IM_COL32(229, 169, 60, 230)},
    {"SR-101", -45.0f,  590.0f, IM_COL32(45, 212, 191, 230)},
  };
  for (const auto& sh : kShields) {
    const ImVec2 sp = worldToScreen(sh.x, sh.z);
    const ImVec2 ts = fMono->CalcTextSizeA(fMono->LegacySize * 0.74f, 80.0f, 0.0f, sh.code);
    const ImVec2 b0(sp.x - ts.x * 0.5f - 6.0f, sp.y - 8.0f);
    const ImVec2 b1(sp.x + ts.x * 0.5f + 6.0f, sp.y + 8.0f);
    dl->AddRectFilled(b0, b1, IM_COL32(9, 14, 24, 225), 4.0f);
    dl->AddRect(b0, b1, sh.col, 4.0f, 0, 1.2f);
    dl->AddText(fMono, fMono->LegacySize * 0.74f, {sp.x - ts.x * 0.5f, sp.y - 6.0f}, sh.col, sh.code);
  }

  // Live Road-Snapped Cyan GPS Route
  float gpsDistM = 0.0f;
  std::vector<glm::vec2> gpsRoute;
  session.computeGpsRouteXZ(world, player.position(), gpsRoute, &gpsDistM);
  if (gpsRoute.size() >= 2) {
    std::vector<ImVec2> rPts;
    rPts.reserve(gpsRoute.size());
    for (const auto& p : gpsRoute) rPts.push_back(worldToScreen(p.x, p.y));
    dl->AddPolyline(rPts.data(), static_cast<int>(rPts.size()), IM_COL32(6, 32, 52, 235), ImDrawFlags_None, 6.0f);
    dl->AddPolyline(rPts.data(), static_cast<int>(rPts.size()), IM_COL32(56, 224, 255, 255), ImDrawFlags_None, 3.2f);
  }

  // Collect interactive blips for click hit-testing
  struct HitBlip { int kind; int idx; ImVec2 screenPos; float rad; };
  std::vector<HitBlip> hitBlips;

  // Properties & Shops Layer
  if (ui.mapLayerFilter == 0 || ui.mapLayerFilter == 2) {
    for (size_t i = 0; i < session.apartments().size(); ++i) {
      const auto& apt = session.apartments()[i];
      const ImVec2 sp = worldToScreen(apt.doorPos.x, apt.doorPos.z);
      const ImU32 c = apt.owned ? IM_COL32(52, 211, 153, 255) : IM_COL32(251, 191, 36, 245);
      dl->AddRectFilled({sp.x - 6.5f, sp.y - 6.5f}, {sp.x + 6.5f, sp.y + 6.5f}, IM_COL32(8, 13, 22, 235), 2.5f);
      dl->AddRect({sp.x - 6.5f, sp.y - 6.5f}, {sp.x + 6.5f, sp.y + 6.5f}, c, 2.5f, 0, 1.8f);
      dl->AddText(fMono, fMono->LegacySize * 0.72f, {sp.x - 3.5f, sp.y - 5.5f}, c, "H");
      hitBlips.push_back({2, static_cast<int>(i), sp, 10.0f});
    }
    for (size_t i = 0; i < session.shops().size(); ++i) {
      const auto& s = session.shops()[i];
      const ImVec2 sp = worldToScreen(s.pos.x, s.pos.z);
      const ImU32 c = (s.kind == ShopKind::Armory) ? IM_COL32(252, 178, 42, 250)
                    : ((s.kind == ShopKind::Boutique) ? IM_COL32(244, 114, 182, 250)
                    : (s.isGarage ? IM_COL32(192, 132, 252, 250) : IM_COL32(74, 222, 128, 240)));
      dl->AddCircleFilled(sp, 5.8f, IM_COL32(8, 13, 22, 235), 14);
      dl->AddCircleFilled(sp, 4.2f, c, 14);
      hitBlips.push_back({3, static_cast<int>(i), sp, 9.0f});
    }
  }

  // Activities & Fast-Travel Sectors Layer
  if (ui.mapLayerFilter == 0 || ui.mapLayerFilter == 3) {
    // Iron Pit Arena
    {
      const ImVec2 ip = worldToScreen(world.fightPitPos.x, world.fightPitPos.z);
      dl->AddCircleFilled(ip, 8.5f, IM_COL32(124, 24, 28, 235), 16);
      dl->AddCircle(ip, 8.5f, IM_COL32(251, 191, 36, 245), 16, 1.8f);
      dl->AddText(fMono, fMono->LegacySize * 0.76f, {ip.x - 3.5f, ip.y - 6.0f}, IM_COL32(254, 240, 138, 255), "P");
    }
    // Ironworks Athletic Club (Midtown Open-Air Gym & Sparring Ring)
    {
      const glm::vec3 gc = session.gymFloorCenter();
      const ImVec2 gp = worldToScreen(gc.x, gc.z);
      dl->AddCircleFilled(gp, 9.0f, IM_COL32(136, 28, 24, 242), 18);
      dl->AddCircle(gp, 9.0f, IM_COL32(251, 191, 36, 255), 18, 2.0f);
      dl->AddText(fMono, fMono->LegacySize * 0.78f, {gp.x - 4.0f, gp.y - 6.0f}, IM_COL32(255, 244, 168, 255), "G");
    }
    // Empire Business Properties
    for (const auto& b : session.businesses()) {
      const ImVec2 bp = worldToScreen(b.pos.x, b.pos.z);
      const ImU32 bc = b.owned ? IM_COL32(52, 211, 153, 250) : IM_COL32(56, 189, 248, 240);
      dl->AddRectFilled({bp.x - 6.0f, bp.y - 6.0f}, {bp.x + 6.0f, bp.y + 6.0f}, IM_COL32(8, 14, 24, 235), 2.5f);
      dl->AddRect({bp.x - 6.0f, bp.y - 6.0f}, {bp.x + 6.0f, bp.y + 6.0f}, bc, 2.5f, 0, 1.6f);
      dl->AddText(fMono, fMono->LegacySize * 0.72f, {bp.x - 3.5f, bp.y - 5.5f}, bc, "$");
    }
    for (size_t i = 0; i < session.speedTraps().size(); ++i) {
      const auto& st = session.speedTraps()[i];
      const ImVec2 sp = worldToScreen(st.pos.x, st.pos.z);
      dl->AddCircleFilled(sp, 5.2f, IM_COL32(14, 165, 233, 230), 12);
      hitBlips.push_back({5, static_cast<int>(i), sp, 8.5f});
    }
    for (size_t i = 0; i < world.teleports.size(); ++i) {
      const auto& tp = world.teleports[i];
      const ImVec2 sp = worldToScreen(tp.pos.x, tp.pos.z);
      dl->AddCircleFilled(sp, 6.2f, IM_COL32(15, 23, 42, 235), 14);
      dl->AddCircle(sp, 6.2f, IM_COL32(56, 189, 248, 215), 14, 1.5f);
      hitBlips.push_back({4, static_cast<int>(i), sp, 9.5f});
    }
  }

  // Story Chapters & Surveillance Contracts Layer (CH 00..09)
  if (ui.mapLayerFilter == 0 || ui.mapLayerFilter == 1) {
    for (size_t i = 0; i < session.storyChapters().size(); ++i) {
      const auto& ch = session.storyChapters()[i];
      if (!session.isChapterUnlocked(ch.chapter)) continue;
      const ImVec2 sp = worldToScreen(ch.beaconPos.x, ch.beaconPos.z);
      const ImU32 ringCol = ch.completed
        ? IM_COL32(52, 211, 153, 245)
        : IM_COL32(static_cast<int>(ch.accentColor.r * 255.0f),
                   static_cast<int>(ch.accentColor.g * 255.0f),
                   static_cast<int>(ch.accentColor.b * 255.0f), 255);
      const float pulseR = 11.5f + std::sin(elapsedSec * 3.2f + static_cast<float>(i)) * 1.6f;
      dl->AddCircleFilled(sp, 10.5f, IM_COL32(8, 12, 20, 242), 20);
      dl->AddCircle(sp, pulseR, ringCol, 20, 2.0f);
      const char* ltr = ch.letter.empty() ? "C" : ch.letter.c_str();
      dl->AddText(fHead, fHead->LegacySize * 0.80f, {sp.x - 4.5f, sp.y - 7.5f}, ringCol, ltr);
      hitBlips.push_back({1, static_cast<int>(i), sp, 13.0f});
    }
  }

  // Custom / Active GPS Pin
  if (session.hasGpsWaypoint()) {
    const glm::vec3 wp = session.gpsWaypoint();
    const ImVec2 sp = worldToScreen(wp.x, wp.z);
    dl->AddCircleFilled(sp, 6.5f, IM_COL32(56, 224, 255, 255), 16);
    dl->AddCircle(sp, 10.5f, IM_COL32(255, 255, 255, 225), 16, 1.8f);
  }

  // Player Live Position & Heading Cone
  {
    const glm::vec3 pp = player.position();
    const ImVec2 sp = worldToScreen(pp.x, pp.z);
    const float yaw = player.yaw();
    const ImVec2 fwd(std::sin(yaw), std::cos(yaw));
    const ImVec2 right(fwd.y, -fwd.x);
    dl->AddTriangleFilled(
      sp,
      {sp.x + (fwd.x * 26.0f + right.x * 13.0f), sp.y + (fwd.y * 26.0f + right.y * 13.0f)},
      {sp.x + (fwd.x * 26.0f - right.x * 13.0f), sp.y + (fwd.y * 26.0f - right.y * 13.0f)},
      IM_COL32(251, 191, 36, 64)
    );
    dl->AddTriangleFilled(
      {sp.x + fwd.x * 9.0f, sp.y + fwd.y * 9.0f},
      {sp.x - fwd.x * 6.0f + right.x * 6.0f, sp.y - fwd.y * 6.0f + right.y * 6.0f},
      {sp.x - fwd.x * 6.0f - right.x * 6.0f, sp.y - fwd.y * 6.0f - right.y * 6.0f},
      IM_COL32(255, 238, 84, 255)
    );
  }

  // Left-click selects marker; Right-click drops Custom GPS Pin!
  if (canvasHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && io.MouseDragMaxDistanceSqr[0] < 16.0f) {
    int bestK = 0, bestI = -1;
    float bestD = 1e9f;
    for (const auto& hb : hitBlips) {
      const float d = glm::distance(glm::vec2(io.MousePos.x, io.MousePos.y), glm::vec2(hb.screenPos.x, hb.screenPos.y));
      if (d <= hb.rad && d < bestD) {
        bestD = d; bestK = hb.kind; bestI = hb.idx;
      }
    }
    if (bestK > 0) {
      ui.mapSelectedKind = bestK;
      ui.mapSelectedIdx = bestI;
    }
  }
  if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    const glm::vec2 wClick = screenToWorld(io.MousePos);
    const float hAt = world.heightfield.sampleHeight(wClick.x, wClick.y);
    session.setGpsWaypoint({wClick.x, std::max(0.5f, hAt), wClick.y}, "Custom Tactical Waypoint");
  }

  // Bottom-Left Legend Strip inside Map Viewport
  dl->AddRectFilled({mapTl.x + 12.0f, mapBr.y - 34.0f}, {mapTl.x + 560.0f, mapBr.y - 10.0f}, IM_COL32(7, 11, 18, 218), 6.0f);
  dl->AddText(fMono, fMono->LegacySize * 0.78f, {mapTl.x + 20.0f, mapBr.y - 29.0f}, IM_COL32(196, 214, 236, 235),
              "LMB Click Blip: Inspect / Fast-Travel  •  RMB Click Map: Set GPS Route  •  Wheel: Zoom");

  dl->PopClipRect();
  dl->AddRect(mapTl, mapBr, IM_COL32(72, 162, 224, 155), 4.0f, 0, 1.4f);
  ImGui::End();
  ImGui::PopStyleVar();

  // Right-Side Tactical Map Inspector & Fast-Travel Dispatch Panel
  const ImVec2 insTl(mapBr.x + 14.0f, 74.0f);
  const ImVec2 insSz(inspectorW, mapSz.y);
  ImGui::SetNextWindowPos(insTl, ImGuiCond_Always);
  ImGui::SetNextWindowSize(insSz, ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.94f);
  ImGui::Begin("##WestgateMapInspector", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);

  ImGui::TextColored({0.98f, 0.80f, 0.30f, 1.0f}, "TACTICAL DISPATCH & GPS");
  if (gpsDistM > 2.0f) {
    ImGui::TextColored({0.35f, 0.90f, 1.0f, 1.0f}, "Active GPS Route: %.0f m", gpsDistM);
    if (ImGui::SmallButton("Clear GPS Waypoint")) session.clearGpsWaypoint();
  } else {
    ImGui::TextDisabled("Right-click anywhere on map to route GPS.");
  }
  ImGui::Separator();

  if (ui.mapSelectedKind == 1 && ui.mapSelectedIdx >= 0 && static_cast<size_t>(ui.mapSelectedIdx) < session.storyChapters().size()) {
    const auto& ch = session.storyChapters()[static_cast<size_t>(ui.mapSelectedIdx)];
    ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "CH %02d // %s", ch.chapter, ch.codename.c_str());
    ImGui::TextWrapped("%s", ch.title.c_str());
    ImGui::TextDisabled("Client: %s  •  %s", ch.client.c_str(), ch.district.c_str());
    ImGui::Spacing();
    ImGui::TextWrapped("%s", ch.summary.c_str());
    ImGui::Spacing();
    if (ImGui::Button("Set GPS to Contract Beacon", {-1.0f, 28.0f})) {
      session.setGpsWaypoint(ch.beaconPos, "CH " + std::to_string(ch.chapter) + ": " + ch.codename);
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.56f, 0.38f, 1.0f));
    if (ImGui::Button("DEPLOY CHAPTER NOW", {-1.0f, 32.0f})) {
      session.startStoryChapter(ch.chapter, player, world, audio, true);
      ui.showFullMap = false;
      ui.screen = AppScreen::InGame;
      ui.requestEngageMouseCapture = true;
    }
    ImGui::PopStyleColor();
  } else if (ui.mapSelectedKind == 2 && ui.mapSelectedIdx >= 0 && static_cast<size_t>(ui.mapSelectedIdx) < session.apartments().size()) {
    const auto& apt = session.apartments()[static_cast<size_t>(ui.mapSelectedIdx)];
    ImGui::TextColored({0.42f, 0.96f, 0.64f, 1.0f}, "SAFEHOUSE // %s", apt.name.c_str());
    ImGui::TextDisabled("%s  •  %s", apt.district.c_str(), apt.owned ? "OWNED" : ("$" + std::to_string(apt.price)).c_str());
    ImGui::TextWrapped("%s", apt.vibe.c_str());
    if (ImGui::Button("Set GPS Waypoint", {-1.0f, 28.0f})) {
      session.setGpsWaypoint(apt.doorPos, apt.name);
    }
    if (apt.owned && ImGui::Button("Fast-Travel to Safehouse Door", {-1.0f, 30.0f})) {
      session.teleportTo(apt.doorPos + glm::vec3(0.0f, 0.5f, 2.2f), apt.doorYaw, player);
      ui.showFullMap = false;
      ui.screen = AppScreen::InGame;
      ui.requestEngageMouseCapture = true;
    }
  } else if (ui.mapSelectedKind == 3 && ui.mapSelectedIdx >= 0 && static_cast<size_t>(ui.mapSelectedIdx) < session.shops().size()) {
    const auto& s = session.shops()[static_cast<size_t>(ui.mapSelectedIdx)];
    ImGui::TextColored({0.95f, 0.78f, 0.34f, 1.0f}, "%s", s.name.c_str());
    if (ImGui::Button("Set GPS Waypoint", {-1.0f, 28.0f})) {
      session.setGpsWaypoint(s.pos, s.name);
    }
    if (ImGui::Button("Fast-Travel Outside Entrance", {-1.0f, 30.0f})) {
      session.teleportTo(s.pos + glm::vec3(0.0f, 0.6f, 4.0f), 0.0f, player);
      ui.showFullMap = false;
      ui.screen = AppScreen::InGame;
      ui.requestEngageMouseCapture = true;
    }
  } else if (ui.mapSelectedKind == 4 && ui.mapSelectedIdx >= 0 && static_cast<size_t>(ui.mapSelectedIdx) < world.teleports.size()) {
    const auto& tp = world.teleports[static_cast<size_t>(ui.mapSelectedIdx)];
    ImGui::TextColored({0.38f, 0.90f, 1.0f, 1.0f}, "SECTOR // %s", tp.label.c_str());
    if (ImGui::Button("Set GPS Waypoint", {-1.0f, 28.0f})) {
      session.setGpsWaypoint(tp.pos, tp.label);
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.76f, 1.0f));
    if (ImGui::Button("FAST-TRAVEL TO SECTOR", {-1.0f, 32.0f})) {
      session.teleportTo(tp.pos, tp.yawDeg, player);
      ui.showFullMap = false;
      ui.screen = AppScreen::InGame;
      ui.requestEngageMouseCapture = true;
    }
    ImGui::PopStyleColor();
  }

  ImGui::Separator();
  ImGui::TextColored({0.78f, 0.88f, 1.0f, 1.0f}, "QUICK SECTOR FAST-TRAVEL");
  ImGui::BeginChild("##SectorQuickList", {0.0f, 0.0f}, false);
  if (ImGui::Button("Ironworks Athletic Club (Gym)", {-1.0f, 25.0f})) {
    const float gy = std::max(0.5f, world.heightfield.sampleHeight(-273.0f, 20.0f));
    session.teleportTo({-273.0f, gy + 0.6f, 20.0f}, 90.0f, player);
    ui.showFullMap = false;
    ui.screen = AppScreen::InGame;
    ui.requestEngageMouseCapture = true;
  }
  if (ImGui::Button("South Airport Jet Runway", {-1.0f, 25.0f})) {
    const float ay = std::max(0.5f, world.heightfield.sampleHeight(-132.0f, 955.0f));
    session.teleportTo({-132.0f, ay + 0.6f, 955.0f}, 90.0f, player);
    ui.showFullMap = false;
    ui.screen = AppScreen::InGame;
    ui.requestEngageMouseCapture = true;
  }
  for (size_t i = 0; i < world.teleports.size(); ++i) {
    const auto& tp = world.teleports[i];
    ImGui::PushID(static_cast<int>(9200 + i));
    if (ImGui::Button(tp.label.c_str(), {-1.0f, 25.0f})) {
      session.teleportTo(tp.pos, tp.yawDeg, player);
      ui.showFullMap = false;
      ui.screen = AppScreen::InGame;
      ui.requestEngageMouseCapture = true;
    }
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::End();
  (void)fBody;
  (void)fTitle;
}

// ===========================================================================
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
    if (ImGui::Button("Open Interactive Satellite Map [M]", {250.0f, 30.0f})) {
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
          session.setGpsWaypoint(ch.beaconPos, "CH " + std::to_string(ch.chapter) + ": " + ch.codename);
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
