#include "westgate/WeaponSystem3D.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace westgate {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

uint32_t hash2dWrap(int x, int y, int period, uint32_t seed) {
  const uint32_t ux = static_cast<uint32_t>(((x % period) + period) % period);
  const uint32_t uy = static_cast<uint32_t>(((y % period) + period) % period);
  uint32_t h = ux * 374761393u + uy * 668265263u + seed * 2246822519u;
  h = (h ^ (h >> 13u)) * 1274126177u;
  return h ^ (h >> 16u);
}

float hash01Wrap(int x, int y, int period, uint32_t seed) {
  return static_cast<float>(hash2dWrap(x, y, period, seed) & 0xFFFFu) * (1.0f / 65535.0f);
}

float valueNoiseWrap(float fx, float fy, int period, uint32_t seed) {
  const int x0 = static_cast<int>(std::floor(fx));
  const int y0 = static_cast<int>(std::floor(fy));
  const float tx = fx - static_cast<float>(x0);
  const float ty = fy - static_cast<float>(y0);
  const float sx = tx * tx * (3.0f - 2.0f * tx);
  const float sy = ty * ty * (3.0f - 2.0f * ty);
  const float n00 = hash01Wrap(x0, y0, period, seed);
  const float n10 = hash01Wrap(x0 + 1, y0, period, seed);
  const float n01 = hash01Wrap(x0, y0 + 1, period, seed);
  const float n11 = hash01Wrap(x0 + 1, y0 + 1, period, seed);
  const float nx0 = n00 + (n10 - n00) * sx;
  const float nx1 = n01 + (n11 - n01) * sx;
  return nx0 + (nx1 - nx0) * sy;
}

uint8_t toByte(float v01) {
  return static_cast<uint8_t>(std::clamp(std::round(v01 * 255.0f), 0.0f, 255.0f));
}

struct MeshBuilder {
  WeaponPartCpuMesh* dst = nullptr;

  void emitTri(const WeaponPartVertex& a, const WeaponPartVertex& b, const WeaponPartVertex& c) {
    const uint32_t base = static_cast<uint32_t>(dst->vertices.size());
    dst->vertices.push_back(a);
    dst->vertices.push_back(b);
    dst->vertices.push_back(c);
    dst->indices.push_back(base);
    dst->indices.push_back(base + 1);
    dst->indices.push_back(base + 2);
  }

  void emitQuad(
    const glm::vec3& p0,
    const glm::vec3& p1,
    const glm::vec3& p2,
    const glm::vec3& p3,
    const glm::vec3& n0,
    const glm::vec3& n1,
    const glm::vec3& n2,
    const glm::vec3& n3,
    const glm::vec2& uv0,
    const glm::vec2& uv1,
    const glm::vec2& uv2,
    const glm::vec2& uv3,
    float shade = 1.0f
  ) {
    const auto mk = [&](const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv) {
      const glm::vec3 nn = glm::length(n) > 1e-5f ? glm::normalize(n) : glm::vec3(0.0f, 1.0f, 0.0f);
      return WeaponPartVertex{p.x, p.y, p.z, nn.x, nn.y, nn.z, uv.x, uv.y, shade, shade, shade, 1.0f, 1.0f};
    };
    const WeaponPartVertex v0 = mk(p0, n0, uv0);
    const WeaponPartVertex v1 = mk(p1, n1, uv1);
    const WeaponPartVertex v2 = mk(p2, n2, uv2);
    const WeaponPartVertex v3 = mk(p3, n3, uv3);
    emitTri(v0, v1, v2);
    emitTri(v0, v2, v3);
  }

  // Smooth chamfered rounded box with soft bevel normals & clean triplanar UVs
  void addChamferBox(
    const glm::vec3& center,
    const glm::vec3& size,
    float bevel,
    float rotXRad = 0.0f,
    float uvDensity = 14.0f,
    float shade = 1.0f
  ) {
    const glm::vec3 h = glm::max(size * 0.5f, glm::vec3(0.0005f));
    const float b = std::min({bevel, h.x * 0.42f, h.y * 0.42f, h.z * 0.42f});
    const glm::mat3 rotM = (std::abs(rotXRad) > 1e-5f)
      ? glm::mat3(glm::rotate(glm::mat4(1.0f), rotXRad, glm::vec3(1.0f, 0.0f, 0.0f)))
      : glm::mat3(1.0f);

    // 4-ring profile along Z (-h.z, -h.z+b, +h.z-b, +h.z) with 8-vertex octagon cross-section in XY
    auto ringVert = [&](float zVal, float shrinkXY, int idx8, glm::vec3& outLocalN) -> glm::vec3 {
      const float hx = std::max(0.0003f, h.x - shrinkXY);
      const float hy = std::max(0.0003f, h.y - shrinkXY);
      const float ix = std::max(0.0002f, hx - b * 0.85f);
      const float iy = std::max(0.0002f, hy - b * 0.85f);
      glm::vec2 p2(0.0f);
      glm::vec2 n2(0.0f);
      switch (idx8 & 7) {
        case 0: p2 = { ix,  hy}; n2 = { 0.28f,  0.96f}; break;
        case 1: p2 = { hx,  iy}; n2 = { 0.96f,  0.28f}; break;
        case 2: p2 = { hx, -iy}; n2 = { 0.96f, -0.28f}; break;
        case 3: p2 = { ix, -hy}; n2 = { 0.28f, -0.96f}; break;
        case 4: p2 = {-ix, -hy}; n2 = {-0.28f, -0.96f}; break;
        case 5: p2 = {-hx, -iy}; n2 = {-0.96f, -0.28f}; break;
        case 6: p2 = {-hx,  iy}; n2 = {-0.96f,  0.28f}; break;
        default:p2 = {-ix,  hy}; n2 = {-0.28f,  0.96f}; break;
      }
      const float nz = (zVal > h.z - b * 0.5f) ? 0.55f : ((zVal < -h.z + b * 0.5f) ? -0.55f : 0.0f);
      outLocalN = glm::normalize(glm::vec3(n2.x, n2.y, nz));
      return glm::vec3(p2.x, p2.y, zVal);
    };

    const float zRings[4] = {-h.z, -h.z + b, h.z - b, h.z};
    const float shrink[4] = {b * 0.72f, 0.0f, 0.0f, b * 0.72f};
    const float uvScale = uvDensity * 1.45f;

    // Precompute true perimeter arc-length UVs around the 8-vertex XY cross-section so small & flat
    // firearm parts never stretch 20 pixels across the entire side of a receiver!
    float arcU[9] = {};
    {
      glm::vec3 dN;
      glm::vec3 prev = ringVert(0.0f, 0.0f, 0, dN);
      for (int i = 0; i < 8; ++i) {
        const glm::vec3 nxt = ringVert(0.0f, 0.0f, (i + 1) & 7, dN);
        arcU[i + 1] = arcU[i] + glm::length(glm::vec2(nxt.x - prev.x, nxt.y - prev.y)) * uvScale;
        prev = nxt;
      }
    }

    for (int rz = 0; rz < 3; ++rz) {
      for (int i = 0; i < 8; ++i) {
        const int ni = (i + 1) & 7;
        glm::vec3 n00, n10, n11, n01;
        const glm::vec3 l00 = ringVert(zRings[rz], shrink[rz], i, n00);
        const glm::vec3 l10 = ringVert(zRings[rz], shrink[rz], ni, n10);
        const glm::vec3 l11 = ringVert(zRings[rz + 1], shrink[rz + 1], ni, n11);
        const glm::vec3 l01 = ringVert(zRings[rz + 1], shrink[rz + 1], i, n01);

        const glm::vec3 p00 = center + rotM * l00;
        const glm::vec3 p10 = center + rotM * l10;
        const glm::vec3 p11 = center + rotM * l11;
        const glm::vec3 p01 = center + rotM * l01;

        const float u0 = arcU[i];
        const float u1 = arcU[i + 1];
        const float v0 = (zRings[rz] + h.z) * uvScale;
        const float v1 = (zRings[rz + 1] + h.z) * uvScale;

        // Baked Substance-style curvature & bevel edge-wear:
        // 45-deg machined chamfer bevels (even i or end caps) catch subtle silver edge-wear highlights,
        // while downward-facing bellies get natural self-occlusion!
        const bool isBevelStrip = ((i & 1) == 0) || (rz != 1);
        float faceShade = shade;
        if (isBevelStrip) {
          faceShade *= (i == 0 || i == 6) ? 1.18f : 1.09f;
        } else if (i == 3) {
          faceShade *= 0.80f;
        } else if (i == 7) {
          faceShade *= 1.05f;
        }

        // Outward winding around +Z axis (clockwise index order when viewed from +Z -> p00, p01, p11, p10)
        emitQuad(
          p00, p01, p11, p10,
          rotM * n00, rotM * n01, rotM * n11, rotM * n10,
          {v0, u0}, {v1, u0}, {v1, u1}, {v0, u1},
          faceShade
        );
      }
    }

    // Back cap (-Z) and Front cap (+Z)
    for (int cap = 0; cap < 2; ++cap) {
      const float zc = (cap == 0) ? zRings[0] : zRings[3];
      const float sh = shrink[cap == 0 ? 0 : 3];
      const glm::vec3 capN = rotM * glm::vec3(0.0f, 0.0f, cap == 0 ? -1.0f : 1.0f);
      const glm::vec3 cPos = center + rotM * glm::vec3(0.0f, 0.0f, zc);
      const float capShade = shade * 0.94f;
      const WeaponPartVertex vc{cPos.x, cPos.y, cPos.z, capN.x, capN.y, capN.z, 0.5f, 0.5f, capShade, capShade, capShade, 1.0f, 1.0f};
      for (int i = 0; i < 8; ++i) {
        const int ni = (i + 1) & 7;
        glm::vec3 d0, d1;
        const glm::vec3 l0 = ringVert(zc, sh, i, d0);
        const glm::vec3 l1 = ringVert(zc, sh, ni, d1);
        const glm::vec3 p0 = center + rotM * l0;
        const glm::vec3 p1 = center + rotM * l1;
        const WeaponPartVertex v0{p0.x, p0.y, p0.z, capN.x, capN.y, capN.z, l0.x * uvScale, l0.y * uvScale, shade * 1.06f, shade * 1.06f, shade * 1.06f, 1.0f, 1.0f};
        const WeaponPartVertex v1{p1.x, p1.y, p1.z, capN.x, capN.y, capN.z, l1.x * uvScale, l1.y * uvScale, shade * 1.06f, shade * 1.06f, shade * 1.06f, 1.0f, 1.0f};
        if (cap == 0) {
          emitTri(vc, v0, v1);
        } else {
          emitTri(vc, v1, v0);
        }
      }
    }
  }

  // Smooth cylinder / frustum aligned along +Z (barrel/suppressor/scope axis)
  void addCylinderZ(
    const glm::vec3& center,
    float rBack,
    float rFront,
    float length,
    int segs = 20,
    bool capEnds = true,
    float uvDensity = 16.0f,
    float shade = 1.0f
  ) {
    const float hz = length * 0.5f;
    const float slopeY = (rBack - rFront) / std::max(1e-4f, length);
    for (int i = 0; i < segs; ++i) {
      const float a0 = (static_cast<float>(i) / static_cast<float>(segs)) * kTwoPi;
      const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * kTwoPi;
      const float c0 = std::cos(a0), s0 = std::sin(a0);
      const float c1 = std::cos(a1), s1 = std::sin(a1);

      const glm::vec3 p00 = center + glm::vec3(c0 * rBack, s0 * rBack, -hz);
      const glm::vec3 p01 = center + glm::vec3(c0 * rFront, s0 * rFront, hz);
      const glm::vec3 p11 = center + glm::vec3(c1 * rFront, s1 * rFront, hz);
      const glm::vec3 p10 = center + glm::vec3(c1 * rBack, s1 * rBack, -hz);

      const glm::vec3 n0 = glm::normalize(glm::vec3(c0, s0, slopeY));
      const glm::vec3 n1 = glm::normalize(glm::vec3(c1, s1, slopeY));

      const float cylUv = uvDensity * 1.45f;
      const float u0 = (static_cast<float>(i) / static_cast<float>(segs)) * std::max(1.0f, std::round(kTwoPi * std::max(rBack, rFront) * cylUv));
      const float u1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * std::max(1.0f, std::round(kTwoPi * std::max(rBack, rFront) * cylUv));
      const float v0 = 0.0f;
      const float v1 = length * cylUv;

      emitQuad(p00, p10, p11, p01, n0, n1, n1, n0, {v0, u0}, {v0, u1}, {v1, u1}, {v1, u0}, shade);

      if (capEnds) {
        if (rBack > 1e-5f) {
          const glm::vec3 cb = center + glm::vec3(0.0f, 0.0f, -hz);
          const WeaponPartVertex vc{cb.x, cb.y, cb.z, 0.0f, 0.0f, -1.0f, 0.5f, 0.5f, shade * 0.92f, shade * 0.92f, shade * 0.92f, 1.0f, 1.0f};
          const WeaponPartVertex v0b{p00.x, p00.y, p00.z, 0.0f, 0.0f, -1.0f, 0.5f + c0 * 0.45f, 0.5f + s0 * 0.45f, shade, shade, shade, 1.0f, 1.0f};
          const WeaponPartVertex v1b{p10.x, p10.y, p10.z, 0.0f, 0.0f, -1.0f, 0.5f + c1 * 0.45f, 0.5f + s1 * 0.45f, shade, shade, shade, 1.0f, 1.0f};
          emitTri(vc, v1b, v0b);
        }
        if (rFront > 1e-5f) {
          const glm::vec3 cf = center + glm::vec3(0.0f, 0.0f, hz);
          const WeaponPartVertex vc{cf.x, cf.y, cf.z, 0.0f, 0.0f, 1.0f, 0.5f, 0.5f, shade * 0.92f, shade * 0.92f, shade * 0.92f, 1.0f, 1.0f};
          const WeaponPartVertex v0f{p01.x, p01.y, p01.z, 0.0f, 0.0f, 1.0f, 0.5f + c0 * 0.45f, 0.5f + s0 * 0.45f, shade, shade, shade, 1.0f, 1.0f};
          const WeaponPartVertex v1f{p11.x, p11.y, p11.z, 0.0f, 0.0f, 1.0f, 0.5f + c1 * 0.45f, 0.5f + s1 * 0.45f, shade, shade, shade, 1.0f, 1.0f};
          emitTri(vc, v0f, v1f);
        }
      }
    }
  }

  // Smooth cylinder aligned along +Y (vertical grips, scope turrets)
  void addCylinderY(
    const glm::vec3& center,
    float rBot,
    float rTop,
    float height,
    int segs = 18,
    float uvDensity = 16.0f,
    float shade = 1.0f
  ) {
    const float hy = height * 0.5f;
    for (int i = 0; i < segs; ++i) {
      const float a0 = (static_cast<float>(i) / static_cast<float>(segs)) * kTwoPi;
      const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * kTwoPi;
      const float c0 = std::cos(a0), s0 = std::sin(a0);
      const float c1 = std::cos(a1), s1 = std::sin(a1);

      const glm::vec3 p00 = center + glm::vec3(c0 * rBot, -hy, s0 * rBot);
      const glm::vec3 p01 = center + glm::vec3(c0 * rTop, hy, s0 * rTop);
      const glm::vec3 p11 = center + glm::vec3(c1 * rTop, hy, s1 * rTop);
      const glm::vec3 p10 = center + glm::vec3(c1 * rBot, -hy, s1 * rBot);

      const glm::vec3 n0 = glm::normalize(glm::vec3(c0, 0.0f, s0));
      const glm::vec3 n1 = glm::normalize(glm::vec3(c1, 0.0f, s1));

      const float u0 = (static_cast<float>(i) / static_cast<float>(segs)) * (kTwoPi * std::max(rBot, rTop) * uvDensity);
      const float u1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * (kTwoPi * std::max(rBot, rTop) * uvDensity);
      emitQuad(p00, p01, p11, p10, n0, n0, n1, n1, {u0, 0.0f}, {u0, height * uvDensity}, {u1, height * uvDensity}, {u1, 0.0f}, shade);

      const glm::vec3 cb = center + glm::vec3(0.0f, -hy, 0.0f);
      const glm::vec3 ct = center + glm::vec3(0.0f, hy, 0.0f);
      emitTri(
        {cb.x, cb.y, cb.z, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f, shade, shade, shade, 1.0f, 1.0f},
        {p00.x, p00.y, p00.z, 0.0f, -1.0f, 0.0f, 0.5f + c0 * 0.4f, 0.5f + s0 * 0.4f, shade, shade, shade, 1.0f, 1.0f},
        {p10.x, p10.y, p10.z, 0.0f, -1.0f, 0.0f, 0.5f + c1 * 0.4f, 0.5f + s1 * 0.4f, shade, shade, shade, 1.0f, 1.0f}
      );
      emitTri(
        {ct.x, ct.y, ct.z, 0.0f, 1.0f, 0.0f, 0.5f, 0.5f, shade, shade, shade, 1.0f, 1.0f},
        {p11.x, p11.y, p11.z, 0.0f, 1.0f, 0.0f, 0.5f + c1 * 0.4f, 0.5f + s1 * 0.4f, shade, shade, shade, 1.0f, 1.0f},
        {p01.x, p01.y, p01.z, 0.0f, 1.0f, 0.0f, 0.5f + c0 * 0.4f, 0.5f + s0 * 0.4f, shade, shade, shade, 1.0f, 1.0f}
      );
    }
  }

  // Torus bezel ring in XY plane facing +Z
  void addRingZ(
    const glm::vec3& center,
    float majorR,
    float tubeR,
    int segs = 20,
    int tubeSegs = 8,
    float shade = 1.0f
  ) {
    for (int i = 0; i < segs; ++i) {
      const float u0 = (static_cast<float>(i) / static_cast<float>(segs)) * kTwoPi;
      const float u1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * kTwoPi;
      const float cu0 = std::cos(u0), su0 = std::sin(u0);
      const float cu1 = std::cos(u1), su1 = std::sin(u1);
      for (int j = 0; j < tubeSegs; ++j) {
        const float v0 = (static_cast<float>(j) / static_cast<float>(tubeSegs)) * kTwoPi;
        const float v1 = (static_cast<float>(j + 1) / static_cast<float>(tubeSegs)) * kTwoPi;
        auto pt = [&](float cu, float su, float v, glm::vec3& outN) {
          const float cv = std::cos(v), sv = std::sin(v);
          outN = glm::normalize(glm::vec3(cu * cv, su * cv, sv));
          return center + glm::vec3((majorR + tubeR * cv) * cu, (majorR + tubeR * cv) * su, tubeR * sv);
        };
        glm::vec3 n00, n10, n11, n01;
        const glm::vec3 p00 = pt(cu0, su0, v0, n00);
        const glm::vec3 p10 = pt(cu1, su1, v0, n10);
        const glm::vec3 p11 = pt(cu1, su1, v1, n11);
        const glm::vec3 p01 = pt(cu0, su0, v1, n01);
        emitQuad(p00, p10, p11, p01, n00, n10, n11, n01, {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}, shade);
      }
    }
  }

  void addPicatinnyRail(float yBase, float zStart, float zEnd, float width = 0.021f) {
    const float len = zEnd - zStart;
    if (len <= 0.005f) return;
    addChamferBox({0.0f, yBase, (zStart + zEnd) * 0.5f}, {width, 0.006f, len}, 0.0012f, 0.0f, 18.0f, 0.62f);
    const int teeth = std::max(2, static_cast<int>(std::floor(len / 0.0115f)));
    for (int i = 0; i < teeth; ++i) {
      const float z = zStart + 0.006f + static_cast<float>(i) * 0.0115f;
      if (z > zEnd - 0.004f) break;
      addChamferBox({0.0f, yBase + 0.0042f, z}, {width + 0.002f, 0.0035f, 0.0055f}, 0.0008f, 0.0f, 20.0f, 1.18f);
    }
  }
};

WeaponMountSpec mountSpecForWeapon(const std::string& id) {
  WeaponMountSpec s{};
  if (id == "pistol" || id == "pistol_sd") {
    s.opticPos = {0.0f, 0.064f, 0.025f};
    s.opticScale = 0.58f;
    s.muzzlePos = {0.0f, 0.048f, 0.190f};
    s.muzzleScale = 0.72f;
    s.underPos = {0.0f, 0.022f, 0.118f};
    s.underScale = 0.56f;
    s.magPos = {0.0f, -0.068f, -0.008f};
    s.magScale = {0.72f, 0.62f, 0.58f};
    s.hasBoxMag = true;
  } else if (id == "smg") {
    s.opticPos = {0.0f, 0.084f, 0.075f};
    s.opticScale = 0.86f;
    s.muzzlePos = {0.0f, 0.052f, 0.355f};
    s.muzzleScale = 0.88f;
    s.underPos = {0.0f, 0.022f, 0.235f};
    s.underScale = 0.85f;
    s.magPos = {0.0f, -0.055f, 0.125f};
    s.magScale = {0.76f, 0.92f, 0.68f};
    s.hasBoxMag = true;
  } else if (id == "shotgun") {
    s.opticPos = {0.0f, 0.080f, 0.095f};
    s.opticScale = 0.92f;
    s.muzzlePos = {0.0f, 0.056f, 0.640f};
    s.muzzleScale = 0.96f;
    s.underPos = {0.0f, 0.012f, 0.305f};
    s.underScale = 0.92f;
    s.hasBoxMag = false;
  } else if (id == "dmr") {
    s.opticPos = {0.0f, 0.092f, 0.105f};
    s.opticScale = 1.05f;
    s.muzzlePos = {0.0f, 0.056f, 0.715f};
    s.muzzleScale = 1.12f;
    s.underPos = {0.0f, 0.022f, 0.320f};
    s.underScale = 1.0f;
    s.magPos = {0.0f, -0.048f, 0.145f};
    s.magScale = {1.04f, 0.86f, 1.18f};
    s.hasBoxMag = true;
  } else {
    // Default Vanguard M4A1-S Carbine
    s.opticPos = {0.0f, 0.090f, 0.085f};
    s.opticScale = 1.0f;
    s.muzzlePos = {0.0f, 0.055f, 0.555f};
    s.muzzleScale = 1.0f;
    s.underPos = {0.0f, 0.022f, 0.295f};
    s.underScale = 1.0f;
    s.magPos = {0.0f, -0.052f, 0.135f};
    s.magScale = {1.0f, 1.0f, 1.0f};
    s.hasBoxMag = true;
  }
  return s;
}

float opticAxisOffsetLocalY(WeaponOpticKind optic) {
  switch (optic) {
    case WeaponOpticKind::IronSights:  return 0.016f;
    case WeaponOpticKind::RedDot:      return 0.028f;
    case WeaponOpticKind::Holo:        return 0.032f;
    case WeaponOpticKind::Acog:        return 0.030f;
    case WeaponOpticKind::SniperScope: return 0.031f;
  }
  return 0.026f;
}

} // namespace

WeaponMountSpec WeaponSystem3D::mountSpecForWeapon(const std::string& id) {
  return ::westgate::mountSpecForWeapon(id);
}

void WeaponSystem3D::generateProceduralTextures(
  std::array<WeaponPbrTextureSet, kWeaponSurfaceMatCount>& outTextures
) {
  constexpr int W = 512;
  constexpr int H = 512;

  auto bakeFromHeight = [&](
    WeaponPbrTextureSet& dst,
    float normalStrength,
    auto&& evalPixel // (int x, int y, float& outHeight, glm::vec3& outAlbedo, float& outAo, float& outRough, float& outMetal)
  ) {
    dst.width = W;
    dst.height = H;
    dst.albedoRgba.resize(W * H * 4);
    dst.normalRgba.resize(W * H * 4);
    dst.ormRgba.resize(W * H * 4);

    std::vector<float> hMap(W * H, 0.5f);
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        float h = 0.5f, ao = 1.0f, rough = 1.0f, metal = 1.0f;
        glm::vec3 alb(0.95f);
        evalPixel(x, y, h, alb, ao, rough, metal);
        const size_t idx = static_cast<size_t>(y * W + x);
        hMap[idx] = h;
        dst.albedoRgba[idx * 4 + 0] = toByte(alb.r);
        dst.albedoRgba[idx * 4 + 1] = toByte(alb.g);
        dst.albedoRgba[idx * 4 + 2] = toByte(alb.b);
        dst.albedoRgba[idx * 4 + 3] = 255;

        dst.ormRgba[idx * 4 + 0] = toByte(ao);
        dst.ormRgba[idx * 4 + 1] = toByte(rough);
        dst.ormRgba[idx * 4 + 2] = toByte(metal);
        dst.ormRgba[idx * 4 + 3] = 255;
      }
    }

    for (int y = 0; y < H; ++y) {
      const int ym = (y - 1 + H) % H;
      const int yp = (y + 1) % H;
      for (int x = 0; x < W; ++x) {
        const int xm = (x - 1 + W) % W;
        const int xp = (x + 1) % W;
        const float dx = (hMap[static_cast<size_t>(y * W + xp)] - hMap[static_cast<size_t>(y * W + xm)]) * normalStrength;
        const float dy = (hMap[static_cast<size_t>(yp * W + x)] - hMap[static_cast<size_t>(ym * W + x)]) * normalStrength;
        const glm::vec3 n = glm::normalize(glm::vec3(-dx, -dy, 1.0f));
        const size_t idx = static_cast<size_t>(y * W + x);
        dst.normalRgba[idx * 4 + 0] = toByte(n.x * 0.5f + 0.5f);
        dst.normalRgba[idx * 4 + 1] = toByte(n.y * 0.5f + 0.5f);
        dst.normalRgba[idx * 4 + 2] = toByte(n.z * 0.5f + 0.5f);
        dst.normalRgba[idx * 4 + 3] = 255;
      }
    }
  };

  // 0: CNC Endmill-Machined & Bead-Blasted Type-III Hardcoat Anodized Billet Receiver & Slide
  bakeFromHeight(
    outTextures[static_cast<size_t>(WeaponSurfaceMat::ReceiverAnodized)],
    4.6f,
    [&](int x, int y, float& h, glm::vec3& alb, float& ao, float& rough, float& metal) {
      const float fx = static_cast<float>(x);
      const float fy = static_cast<float>(y);
      const float brushLong = valueNoiseWrap(fx * 0.10f, fy * 1.9f, 64, 101u);
      const float brushFine = valueNoiseWrap(fx * 0.24f, fy * 4.2f, 128, 203u);
      // Cyclical CNC endmill pass arcs + smooth anodized bead-blast grain
      const float cncArc = 0.5f + 0.5f * std::sin((fx * 0.16f + std::sin(fy * 0.04f) * 2.4f) * 1.0f);
      const float bead = valueNoiseWrap(fx * 0.65f, fy * 0.65f, 128, 307u);
      // Milled panel groove + holster/operator handling micro-scratches revealing bare 7075 aluminum
      const int gx = x & 127;
      const float panelGroove = (gx <= 2 || gx >= 126) ? 1.0f : 0.0f;
      const float diagA = std::sin((fx * 0.55f + fy * 1.15f) * 0.24f);
      const float scratch = (diagA > 0.988f && valueNoiseWrap(fx * 0.08f, fy * 0.08f, 32, 409u) > 0.56f) ? 1.0f : 0.0f;

      h = 0.40f + 0.30f * brushLong + 0.16f * brushFine + 0.08f * cncArc + 0.06f * bead
        - panelGroove * 0.36f - scratch * 0.22f;
      const float lum = std::clamp(0.80f + 0.15f * brushLong + 0.06f * cncArc + 0.04f * bead
        - panelGroove * 0.20f + scratch * 0.24f, 0.54f, 1.10f);
      alb = glm::vec3(lum * 0.98f, lum, lum * 1.02f);
      ao = std::clamp(0.86f + 0.14f * brushLong - panelGroove * 0.28f - scratch * 0.05f, 0.52f, 1.0f);
      rough = std::clamp(0.70f + 0.24f * (1.0f - brushLong) - 0.08f * cncArc - scratch * 0.30f, 0.26f, 0.95f);
      metal = std::min(1.0f, 0.92f + scratch * 0.08f);
    }
  );

  // 1: Custom Laser-Stippled Fiberglass-Reinforced Tactical Polymer (Grip, Stock, Handguard, PMAG)
  bakeFromHeight(
    outTextures[static_cast<size_t>(WeaponSurfaceMat::TacticalStipple)],
    6.2f,
    [&](int x, int y, float& h, glm::vec3& alb, float& ao, float& rough, float& metal) {
      // Crisp staggered hexagonal honeycomb laser-stipple lattice (32x32 smooth 16px cells across 512x512)
      const float cellSz = 16.0f;
      const int row = static_cast<int>(std::floor(static_cast<float>(y) / cellSz));
      const float fx = static_cast<float>(x) / cellSz + ((row & 1) ? 0.5f : 0.0f);
      const float fy = static_cast<float>(y) / cellSz;
      const float cx = fx - std::floor(fx) - 0.5f;
      const float cy = fy - std::floor(fy) - 0.5f;
      const float r = std::sqrt(cx * cx + cy * cy);
      // Smooth laser-melted center pit surrounded by raised tactile ridge rim!
      const float ridge = std::clamp((r - 0.17f) / 0.25f, 0.0f, 1.0f);
      const float micro = valueNoiseWrap(x * 0.45f, y * 0.45f, 128, 521u);
      const float macroMold = valueNoiseWrap(x * 0.06f, y * 0.06f, 32, 811u);

      h = 0.16f + 0.74f * ridge + 0.10f * micro;
      const float lum = 0.64f + 0.32f * ridge + 0.05f * (macroMold - 0.5f) + 0.04f * micro;
      alb = glm::vec3(lum, lum * 0.995f, lum * 0.985f);
      ao = std::clamp(0.52f + 0.48f * ridge, 0.48f, 1.0f);
      rough = std::clamp(0.84f + 0.12f * (1.0f - ridge), 0.72f, 0.98f);
      // True matte nylon/polymer ORM (low metallic channel so polymer strongly contrasts against gunmetal!)
      metal = 0.14f + 0.10f * ridge;
    }
  );

  // 2: Lathe-Turned Fluted Match Steel & Diamond-Knurled Hardware
  bakeFromHeight(
    outTextures[static_cast<size_t>(WeaponSurfaceMat::MachinedBarrel)],
    4.8f,
    [&](int x, int y, float& h, glm::vec3& alb, float& ao, float& rough, float& metal) {
      const float u = static_cast<float>(x) / static_cast<float>(W);
      const float v = static_cast<float>(y) / static_cast<float>(H);
      const float latheRings = 0.5f + 0.5f * std::sin(u * kTwoPi * 56.0f);
      const float knurlA = std::abs(std::sin((u + v) * kTwoPi * 24.0f));
      const float knurlB = std::abs(std::sin((u - v) * kTwoPi * 24.0f));
      const float knurl = knurlA * knurlB;
      const float grain = valueNoiseWrap(x * 0.35f, y * 0.35f, 128, 733u);

      h = 0.26f + 0.40f * latheRings + 0.26f * knurl + 0.08f * grain;
      const float lum = 0.74f + 0.20f * latheRings + 0.08f * knurl + 0.04f * grain;
      alb = glm::vec3(lum * 0.98f, lum, lum * 1.03f);
      ao = std::clamp(0.66f + 0.34f * h, 0.54f, 1.0f);
      rough = std::clamp(0.58f + 0.26f * (1.0f - latheRings) - 0.08f * knurl, 0.24f, 0.88f);
      metal = 0.98f;
    }
  );

  // 3: Multi-Coated Sapphire Reflex/Scope Lens & Reticle
  bakeFromHeight(
    outTextures[static_cast<size_t>(WeaponSurfaceMat::OpticGlass)],
    3.2f,
    [&](int x, int y, float& h, glm::vec3& alb, float& ao, float& rough, float& metal) {
      const float nx = (static_cast<float>(x) / static_cast<float>(W)) * 2.0f - 1.0f;
      const float ny = (static_cast<float>(y) / static_cast<float>(H)) * 2.0f - 1.0f;
      const float r2 = std::min(1.0f, nx * nx + ny * ny);
      const float coatRing = 0.04f * std::sin(std::sqrt(r2) * kTwoPi * 6.0f);
      h = 0.88f - 0.42f * r2 + coatRing;
      alb = glm::mix(glm::vec3(0.94f, 0.99f, 1.0f), glm::vec3(0.70f, 0.86f, 0.98f), r2);
      ao = 1.0f;
      rough = 0.22f;
      metal = 0.38f;
    }
  );
}

void WeaponSystem3D::generateAllPartMeshes(
  std::array<WeaponPartCpuMesh, kWeaponMeshPartCount>& outMeshes
) {
  for (auto& m : outMeshes) {
    m.vertices.clear();
    m.indices.clear();
  }

  auto initPart = [&](WeaponMeshPartId id, WeaponSurfaceMat mat) -> MeshBuilder {
    auto& m = outMeshes[static_cast<size_t>(id)];
    m.material = mat;
    return MeshBuilder{&m};
  };

  // =========================================================================
  // 1. PISTOL (Apex P226-SD)
  // =========================================================================
  {
    auto b = initPart(WeaponMeshPartId::Pistol_Body, WeaponSurfaceMat::ReceiverAnodized);
    // CNC Slide + forward/rear serrations + ejection port chamfer (right side = -X)
    b.addChamferBox({0.0f, 0.048f, 0.068f}, {0.029f, 0.028f, 0.192f}, 0.0045f);
    b.addChamferBox({-0.007f, 0.053f, 0.058f}, {0.017f, 0.015f, 0.036f}, 0.002f, 0.0f, 16.0f, 0.72f); // ejection port
    for (int i = 0; i < 6; ++i) {
      b.addChamferBox({0.0f, 0.047f, -0.014f + i * 0.0075f}, {0.0308f, 0.020f, 0.0032f}, 0.0008f, 0.0f, 18.0f, 0.86f);
    }
    for (int i = 0; i < 4; ++i) {
      b.addChamferBox({0.0f, 0.047f, 0.122f + i * 0.0075f}, {0.0308f, 0.018f, 0.0032f}, 0.0008f, 0.0f, 18.0f, 0.86f);
    }
  }
  {
    auto b = initPart(WeaponMeshPartId::Pistol_Accent, WeaponSurfaceMat::TacticalStipple);
    // Ergonomic raked stippled grip, undercut trigger guard, dustcover & under-rail
    b.addChamferBox({0.0f, -0.018f, -0.006f}, {0.030f, 0.106f, 0.042f}, 0.006f, 0.24f);
    b.addChamferBox({0.0f, -0.068f, -0.018f}, {0.033f, 0.012f, 0.046f}, 0.003f, 0.24f, 14.0f, 0.85f); // magwell flare
    b.addChamferBox({0.0f, 0.026f, 0.066f}, {0.027f, 0.020f, 0.168f}, 0.0035f);
    b.addChamferBox({0.0f, 0.028f, -0.024f}, {0.024f, 0.012f, 0.026f}, 0.003f, -0.25f); // beavertail
    b.addChamferBox({0.0f, -0.002f, 0.052f}, {0.011f, 0.007f, 0.052f}, 0.002f); // trigger guard bottom
    b.addChamferBox({0.0f, 0.011f, 0.076f}, {0.011f, 0.026f, 0.008f}, 0.002f);  // trigger guard front
  }
  {
    auto b = initPart(WeaponMeshPartId::Pistol_Hardware, WeaponSurfaceMat::MachinedBarrel);
    b.addCylinderZ({0.0f, 0.048f, 0.175f}, 0.0072f, 0.0072f, 0.038f, 18); // threaded barrel tip
    b.addChamferBox({0.0f, 0.013f, 0.048f}, {0.006f, 0.021f, 0.006f}, 0.0015f, 0.28f); // curved trigger
    b.addChamferBox({0.0f, 0.048f, -0.032f}, {0.007f, 0.016f, 0.014f}, 0.002f, -0.35f); // skeleton hammer
    b.addChamferBox({-0.0155f, 0.032f, 0.032f}, {0.004f, 0.009f, 0.028f}, 0.001f); // right-side extractor detail
    b.addChamferBox({ 0.0155f, 0.032f, 0.036f}, {0.004f, 0.010f, 0.032f}, 0.001f); // left-side slide stop & takedown lever
    b.addChamferBox({0.0f, 0.066f, -0.016f}, {0.016f, 0.009f, 0.012f}, 0.0015f); // rear tritium sight
    b.addChamferBox({0.0f, 0.066f, 0.152f}, {0.005f, 0.009f, 0.010f}, 0.0012f);  // front sight blade
    b.addPicatinnyRail(0.015f, 0.092f, 0.145f, 0.022f);
  }

  // =========================================================================
  // 2. CARBINE (Vanguard M4A1-S)
  // =========================================================================
  {
    auto b = initPart(WeaponMeshPartId::Carbine_Body, WeaponSurfaceMat::ReceiverAnodized);
    // Upper & lower forged receiver, flared magwell, brass deflector & buffer castle nut
    b.addChamferBox({0.0f, 0.060f, 0.088f}, {0.042f, 0.044f, 0.235f}, 0.0055f);
    b.addChamferBox({0.0f, 0.026f, 0.068f}, {0.040f, 0.038f, 0.195f}, 0.005f);
    b.addChamferBox({0.0f, -0.004f, 0.135f}, {0.044f, 0.048f, 0.072f}, 0.0045f); // flared magwell
    b.addChamferBox({-0.023f, 0.060f, 0.045f}, {0.012f, 0.024f, 0.026f}, 0.003f); // brass deflector (right)
    b.addChamferBox({-0.022f, 0.058f, 0.095f}, {0.005f, 0.022f, 0.068f}, 0.0015f, 0.0f, 16.0f, 0.80f); // ejection port cover
    b.addCylinderZ({0.0f, 0.054f, -0.082f}, 0.016f, 0.016f, 0.120f, 18); // receiver extension buffer tube
  }
  {
    auto b = initPart(WeaponMeshPartId::Carbine_Accent, WeaponSurfaceMat::TacticalStipple);
    // Ergonomic stippled grip + trigger guard + octagonal M-LOK handguard + collapsible SOPMOD stock
    b.addChamferBox({0.0f, -0.036f, -0.004f}, {0.033f, 0.106f, 0.046f}, 0.0065f, 0.28f);
    b.addChamferBox({0.0f, -0.002f, 0.068f}, {0.012f, 0.007f, 0.064f}, 0.002f);
    // Slotted octagonal M-LOK free-float handguard with dark ventilated M-LOK cutouts
    b.addChamferBox({0.0f, 0.055f, 0.335f}, {0.048f, 0.054f, 0.265f}, 0.011f);
    for (int i = 0; i < 5; ++i) {
      const float z = 0.235f + static_cast<float>(i) * 0.048f;
      b.addChamferBox({0.0f, 0.055f, z}, {0.0492f, 0.013f, 0.025f}, 0.0018f, 0.0f, 18.0f, 0.20f);
    }
    // SOPMOD collapsible CQB tactical stock + sloped cheekweld + rubber recoil buttpad (rear z = -0.215m)
    b.addChamferBox({0.0f, 0.050f, -0.135f}, {0.044f, 0.068f, 0.135f}, 0.008f);
    b.addChamferBox({0.0f, 0.018f, -0.158f}, {0.036f, 0.068f, 0.088f}, 0.006f, 0.32f);
    b.addChamferBox({0.0f, 0.036f, -0.206f}, {0.046f, 0.116f, 0.018f}, 0.004f, 0.0f, 14.0f, 0.56f);
  }
  {
    auto b = initPart(WeaponMeshPartId::Carbine_Hardware, WeaponSurfaceMat::MachinedBarrel);
    b.addPicatinnyRail(0.084f, -0.022f, 0.465f, 0.022f);
    b.addPicatinnyRail(0.025f, 0.245f, 0.450f, 0.020f); // bottom M-LOK rail section
    b.addCylinderZ({0.0f, 0.055f, 0.495f}, 0.0105f, 0.0098f, 0.155f, 20); // fluted match barrel
    b.addCylinderZ({0.0f, 0.068f, 0.385f}, 0.0045f, 0.0045f, 0.165f, 12, true, 16.0f, 1.35f); // stainless gas tube
    b.addChamferBox({-0.0215f, 0.058f, 0.095f}, {0.006f, 0.018f, 0.058f}, 0.0012f, 0.0f, 20.0f, 1.42f); // Nickel-Boron bolt carrier group!
    b.addChamferBox({0.0f, 0.060f, 0.468f}, {0.022f, 0.030f, 0.026f}, 0.003f); // low-pro gas block
    b.addCylinderZ({-0.022f, 0.052f, -0.012f}, 0.0065f, 0.0075f, 0.026f, 14); // forward assist (right)
    b.addChamferBox({ 0.022f, 0.030f, 0.018f}, {0.005f, 0.008f, 0.022f}, 0.0015f); // fire selector lever (left)
    b.addChamferBox({ 0.022f, 0.048f, 0.088f}, {0.005f, 0.018f, 0.014f}, 0.0015f); // bolt catch paddle (left)
    b.addChamferBox({0.0f, 0.075f, -0.032f}, {0.036f, 0.011f, 0.024f}, 0.003f); // T-charging handle
    b.addChamferBox({0.0f, 0.012f, 0.058f}, {0.006f, 0.022f, 0.006f}, 0.0015f, 0.25f); // trigger
  }

  // =========================================================================
  // 3. SMG (Spectre MP5-SD / Tactical PDW)
  // =========================================================================
  {
    auto b = initPart(WeaponMeshPartId::Smg_Body, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.054f, 0.105f}, {0.040f, 0.048f, 0.285f}, 0.007f);
    b.addChamferBox({0.0f, 0.004f, 0.125f}, {0.036f, 0.048f, 0.054f}, 0.004f); // PDW magwell
  }
  {
    auto b = initPart(WeaponMeshPartId::Smg_Accent, WeaponSurfaceMat::TacticalStipple);
    b.addChamferBox({0.0f, -0.034f, 0.002f}, {0.032f, 0.102f, 0.042f}, 0.006f, 0.18f);
    b.addChamferBox({0.0f, 0.042f, 0.255f}, {0.044f, 0.044f, 0.135f}, 0.008f); // polymer forend
    b.addChamferBox({0.0f, 0.022f, 0.312f}, {0.032f, 0.028f, 0.022f}, 0.004f); // integrated handstop
    b.addChamferBox({0.0f, 0.046f, -0.152f}, {0.038f, 0.096f, 0.022f}, 0.005f); // collapsing buttpad
  }
  {
    auto b = initPart(WeaponMeshPartId::Smg_Hardware, WeaponSurfaceMat::MachinedBarrel);
    b.addPicatinnyRail(0.080f, -0.020f, 0.305f, 0.021f);
    b.addCylinderZ({-0.021f, 0.050f, -0.092f}, 0.0042f, 0.0042f, 0.120f, 12); // left collapsing stock rod
    b.addCylinderZ({ 0.021f, 0.050f, -0.092f}, 0.0042f, 0.0042f, 0.120f, 12); // right collapsing stock rod
    b.addCylinderZ({0.0f, 0.052f, 0.325f}, 0.0115f, 0.0105f, 0.085f, 18); // heavy PDW barrel shroud
    b.addCylinderZ({ 0.022f, 0.064f, 0.215f}, 0.005f, 0.005f, 0.018f, 12); // left MP5 cocking handle knob
    b.addChamferBox({ 0.021f, 0.032f, 0.022f}, {0.005f, 0.008f, 0.022f}, 0.0015f); // ambidextrous fire selector
    b.addChamferBox({0.0f, 0.012f, 0.050f}, {0.006f, 0.022f, 0.006f}, 0.0015f, 0.22f);
  }

  // =========================================================================
  // 4. SHOTGUN (Breacher M1014 Combat Auto)
  // =========================================================================
  {
    auto b = initPart(WeaponMeshPartId::Shotgun_Body, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.050f, 0.105f}, {0.044f, 0.056f, 0.255f}, 0.007f);
    b.addChamferBox({-0.022f, 0.054f, 0.125f}, {0.006f, 0.022f, 0.078f}, 0.0015f, 0.0f, 16.0f, 0.75f); // shell ejection window
  }
  {
    auto b = initPart(WeaponMeshPartId::Shotgun_Accent, WeaponSurfaceMat::TacticalStipple);
    b.addChamferBox({0.0f, -0.032f, -0.008f}, {0.034f, 0.104f, 0.046f}, 0.0065f, 0.26f);
    // Angled combat shotgun tactical CQB stock + cheek riser (rear z = -0.218m)
    b.addChamferBox({0.0f, 0.032f, -0.118f}, {0.040f, 0.068f, 0.175f}, 0.008f, -0.08f);
    b.addChamferBox({0.0f, 0.026f, -0.208f}, {0.044f, 0.116f, 0.020f}, 0.005f, 0.0f, 14.0f, 0.70f);
    // Ribbed tactical forend
    b.addChamferBox({0.0f, 0.032f, 0.345f}, {0.048f, 0.044f, 0.255f}, 0.009f);
    for (int i = 0; i < 7; ++i) {
      b.addChamferBox({0.0f, 0.028f, 0.255f + i * 0.028f}, {0.051f, 0.036f, 0.010f}, 0.002f, 0.0f, 16.0f, 0.84f);
    }
  }
  {
    auto b = initPart(WeaponMeshPartId::Shotgun_Hardware, WeaponSurfaceMat::MachinedBarrel);
    b.addPicatinnyRail(0.079f, 0.015f, 0.215f, 0.021f);
    b.addCylinderZ({0.0f, 0.056f, 0.435f}, 0.0128f, 0.0122f, 0.415f, 20); // 18.5" smoothbore barrel
    b.addCylinderZ({0.0f, 0.026f, 0.420f}, 0.0122f, 0.0122f, 0.390f, 18); // full-length 7-shell mag tube
    b.addChamferBox({0.0f, 0.041f, 0.565f}, {0.030f, 0.046f, 0.018f}, 0.003f); // barrel/tube figure-8 clamp
    b.addCylinderZ({-0.028f, 0.054f, 0.145f}, 0.0055f, 0.0065f, 0.022f, 12); // oversized combat bolt knob (right)
    b.addRingZ({0.0f, 0.088f, 0.012f}, 0.0075f, 0.002f, 16, 6); // ghost-ring rear aperture
    b.addChamferBox({0.0f, 0.074f, 0.618f}, {0.014f, 0.016f, 0.016f}, 0.002f); // winged front post
  }

  // =========================================================================
  // 5. DMR (SR-25 / MK14 Precision Match Rifle)
  // =========================================================================
  {
    auto b = initPart(WeaponMeshPartId::Dmr_Body, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.062f, 0.105f}, {0.045f, 0.048f, 0.275f}, 0.0055f);
    b.addChamferBox({0.0f, 0.026f, 0.085f}, {0.043f, 0.040f, 0.225f}, 0.005f);
    b.addChamferBox({0.0f, -0.004f, 0.145f}, {0.046f, 0.050f, 0.088f}, 0.0045f); // 7.62 NATO straight magwell
  }
  {
    auto b = initPart(WeaponMeshPartId::Dmr_Accent, WeaponSurfaceMat::TacticalStipple);
    b.addChamferBox({0.0f, -0.038f, -0.006f}, {0.035f, 0.110f, 0.048f}, 0.0065f, 0.18f);
    // Long 15" precision octagonal M-LOK free-float handguard with dark M-LOK cutouts
    b.addChamferBox({0.0f, 0.056f, 0.395f}, {0.048f, 0.054f, 0.355f}, 0.010f);
    for (int i = 0; i < 7; ++i) {
      b.addChamferBox({0.0f, 0.056f, 0.255f + i * 0.046f}, {0.0492f, 0.013f, 0.025f}, 0.0018f, 0.0f, 18.0f, 0.20f);
    }
    // Precision PRS sniper buttstock + raised adjustable cheekpiece (rear z = -0.233m)
    b.addChamferBox({0.0f, 0.046f, -0.132f}, {0.044f, 0.078f, 0.175f}, 0.007f);
    b.addChamferBox({0.0f, 0.086f, -0.120f}, {0.038f, 0.022f, 0.115f}, 0.005f, 0.0f, 14.0f, 0.82f); // cheek riser
    b.addChamferBox({0.0f, 0.034f, -0.222f}, {0.046f, 0.120f, 0.022f}, 0.004f, 0.0f, 14.0f, 0.56f);
  }
  {
    auto b = initPart(WeaponMeshPartId::Dmr_Hardware, WeaponSurfaceMat::MachinedBarrel);
    b.addPicatinnyRail(0.088f, -0.028f, 0.568f, 0.022f);
    b.addPicatinnyRail(0.025f, 0.265f, 0.560f, 0.020f);
    b.addChamferBox({-0.0228f, 0.060f, 0.105f}, {0.006f, 0.019f, 0.066f}, 0.0012f, 0.0f, 20.0f, 1.42f); // Chrome match bolt carrier!
    b.addCylinderZ({0.0f, 0.056f, 0.625f}, 0.0118f, 0.0108f, 0.195f, 22); // 20" heavy fluted match barrel
    b.addChamferBox({0.0f, 0.060f, 0.578f}, {0.024f, 0.032f, 0.028f}, 0.003f); // adjustable gas block
    // Folded front precision bipod legs under forend tip
    b.addCylinderZ({-0.024f, 0.018f, 0.485f}, 0.0055f, 0.0050f, 0.155f, 12);
    b.addCylinderZ({ 0.024f, 0.018f, 0.485f}, 0.0055f, 0.0050f, 0.155f, 12);
    b.addChamferBox({0.0f, 0.012f, 0.058f}, {0.006f, 0.022f, 0.006f}, 0.0015f, 0.20f);
  }

  // =========================================================================
  // 6. MODULAR OPTICS + COATED SAPPHIRE LENS + ILLUMINATED RETICLE
  // =========================================================================
  {
    // Micro T2 Red Dot
    auto b = initPart(WeaponMeshPartId::Optic_RedDot, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.008f, 0.0f}, {0.028f, 0.016f, 0.042f}, 0.003f); // skeleton riser
    b.addCylinderZ({0.0f, 0.028f, 0.0f}, 0.0165f, 0.0165f, 0.068f, 22, false);
    b.addRingZ({0.0f, 0.028f,  0.034f}, 0.0155f, 0.0022f, 20, 8);
    b.addRingZ({0.0f, 0.028f, -0.034f}, 0.0155f, 0.0022f, 20, 8);
    b.addCylinderY({0.0f, 0.046f, 0.0f}, 0.0065f, 0.0065f, 0.008f, 14); // elevation cap
    b.addChamferBox({0.018f, 0.028f, 0.0f}, {0.008f, 0.014f, 0.014f}, 0.002f); // brightness dial
  }
  {
    // EXPS3 Holographic Sight
    auto b = initPart(WeaponMeshPartId::Optic_Holo, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.007f, 0.0f}, {0.036f, 0.014f, 0.078f}, 0.003f); // QD rail base
    // Outer protective aluminum hood (left wall, right wall, roof bridge)
    b.addChamferBox({-0.022f, 0.032f, 0.0f}, {0.006f, 0.042f, 0.074f}, 0.002f);
    b.addChamferBox({ 0.022f, 0.032f, 0.0f}, {0.006f, 0.042f, 0.074f}, 0.002f);
    b.addChamferBox({0.0f, 0.052f, 0.0f}, {0.048f, 0.006f, 0.074f}, 0.002f);
    b.addCylinderZ({0.014f, 0.014f, 0.032f}, 0.0075f, 0.0075f, 0.032f, 14); // transverse CR123 battery cap
  }
  {
    // 4x32 ACOG Prism Scope
    auto b = initPart(WeaponMeshPartId::Optic_Acog, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.006f, 0.0f}, {0.028f, 0.014f, 0.088f}, 0.003f);
    b.addCylinderZ({0.0f, 0.030f, -0.005f}, 0.016f, 0.0175f, 0.125f, 22, false);
    b.addCylinderZ({0.0f, 0.030f,  0.072f}, 0.0175f, 0.0225f, 0.042f, 22, false); // flared objective bell
    b.addRingZ({0.0f, 0.030f,  0.093f}, 0.0215f, 0.0024f, 20, 8);
    b.addRingZ({0.0f, 0.030f, -0.068f}, 0.0155f, 0.0022f, 20, 8);
    b.addChamferBox({0.0f, 0.050f, 0.015f}, {0.009f, 0.008f, 0.078f}, 0.002f); // fiber-optic collector housing
  }
  {
    // 8x Variable Long-Range Sniper Scope
    auto b = initPart(WeaponMeshPartId::Optic_Sniper, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.010f, -0.055f}, {0.028f, 0.022f, 0.022f}, 0.003f); // rear scope ring
    b.addChamferBox({0.0f, 0.010f,  0.065f}, {0.028f, 0.022f, 0.022f}, 0.003f); // front scope ring
    b.addCylinderZ({0.0f, 0.031f, 0.005f}, 0.0155f, 0.0155f, 0.215f, 22, false); // 30mm main tube
    b.addCylinderZ({0.0f, 0.031f, 0.135f}, 0.0160f, 0.0265f, 0.078f, 24, false); // 50mm objective bell
    b.addCylinderZ({0.0f, 0.031f, -0.118f}, 0.0205f, 0.0160f, 0.058f, 22, false); // ocular bell
    b.addRingZ({0.0f, 0.031f,  0.174f}, 0.0255f, 0.0024f, 22, 8);
    b.addRingZ({0.0f, 0.031f, -0.147f}, 0.0195f, 0.0022f, 20, 8);
    b.addCylinderY({0.0f, 0.052f, 0.005f}, 0.0105f, 0.0105f, 0.018f, 16); // tactical elevation turret
    b.addChamferBox({0.022f, 0.031f, 0.005f}, {0.014f, 0.018f, 0.018f}, 0.003f); // windage turret
  }
  {
    // Coated Sapphire Peripheral Glass Ring + Corner Specular Glint (leaves sight bore 100% clear for ADS!)
    auto b = initPart(WeaponMeshPartId::Optic_Lens, WeaponSurfaceMat::OpticGlass);
    b.addRingZ({0.0f, 0.0f, 0.0f}, 0.0138f, 0.0015f, 22, 8, 0.92f);
    b.addChamferBox({-0.0058f, 0.0078f, 0.0004f}, {0.0062f, 0.0013f, 0.0010f}, 0.0003f, 0.0f, 12.0f, 1.0f);
  }
  {
    // Crisp Illuminated Holographic Ring + Center Dot Reticle
    auto b = initPart(WeaponMeshPartId::Optic_Reticle, WeaponSurfaceMat::OpticGlass);
    b.addCylinderZ({0.0f, 0.0f, 0.0f}, 0.0024f, 0.0024f, 0.0022f, 12, true, 8.0f, 1.0f);
    b.addRingZ({0.0f, 0.0f, 0.0f}, 0.0085f, 0.0009f, 18, 6, 1.0f);
  }

  // =========================================================================
  // 7. MODULAR MUZZLE DEVICES
  // =========================================================================
  {
    // Ti-Baffle Cylindrical Suppressor + knurled QD mount collar
    auto b = initPart(WeaponMeshPartId::Muzzle_Suppressor, WeaponSurfaceMat::MachinedBarrel);
    b.addCylinderZ({0.0f, 0.0f, 0.018f}, 0.0175f, 0.0185f, 0.036f, 20); // QD locking collar
    b.addCylinderZ({0.0f, 0.0f, 0.105f}, 0.0195f, 0.0195f, 0.145f, 24); // main titanium can
    b.addRingZ({0.0f, 0.0f, 0.045f}, 0.0198f, 0.0014f, 20, 6);
    b.addRingZ({0.0f, 0.0f, 0.176f}, 0.0165f, 0.0022f, 20, 6);
  }
  {
    // 3-Chamber Match Muzzle Brake / Compensator
    auto b = initPart(WeaponMeshPartId::Muzzle_Compensator, WeaponSurfaceMat::MachinedBarrel);
    b.addChamferBox({0.0f, 0.0f, 0.032f}, {0.026f, 0.024f, 0.064f}, 0.004f);
    for (int i = 0; i < 3; ++i) {
      b.addChamferBox({0.0f, 0.0f, 0.016f + i * 0.016f}, {0.0285f, 0.012f, 0.007f}, 0.001f, 0.0f, 18.0f, 0.55f);
    }
    b.addCylinderZ({0.0f, 0.0f, 0.065f}, 0.0095f, 0.0085f, 0.008f, 16);
  }
  {
    // Osprey Eccentric Polygonal Flat-Profile Suppressor
    auto b = initPart(WeaponMeshPartId::Muzzle_Osprey, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, -0.006f, 0.095f}, {0.033f, 0.044f, 0.185f}, 0.0065f);
    b.addChamferBox({0.0f, -0.028f, 0.018f}, {0.018f, 0.008f, 0.028f}, 0.002f); // eccentric cam latch
    b.addCylinderZ({0.0f, 0.0f, 0.188f}, 0.0095f, 0.0095f, 0.008f, 16);
  }
  {
    // Cordura Thermal-Mirage Wrapped Suppressor + cinch straps
    auto b = initPart(WeaponMeshPartId::Muzzle_Wrapped, WeaponSurfaceMat::TacticalStipple);
    b.addCylinderZ({0.0f, 0.0f, 0.098f}, 0.0218f, 0.0218f, 0.155f, 22);
    for (int i = 0; i < 4; ++i) {
      b.addRingZ({0.0f, 0.0f, 0.038f + i * 0.038f}, 0.0222f, 0.0018f, 20, 6, 0.78f);
    }
    b.addCylinderZ({0.0f, 0.0f, 0.184f}, 0.0165f, 0.0155f, 0.022f, 18, true, 16.0f, 0.85f);
  }

  // =========================================================================
  // 8. MODULAR UNDERBARREL ATTACHMENTS
  // =========================================================================
  {
    // Stubby Stippled Vertical Foregrip
    auto b = initPart(WeaponMeshPartId::Under_VertGrip, WeaponSurfaceMat::TacticalStipple);
    b.addChamferBox({0.0f, -0.004f, 0.0f}, {0.030f, 0.014f, 0.044f}, 0.003f);
    b.addCylinderY({0.0f, -0.046f, 0.0f}, 0.0155f, 0.0145f, 0.076f, 18);
    b.addCylinderY({0.0f, -0.084f, 0.0f}, 0.0168f, 0.0160f, 0.010f, 18, 16.0f, 0.82f);
  }
  {
    // AN/PEQ-15 Tactical Laser & IR Illuminator Box
    auto b = initPart(WeaponMeshPartId::Under_PeqLaser, WeaponSurfaceMat::TacticalStipple);
    b.addChamferBox({0.0f, -0.014f, 0.0f}, {0.046f, 0.024f, 0.082f}, 0.0045f);
    b.addCylinderZ({-0.013f, -0.014f, 0.045f}, 0.0065f, 0.0065f, 0.012f, 14); // visible/IR laser emitter
    b.addCylinderZ({ 0.013f, -0.014f, 0.045f}, 0.0080f, 0.0080f, 0.014f, 14); // IR illuminator bezel
    b.addCylinderY({0.0f, -0.001f, -0.008f}, 0.0085f, 0.0085f, 0.006f, 12, 14.0f, 0.75f); // mode selector
  }
  {
    // Ergonomic Angled Foregrip (AFG) + Thumb-Stop
    auto b = initPart(WeaponMeshPartId::Under_AngledGrip, WeaponSurfaceMat::TacticalStipple);
    b.addChamferBox({0.0f, -0.006f, 0.0f}, {0.028f, 0.012f, 0.108f}, 0.003f);
    b.addChamferBox({0.0f, -0.020f, -0.012f}, {0.028f, 0.024f, 0.078f}, 0.0045f, -0.34f);
    b.addChamferBox({0.0f, -0.022f,  0.044f}, {0.028f, 0.026f, 0.016f}, 0.0035f,  0.25f); // front index stop
  }

  // =========================================================================
  // 9. MODULAR MAGAZINES (Curved Ribbed PMAG & 50-Round Drum)
  // =========================================================================
  {
    auto b = initPart(WeaponMeshPartId::Mag_Curved, WeaponSurfaceMat::TacticalStipple);
    b.addChamferBox({0.0f, 0.018f, 0.0f}, {0.026f, 0.085f, 0.060f}, 0.004f);
    b.addChamferBox({0.0f, -0.052f, 0.010f}, {0.026f, 0.082f, 0.060f}, 0.004f, -0.16f);
    for (int i = 0; i < 4; ++i) {
      b.addChamferBox({0.0f, -0.015f - i * 0.020f, 0.002f + i * 0.003f}, {0.0285f, 0.006f, 0.062f}, 0.0015f, -0.12f, 16.0f, 0.85f);
    }
    b.addChamferBox({0.0f, -0.094f, 0.018f}, {0.030f, 0.014f, 0.066f}, 0.003f, -0.16f, 14.0f, 0.78f); // Ranger floorplate
  }
  {
    auto b = initPart(WeaponMeshPartId::Mag_Drum, WeaponSurfaceMat::MachinedBarrel);
    b.addChamferBox({0.0f, 0.032f, 0.0f}, {0.026f, 0.068f, 0.056f}, 0.0035f); // feed tower
    b.addCylinderZ({0.0f, -0.038f, 0.0f}, 0.064f, 0.064f, 0.072f, 24);        // 50-rd drum housing
    b.addRingZ({0.0f, -0.038f,  0.036f}, 0.048f, 0.003f, 20, 6);
    b.addRingZ({0.0f, -0.038f, -0.036f}, 0.048f, 0.003f, 20, 6);
    b.addCylinderZ({0.0f, -0.038f, 0.038f}, 0.018f, 0.018f, 0.008f, 16);      // ratcheting tension hub
  }

  // =========================================================================
  // 10. FIRST-PERSON TACTICAL ARMORED FOREARM & HARD-KNUCKLE GLOVE
  // =========================================================================
  {
    auto b = initPart(WeaponMeshPartId::Fpv_Forearm, WeaponSurfaceMat::TacticalStipple);
    b.addCylinderZ({0.0f, 0.0f, 0.0f}, 0.046f, 0.036f, 0.28f, 16);
    b.addChamferBox({0.0f, 0.034f, 0.02f}, {0.056f, 0.018f, 0.18f}, 0.005f, 0.0f, 14.0f, 0.88f); // forearm armor plate
    b.addRingZ({0.0f, 0.0f, 0.125f}, 0.037f, 0.0045f, 16, 6, 0.75f); // tactical wrist cuff / watch strap
  }
  {
    auto b = initPart(WeaponMeshPartId::Fpv_GloveHand, WeaponSurfaceMat::ReceiverAnodized);
    b.addChamferBox({0.0f, 0.0f, 0.0f}, {0.078f, 0.052f, 0.088f}, 0.014f);
    for (int k = 0; k < 4; ++k) {
      const float kx = -0.025f + static_cast<float>(k) * 0.0165f;
      b.addChamferBox({kx, 0.024f, 0.022f}, {0.014f, 0.014f, 0.024f}, 0.004f, 0.0f, 16.0f, 1.08f); // carbon knuckles
      b.addChamferBox({kx, -0.006f, 0.046f}, {0.015f, 0.034f, 0.024f}, 0.005f, 0.25f, 16.0f, 0.82f); // curled fingers
    }
    b.addChamferBox({0.042f, -0.004f, 0.012f}, {0.024f, 0.026f, 0.052f}, 0.006f, 0.18f, 16.0f, 0.86f); // thumb
  }
}

float WeaponSystem3D::opticSightLineY(const WeaponSlotState& w) {
  const WeaponMountSpec ms = mountSpecForWeapon(w.id);
  if (w.optic == WeaponOpticKind::IronSights) {
    return ms.opticPos.y + 0.012f;
  }
  return ms.opticPos.y + opticAxisOffsetLocalY(w.optic) * ms.opticScale;
}

WeaponReloadKinematics WeaponSystem3D::evaluateReloadKinematics(
  const std::string& weaponId,
  WeaponMagKind magKind,
  float reloadProgress01
) {
  WeaponReloadKinematics out{};
  const WeaponMountSpec ms = mountSpecForWeapon(weaponId);
  const bool isPistol = (weaponId == "pistol" || weaponId == "pistol_sd");
  const bool isShotgun = (weaponId == "shotgun");
  const bool isSmg = (weaponId == "smg");
  const bool isDrum = (magKind == WeaponMagKind::Drum);
  const bool isExtended = (magKind == WeaponMagKind::Extended);
  const bool hasBoxOrDrum = ms.hasBoxMag || isDrum;

  glm::vec3 baseMagPos = ms.hasBoxMag ? ms.magPos : glm::vec3(0.0f, -0.018f, 0.125f);
  if (!(isDrum && !isPistol)) {
    if (isExtended) {
      baseMagPos.y -= 0.022f;
    } else if (isDrum && isPistol) {
      baseMagPos.y -= 0.034f;
    }
  }

  out.showPrimaryMag = hasBoxOrDrum;
  out.primaryMagLocalPos = baseMagPos;
  out.primaryMagLocalRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

  const float r = std::clamp(reloadProgress01, 0.0f, 1.0f);
  if (r <= 0.001f || r >= 0.999f) {
    return out;
  }

  auto sstep = [](float a, float b, float x) -> float {
    const float u = std::clamp((x - a) / std::max(1e-4f, b - a), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
  };
  auto bezier2 = [](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, float t) -> glm::vec3 {
    const float omt = 1.0f - t;
    return omt * omt * p0 + 2.0f * omt * t * p1 + t * t * p2;
  };

  out.cantEnvelope = sstep(0.0f, 0.14f, r) * (1.0f - sstep(0.88f, 1.0f, r));
  out.overrideLeftHand = true;

  // ---------------------------------------------------------------------------
  // CASE 1: Tube-Fed Combat Shotgun (shell-by-shell port loading + forend check)
  // ---------------------------------------------------------------------------
  if (isShotgun && !isDrum) {
    out.showPrimaryMag = false;
    const glm::vec3 beltCaddy(+0.115f, -0.320f, -0.175f);
    const glm::vec3 portApproach(0.0f, -0.028f, +0.125f);
    const glm::vec3 portInserted(0.0f, +0.012f, +0.125f);
    const glm::vec3 shellPalmOff(+0.010f, -0.014f, -0.006f);
    const glm::vec3 shellF = glm::normalize(glm::vec3(-0.34f, +0.16f, +0.92f));
    const glm::vec3 shellP = glm::normalize(glm::vec3(-0.22f, +0.96f, -0.18f));

    if (r < 0.78f) {
      out.leftHandOverrideBlend = sstep(0.0f, 0.10f, r);
      const float cycStart = (r < 0.45f) ? 0.10f : 0.45f;
      const float cycEnd   = (r < 0.45f) ? 0.45f : 0.78f;
      const float u = std::clamp((r - cycStart) / (cycEnd - cycStart), 0.0f, 1.0f);
      if (r < 0.10f) {
        out.leftHandLocalAnchor = beltCaddy + shellPalmOff;
        out.leftHandLocalF = shellF;
        out.leftHandLocalP = shellP;
        out.leftFingerCurlScale = 0.65f;
      } else if (u < 0.28f) {
        const float t = sstep(0.0f, 0.28f, u);
        out.leftHandLocalAnchor = glm::mix(portApproach + shellPalmOff, beltCaddy + shellPalmOff, (r < 0.45f) ? 1.0f : t);
        out.leftHandLocalF = shellF;
        out.leftHandLocalP = shellP;
        out.leftFingerCurlScale = 0.72f;
      } else if (u < 0.74f) {
        const float t = sstep(0.28f, 0.74f, u);
        out.showShotgunShell = true;
        out.shellLocalPos = bezier2(beltCaddy, glm::vec3(+0.055f, -0.16f, +0.02f), portApproach, t);
        out.shellLocalRot = glm::angleAxis(glm::mix(0.38f, -0.18f, t), glm::vec3(1.0f, 0.0f, 0.0f));
        out.leftHandLocalAnchor = out.shellLocalPos + out.shellLocalRot * shellPalmOff;
        out.leftHandLocalF = glm::normalize(out.shellLocalRot * shellF);
        out.leftHandLocalP = glm::normalize(out.shellLocalRot * shellP);
        out.leftFingerCurlScale = 1.02f;
      } else {
        const float t = sstep(0.74f, 1.0f, u);
        out.showShotgunShell = (u < 0.94f);
        out.shellLocalPos = glm::mix(portApproach, portInserted, t);
        out.shellLocalRot = glm::angleAxis(glm::mix(-0.18f, 0.0f, t), glm::vec3(1.0f, 0.0f, 0.0f));
        out.leftHandLocalAnchor = out.shellLocalPos + shellPalmOff;
        out.leftHandLocalF = shellF;
        out.leftHandLocalP = shellP;
        out.leftFingerCurlScale = 0.78f;
        const float click = std::sin(t * kPi);
        out.gunImpulseCanon.y += 0.011f * click;
      }
    } else {
      // Bolt-release / forend rack check & return
      const glm::vec3 boltKnob(-0.022f, +0.048f, +0.145f);
      const float tRack = sstep(0.78f, 0.86f, r);
      out.leftHandLocalAnchor = glm::mix(portInserted + glm::vec3(+0.02f, -0.02f, 0.0f), boltKnob, tRack);
      out.leftHandLocalF = glm::normalize(glm::vec3(-0.78f, +0.18f, +0.60f));
      out.leftHandLocalP = glm::normalize(glm::vec3(-0.18f, +0.96f, -0.20f));
      out.leftFingerCurlScale = 0.85f;
      out.leftHandOverrideBlend = 1.0f - sstep(0.89f, 1.0f, r);
      if (r >= 0.83f && r <= 0.90f) {
        const float snap = std::sin(std::clamp((r - 0.83f) / 0.07f, 0.0f, 1.0f) * kPi);
        out.gunImpulseCanon.z -= 0.012f * snap;
      }
    }
    return out;
  }

  // ---------------------------------------------------------------------------
  // CASE 2: Semi-Auto Pistol Speed Reload (drop spent mag free, draw fresh mag from coat, heel seat & rack slide)
  // ---------------------------------------------------------------------------
  if (isPistol) {
    const glm::vec3 magGripOff(+0.010f, -0.076f, +0.008f); // Left palm heels baseplate below right hand
    const glm::vec3 magF = glm::normalize(glm::vec3(-0.60f, +0.12f, +0.79f));
    const glm::vec3 magP = glm::normalize(glm::vec3(-0.30f, +0.91f, -0.28f));
    const glm::vec3 clearPos = baseMagPos + glm::vec3(0.0f, -0.118f, -0.028f);
    const glm::vec3 pouchPos(+0.125f, -0.340f, -0.115f);
    const glm::quat pouchRot =
      glm::angleAxis(0.46f, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(-0.24f, glm::vec3(0.0f, 0.0f, 1.0f));

    // Slide locks back on empty at start, pulls extra 5mm at r=0.82, and snaps into battery at r=0.87!
    if (r < 0.80f) {
      out.slideOffsetZ = -0.028f * sstep(0.0f, 0.07f, r);
    } else if (r < 0.84f) {
      out.slideOffsetZ = glm::mix(-0.028f, -0.034f, sstep(0.80f, 0.84f, r));
    } else if (r < 0.88f) {
      out.slideOffsetZ = glm::mix(-0.034f, 0.0f, sstep(0.84f, 0.88f, r));
    }

    // Spent pistol magazine drops straight out on button press at r=0.10 under real gravity
    if (r >= 0.10f && r <= 0.52f) {
      const float dtDrop = (r - 0.10f) * 1.85f;
      out.showDroppedMag = true;
      out.droppedMagLocalPos = baseMagPos + glm::vec3(+0.015f * dtDrop, -0.62f * dtDrop - 4.1f * dtDrop * dtDrop, -0.15f * dtDrop);
      out.droppedMagLocalRot =
        glm::angleAxis(-2.8f * dtDrop, glm::vec3(1.0f, 0.0f, 0.0f)) *
        glm::angleAxis(+1.7f * dtDrop, glm::vec3(0.0f, 0.0f, 1.0f));
      out.droppedMagScale = 1.0f - sstep(0.38f, 0.52f, r);
    }

    out.leftHandOverrideBlend = sstep(0.0f, 0.12f, r) * (1.0f - sstep(0.90f, 1.0f, r));

    if (r < 0.10f) {
      out.showPrimaryMag = true;
      out.primaryMagLocalPos = baseMagPos;
      out.leftHandLocalAnchor = glm::mix(glm::vec3(+0.022f, -0.020f, +0.012f), pouchPos + pouchRot * magGripOff, sstep(0.0f, 0.28f, r));
      out.leftHandLocalF = glm::normalize(pouchRot * magF);
      out.leftHandLocalP = glm::normalize(pouchRot * magP);
      out.leftFingerCurlScale = 0.60f;
    } else if (r < 0.28f) {
      // Empty grip while left hand reaches into jacket/belt mag carrier
      out.showPrimaryMag = false;
      const float tReach = sstep(0.0f, 0.28f, r);
      out.leftHandLocalAnchor = glm::mix(glm::vec3(+0.022f, -0.020f, +0.012f), pouchPos + pouchRot * magGripOff, tReach);
      out.leftHandLocalF = glm::normalize(pouchRot * magF);
      out.leftHandLocalP = glm::normalize(pouchRot * magP);
      out.leftFingerCurlScale = 0.75f;
    } else if (r < 0.56f) {
      // Draw fresh pistol mag 1:1 in left hand & index beneath flared magwell
      out.showPrimaryMag = true;
      const float tDraw = sstep(0.28f, 0.56f, r);
      out.primaryMagLocalPos = bezier2(pouchPos, glm::vec3(+0.068f, -0.225f, -0.045f), clearPos, tDraw);
      out.primaryMagLocalRot = glm::normalize(glm::slerp(pouchRot, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), tDraw));
      out.leftHandLocalAnchor = out.primaryMagLocalPos + out.primaryMagLocalRot * magGripOff;
      out.leftHandLocalF = glm::normalize(out.primaryMagLocalRot * magF);
      out.leftHandLocalP = glm::normalize(out.primaryMagLocalRot * magP);
      out.leftFingerCurlScale = 1.05f;
    } else if (r < 0.70f) {
      // Heel-slam fresh mag straight up into pistol grip!
      out.showPrimaryMag = true;
      const float tSeat = sstep(0.56f, 0.67f, r);
      out.primaryMagLocalPos = glm::mix(clearPos, baseMagPos, tSeat);
      out.primaryMagLocalRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
      out.leftHandLocalAnchor = out.primaryMagLocalPos + magGripOff;
      out.leftHandLocalF = magF;
      out.leftHandLocalP = magP;
      out.leftFingerCurlScale = 0.85f;
      if (r >= 0.65f) {
        const float tap = std::sin(std::clamp((r - 0.65f) / 0.06f, 0.0f, 1.0f) * kPi);
        out.gunImpulseCanon.y += 0.015f * tap;
      }
    } else {
      // Overhand rear slide rack & release into battery
      out.showPrimaryMag = true;
      out.primaryMagLocalPos = baseMagPos;
      const glm::vec3 slideSerrations(+0.014f, +0.052f + out.slideOffsetZ * 0.0f, -0.012f + out.slideOffsetZ);
      const float tUp = sstep(0.70f, 0.79f, r);
      out.leftHandLocalAnchor = glm::mix(baseMagPos + magGripOff, slideSerrations, tUp);
      out.leftHandLocalF = glm::normalize(glm::vec3(-0.78f, -0.22f, +0.58f));
      out.leftHandLocalP = glm::normalize(glm::vec3(-0.22f, -0.92f, -0.32f));
      out.leftFingerCurlScale = 0.95f;
      if (r >= 0.84f && r <= 0.90f) {
        const float snap = std::sin(std::clamp((r - 0.84f) / 0.06f, 0.0f, 1.0f) * kPi);
        out.gunImpulseCanon.z += 0.012f * snap;
      }
    }
    return out;
  }

  // ---------------------------------------------------------------------------
  // CASE 3: Rifle / Carbine / SMG / DMR / Drum Shotgun Tactical Box-Mag Reload
  // ---------------------------------------------------------------------------
  const glm::vec3 magGripOff = isDrum
    ? glm::vec3(+0.054f, -0.050f, +0.004f)
    : glm::vec3(+0.015f, -0.048f, +0.006f);
  const glm::vec3 magF = isDrum
    ? glm::normalize(glm::vec3(-0.55f, -0.18f, +0.81f))
    : glm::normalize(glm::vec3(-0.42f, -0.10f, +0.90f));
  const glm::vec3 magP = isDrum
    ? glm::normalize(glm::vec3(-0.80f, +0.42f, -0.42f))
    : glm::normalize(glm::vec3(-0.89f, +0.12f, -0.44f));

  const glm::vec3 clearPos = baseMagPos + glm::vec3(0.0f, -0.135f, +0.018f);
  const glm::vec3 pouchPos(+0.125f, -0.355f, -0.225f);
  const glm::quat pouchRot =
    glm::angleAxis(0.48f, glm::vec3(1.0f, 0.0f, 0.0f)) *
    glm::angleAxis(-0.24f, glm::vec3(0.0f, 0.0f, 1.0f));
  const glm::quat clearTilt = glm::angleAxis(-0.10f, glm::vec3(1.0f, 0.0f, 0.0f));

  // Spent magazine drops free at r=0.27 after Julian strips it clear of the magwell!
  if (r >= 0.27f && r <= 0.64f) {
    const float dtDrop = (r - 0.27f) * 1.85f;
    out.showDroppedMag = true;
    out.droppedMagLocalPos = clearPos + glm::vec3(+0.03f * dtDrop, -0.72f * dtDrop - 4.2f * dtDrop * dtDrop, +0.04f * dtDrop);
    out.droppedMagLocalRot =
      glm::angleAxis(-0.10f - 2.9f * dtDrop, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(+2.1f * dtDrop, glm::vec3(0.0f, 0.0f, 1.0f));
    out.droppedMagScale = 1.0f - sstep(0.50f, 0.64f, r);
  }

  out.leftHandOverrideBlend = sstep(0.0f, 0.13f, r) * (1.0f - sstep(0.90f, 1.0f, r));

  if (r < 0.14f) {
    // Stage 1: Left hand moves from foregrip to wrap directly around seated magazine
    out.showPrimaryMag = true;
    out.primaryMagLocalPos = baseMagPos;
    out.leftHandLocalAnchor = baseMagPos + magGripOff;
    out.leftHandLocalF = magF;
    out.leftHandLocalP = magP;
    out.leftFingerCurlScale = 1.02f;
  } else if (r < 0.27f) {
    // Stage 2: Left hand strips spent magazine straight down out of magwell (1:1 locked!)
    out.showPrimaryMag = true;
    const float tStrip = sstep(0.14f, 0.27f, r);
    out.primaryMagLocalPos = glm::mix(baseMagPos, clearPos, tStrip);
    out.primaryMagLocalRot = glm::normalize(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), clearTilt, tStrip));
    out.leftHandLocalAnchor = out.primaryMagLocalPos + out.primaryMagLocalRot * magGripOff;
    out.leftHandLocalF = glm::normalize(out.primaryMagLocalRot * magF);
    out.leftHandLocalP = glm::normalize(out.primaryMagLocalRot * magP);
    out.leftFingerCurlScale = 1.06f;
    out.gunImpulseCanon.y -= 0.009f * std::sin(tStrip * kPi);
  } else if (r < 0.40f) {
    // Stage 3: Spent mag falls away; empty left hand reaches into inside-jacket / belt mag carrier
    out.showPrimaryMag = false;
    const float tReach = sstep(0.27f, 0.40f, r);
    out.leftHandLocalAnchor = glm::mix(clearPos + clearTilt * magGripOff, pouchPos + pouchRot * magGripOff, tReach);
    const glm::quat handRot = glm::normalize(glm::slerp(clearTilt, pouchRot, tReach));
    out.leftHandLocalF = glm::normalize(handRot * magF);
    out.leftHandLocalP = glm::normalize(handRot * magP);
    out.leftFingerCurlScale = glm::mix(0.48f, 0.98f, tReach);
  } else if (r < 0.62f) {
    // Stage 4: Left hand draws fresh magazine from suit jacket pouch & sweeps it under empty magwell (1:1 locked!)
    out.showPrimaryMag = true;
    const float tDraw = sstep(0.40f, 0.62f, r);
    out.primaryMagLocalPos = bezier2(pouchPos, glm::vec3(+0.075f, -0.245f, +0.015f), clearPos, tDraw);
    out.primaryMagLocalRot = glm::normalize(glm::slerp(pouchRot, clearTilt, tDraw));
    out.leftHandLocalAnchor = out.primaryMagLocalPos + out.primaryMagLocalRot * magGripOff;
    out.leftHandLocalF = glm::normalize(out.primaryMagLocalRot * magF);
    out.leftHandLocalP = glm::normalize(out.primaryMagLocalRot * magP);
    out.leftFingerCurlScale = 1.08f;
  } else if (r < 0.74f) {
    // Stage 5: Left hand drives fresh magazine straight up into magwell & seats with tactile upward click!
    out.showPrimaryMag = true;
    const float tSeat = sstep(0.62f, 0.72f, r);
    out.primaryMagLocalPos = glm::mix(clearPos, baseMagPos, tSeat);
    out.primaryMagLocalRot = glm::normalize(glm::slerp(clearTilt, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), tSeat));
    out.leftHandLocalAnchor = out.primaryMagLocalPos + out.primaryMagLocalRot * magGripOff;
    out.leftHandLocalF = glm::normalize(out.primaryMagLocalRot * magF);
    out.leftHandLocalP = glm::normalize(out.primaryMagLocalRot * magP);
    out.leftFingerCurlScale = 1.04f;
    if (r >= 0.70f) {
      const float tap = std::sin(std::clamp((r - 0.70f) / 0.06f, 0.0f, 1.0f) * kPi);
      out.gunImpulseCanon.y += 0.016f * tap;
      out.gunImpulseCanon.z -= 0.006f * tap;
    }
  } else {
    // Stage 6: Fresh magazine locked in magwell; left palm slaps bolt-catch paddle (or MP5 cocking handle)
    out.showPrimaryMag = true;
    out.primaryMagLocalPos = baseMagPos;
    const glm::vec3 boltAnchor = isSmg
      ? glm::vec3(+0.026f, +0.064f, +0.215f)
      : glm::vec3(+0.028f, +0.026f, +0.082f);
    const glm::vec3 boltWindup = boltAnchor + glm::vec3(+0.032f, +0.012f, isSmg ? +0.020f : 0.0f);
    glm::vec3 targetAnc = boltAnchor;
    if (r < 0.81f) {
      targetAnc = glm::mix(baseMagPos + magGripOff, boltWindup, sstep(0.74f, 0.81f, r));
    } else if (r < 0.85f) {
      targetAnc = glm::mix(boltWindup, boltAnchor, sstep(0.81f, 0.85f, r));
    }
    out.leftHandLocalAnchor = targetAnc;
    out.leftHandLocalF = glm::normalize(glm::vec3(-0.18f, +0.22f, +0.96f));
    out.leftHandLocalP = glm::normalize(glm::vec3(-0.96f, +0.16f, -0.22f));
    out.leftFingerCurlScale = 0.42f;
    if (r >= 0.83f && r <= 0.89f) {
      const float slap = std::sin(std::clamp((r - 0.83f) / 0.06f, 0.0f, 1.0f) * kPi);
      out.gunImpulseCanon.x -= 0.008f * slap;
      out.gunImpulseCanon.z -= 0.011f * slap;
    }
  }

  return out;
}

void WeaponSystem3D::appendAssembledWeapon(
  const glm::vec3& gripWorldPos,
  const glm::quat& gunWorldRot,
  const WeaponSlotState& w,
  float recoil01,
  float reloadProgress01,
  float uniformScale,
  bool castShadow,
  std::vector<WeaponPartDrawInstance>& outInstances
) {
  if (w.isMelee) return;

  glm::vec3 bodyCol, accCol, hwCol;
  float bodyRough = 0.34f, bodyMetal = 0.85f;
  float accRough = 0.56f, accMetal = 0.22f;
  float hwRough = 0.26f, hwMetal = 0.92f;
  GameSession::weaponFinishPbr(w.bodyFinish, w.surfaceSheen, bodyCol, bodyRough, bodyMetal, nullptr);
  GameSession::weaponFinishPbr(w.accentFinish, w.surfaceSheen * 0.75f, accCol, accRough, accMetal, nullptr);
  GameSession::weaponFinishPbr(w.hardwareFinish, std::min(1.0f, w.surfaceSheen + 0.20f), hwCol, hwRough, hwMetal, nullptr);

  // Enforce authentic three-material gunsmith contrast:
  // 1) Anodized billet receiver: satin metallic sheen so CNC brush/scratches & bevels pop
  if (w.bodyFinish == WeaponFinishKind::Obsidian) {
    bodyCol = glm::max(bodyCol * 1.45f, glm::vec3(0.32f, 0.35f, 0.40f)); // Type-III hardcoat gunmetal slate
  }
  bodyRough = std::clamp(bodyRough * 0.86f, 0.16f, 0.46f);
  bodyMetal = std::clamp(bodyMetal, 0.78f, 0.96f);

  // 2) Laser-stippled polymer furniture (grip, M-LOK handguard, SOPMOD stock, PMAG): matte non-metallic
  if (w.accentFinish == WeaponFinishKind::Obsidian) {
    accCol = glm::vec3(0.22f, 0.225f, 0.215f); // warm tactical charcoal polymer
  } else if (w.accentFinish == w.bodyFinish) {
    accCol *= 0.80f;
  }
  accRough = std::clamp(accRough + 0.18f, 0.62f, 0.90f);
  accMetal = (w.accentFinish == WeaponFinishKind::Gold || w.accentFinish == WeaponFinishKind::Titanium ||
              w.accentFinish == WeaponFinishKind::Cobalt)
    ? accMetal
    : 0.18f;

  // 3) Match-grade fluted barrel, Picatinny rails, gas tube & controls: crisp machined steel
  hwCol = glm::max(hwCol * 1.12f, glm::vec3(0.46f, 0.49f, 0.54f));
  hwRough = std::clamp(hwRough * 0.78f, 0.14f, 0.38f);
  hwMetal = std::max(hwMetal, 0.94f);
  const glm::vec3 retCol = GameSession::weaponReticleColor(w.reticleColorIdx, nullptr);

  auto pushPart = [&](
    WeaponMeshPartId part,
    const glm::vec3& localPos,
    const glm::vec3& localScale,
    const glm::vec3& col,
    float rough,
    float metal,
    float emissive = 0.0f,
    const glm::quat& localRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
  ) {
    WeaponPartDrawInstance inst{};
    inst.part = part;
    inst.pos = gripWorldPos + gunWorldRot * (localPos * uniformScale);
    inst.rot = gunWorldRot * localRot;
    inst.scale = localScale * uniformScale;
    inst.color = col;
    inst.roughness = rough;
    inst.metallic = metal;
    inst.emissive = emissive;
    inst.castShadow = castShadow;
    outInstances.push_back(inst);
  };

  WeaponMeshPartId bodyId = WeaponMeshPartId::Carbine_Body;
  WeaponMeshPartId accId = WeaponMeshPartId::Carbine_Accent;
  WeaponMeshPartId hwId = WeaponMeshPartId::Carbine_Hardware;
  const bool isPistol = (w.id == "pistol" || w.id == "pistol_sd");
  if (isPistol) {
    bodyId = WeaponMeshPartId::Pistol_Body;
    accId = WeaponMeshPartId::Pistol_Accent;
    hwId = WeaponMeshPartId::Pistol_Hardware;
  } else if (w.id == "smg") {
    bodyId = WeaponMeshPartId::Smg_Body;
    accId = WeaponMeshPartId::Smg_Accent;
    hwId = WeaponMeshPartId::Smg_Hardware;
  } else if (w.id == "shotgun") {
    bodyId = WeaponMeshPartId::Shotgun_Body;
    accId = WeaponMeshPartId::Shotgun_Accent;
    hwId = WeaponMeshPartId::Shotgun_Hardware;
  } else if (w.id == "dmr") {
    bodyId = WeaponMeshPartId::Dmr_Body;
    accId = WeaponMeshPartId::Dmr_Accent;
    hwId = WeaponMeshPartId::Dmr_Hardware;
  }

  const WeaponMountSpec ms = mountSpecForWeapon(w.id);
  const WeaponReloadKinematics relKin = evaluateReloadKinematics(w.id, w.mag, reloadProgress01);

  // Pistol slide reciprocates backward on shot kick & locks back until racked forward into battery!
  const float slideKickZ = isPistol
    ? (-recoil01 * 0.032f + relKin.slideOffsetZ)
    : 0.0f;

  pushPart(bodyId, {0.0f, 0.0f, slideKickZ}, {1.0f, 1.0f, 1.0f}, bodyCol, bodyRough, bodyMetal);
  pushPart(accId, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, accCol, accRough, accMetal);
  pushPart(hwId, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, hwCol, hwRough, hwMetal);

  // Custom Laser-Engraved Receiver Serial Plate (visible in 1st-person viewmodel & Gunsmith Studio)
  if (!w.serialTag.empty()) {
    const glm::vec3 plateCol = (w.bodyFinish == WeaponFinishKind::Gold)
      ? glm::vec3(0.14f, 0.14f, 0.16f)
      : glm::vec3(0.86f, 0.74f, 0.42f);
    const glm::vec3 plateLocal(isPistol ? -0.0145f : -0.0205f, isPistol ? 0.036f : 0.044f, (isPistol ? 0.035f : 0.055f) + slideKickZ);
    pushPart(WeaponMeshPartId::Optic_Lens, plateLocal, glm::vec3(0.06f, 0.30f, 1.35f), plateCol, 0.22f, 0.94f);
  }

  // Modular Magazine(s): renders both the tumbling gravity-dropped spent mag AND the fresh mag locked in Julian's left hand!
  if (ms.hasBoxMag || w.mag == WeaponMagKind::Drum) {
    const bool useDrumMesh = (w.mag == WeaponMagKind::Drum && !isPistol);
    const WeaponMeshPartId magPartId = useDrumMesh ? WeaponMeshPartId::Mag_Drum : WeaponMeshPartId::Mag_Curved;
    glm::vec3 mScale = useDrumMesh ? glm::vec3(1.0f) : ms.magScale;
    if (!useDrumMesh) {
      if (w.mag == WeaponMagKind::Extended) mScale.y *= 1.34f;
      else if (w.mag == WeaponMagKind::Drum && isPistol) mScale.y *= 1.55f;
    }
    const glm::vec3& magCol = useDrumMesh ? hwCol : accCol;
    const float magRough = useDrumMesh ? hwRough : accRough;
    const float magMetal = useDrumMesh ? hwMetal : accMetal;

    if (relKin.showPrimaryMag) {
      pushPart(magPartId, relKin.primaryMagLocalPos, mScale, magCol, magRough, magMetal, 0.0f, relKin.primaryMagLocalRot);
    }
    if (relKin.showDroppedMag && relKin.droppedMagScale > 0.02f) {
      // Slightly darker empty/spent magazine falling away under gravity
      pushPart(
        magPartId,
        relKin.droppedMagLocalPos,
        mScale * relKin.droppedMagScale,
        magCol * 0.88f,
        std::min(0.95f, magRough + 0.08f),
        magMetal,
        0.0f,
        relKin.droppedMagLocalRot
      );
    }
  }

  // 12-Gauge crimson hull + brass head shotshell held in left hand during tube-fed shotgun reload
  if (relKin.showShotgunShell) {
    pushPart(
      WeaponMeshPartId::Muzzle_Suppressor,
      relKin.shellLocalPos,
      glm::vec3(0.54f, 0.54f, 0.28f),
      glm::vec3(0.76f, 0.11f, 0.11f),
      0.42f,
      0.10f,
      0.0f,
      relKin.shellLocalRot
    );
    pushPart(
      WeaponMeshPartId::Muzzle_Suppressor,
      relKin.shellLocalPos + relKin.shellLocalRot * glm::vec3(0.0f, 0.0f, -0.024f),
      glm::vec3(0.56f, 0.56f, 0.09f),
      glm::vec3(0.86f, 0.69f, 0.24f),
      0.22f,
      0.92f,
      0.0f,
      relKin.shellLocalRot
    );
  }

  // Modular Muzzle Attachment
  if (w.muzzle != WeaponMuzzleKind::Standard) {
    WeaponMeshPartId muzId = WeaponMeshPartId::Muzzle_Suppressor;
    glm::vec3 muzCol = hwCol;
    float muzRough = hwRough, muzMetal = hwMetal;
    if (w.muzzle == WeaponMuzzleKind::Compensator) {
      muzId = WeaponMeshPartId::Muzzle_Compensator;
    } else if (w.muzzle == WeaponMuzzleKind::Osprey) {
      muzId = WeaponMeshPartId::Muzzle_Osprey;
      muzCol = bodyCol;
      muzRough = bodyRough;
      muzMetal = bodyMetal;
    } else if (w.muzzle == WeaponMuzzleKind::Wrapped) {
      muzId = WeaponMeshPartId::Muzzle_Wrapped;
      muzCol = accCol;
      muzRough = accRough;
      muzMetal = accMetal;
    }
    pushPart(muzId, ms.muzzlePos, glm::vec3(ms.muzzleScale), muzCol, muzRough, muzMetal);
  }

  // Modular Underbarrel Attachment
  if (w.underbarrel != WeaponUnderbarrelKind::None) {
    WeaponMeshPartId ubId = WeaponMeshPartId::Under_VertGrip;
    if (w.underbarrel == WeaponUnderbarrelKind::LaserSight) ubId = WeaponMeshPartId::Under_PeqLaser;
    else if (w.underbarrel == WeaponUnderbarrelKind::AngledGrip) ubId = WeaponMeshPartId::Under_AngledGrip;
    pushPart(ubId, ms.underPos, glm::vec3(ms.underScale), accCol, accRough, accMetal);
  }

  // Modular Optic + Coated Lens + Emissive Reticle
  if (w.optic != WeaponOpticKind::IronSights) {
    const glm::vec3 optBase = ms.opticPos + glm::vec3(0.0f, 0.0f, slideKickZ);
    const float os = ms.opticScale;
    const float axisY = opticAxisOffsetLocalY(w.optic) * os;
    WeaponMeshPartId optId = WeaponMeshPartId::Optic_RedDot;
    float lensScale = 0.95f * os;
    float fLensZ = 0.032f * os;
    float bLensZ = -0.032f * os;
    if (w.optic == WeaponOpticKind::Holo) {
      optId = WeaponMeshPartId::Optic_Holo;
      lensScale = 1.10f * os;
      fLensZ = 0.034f * os;
      bLensZ = -0.034f * os;
    } else if (w.optic == WeaponOpticKind::Acog) {
      optId = WeaponMeshPartId::Optic_Acog;
      lensScale = 1.25f * os;
      fLensZ = 0.090f * os;
      bLensZ = -0.065f * os;
    } else if (w.optic == WeaponOpticKind::SniperScope) {
      optId = WeaponMeshPartId::Optic_Sniper;
      lensScale = 1.48f * os;
      fLensZ = 0.170f * os;
      bLensZ = -0.144f * os;
    }
    pushPart(optId, optBase, glm::vec3(os), bodyCol, bodyRough, bodyMetal);
    pushPart(WeaponMeshPartId::Optic_Lens, optBase + glm::vec3(0.0f, axisY, fLensZ), glm::vec3(lensScale), {0.16f, 0.42f, 0.56f}, 0.08f, 0.35f, 0.25f);
    pushPart(WeaponMeshPartId::Optic_Lens, optBase + glm::vec3(0.0f, axisY, bLensZ), glm::vec3(lensScale * 0.85f), {0.12f, 0.32f, 0.44f}, 0.08f, 0.35f, 0.18f);
    pushPart(WeaponMeshPartId::Optic_Reticle, optBase + glm::vec3(0.0f, axisY, 0.0f), glm::vec3(os), retCol, 0.10f, 0.0f, 4.5f);
  }
}

void WeaponSystem3D::appendFirstPersonViewmodel(
  const glm::vec3& camPos,
  const glm::vec3& camTarget,
  const WeaponSlotState& activeWep,
  PlayerSuitPreset suitPreset,
  float adsBlend01,
  float recoil01,
  float reloadProgress01,
  float walkSpeedMps,
  bool sprinting,
  float locomotionClock,
  float yawTurnBank,
  const std::string& meleeAttackClip,
  float meleeAttackNorm01,
  bool meleeBlocking,
  std::vector<WeaponPartDrawInstance>& outInstances
) {
  const size_t vmStartIdx = outInstances.size();
  const glm::vec3 camFwd = glm::normalize(camTarget - camPos);
  // Note: In a right-handed world, cross(camFwd, +Y) points to the camera's RIGHT on screen!
  const glm::vec3 camRight = glm::normalize(glm::cross(camFwd, glm::vec3(0.0f, 1.0f, 0.0f)));
  const glm::vec3 camUp = glm::normalize(glm::cross(camRight, camFwd));

  // Orthonormal camera->world rotation where local (+X = screen Left, +Y = screen Up, +Z = camFwd)
  // Wait: weapon mesh has +Z = muzzle forward, +Y = up, +X = weapon's left (-camRight)!
  const glm::mat3 gunBasis(-camRight, camUp, camFwd);
  const glm::quat qCamGun = glm::normalize(glm::quat_cast(gunBasis));

  const glm::vec4 suitTint4 = GameSession::suitTintColor(suitPreset, nullptr);
  const glm::vec3 sleeveCol = glm::clamp(glm::vec3(suitTint4) * 0.42f, glm::vec3(0.10f), glm::vec3(0.65f));
  const glm::vec3 gloveCol(0.14f, 0.15f, 0.17f);

  const float spd01 = std::clamp(walkSpeedMps / 8.6f, 0.0f, 1.0f);
  const float bobFreq = sprinting ? 10.5f : 7.6f;
  const float bobAmp = spd01 * (1.0f - adsBlend01 * 0.85f);
  const float bobX = std::cos(locomotionClock * bobFreq) * 0.011f * bobAmp;
  const float bobY = -std::abs(std::sin(locomotionClock * bobFreq)) * 0.013f * bobAmp;
  const float breatheY = std::sin(locomotionClock * 2.1f) * 0.0022f * (1.0f - adsBlend01 * 0.75f);

  auto emitArmAndGlove = [&](const glm::vec3& wristWorld, const glm::quat& qHand, float mirrorX) {
    WeaponPartDrawInstance glove{};
    glove.part = WeaponMeshPartId::Fpv_GloveHand;
    glove.pos = wristWorld;
    glove.rot = qHand;
    glove.scale = {mirrorX, 1.0f, 1.0f};
    glove.color = gloveCol;
    glove.roughness = 0.46f;
    glove.metallic = 0.25f;
    glove.castShadow = false;
    outInstances.push_back(glove);

    WeaponPartDrawInstance arm{};
    arm.part = WeaponMeshPartId::Fpv_Forearm;
    arm.pos = wristWorld + qHand * glm::vec3(0.0f, -0.015f, -0.155f);
    arm.rot = qHand;
    arm.scale = {1.0f, 1.0f, 1.0f};
    arm.color = sleeveCol;
    arm.roughness = 0.58f;
    arm.metallic = 0.18f;
    arm.castShadow = false;
    outInstances.push_back(arm);
  };

  // Unarmed First-Person Boxing Fists & Tactical Forearms (including Iron Pit!)
  if (activeWep.isMelee) {
    const float punchWave = std::sin(std::clamp(meleeAttackNorm01, 0.0f, 1.0f) * kPi);
    const bool leftPunch = (meleeAttackClip == "jab" || meleeAttackClip == "hook");
    const bool rightPunch = (meleeAttackClip == "cross" || meleeAttackClip == "uppercut" || meleeAttackClip == "kick");
    const float guardLift = meleeBlocking ? 0.075f : 0.0f;
    const float guardIn = meleeBlocking ? 0.065f : 0.0f;

    glm::vec3 lOff(-0.165f + guardIn + bobX, -0.175f + guardLift + bobY + breatheY, 0.34f);
    glm::vec3 rOff( 0.165f - guardIn + bobX, -0.180f + guardLift + bobY - breatheY, 0.32f);
    if (leftPunch) {
      lOff.z += punchWave * 0.28f;
      lOff.x += punchWave * ((meleeAttackClip == "hook") ? 0.12f : 0.07f);
      lOff.y += punchWave * 0.04f;
    }
    if (rightPunch) {
      rOff.z += punchWave * 0.30f;
      rOff.x -= punchWave * 0.08f;
      rOff.y += punchWave * ((meleeAttackClip == "uppercut") ? 0.12f : 0.04f);
    }

    const glm::vec3 lWorld = camPos + camRight * lOff.x + camUp * lOff.y + camFwd * lOff.z;
    const glm::vec3 rWorld = camPos + camRight * rOff.x + camUp * rOff.y + camFwd * rOff.z;
    const glm::quat qLeft = qCamGun *
      glm::angleAxis(-0.32f - guardLift * 1.4f, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(-0.22f, glm::vec3(0.0f, 1.0f, 0.0f)) *
      glm::angleAxis( 0.45f, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::quat qRight = qCamGun *
      glm::angleAxis(-0.32f - guardLift * 1.4f, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis( 0.22f, glm::vec3(0.0f, 1.0f, 0.0f)) *
      glm::angleAxis(-0.45f, glm::vec3(0.0f, 0.0f, 1.0f));

    emitArmAndGlove(lWorld, qLeft, -1.0f);
    emitArmAndGlove(rWorld, qRight, 1.0f);
    for (size_t i = vmStartIdx; i < outInstances.size(); ++i) {
      outInstances[i].isViewmodel = true;
      outInstances[i].castShadow = false;
    }
    return;
  }

  // Hide 3D mesh at full 8x Sniper Scope zoom so the precision full-screen scope lens HUD is clean
  if (activeWep.optic == WeaponOpticKind::SniperScope && adsBlend01 > 0.88f) {
    return;
  }

  const bool isPistol = (activeWep.id == "pistol" || activeWep.id == "pistol_sd");
  const float ads = adsBlend01 * adsBlend01 * (3.0f - 2.0f * adsBlend01);
  const float sightY = opticSightLineY(activeWep);

  const glm::vec3 hipOffset(
    (isPistol ? 0.145f : 0.168f) + bobX - yawTurnBank * 0.018f,
    (isPistol ? -0.132f : -0.148f) + bobY + breatheY,
    isPistol ? 0.34f : 0.30f
  );
  const glm::vec3 adsOffset(
    0.0f,
    -sightY,
    isPistol ? 0.26f : 0.20f
  );

  const WeaponReloadKinematics relKin = evaluateReloadKinematics(activeWep.id, activeWep.mag, reloadProgress01);
  const float reloadEnv = relKin.cantEnvelope;
  glm::vec3 localViewOff = glm::mix(hipOffset, adsOffset, ads * (1.0f - reloadEnv));
  localViewOff.z -= recoil01 * (isPistol ? 0.032f : 0.044f) * (1.0f - ads * 0.35f) - relKin.gunImpulseCanon.z;
  localViewOff.y += recoil01 * 0.008f - reloadEnv * 0.038f + relKin.gunImpulseCanon.y;
  localViewOff.x -= reloadEnv * 0.028f + relKin.gunImpulseCanon.x;

  // Sprint tactical port-arms cant when running full speed without ADS
  const float sprintCant = (sprinting && ads < 0.15f && reloadProgress01 <= 0.001f) ? (spd01 * 0.38f) : 0.0f;

  const glm::quat qKickAndCant =
    glm::angleAxis(-recoil01 * (isPistol ? 0.14f : 0.085f) * (1.0f - ads * 0.45f) + reloadEnv * 0.22f + sprintCant * 0.22f, glm::vec3(1.0f, 0.0f, 0.0f)) *
    glm::angleAxis(sprintCant * 0.55f + reloadEnv * 0.18f + yawTurnBank * 0.04f * (1.0f - ads), glm::vec3(0.0f, 1.0f, 0.0f)) *
    glm::angleAxis(reloadEnv * 0.44f + sprintCant * 0.35f, glm::vec3(0.0f, 0.0f, 1.0f));

  const glm::vec3 gripWorld =
    camPos +
    camRight * localViewOff.x +
    camUp * localViewOff.y +
    camFwd * localViewOff.z;
  const glm::quat qGun = qCamGun * qKickAndCant;

  appendAssembledWeapon(gripWorld, qGun, activeWep, recoil01, reloadProgress01, 1.0f, false, outInstances);

  // Right shooting glove & forearm anchored on pistol grip
  const glm::vec3 rWrist = gripWorld + qGun * glm::vec3(-0.006f, -0.042f, -0.018f);
  const glm::quat qRightArm = qGun * glm::angleAxis(-0.18f, glm::vec3(1.0f, 0.0f, 0.0f));
  emitArmAndGlove(rWrist, qRightArm, 1.0f);

  // Left support glove & forearm reaching forward to handguard / underbarrel grip (or 1:1 locked to magazine/shell/bolt during reload!)
  const WeaponMountSpec ms = mountSpecForWeapon(activeWep.id);
  glm::vec3 lSupportLocal = isPistol
    ? glm::vec3(0.012f, -0.038f, 0.012f)
    : (ms.underPos + glm::vec3(0.018f, (activeWep.underbarrel == WeaponUnderbarrelKind::VerticalGrip) ? -0.048f : -0.014f, -0.015f));
  if (relKin.overrideLeftHand && relKin.leftHandOverrideBlend > 0.001f) {
    lSupportLocal = glm::mix(lSupportLocal, relKin.leftHandLocalAnchor + glm::vec3(+0.012f, -0.012f, -0.018f), relKin.leftHandOverrideBlend);
  }
  const glm::vec3 lWrist = gripWorld + qGun * lSupportLocal;
  const glm::quat qLeftArm = qGun *
    glm::angleAxis(-0.12f, glm::vec3(1.0f, 0.0f, 0.0f)) *
    glm::angleAxis(-0.24f, glm::vec3(0.0f, 1.0f, 0.0f));
  emitArmAndGlove(lWrist, qLeftArm, -1.0f);

  for (size_t i = vmStartIdx; i < outInstances.size(); ++i) {
    outInstances[i].isViewmodel = true;
    outInstances[i].castShadow = false;
  }
}

} // namespace westgate
