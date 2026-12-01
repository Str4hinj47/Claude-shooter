// Westgate Bay urban architecture, streetscape, signage, traffic-engineering and
// landscaped public-realm builder.
//
// Everything emitted here is real 3D PackedArchBox geometry streamed through the
// chunk near-box pipeline (instanced unit cubes with per-instance material) so it
// casts shadows, collides (where structurally meaningful) and obeys chunk LOD.
#include "westgate/UrbanArchitecture.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace westgate {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kCell = 4.0f;

// ---------------------------------------------------------------------------
// Material helper
// ---------------------------------------------------------------------------
struct Mat {
  uint8_t r = 200;
  uint8_t g = 200;
  uint8_t b = 200;
  uint8_t a = 255;
  uint8_t rough = 200;
  uint8_t metal = 10;
  uint8_t emissive = 0;
  uint8_t family = 0;
};

Mat matHex(uint32_t hex, float rough, float metal, uint8_t fam, float emis = 0.0f, uint8_t alpha = 255) {
  Mat m;
  m.r = static_cast<uint8_t>((hex >> 16) & 0xFFu);
  m.g = static_cast<uint8_t>((hex >> 8) & 0xFFu);
  m.b = static_cast<uint8_t>(hex & 0xFFu);
  m.a = alpha;
  m.rough = static_cast<uint8_t>(std::clamp(rough * 255.0f, 8.0f, 252.0f));
  m.metal = static_cast<uint8_t>(std::clamp(metal * 255.0f, 0.0f, 255.0f));
  m.emissive = static_cast<uint8_t>(std::clamp(emis * 63.75f, 0.0f, 255.0f));
  m.family = fam;
  return m;
}

Mat matShade(const Mat& base, float mul) {
  Mat m = base;
  m.r = static_cast<uint8_t>(std::clamp(static_cast<float>(base.r) * mul, 4.0f, 255.0f));
  m.g = static_cast<uint8_t>(std::clamp(static_cast<float>(base.g) * mul, 4.0f, 255.0f));
  m.b = static_cast<uint8_t>(std::clamp(static_cast<float>(base.b) * mul, 4.0f, 255.0f));
  return m;
}

float hashf(uint32_t v) {
  v ^= 2747636419u;
  v *= 2654435769u;
  v ^= v >> 16;
  v *= 2654435769u;
  v ^= v >> 16;
  v *= 2654435769u;
  return static_cast<float>(v & 0xFFFFFFu) / 16777215.0f;
}

uint64_t cellKey(int32_t ix, int32_t iz) {
  return (static_cast<uint64_t>(static_cast<uint32_t>(ix)) << 32) | static_cast<uint32_t>(iz);
}

// ---------------------------------------------------------------------------
// Shared material palette
// ---------------------------------------------------------------------------
const Mat kConcrete    = matHex(0xa5a29a, 0.88f, 0.03f, 2);
const Mat kConcreteDk  = matHex(0x7c7a75, 0.90f, 0.03f, 2);
const Mat kAsphalt     = matHex(0x2b2d30, 0.92f, 0.02f, 1);
const Mat kAsphaltDk   = matHex(0x212327, 0.94f, 0.02f, 1);
const Mat kPavers      = matHex(0xa9a396, 0.82f, 0.02f, 10);
// Service yards, rear lots and parking aprons inside the core are asphalt or darkened concrete,
// not the bright plaza pavers used for sidewalks: paving the whole fabric in pavement-white is
// what made downtown read as a washed-out board.
const Mat kYardAsphalt = matHex(0x33363a, 0.93f, 0.02f, 1);
const Mat kYardConcrete= matHex(0x6f6d68, 0.90f, 0.02f, 2);
const Mat kYardPavers  = matHex(0x7d786e, 0.87f, 0.02f, 10);
// Sidewalk paving: flagstone tone with the paver family so the walk reads as slabs and joints
// instead of a plain concrete ribbon.
const Mat kSidewalk     = matHex(0x8e897f, 0.84f, 0.02f, 10);
const Mat kGutter       = matHex(0x2e3033, 0.93f, 0.02f, 1);
// Flat roofs read as one uniform pale slab from any distance, which is why a downtown looked like
// a tray of grey boxes. Real roofs are tar, weathered membrane, gravel ballast or a rust-stained
// deck, and each building keeps its own - so the material is chosen per building seed.
const Mat kRoofTar      = matHex(0x2b2c2e, 0.94f, 0.03f, 1);
const Mat kRoofMembrane = matHex(0x5f5c56, 0.91f, 0.02f, 2);
const Mat kRoofGravel   = matHex(0x8d897d, 0.95f, 0.02f, 2);
const Mat kRoofRust     = matHex(0x6b4a3c, 0.92f, 0.03f, 2);
const Mat kRoofTarEdge  = matHex(0x1d1e20, 0.93f, 0.03f, 1);
const Mat kCutStone    = matHex(0xc8c2b3, 0.80f, 0.02f, 9);
const Mat kGrass       = matHex(0x415f36, 0.94f, 0.00f, 7);
const Mat kGrassDeep   = matHex(0x33492b, 0.95f, 0.00f, 7);
const Mat kHedge       = matHex(0x2f4a29, 0.92f, 0.00f, 7);
const Mat kSteel       = matHex(0x39424c, 0.40f, 0.74f, 6);
const Mat kSteelDark   = matHex(0x22282e, 0.44f, 0.70f, 6);
const Mat kGalv        = matHex(0x9aa3ab, 0.42f, 0.66f, 6);
const Mat kBrick       = matHex(0x8d4a38, 0.86f, 0.03f, 4);
const Mat kBrickBuff   = matHex(0x9d7a58, 0.86f, 0.03f, 4);
const Mat kWood        = matHex(0x7a5636, 0.86f, 0.02f, 5);
const Mat kGlass       = matHex(0x27435c, 0.06f, 0.86f, 8);
const Mat kGlassLit    = matHex(0xffe2ad, 0.10f, 0.30f, 8, 1.30f);
const Mat kWhite       = matHex(0xf2f1ec, 0.72f, 0.03f, 0);
const Mat kBlack       = matHex(0x14161a, 0.66f, 0.06f, 0);
const Mat kSignGreen   = matHex(0x0c6b3a, 0.62f, 0.06f, 11);
const Mat kSignRed     = matHex(0xb31f26, 0.58f, 0.05f, 11);
const Mat kSignYellow  = matHex(0xe8b21a, 0.62f, 0.04f, 11);
const Mat kSignBlue    = matHex(0x1a4f9c, 0.62f, 0.05f, 11);
const Mat kSignOrange  = matHex(0xd8730f, 0.66f, 0.04f, 11);
const Mat kSignBrown   = matHex(0x5a3b1e, 0.66f, 0.04f, 11);
const Mat kMarkerWhite = matHex(0xe9e6dc, 0.62f, 0.03f, 3);
const Mat kMarkerYellow= matHex(0xe0b023, 0.64f, 0.03f, 3);
const Mat kWoodDark    = matHex(0x4d3822, 0.88f, 0.02f, 5);
// Masts and antennas: matte galvanised steel with aviation bands and a red obstruction beacon.
// Bare kGalv needles at 9 cm radius read as thin glowing rods against the sky, because the
// metalness term reflects the sky on sub-pixel geometry.
const Mat kMastSteel   = matHex(0x63686c, 0.62f, 0.20f, 6);
const Mat kAviationRed = matHex(0x8f3028, 0.66f, 0.04f, 2);
const Mat kBeaconRed   = matHex(0xa8241d, 0.50f, 0.03f, 2);

// ---------------------------------------------------------------------------
// Stroke font (4 x 6 glyph grid) used for genuine 3D sign + address lettering
// ---------------------------------------------------------------------------
struct Seg { float x0, y0, x1, y1; };

struct Glyph { Seg s[9]; int n; };

Glyph glyphFor(char c) {
  Glyph g{};
  auto add = [&g](float x0, float y0, float x1, float y1) {
    if (g.n < 9) g.s[g.n++] = Seg{x0, y0, x1, y1};
  };
  switch (c) {
    case 'A': add(0,0,0,4.2f); add(0,4.2f,2,6); add(2,6,4,4.2f); add(4,4.2f,4,0); add(0,2.4f,4,2.4f); break;
    case 'B': add(0,0,0,6); add(0,6,3.4f,6); add(3.4f,6,4,5.2f); add(4,5.2f,3.4f,3.3f); add(3.4f,3.3f,0,3.3f);
              add(3.4f,3.3f,4,2.4f); add(4,2.4f,4,0.9f); add(4,0.9f,3.4f,0); add(3.4f,0,0,0); break;
    case 'C': add(4,6,0,6); add(0,6,0,0); add(0,0,4,0); break;
    case 'D': add(0,0,0,6); add(0,6,2.6f,6); add(2.6f,6,4,4.6f); add(4,4.6f,4,1.4f); add(4,1.4f,2.6f,0); add(2.6f,0,0,0); break;
    case 'E': add(4,6,0,6); add(0,6,0,0); add(0,0,4,0); add(0,3,3.2f,3); break;
    case 'F': add(4,6,0,6); add(0,6,0,0); add(0,3,3.2f,3); break;
    case 'G': add(4,6,0,6); add(0,6,0,0); add(0,0,4,0); add(4,0,4,2.6f); add(4,2.6f,2.2f,2.6f); break;
    case 'H': add(0,0,0,6); add(4,0,4,6); add(0,3,4,3); break;
    case 'I': add(1.1f,6,2.9f,6); add(2,6,2,0); add(1.1f,0,2.9f,0); break;
    case 'J': add(4,6,4,1.1f); add(4,1.1f,2.9f,0); add(2.9f,0,0,0); add(0,0,0,1.3f); break;
    case 'K': add(0,0,0,6); add(0,3,3.8f,6); add(0,3,3.8f,0); break;
    case 'L': add(0,6,0,0); add(0,0,4,0); break;
    case 'M': add(0,0,0,6); add(0,6,2,2.6f); add(2,2.6f,4,6); add(4,6,4,0); break;
    case 'N': add(0,0,0,6); add(0,6,4,0); add(4,0,4,6); break;
    case 'O': add(0,0,4,0); add(4,0,4,6); add(4,6,0,6); add(0,6,0,0); break;
    case 'P': add(0,0,0,6); add(0,6,3.4f,6); add(3.4f,6,4,5.1f); add(4,5.1f,4,3.5f); add(4,3.5f,3.4f,2.7f); add(3.4f,2.7f,0,2.7f); break;
    case 'Q': add(0,0,4,0); add(4,0,4,6); add(4,6,0,6); add(0,6,0,0); add(2.1f,2.4f,4,-0.1f); break;
    case 'R': add(0,0,0,6); add(0,6,3.4f,6); add(3.4f,6,4,5.1f); add(4,5.1f,4,3.6f); add(4,3.6f,3.4f,2.8f); add(3.4f,2.8f,0,2.8f); add(2.1f,2.8f,4,0); break;
    case 'S': add(4,6,0,6); add(0,6,0,3.3f); add(0,3.3f,4,2.7f); add(4,2.7f,4,0); add(4,0,0,0); break;
    case 'T': add(0,6,4,6); add(2,6,2,0); break;
    case 'U': add(0,6,0,1); add(0,1,1.2f,0); add(1.2f,0,2.8f,0); add(2.8f,0,4,1); add(4,1,4,6); break;
    case 'V': add(0,6,2,0); add(2,0,4,6); break;
    case 'W': add(0,6,0.8f,0); add(0.8f,0,2,4); add(2,4,3.2f,0); add(3.2f,0,4,6); break;
    case 'X': add(0,0,4,6); add(0,6,4,0); break;
    case 'Y': add(0,6,2,3.2f); add(4,6,2,3.2f); add(2,3.2f,2,0); break;
    case 'Z': add(0,6,4,6); add(4,6,0,0); add(0,0,4,0); break;
    case '0': add(0,0,4,0); add(4,0,4,6); add(4,6,0,6); add(0,6,0,0); add(0,0,3.4f,5.2f); break;
    case '1': add(1.2f,4.8f,2,6); add(2,6,2,0); add(1.1f,0,2.9f,0); break;
    case '2': add(0,6,4,6); add(4,6,4,3.4f); add(4,3.4f,0,2.8f); add(0,2.8f,0,0); add(0,0,4,0); break;
    case '3': add(0,6,4,6); add(4,6,4,0); add(4,0,0,0); add(0,3.1f,3.6f,3.1f); break;
    case '4': add(0,6,0,2.9f); add(0,2.9f,4,2.9f); add(4,6,4,0); break;
    case '5': add(4,6,0,6); add(0,6,0,3.4f); add(0,3.4f,4,2.9f); add(4,2.9f,4,0); add(4,0,0,0); break;
    case '6': add(4,6,0,6); add(0,6,0,0); add(0,0,4,0); add(4,0,4,3.1f); add(4,3.1f,0,3.1f); break;
    case '7': add(0,6,4,6); add(4,6,1.9f,0); break;
    case '8': add(0,0,4,0); add(4,0,4,6); add(4,6,0,6); add(0,6,0,0); add(0,3.1f,4,3.1f); break;
    case '9': add(4,3.1f,0,3.1f); add(0,3.1f,0,6); add(0,6,4,6); add(4,6,4,0); add(4,0,0,0); break;
    case '-': add(0.6f,2.9f,3.4f,2.9f); break;
    case '.': add(1.7f,0,2.3f,0); break;
    case '/': add(0.4f,0,3.6f,6); break;
    case '&': add(4,0,1.2f,6); add(1.2f,6,0,4.8f); add(0,4.8f,2,3); add(2,3,4,3.7f); break;
    case '!': add(2,6,2,2); add(2,0.6f,2,0); break;
    default: break;
  }
  return g;
}

struct Builder {
  WorldData& W;
  int32_t side = 0;
  float wmin = -1200.0f;
  std::vector<uint8_t> occ;
  std::vector<uint8_t> mass;   // coarse layer: only building/road-scale volumes
  float textBoxes = 0.0f;

  explicit Builder(WorldData& world) : W(world) {
    side = static_cast<int32_t>(std::lround((W.worldMax - W.worldMin) / kCell));
    if (side < 8) side = 8;
    occ.assign(static_cast<size_t>(side) * static_cast<size_t>(side), 0);
    mass.assign(static_cast<size_t>(side) * static_cast<size_t>(side), 0);
    wmin = W.worldMin;
  }

  size_t chunkAt(float x, float z) const {
    if (W.chunks.empty() || W.chunkSize <= 0.0f) return 0;
    const int32_t gridSide = static_cast<int32_t>(std::lround((W.worldMax - W.worldMin) / W.chunkSize));
    const int32_t gx = std::clamp(static_cast<int32_t>(std::floor((x - W.worldMin) / W.chunkSize)), 0, std::max(1, gridSide) - 1);
    const int32_t gz = std::clamp(static_cast<int32_t>(std::floor((z - W.worldMin) / W.chunkSize)), 0, std::max(1, gridSide) - 1);
    const size_t idx = static_cast<size_t>(gx * std::max(1, gridSide) + gz);
    return std::min(idx, W.chunks.size() - 1);
  }

  float groundAt(float x, float z) const { return W.heightfield.sampleHeight(x, z); }

  float slopeAt(float x, float z) const { return W.heightfield.sampleNormal(x, z).y; }

  void add(const glm::vec3& c, const glm::vec3& h, const glm::quat& q, const Mat& m) {
    if (h.x <= 0.004f || h.y <= 0.004f || h.z <= 0.004f) return;
    const size_t ci = chunkAt(c.x, c.z);
    PackedArchBox b;
    b.cx = c.x; b.cy = c.y; b.cz = c.z;
    b.hx = h.x; b.hy = h.y; b.hz = h.z;
    const glm::quat nq = glm::normalize(q);
    auto q16 = [](float v) -> int16_t {
      return static_cast<int16_t>(std::clamp(std::round(v * 32767.0f), -32767.0f, 32767.0f));
    };
    b.qx = q16(nq.x); b.qy = q16(nq.y); b.qz = q16(nq.z); b.qw = q16(nq.w);
    b.r = m.r; b.g = m.g; b.b = m.b; b.a = m.a;
    b.rough = m.rough; b.metal = m.metal; b.emissive = m.emissive; b.family = m.family;
    W.chunks[ci].nearBoxes.push_back(b);
    AABB& bb = W.chunks[ci].bounds;
    bb.min.y = std::min(bb.min.y, c.y - h.y);
    bb.max.y = std::max(bb.max.y, c.y + h.y);
  }

  // Axis-aligned box with only a yaw rotation (full sizes in metres).
  void box(float x, float y, float z, float sx, float sy, float sz, float yaw, const Mat& m) {
    const glm::quat q = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
    add(glm::vec3(x, y, z), glm::vec3(sx * 0.5f, sy * 0.5f, sz * 0.5f), q, m);
  }

  // Local-space box around an origin with a root yaw and optional local yaw.
  void lbox(const glm::vec3& origin, float rootYaw, float lx, float ly, float lz,
            float sx, float sy, float sz, const Mat& m, float localYaw = 0.0f) {
    boxLocalQ(origin, rootYaw, lx, ly, lz, sx, sy, sz,
              glm::angleAxis(localYaw, glm::vec3(0.0f, 1.0f, 0.0f)), m);
  }

  void boxLocalQ(const glm::vec3& origin, float rootYaw, float lx, float ly, float lz,
                 float sx, float sy, float sz, const glm::quat& localQ, const Mat& m) {
    const glm::quat rootQ = glm::angleAxis(rootYaw, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 c = origin + rootQ * glm::vec3(lx, ly, lz);
    add(c, glm::vec3(sx * 0.5f, sy * 0.5f, sz * 0.5f), rootQ * localQ, m);
  }

  // Billboard-style box tilted around its local X axis (awnings, canopy edges).
  void ltilt(const glm::vec3& origin, float rootYaw, float lx, float ly, float lz,
             float sx, float sy, float sz, const Mat& m, float pitch) {
    boxLocalQ(origin, rootYaw, lx, ly, lz, sx, sy, sz,
              glm::angleAxis(pitch, glm::vec3(1.0f, 0.0f, 0.0f)), m);
  }

  void cylinderY(const glm::vec3& origin, float rootYaw, float lx, float ly, float lz,
                 float radius, float height, const Mat& m, int segs = 8) {
    const glm::quat rootQ = glm::angleAxis(rootYaw, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 c = origin + rootQ * glm::vec3(lx, ly, lz);
    const float step = 2.0f * kPi / static_cast<float>(segs);
    const float chord = 2.0f * radius * std::tan(step * 0.5f);
    for (int i = 0; i < segs; ++i) {
      const float a = step * static_cast<float>(i);
      const glm::vec3 off(std::sin(a) * (radius - chord * 0.25f), 0.0f, std::cos(a) * (radius - chord * 0.25f));
      add(c + rootQ * off, glm::vec3(radius * 1.02f, height * 0.5f, chord * 0.55f),
          rootQ * glm::angleAxis(a, glm::vec3(0.0f, 1.0f, 0.0f)), m);
    }
  }

  // ---- occupancy grid -----------------------------------------------------
  int32_t cx(float x) const { return std::clamp(static_cast<int32_t>(std::floor((x - wmin) / kCell)), 0, side - 1); }
  int32_t cz(float z) const { return std::clamp(static_cast<int32_t>(std::floor((z - wmin) / kCell)), 0, side - 1); }

  bool occAt(int32_t ix, int32_t iz) const {
    if (ix < 0 || iz < 0 || ix >= side || iz >= side) return true;
    return occ[static_cast<size_t>(ix) * static_cast<size_t>(side) + static_cast<size_t>(iz)] != 0;
  }

  void markRect(float x, float z, float yaw, float w, float d) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float hw = w * 0.5f, hd = d * 0.5f;
    float ex = std::fabs(c) * hw + std::fabs(s) * hd;
    float ez = std::fabs(s) * hw + std::fabs(c) * hd;
    const int32_t x0 = cx(x - ex), x1 = cx(x + ex), z0 = cz(z - ez), z1 = cz(z + ez);
    for (int32_t ix = x0; ix <= x1; ++ix) {
      for (int32_t iz = z0; iz <= z1; ++iz) {
        occ[static_cast<size_t>(ix) * static_cast<size_t>(side) + static_cast<size_t>(iz)] = 2;
      }
    }
  }

  void markCircle(float x, float z, float r) { markRect(x, z, 0.0f, r * 2.0f, r * 2.0f); }

  // "soft" cells are reserved for gameplay (stealth clearings, spawn pads); they
  // still block buildings but a paved surface is allowed to land on them.
  void markSoftCircle(float x, float z, float r) {
    const float hw = r;
    const int32_t x0 = cx(x - hw), x1 = cx(x + hw), z0 = cz(z - hw), z1 = cz(z + hw);
    for (int32_t ix = x0; ix <= x1; ++ix) {
      for (int32_t iz = z0; iz <= z1; ++iz) {
        uint8_t& c = occ[static_cast<size_t>(ix) * static_cast<size_t>(side) + static_cast<size_t>(iz)];
        if (c == 0) c = 1;
      }
    }
  }

  void markMassRect(float x, float z, float yaw, float w, float d) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float hw = w * 0.5f, hd = d * 0.5f;
    const float ex = std::fabs(c) * hw + std::fabs(s) * hd;
    const float ez = std::fabs(s) * hw + std::fabs(c) * hd;
    const int32_t x0 = cx(x - ex), x1 = cx(x + ex), z0 = cz(z - ez), z1 = cz(z + ez);
    for (int32_t ix = x0; ix <= x1; ++ix) {
      for (int32_t iz = z0; iz <= z1; ++iz) {
        mass[static_cast<size_t>(ix) * static_cast<size_t>(side) + static_cast<size_t>(iz)] = 1;
      }
    }
  }

  bool rectFreeMass(float x, float z, float yaw, float w, float d, float pad = 1.0f) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float hw = w * 0.5f + pad, hd = d * 0.5f + pad;
    const float step = 2.2f;
    for (float lx = -hw; lx <= hw + 0.01f; lx += step) {
      for (float lz = -hd; lz <= hd + 0.01f; lz += step) {
        const float px = x + lx * c + lz * s;
        const float pz = z - lx * s + lz * c;
        const int32_t ix = cx(px), iz = cz(pz);
        if (mass[static_cast<size_t>(ix) * static_cast<size_t>(side) + static_cast<size_t>(iz)]) return false;
      }
    }
    return true;
  }

  bool rectFreeHard(float x, float z, float yaw, float w, float d, float pad = 1.0f) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float hw = w * 0.5f + pad, hd = d * 0.5f + pad;
    const float step = 2.6f;
    for (float lx = -hw; lx <= hw + 0.01f; lx += step) {
      for (float lz = -hd; lz <= hd + 0.01f; lz += step) {
        const float px = x + lx * c + lz * s;
        const float pz = z - lx * s + lz * c;
        const int32_t ix = cx(px), iz = cz(pz);
        if (occ[static_cast<size_t>(ix) * static_cast<size_t>(side) + static_cast<size_t>(iz)] > 1) return false;
      }
    }
    return true;
  }

  bool rectFree(float x, float z, float yaw, float w, float d, float pad = 1.0f) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float hw = w * 0.5f + pad, hd = d * 0.5f + pad;
    const float step = 2.6f;
    for (float lx = -hw; lx <= hw + 0.01f; lx += step) {
      for (float lz = -hd; lz <= hd + 0.01f; lz += step) {
        const float px = x + lx * c + lz * s;
        const float pz = z - lx * s + lz * c;
        if (occAt(cx(px), cz(pz))) return false;
      }
    }
    return true;
  }

  bool terrainFlat(float x, float z, float yaw, float w, float d, float maxSpread = 2.6f) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    float lo = 1e9f, hi = -1e9f;
    float h0 = 0.0f;
    int n = 0;
    for (float lx = -w * 0.5f; lx <= w * 0.5f + 0.01f; lx += std::max(2.0f, w * 0.34f)) {
      for (float lz = -d * 0.5f; lz <= d * 0.5f + 0.01f; lz += std::max(2.0f, d * 0.34f)) {
        const float px = x + lx * c + lz * s;
        const float pz = z - lx * s + lz * c;
        const float h = groundAt(px, pz);
        lo = std::min(lo, h);
        hi = std::max(hi, h);
        if (n == 0) h0 = h;
        if (slopeAt(px, pz) < 0.82f) return false;
        ++n;
      }
    }
    if (lo < 1.9f) return false;      // never in the bay / canals / lakes
    if (hi - lo > maxSpread) return false;
    // Keep terrain pads sane relative to the sampled centre
    const float centerH = groundAt(x, z);
    if (std::fabs(centerH - (lo + hi) * 0.5f) > maxSpread * 0.6f) return false;
    (void)h0;
    return true;
  }

  // ---- text ---------------------------------------------------------------
  // Renders `text` as real 3D stroke geometry on a vertical plane whose outward
  // face normal is local +Z. `capH` is the capital height in metres.
  void text(const glm::vec3& origin, float yaw, const char* text, float capH,
            float cursorX, float baseY, float zOff, const Mat& m, float depth = 0.035f,
            float startLx = 0.0f, float weight = 0.16f) {
    const float gw = capH * (4.0f / 6.0f);
    const float adv = gw + capH * 0.30f;
    float x = startLx + cursorX;
    const float thick = capH * weight;
    for (const char* p = text; *p; ++p) {
      const Glyph g = glyphFor(static_cast<char>(std::toupper(static_cast<unsigned char>(*p))));
      for (int i = 0; i < g.n; ++i) {
        const Seg& s = g.s[i];
        const float x0 = (s.x0 / 4.0f) * gw;
        const float x1 = (s.x1 / 4.0f) * gw;
        const float y0 = (s.y0 / 6.0f) * capH;
        const float y1 = (s.y1 / 6.0f) * capH;
        const float len = std::hypot(x1 - x0, y1 - y0);
        if (len < 1e-4f) continue;
        const float ang = std::atan2(y1 - y0, x1 - x0);
        boxLocalQ(origin, yaw, x + (x0 + x1) * 0.5f, baseY + (y0 + y1) * 0.5f, zOff,
                  len + thick * 0.75f, thick, depth,
                  glm::angleAxis(ang, glm::vec3(0.0f, 0.0f, 1.0f)), m);
        textBoxes += 1.0f;
      }
      x += adv;
    }
  }

  static float textWidth(const char* text, float capH) {
    const float gw = capH * (4.0f / 6.0f);
    const float adv = gw + capH * 0.30f;
    size_t n = 0;
    for (const char* p = text; *p; ++p) if (*p != ' ') ++n; else ++n;
    return static_cast<float>(n) * adv;
  }

  // ---- props (instanced GLB / procedural meshes) --------------------------
  void prop(const std::string& proto, float x, float y, float z, float ry, float scale) {
    PropInstanceData p;
    p.proto = proto;
    p.pos = glm::vec3(x, y, z);
    p.ry = ry;
    p.scale = scale;
    W.props.push_back(std::move(p));
  }
};

// ---------------------------------------------------------------------------
// Road helpers
// ---------------------------------------------------------------------------
struct RoadInfo {
  float length = 0.0f;
  std::vector<float> accum;
};

std::vector<RoadInfo> buildRoadInfos(const WorldData& W) {
  std::vector<RoadInfo> out(W.roads.size());
  for (size_t i = 0; i < W.roads.size(); ++i) {
    const auto& seg = W.roads[i];
    out[i].accum.resize(seg.samples.size(), 0.0f);
    float acc = 0.0f;
    for (size_t k = 1; k < seg.samples.size(); ++k) {
      acc += glm::length(glm::vec2(seg.samples[k].pos.x - seg.samples[k - 1].pos.x,
                                   seg.samples[k].pos.z - seg.samples[k - 1].pos.z));
      out[i].accum[k] = acc;
    }
    out[i].length = acc;
  }
  return out;
}

int speedLimitMph(const std::string& tier) {
  if (tier == "freeway") return 65;
  if (tier == "ramp") return 45;
  if (tier == "arterial") return 35;
  if (tier == "secondary") return 30;
  if (tier == "collector") return 25;
  return 25;
}

uint32_t roadSeed(const std::string& id) {
  uint32_t h = 2166136261u;
  for (unsigned char c : id) { h ^= c; h *= 16777619u; }
  return h;
}

// District classification used for traffic density + streetlight design.
enum class District { Downtown, Midtown, OldQuarter, Coastal, Hillside, Industrial, Airport, Suburb };

District districtAt(float x, float z) {
  if (z > 240.0f && x > 320.0f) return District::Hillside;
  if (z > 180.0f) return District::OldQuarter;
  if (x < -420.0f && z < 240.0f) return District::Coastal;
  if (x > 430.0f && z < -40.0f) return District::Industrial;
  if (x > 180.0f && z < -520.0f) return District::Airport;
  if (std::fabs(x) < 210.0f && z < 120.0f) return District::Downtown;
  if (z < -320.0f) return District::Suburb;
  return District::Midtown;
}

// ---------------------------------------------------------------------------
// Street furniture: lights, signals, signs, blades, park fittings
// ---------------------------------------------------------------------------
const Mat kLampWarm   = matHex(0xfff3d2, 0.16f, 0.06f, 0, 1.15f);
const Mat kLampCool   = matHex(0xe8f4ff, 0.16f, 0.06f, 0, 1.05f);
const Mat kLampAmber  = matHex(0xffbf5e, 0.18f, 0.06f, 0, 1.25f);
const Mat kLensRed    = matHex(0x3a0c0c, 0.22f, 0.10f, 8);
const Mat kLensAmber  = matHex(0x3a2a08, 0.22f, 0.10f, 8);
const Mat kLensGreen  = matHex(0x08301a, 0.22f, 0.10f, 8);

void addSignPost(Builder& B, float x, float z, float h, const Mat& m = kGalv, float sx = 0.085f) {
  const float gy = B.groundAt(x, z);
  B.box(x, gy + h * 0.5f, z, sx, h, sx, 0.0f, m);
}

// Stepped-octagon silhouette (STOP signs) built from overlapping slabs.
void octagonFace(Builder& B, const glm::vec3& o, float yaw, float cy, float lz,
                 float size, float thick, float grow, const Mat& m) {
  const float S = size * grow;
  struct Row { float y, w, h; };
  const Row rows[5] = {
    { 0.415f, 0.60f, 0.22f },
    { 0.275f, 0.905f, 0.26f },
    { 0.0f,    1.0f,  0.36f },
    { -0.275f, 0.905f, 0.26f },
    { -0.415f, 0.60f, 0.22f },
  };
  for (const auto& r : rows) {
    B.lbox(o, yaw, 0.0f, cy + r.y * S, lz, S * r.w, S * r.h, thick, m);
  }
  (void)S;
}

void invertedTriangle(Builder& B, const glm::vec3& o, float yaw, float cy, float lz,
                      float size, float thick, float grow, const Mat& m) {
  struct Row { float y, w, h; };
  const Row rows[5] = {
    { 0.36f, 1.0f, 0.22f },
    { 0.18f, 0.74f, 0.22f },
    { 0.0f, 0.50f, 0.22f },
    { -0.18f, 0.26f, 0.22f },
    { -0.33f, 0.10f, 0.18f },
  };
  const float S = size * grow;
  for (const auto& r : rows) {
    B.lbox(o, yaw, 0.0f, cy + r.y * S, lz, S * r.w, S * r.h, thick, m);
  }
}

void addGroundArrow(Builder& B, float x, float z, float yaw, float gy, int kind) {
  // kind: 0 = straight, 1 = straight + right, 2 = left turn, 3 = right turn
  const Mat paint = kMarkerWhite;
  const float y = gy + 0.022f;
  const float shaft = (kind == 1) ? 2.2f : 2.6f;
  B.box(x, y, z, 0.30f, 0.02f, shaft, yaw, paint);
  // arrow head as a chevron of two rotated slabs pointing along local +Z
  const float hz = shaft * 0.5f + 0.30f;
  const glm::quat rootQ = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
  auto headSlab = [&](float side) {
    const glm::vec3 local(side * 0.16f, 0.0f, hz);
    const glm::vec3 c = glm::vec3(x, y, z) + rootQ * local;
    const glm::quat q = rootQ * glm::angleAxis(side * 0.72f, glm::vec3(0.0f, 1.0f, 0.0f));
    B.add(c, glm::vec3(0.10f, 0.01f, 0.42f), q, paint);
  };
  headSlab(1.0f);
  headSlab(-1.0f);
  if (kind == 1 || kind == 3) {
    // branch curving to the driver's right (local +X)
    const glm::quat rq = rootQ * glm::angleAxis(-0.55f, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 c = glm::vec3(x, y, z) + rootQ * glm::vec3(0.42f, 0.0f, -0.15f);
    B.add(c, glm::vec3(0.30f, 0.01f, 0.10f), rq, paint);
    const glm::vec3 tip = glm::vec3(x, y, z) + rootQ * glm::vec3(0.78f, 0.0f, -0.42f);
    B.add(tip, glm::vec3(0.10f, 0.01f, 0.36f), rootQ * glm::angleAxis(-0.55f, glm::vec3(0.0f, 1.0f, 0.0f)), paint);
    B.add(tip + rootQ * glm::vec3(0.0f, 0.0f, -0.22f), glm::vec3(0.24f, 0.01f, 0.10f),
          rootQ * glm::angleAxis(-1.2f, glm::vec3(0.0f, 1.0f, 0.0f)), paint);
  }
  if (kind == 2) {
    const glm::quat lq = rootQ * glm::angleAxis(0.62f, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 c = glm::vec3(x, y, z) + rootQ * glm::vec3(-0.40f, 0.0f, -0.20f);
    B.add(c, glm::vec3(0.28f, 0.01f, 0.10f), lq, paint);
    const glm::vec3 tip = glm::vec3(x, y, z) + rootQ * glm::vec3(-0.72f, 0.0f, -0.52f);
    B.add(tip, glm::vec3(0.10f, 0.01f, 0.34f), lq, paint);
    B.add(tip + rootQ * glm::vec3(-0.20f, 0.0f, 0.0f), glm::vec3(0.24f, 0.01f, 0.10f),
          rootQ * glm::angleAxis(1.25f, glm::vec3(0.0f, 1.0f, 0.0f)), paint);
  }
}

// --- five district-specific streetlight designs ----------------------------
void addStreetlight(Builder& B, float x, float z, float yaw, District d) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  switch (d) {
    case District::OldQuarter: {
      // Victorian cast-iron twin-globe
      B.lbox(o, yaw, 0.0f, 0.30f, 0.0f, 0.52f, 0.60f, 0.52f, kSteelDark);
      B.lbox(o, yaw, 0.0f, 0.90f, 0.0f, 0.30f, 0.70f, 0.30f, kSteelDark);
      B.cylinderY(o, yaw, 0.0f, 2.60f, 0.0f, 0.105f, 4.20f, kSteelDark, 6);
      B.lbox(o, yaw, 0.0f, 4.62f, 0.0f, 0.34f, 0.16f, 0.34f, kSteelDark);
      for (float sx : {-1.0f, 1.0f}) {
        B.lbox(o, yaw, sx * 0.46f, 4.72f, 0.0f, 0.90f, 0.075f, 0.075f, kSteelDark);
        B.lbox(o, yaw, sx * 0.86f, 4.42f, 0.0f, 0.10f, 0.60f, 0.10f, kSteelDark);
        B.lbox(o, yaw, sx * 0.86f, 5.06f, 0.0f, 0.36f, 0.10f, 0.36f, kSteelDark);
        B.lbox(o, yaw, sx * 0.86f, 5.20f, 0.0f, 0.30f, 0.28f, 0.30f, kLampWarm);
        B.lbox(o, yaw, sx * 0.86f, 5.40f, 0.0f, 0.20f, 0.12f, 0.20f, kSteelDark);
      }
      B.lbox(o, yaw, 0.0f, 5.02f, 0.0f, 0.26f, 0.30f, 0.26f, kLampWarm);
      break;
    }
    case District::Coastal: {
      // Marine promenade gull-wing twin head
      B.lbox(o, yaw, 0.0f, 0.24f, 0.0f, 0.46f, 0.48f, 0.46f, kConcreteDk);
      B.cylinderY(o, yaw, 0.0f, 3.60f, 0.0f, 0.13f, 6.80f, kGalv, 8);
      for (float sx : {-1.0f, 1.0f}) {
        B.lbox(o, yaw, sx * 0.62f, 6.92f, 0.0f, 1.20f, 0.11f, 0.11f, kGalv, sx * 0.16f);
        B.lbox(o, yaw, sx * 1.28f, 7.14f, 0.0f, 0.90f, 0.09f, 0.09f, kGalv, sx * 0.34f);
        B.lbox(o, yaw, sx * 1.70f, 7.32f, 0.0f, 0.58f, 0.16f, 0.30f, kSteel);
        B.lbox(o, yaw, sx * 1.70f, 7.22f, 0.0f, 0.46f, 0.06f, 0.24f, kLampCool);
      }
      break;
    }
    case District::Hillside: {
      // Modern architectural curved LED davit
      B.lbox(o, yaw, 0.0f, 0.26f, 0.0f, 0.40f, 0.52f, 0.40f, kConcreteDk);
      B.cylinderY(o, yaw, 0.0f, 4.10f, 0.0f, 0.115f, 7.70f, kSteel, 8);
      for (int i = 0; i < 4; ++i) {
        const float t = static_cast<float>(i) / 4.0f;
        B.lbox(o, yaw, 0.30f + t * 1.35f, 8.15f + std::sin(t * kPi * 0.5f) * 0.42f, 0.0f,
               0.62f, 0.12f, 0.12f, kSteel, -0.24f - t * 0.18f);
      }
      B.lbox(o, yaw, 1.86f, 8.44f, 0.0f, 0.92f, 0.13f, 0.34f, kSteel);
      B.lbox(o, yaw, 1.86f, 8.35f, 0.0f, 0.80f, 0.05f, 0.26f, kLampCool);
      break;
    }
    case District::Industrial: {
      // Freeway / seaport high-mast floodlight
      B.lbox(o, yaw, 0.0f, 0.55f, 0.0f, 0.72f, 1.10f, 0.72f, kConcreteDk);
      B.cylinderY(o, yaw, 0.0f, 14.5f, 0.0f, 0.20f, 26.0f, kGalv, 8);
      B.lbox(o, yaw, 0.0f, 27.6f, 0.0f, 1.30f, 0.22f, 1.30f, kGalv);
      for (int i = 0; i < 4; ++i) {
        const float a = static_cast<float>(i) * kPi * 0.5f;
        B.lbox(o, yaw, std::sin(a) * 0.52f, 28.2f, std::cos(a) * 0.52f, 0.70f, 0.42f, 0.34f, kSteel, a);
        B.lbox(o, yaw, std::sin(a) * 0.78f, 27.95f, std::cos(a) * 0.78f, 0.56f, 0.14f, 0.26f, kLampWarm, a);
      }
      break;
    }
    default: {
      // Downtown / arterial twin-arm cobra head
      B.lbox(o, yaw, 0.0f, 0.34f, 0.0f, 0.50f, 0.68f, 0.50f, kConcreteDk);
      B.cylinderY(o, yaw, 0.0f, 4.70f, 0.0f, 0.135f, 8.60f, kSteel, 8);
      for (float sx : {-1.0f, 1.0f}) {
        B.lbox(o, yaw, sx * 0.55f, 8.98f, 0.0f, 1.10f, 0.10f, 0.10f, kSteel, sx * 0.10f);
        B.lbox(o, yaw, sx * 1.42f, 9.08f, 0.0f, 0.90f, 0.10f, 0.10f, kSteel, sx * 0.20f);
        B.lbox(o, yaw, sx * 1.96f, 9.14f, 0.0f, 1.14f, 0.20f, 0.46f, kSteel);
        B.lbox(o, yaw, sx * 1.96f, 9.03f, 0.0f, 1.00f, 0.05f, 0.38f, kLampWarm);
      }
      break;
    }
  }
  B.markCircle(x, z, 0.7f);
}

// --- Painted lane arrows & crosswalks (MUTCD marking geometry) -------------
// kind: 0 = through, 1 = left turn, 2 = right turn, 3 = through + left
void paintLaneArrow(Builder& B, float x, float z, float gy, float yaw, int kind) {
  const glm::vec3 o(x, gy, z);
  const Mat paint = kMarkerWhite;
  auto seg = [&](float lx, float lz, float lw, float ll, float localYaw) {
    B.boxLocalQ(o, yaw, lx, 0.225f, lz, lw, 0.020f, ll,
                glm::angleAxis(localYaw, glm::vec3(0.0f, 1.0f, 0.0f)), paint);
  };
  const float shaftW = 0.32f;
  if (kind == 0) {
    seg(0.0f, 1.45f, shaftW, 2.90f, 0.0f);
    seg(-0.28f, 2.92f, 0.22f, 1.10f, 0.58f);
    seg(0.28f, 2.92f, 0.22f, 1.10f, -0.58f);
  } else if (kind == 1) {
    seg(0.10f, 0.85f, shaftW, 1.70f, 0.0f);
    seg(-0.16f, 1.72f, shaftW, 0.92f, 0.72f);
    seg(-0.68f, 2.02f, shaftW, 0.95f, 1.25f);
    seg(-1.22f, 2.10f, 0.24f, 0.72f, 1.57f);
    seg(-1.40f, 2.28f, 0.22f, 0.66f, 0.80f);
    seg(-1.40f, 1.92f, 0.22f, 0.66f, -0.80f);
  } else if (kind == 2) {
    seg(-0.10f, 0.85f, shaftW, 1.70f, 0.0f);
    seg(0.16f, 1.72f, shaftW, 0.92f, -0.72f);
    seg(0.68f, 2.02f, shaftW, 0.95f, -1.25f);
    seg(1.22f, 2.10f, 0.24f, 0.72f, -1.57f);
    seg(1.40f, 2.28f, 0.22f, 0.66f, -0.80f);
    seg(1.40f, 1.92f, 0.22f, 0.66f, 0.80f);
  } else {
    seg(0.16f, 1.45f, shaftW, 2.90f, 0.0f);
    seg(0.16f, 2.92f, 0.22f, 1.10f, 0.58f);
    seg(0.44f, 2.92f, 0.22f, 1.10f, -0.58f);
    seg(-0.30f, 1.10f, shaftW, 0.90f, 0.80f);
    seg(-0.72f, 1.52f, shaftW, 0.88f, 1.30f);
    seg(-1.18f, 1.62f, 0.24f, 0.72f, 1.57f);
    seg(-1.36f, 1.80f, 0.22f, 0.66f, 0.80f);
    seg(-1.36f, 1.44f, 0.22f, 0.66f, -0.80f);
  }
}

// Continental (ladder-free) crosswalk: bars parallel to the travel direction.
void paintCrosswalk(Builder& B, float cx, float cz, float gy, float yaw,
                    float span, float depth) {
  const int bars = std::max(4, static_cast<int>(span / 1.20f));
  const float step = span / static_cast<float>(bars);
  const glm::vec3 o(cx, gy, cz);
  for (int i = 0; i < bars; ++i) {
    const float lx = -span * 0.5f + step * (static_cast<float>(i) + 0.5f);
    B.boxLocalQ(o, yaw, lx, 0.225f, 0.0f, step * 0.56f, 0.020f, depth, glm::quat(1, 0, 0, 0), kMarkerWhite);
  }
}

void paintStopBar(Builder& B, float cx, float cz, float gy, float yaw, float span, float thick) {
  B.boxLocalQ(glm::vec3(cx, gy, cz), yaw, 0.0f, 0.225f, 0.0f, span, 0.020f, thick,
              glm::quat(1, 0, 0, 0), kMarkerWhite);
}

// --- MUTCD sign builders ---------------------------------------------------
void addStopSign(Builder& B, float x, float z, float yawFacing) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 2.55f);
  octagonFace(B, o, yawFacing, 2.55f, 0.055f, 0.86f, 0.035f, 1.075f, kWhite);
  octagonFace(B, o, yawFacing, 2.55f, 0.075f, 0.86f, 0.035f, 1.0f, kSignRed);
  const float tw = Builder::textWidth("STOP", 0.25f);
  B.text(glm::vec3(x, gy, z), yawFacing, "STOP", 0.25f, -tw * 0.5f, 2.44f, 0.10f, kWhite);
}

void addYieldSign(Builder& B, float x, float z, float yawFacing) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 2.45f);
  invertedTriangle(B, o, yawFacing, 2.40f, 0.055f, 0.96f, 0.035f, 1.08f, kSignRed);
  invertedTriangle(B, o, yawFacing, 2.40f, 0.075f, 0.96f, 0.035f, 0.74f, kWhite);
}

void addSpeedLimitSign(Builder& B, float x, float z, float yawFacing, int mph) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 2.45f);
  B.lbox(o, yawFacing, 0.0f, 2.45f, 0.06f, 0.66f, 0.90f, 0.045f, kBlack);
  B.lbox(o, yawFacing, 0.0f, 2.45f, 0.08f, 0.60f, 0.84f, 0.045f, kWhite);
  const float tw = Builder::textWidth("SPEED", 0.105f);
  B.text(o, yawFacing, "SPEED", 0.105f, -tw * 0.5f, 2.66f, 0.115f, kBlack);
  const float tw2 = Builder::textWidth("LIMIT", 0.105f);
  B.text(o, yawFacing, "LIMIT", 0.105f, -tw2 * 0.5f, 2.50f, 0.115f, kBlack);
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%d", mph);
  const float nw = Builder::textWidth(buf, 0.34f);
  B.text(o, yawFacing, buf, 0.34f, -nw * 0.5f, 2.06f, 0.115f, kBlack, 0.03f, 0.0f, 0.19f);
}

void addWarningDiamond(Builder& B, float x, float z, float yawFacing, int kind) {
  // kind 0 = pedestrian, 1 = curve right, 2 = signal ahead, 3 = construction, 4 = cross road
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 2.55f);
  B.boxLocalQ(o, yawFacing, 0.0f, 2.58f, 0.06f, 0.78f, 0.78f, 0.04f,
              glm::angleAxis(kPi * 0.25f, glm::vec3(0.0f, 0.0f, 1.0f)), kSignYellow);
  B.boxLocalQ(o, yawFacing, 0.0f, 2.58f, 0.085f, 0.58f, 0.58f, 0.035f,
              glm::angleAxis(kPi * 0.25f, glm::vec3(0.0f, 0.0f, 1.0f)), kSignYellow);
  if (kind == 0) {
    // walking figure
    B.lbox(o, yawFacing, 0.0f, 2.80f, 0.11f, 0.11f, 0.11f, 0.03f, kBlack);
    B.lbox(o, yawFacing, 0.02f, 2.62f, 0.11f, 0.10f, 0.24f, 0.03f, kBlack);
    B.lbox(o, yawFacing, -0.10f, 2.44f, 0.11f, 0.10f, 0.22f, 0.03f, kBlack, 0.32f);
    B.lbox(o, yawFacing, 0.12f, 2.44f, 0.11f, 0.10f, 0.22f, 0.03f, kBlack, -0.32f);
  } else if (kind == 1) {
    for (int i = 0; i < 3; ++i) {
      B.lbox(o, yawFacing, -0.08f + static_cast<float>(i) * 0.14f, 2.44f + static_cast<float>(i) * 0.10f,
             0.11f, 0.10f, 0.22f, 0.03f, kBlack, 0.38f);
    }
  } else if (kind == 2) {
    B.lbox(o, yawFacing, 0.0f, 2.60f, 0.11f, 0.24f, 0.34f, 0.03f, kBlack);
    B.lbox(o, yawFacing, 0.0f, 2.44f, 0.11f, 0.16f, 0.10f, 0.03f, kBlack);
  } else if (kind == 3) {
    B.lbox(o, yawFacing, 0.0f, 2.56f, 0.11f, 0.42f, 0.24f, 0.03f, kSignOrange);
    B.lbox(o, yawFacing, -0.16f, 2.68f, 0.11f, 0.08f, 0.26f, 0.03f, kBlack, 0.7f);
  } else {
    B.lbox(o, yawFacing, 0.0f, 2.58f, 0.11f, 0.46f, 0.10f, 0.03f, kBlack);
    B.lbox(o, yawFacing, 0.0f, 2.58f, 0.11f, 0.10f, 0.46f, 0.03f, kBlack);
  }
}

void addOneWaySign(Builder& B, float x, float z, float yawFacing, bool mirrored) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 2.30f);
  B.lbox(o, yawFacing, 0.0f, 2.30f, 0.06f, 1.22f, 0.40f, 0.04f, kWhite);
  B.lbox(o, yawFacing, 0.0f, 2.30f, 0.085f, 1.12f, 0.32f, 0.035f, kBlack);
  const float dir = mirrored ? -1.0f : 1.0f;
  B.lbox(o, yawFacing, 0.0f, 2.30f, 0.11f, 0.62f, 0.09f, 0.03f, kWhite);
  B.boxLocalQ(o, yawFacing, dir * 0.36f, 2.30f, 0.11f, 0.26f, 0.09f, 0.03f,
              glm::angleAxis(dir * -0.9f, glm::vec3(0.0f, 0.0f, 1.0f)), kWhite);
  B.boxLocalQ(o, yawFacing, dir * 0.36f, 2.30f, 0.11f, 0.26f, 0.09f, 0.03f,
              glm::angleAxis(dir * 0.9f, glm::vec3(0.0f, 0.0f, 1.0f)), kWhite);
  const float tw = Builder::textWidth("ONE", 0.075f);
  B.text(o, yawFacing, "ONE", 0.075f, -0.46f - tw * 0.5f, 2.29f, 0.11f, kWhite, 0.02f, 0.0f, 0.20f);
}

void addNoLeftTurnSign(Builder& B, float x, float z, float yawFacing) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 2.40f);
  B.lbox(o, yawFacing, 0.0f, 2.40f, 0.06f, 0.72f, 0.72f, 0.04f, kWhite);
  for (int i = 0; i < 10; ++i) {
    const float a = static_cast<float>(i) * (2.0f * kPi / 10.0f);
    B.boxLocalQ(o, yawFacing, std::sin(a) * 0.29f, 2.40f + std::cos(a) * 0.29f, 0.09f,
                0.10f, 0.30f, 0.03f, glm::angleAxis(-a, glm::vec3(0.0f, 0.0f, 1.0f)), kSignRed);
  }
  // black left-turn arrow
  B.lbox(o, yawFacing, 0.0f, 2.30f, 0.11f, 0.34f, 0.085f, 0.03f, kBlack);
  B.lbox(o, yawFacing, -0.17f, 2.40f, 0.11f, 0.085f, 0.30f, 0.03f, kBlack);
  B.boxLocalQ(o, yawFacing, -0.10f, 2.52f, 0.11f, 0.24f, 0.08f, 0.03f,
              glm::angleAxis(0.8f, glm::vec3(0.0f, 0.0f, 1.0f)), kBlack);
  // red slash
  B.boxLocalQ(o, yawFacing, 0.0f, 2.40f, 0.12f, 0.80f, 0.10f, 0.03f,
              glm::angleAxis(-0.78f, glm::vec3(0.0f, 0.0f, 1.0f)), kSignRed);
}

void addKeepRightSign(Builder& B, float x, float z, float yawFacing) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 1.55f);
  B.lbox(o, yawFacing, 0.0f, 1.55f, 0.06f, 0.62f, 0.62f, 0.04f, kSignYellow);
  B.lbox(o, yawFacing, 0.0f, 1.55f, 0.085f, 0.54f, 0.54f, 0.035f, kWhite);
  B.lbox(o, yawFacing, -0.06f, 1.55f, 0.11f, 0.26f, 0.09f, 0.03f, kBlack);
  B.boxLocalQ(o, yawFacing, 0.10f, 1.55f, 0.11f, 0.26f, 0.09f, 0.03f,
              glm::angleAxis(-0.9f, glm::vec3(0.0f, 0.0f, 1.0f)), kBlack);
  B.boxLocalQ(o, yawFacing, 0.10f, 1.55f, 0.11f, 0.26f, 0.09f, 0.03f,
              glm::angleAxis(0.9f, glm::vec3(0.0f, 0.0f, 1.0f)), kBlack);
}

void addParkingSign(Builder& B, float x, float z, float yawFacing) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addSignPost(B, x, z, 2.30f);
  B.lbox(o, yawFacing, 0.0f, 2.30f, 0.06f, 0.58f, 0.72f, 0.04f, kWhite);
  B.lbox(o, yawFacing, 0.0f, 2.30f, 0.085f, 0.52f, 0.66f, 0.035f, kSignBlue);
  B.text(o, yawFacing, "P", 0.40f, -0.16f, 2.14f, 0.11f, kWhite, 0.03f, 0.0f, 0.20f);
}

void addStreetNamePost(Builder& B, float x, float z, float yawA, const char* nameA,
                       float yawB, const char* nameB) {
  const float gy = B.groundAt(x, z);
  addSignPost(B, x, z, 3.30f, kGalv, 0.10f);
  B.box(x, gy + 0.10f, z, 0.28f, 0.20f, 0.28f, 0.0f, kConcreteDk);

  auto blade = [&](float streetYaw, const char* name) {
    const float yaw = streetYaw - kPi * 0.5f; // local +X runs along the street
    const glm::vec3 o(x, gy, z);
    B.lbox(o, yaw, 0.0f, 3.12f, 0.0f, 2.36f, 0.46f, 0.035f, kWhite);
    B.lbox(o, yaw, 0.0f, 3.12f, 0.0f, 2.26f, 0.38f, 0.055f, kSignGreen);
    // mount bracket
    B.lbox(o, yaw, 0.0f, 3.30f, 0.0f, 0.14f, 0.14f, 0.14f, kGalv);
    char buf[28];
    std::snprintf(buf, sizeof(buf), "%s", name ? name : "");
    buf[26] = '\0';
    const float capH = 0.20f;
    float tw = Builder::textWidth(buf, capH);
    if (tw > 2.02f) {
      // truncate gracefully to fit the blade
      size_t n = std::strlen(buf);
      while (n > 4 && Builder::textWidth(std::string(buf, n).c_str(), capH) > 2.02f) --n;
      buf[n] = '\0';
    }
    tw = Builder::textWidth(buf, capH);
    B.text(o, yaw, buf, capH, -tw * 0.5f, 3.03f, 0.065f, kWhite, 0.025f, 0.0f, 0.15f);
    B.text(o, yaw + kPi, buf, capH, tw * 0.5f, 3.03f, 0.065f, kWhite, 0.025f, 0.0f, 0.15f);
  };
  blade(yawA, nameA);
  blade(yawB, nameB);
  B.markCircle(x, z, 0.6f);
}

void addGuideGantry(Builder& B, float x, float z, float yaw, const char* line1, const char* line2) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  for (float sx : {-1.0f, 1.0f}) {
    B.lbox(o, yaw, sx * 4.6f, 0.40f, 0.0f, 0.85f, 0.80f, 0.85f, kConcreteDk);
    B.lbox(o, yaw, sx * 4.6f, 4.20f, 0.0f, 0.62f, 7.60f, 0.62f, kGalv);
  }
  B.lbox(o, yaw, 0.0f, 7.90f, 0.0f, 9.90f, 0.55f, 0.55f, kGalv);
  B.lbox(o, yaw, 0.0f, 7.90f, 0.0f, 9.20f, 0.30f, 0.30f, kSteelDark);
  for (float sx : {-1.0f, 1.0f}) {
    B.lbox(o, yaw, sx * 3.4f, 6.90f, 0.0f, 0.40f, 1.80f, 0.40f, kGalv);
  }
  B.lbox(o, yaw, 0.0f, 6.30f, 0.30f, 8.60f, 2.55f, 0.16f, kWhite);
  B.lbox(o, yaw, 0.0f, 6.30f, 0.38f, 8.40f, 2.36f, 0.10f, kSignGreen);
  for (int i = 0; i < 3; ++i) {
    B.lbox(o, yaw, -1.35f + static_cast<float>(i) * 1.35f, 6.30f, 0.46f, 0.70f, 0.20f, 0.05f, kWhite);
    B.boxLocalQ(o, yaw + 0.0f, -1.35f + static_cast<float>(i) * 1.35f, 6.16f, 0.46f, 0.34f, 0.16f, 0.05f,
                glm::angleAxis(kPi, glm::vec3(0.0f, 0.0f, 1.0f)), kWhite);
  }
  const float c1 = 0.30f;
  B.text(o, yaw, line1, c1, -Builder::textWidth(line1, c1) * 0.5f, 6.62f, 0.46f, kWhite, 0.03f, 0.0f, 0.18f);
  const float c2 = 0.22f;
  B.text(o, yaw, line2, c2, -Builder::textWidth(line2, c2) * 0.5f, 6.14f, 0.46f, kWhite, 0.03f, 0.0f, 0.18f);
  B.markCircle(x, z, 3.0f);
}

// Signalized intersection: cantilever mast arm with three 3-aspect heads.
void addSignalMast(Builder& B, float x, float z, float yawFace, float armLen, bool leftHandArm) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  B.lbox(o, yawFace, 0.0f, 0.55f, 0.0f, 0.80f, 1.10f, 0.80f, kConcreteDk);
  B.cylinderY(o, yawFace, 0.0f, 3.80f, 0.0f, 0.20f, 7.60f, kSteelDark, 8);
  const float dir = leftHandArm ? -1.0f : 1.0f;
  // tapered mast arm
  const int segs = 5;
  for (int i = 0; i < segs; ++i) {
    const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(segs);
    B.lbox(o, yawFace, dir * armLen * t * 0.98f, 6.95f - t * 0.28f, 0.0f,
           armLen / static_cast<float>(segs) + 0.06f, 0.20f - t * 0.06f, 0.20f - t * 0.06f, kSteelDark);
  }
  // gusset brace
  B.boxLocalQ(o, yawFace, dir * 0.95f, 6.10f, 0.0f, 1.95f, 0.13f, 0.13f,
              glm::angleAxis(dir * -0.72f, glm::vec3(0.0f, 0.0f, 1.0f)), kSteelDark);
  // heads: near, mid and far along the arm
  const float headPos[3] = { 0.34f, 0.66f, 0.96f };
  for (int hi = 0; hi < 3; ++hi) {
    const float lx = dir * armLen * headPos[hi];
    const float hy = (hi == 2) ? 5.30f : 5.62f;
    B.lbox(o, yawFace, lx, hy, 0.0f, 0.34f, 0.34f, 0.34f, kSteelDark);
    // vertical head housing
    B.lbox(o, yawFace, lx, hy - 0.98f, 0.0f, 0.50f, 1.62f, 0.34f, kSteelDark);
    B.lbox(o, yawFace, lx, hy - 0.98f, 0.0f, 0.58f, 0.16f, 0.40f, kSteelDark);
    for (int li = 0; li < 3; ++li) {
      const float ly = hy - 0.48f - static_cast<float>(li) * 0.50f;
      const Mat& lens = (li == 0) ? kLensRed : ((li == 1) ? kLensAmber : kLensGreen);
      B.lbox(o, yawFace, lx, ly, 0.19f, 0.28f, 0.28f, 0.05f, lens);
      // lens hood
      B.lbox(o, yawFace, lx, ly + 0.13f, 0.30f, 0.34f, 0.07f, 0.26f, kSteelDark);
      B.lbox(o, yawFace, lx - 0.17f, ly, 0.27f, 0.06f, 0.30f, 0.20f, kSteelDark);
      B.lbox(o, yawFace, lx + 0.17f, ly, 0.27f, 0.06f, 0.30f, 0.20f, kSteelDark);
    }
    // pedestrian head
    if (hi == 0) {
      B.lbox(o, yawFace, lx, 3.90f, 0.0f, 0.40f, 0.44f, 0.28f, kSteelDark);
      B.lbox(o, yawFace, lx, 3.90f, 0.16f, 0.28f, 0.30f, 0.04f, kLensGreen);
    }
  }
  B.markCircle(x, z, 0.8f);
}

void addBench(Builder& B, float x, float z, float yaw) {
  const float gy = B.groundAt(x, z);
  B.prop("park_bench", x, gy, z, yaw, 1.0f);
  B.markCircle(x, z, 0.9f);
}

void addBollard(Builder& B, float x, float z) {
  const float gy = B.groundAt(x, z);
  B.cylinderY(glm::vec3(x, gy, z), 0.0f, 0.0f, 0.45f, 0.0f, 0.09f, 0.90f, kSteelDark, 6);
  B.lbox(glm::vec3(x, gy, z), 0.0f, 0.0f, 0.92f, 0.0f, 0.20f, 0.08f, 0.20f, kLampWarm);
}

// --- Surface parking lot / service court -----------------------------------
// The last thing that reads as "unfinished city" is a bare grass rectangle
// between two blocks. Every real downtown fills those with kerbed asphalt:
// a stall field, wheel stops, light bollards, a dumpster corral and a lot sign.
void buildVacantLot(Builder& B, float x, float z, float yaw, float w, float d,
                    uint32_t seed, District dist) {
  const float gy = B.groundAt(x, z);
  if (gy < 1.9f || w < 13.0f || d < 11.0f) return;
  const glm::vec3 o(x, gy, z);
  const float hw = w * 0.5f;
  const float hd = d * 0.5f;

  // kerbed asphalt apron with a concrete edge course
  B.box(x, gy + 0.05f, z, w, 0.10f, d, yaw, kAsphalt);
  B.lbox(o, yaw, 0.0f, 0.12f,  hd - 0.13f, w, 0.22f, 0.26f, kConcreteDk);
  B.lbox(o, yaw, 0.0f, 0.12f, -hd + 0.13f, w, 0.22f, 0.26f, kConcreteDk);
  B.lbox(o, yaw,  hw - 0.13f, 0.12f, 0.0f, 0.26f, 0.22f, d, kConcreteDk);
  B.lbox(o, yaw, -hw + 0.13f, 0.12f, 0.0f, 0.26f, 0.22f, d, kConcreteDk);

  // stall field: two facing rows off a central aisle
  const float stallW = 2.60f + 0.30f * hashf(seed);
  const float stallD = 5.10f;
  const int cols = std::max(2, static_cast<int>((w - 2.6f) / stallW));
  const float rowZ = std::min(hd - stallD * 0.5f - 0.45f, stallD * 0.5f + 2.6f);
  const bool twoRows = (d >= stallD * 2.0f + 6.4f);
  const int rows = twoRows ? 2 : 1;
  for (int r = 0; r < rows; ++r) {
    const float rz = twoRows ? ((r == 0) ? -rowZ : rowZ) : 0.0f;
    for (int i = 0; i <= cols; ++i) {
      const float lx = -hw + 1.30f + static_cast<float>(i) * stallW;
      if (lx > hw - 1.30f) break;
      B.lbox(o, yaw, lx, 0.125f, rz, 0.12f, 0.02f, stallD, kMarkerWhite);
    }
    // wheel stops at the head of each stall
    for (int i = 0; i < cols; ++i) {
      const float lx = -hw + 1.30f + (static_cast<float>(i) + 0.5f) * stallW;
      if (lx > hw - 1.30f) break;
      const float stopZ = rz + (rz < 0.0f ? -1.0f : 1.0f) * (stallD * 0.5f - 0.45f);
      B.lbox(o, yaw, lx, 0.20f, stopZ, 1.66f, 0.16f, 0.18f, kConcrete);
    }
  }
  // aisle centre dashes
  for (int i = 0; i < cols; i += 4) {
    const float lx = -hw + 1.30f + (static_cast<float>(i) + 0.5f) * stallW;
    if (lx > hw - 1.30f) break;
    B.lbox(o, yaw, lx, 0.125f, 0.0f, 1.20f, 0.02f, 0.10f, kMarkerYellow);
  }

  // light bollards on the street-side corners
  addBollard(B, x + std::cos(yaw) * (-hw + 0.9f) + std::sin(yaw) * (hd - 0.9f),
                z - std::sin(yaw) * (-hw + 0.9f) + std::cos(yaw) * (hd - 0.9f));
  addBollard(B, x + std::cos(yaw) * ( hw - 0.9f) + std::sin(yaw) * (hd - 0.9f),
                z - std::sin(yaw) * ( hw - 0.9f) + std::cos(yaw) * (hd - 0.9f));

  // dumpster corral in the back corner
  {
    const float cxL = -hw + 1.9f;
    const float czL = -hd + 1.6f;
    B.lbox(o, yaw, cxL, 0.85f, czL, 2.30f, 1.55f, 1.35f, kSignGreen);
    B.lbox(o, yaw, cxL, 1.70f, czL, 2.36f, 0.14f, 1.40f, kSteelDark);
    B.lbox(o, yaw, cxL + 1.9f, 0.62f, czL, 1.05f, 1.20f, 1.10f, kSteelDark);
  }
  // lot identification sign on a post at the street edge
  {
    const float lx = -hw + 1.1f;
    B.lbox(o, yaw, lx, 1.10f, hd - 0.7f, 0.10f, 2.20f, 0.10f, kSteelDark);
    B.lbox(o, yaw, lx, 2.24f, hd - 0.7f, 1.15f, 0.78f, 0.09f, kSignBlue);
    const float tw = Builder::textWidth("P", 0.52f);
    B.text(glm::vec3(x + std::cos(yaw) * lx + std::sin(yaw) * (hd - 0.7f),
                     gy,
                     z - std::sin(yaw) * lx + std::cos(yaw) * (hd - 0.7f)),
           yaw, "P", 0.52f, -tw * 0.5f, 2.02f, 0.10f, kWhite);
  }
  // two planters soften the street edge
  if (dist != District::Industrial) {
    for (int i = 0; i < 2; ++i) {
      const float lx = (i == 0) ? hw - 2.2f : -hw + 4.6f;
      B.lbox(o, yaw, lx, 0.32f, hd - 1.15f, 1.70f, 0.62f, 1.10f, kConcrete);
      B.lbox(o, yaw, lx, 0.66f, hd - 1.15f, 1.42f, 0.22f, 0.84f, kHedge);
    }
  }
  B.markRect(x, z, yaw, w, d);
  B.markMassRect(x, z, yaw, w + 1.0f, d + 1.0f);
}

void addTree(Builder& B, float x, float z, District d, float scale) {
  const float gy = B.groundAt(x, z);
  const char* proto = "oak_tree";
  if (d == District::Coastal) proto = "palm_tree";
  else if (d == District::Hillside) proto = (scale > 1.0f) ? "pine_tree" : "oak_tree";
  else if (d == District::Industrial) proto = (scale > 0.95f) ? "oak_tree" : "pine_tree";
  B.prop(proto, x, gy, z, hashf(static_cast<uint32_t>(x * 13.0f + z * 7.0f)) * 6.28f, scale);
  B.markCircle(x, z, 0.8f);
}

void addBushRow(Builder& B, float x0, float z0, float x1, float z1, float step, District d) {
  const float len = std::hypot(x1 - x0, z1 - z0);
  if (len < 0.5f) return;
  const int n = std::max(1, static_cast<int>(len / step));
  for (int i = 0; i <= n; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(n);
    const float x = x0 + (x1 - x0) * t;
    const float z = z0 + (z1 - z0) * t;
    if (B.groundAt(x, z) < 1.9f) continue;
    B.prop("bush", x, B.groundAt(x, z), z, hashf(static_cast<uint32_t>(i * 91 + x * 3.0f)) * 6.28f,
           0.85f + 0.35f * hashf(static_cast<uint32_t>(i * 17 + z * 5.0f)));
  }
  (void)d;
}

// ---------------------------------------------------------------------------
// Tectonic building generator (tripartite composition + real components)
// ---------------------------------------------------------------------------
struct BldgSpec {
  glm::vec3 pos{0.0f};
  float yaw = 0.0f;
  float w = 16.0f;
  float h = 20.0f;
  float d = 14.0f;
  Mat wall = kConcrete;
  Mat trim = kCutStone;
  Mat accent = kBrick;
  Mat glass = kGlass;
  int floors = 4;
  bool storefront = true;
  bool balconies = false;
  bool fireEscape = true;
  bool cornice = true;
  bool rooftop = true;
  int number = 0;
  uint32_t seed = 1u;
  bool waterTower = false;
};

// Address numerals rendered as genuine 7-segment 3D digits.
void addAddressNumerals(Builder& B, const glm::vec3& o, float yaw, float lx, float ly, float lz,
                        int number, float capH) {
  if (number <= 0) return;
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%d", number);
  const float gw = capH * 0.62f;
  const float adv = gw * 1.45f;
  const float th = capH * 0.19f;
  const float depth = 0.05f;
  const int n = static_cast<int>(std::strlen(buf));
  const float total = adv * static_cast<float>(n);
  float x = lx - total * 0.5f + adv * 0.5f;
  for (int i = 0; i < n; ++i) {
    const Glyph g = glyphFor(buf[i]);
    for (int s = 0; s < g.n; ++s) {
      const Seg& sg = g.s[s];
      const float x0 = (sg.x0 / 4.0f) * gw - gw * 0.5f;
      const float x1 = (sg.x1 / 4.0f) * gw - gw * 0.5f;
      const float y0 = (sg.y0 / 6.0f) * capH;
      const float y1 = (sg.y1 / 6.0f) * capH;
      const float len = std::hypot(x1 - x0, y1 - y0);
      if (len < 1e-4f) continue;
      const float ang = std::atan2(y1 - y0, x1 - x0);
      B.boxLocalQ(o, yaw, x + (x0 + x1) * 0.5f, ly + (y0 + y1) * 0.5f, lz,
                  len + th * 0.7f, th, depth,
                  glm::angleAxis(ang, glm::vec3(0.0f, 0.0f, 1.0f)), kCutStone);
    }
    x += adv;
  }
}

void buildTectonicBuilding(Builder& B, const BldgSpec& s) {
  const glm::vec3 o = s.pos;
  const float yaw = s.yaw;
  const float w = s.w, h = s.h, d = s.d;
  B.W.addMapBuilding(o,w,h,d,yaw);
  const int floors = std::max(1, s.floors);
  const float fh = h / static_cast<float>(floors);
  const Mat wallDk = matShade(s.wall, 0.82f);
  const Mat wallLt = matShade(s.wall, 1.12f);
  const Mat trimSoft = matShade(s.trim, 0.74f);   // sills/lintels: never near-white
  const Mat glassDk = s.glass;

  // --- foundation & plinth ------------------------------------------------
  B.lbox(o, yaw, 0.0f, 0.22f, 0.0f, w + 0.55f, 0.44f, d + 0.55f, kConcreteDk);
  B.lbox(o, yaw, 0.0f, 0.62f, 0.0f, w + 0.34f, 0.52f, d + 0.34f, s.trim);

  // --- main mass ----------------------------------------------------------
  const float bodyH = h - 0.9f;
  B.lbox(o, yaw, 0.0f, 0.88f + bodyH * 0.5f, 0.0f, w - 0.18f, bodyH, d - 0.18f, s.wall);

  // --- continuous structural piers on all four faces ---------------------
  const int baysX = std::clamp(static_cast<int>(std::lround(w / 4.0f)), 2, 7);
  const int baysZ = std::clamp(static_cast<int>(std::lround(d / 4.0f)), 2, 7);
  const float pierW = 0.34f;
  auto faceBlock = [&](int face, int bayCount, int bayIndex, float ly, float lz,
                       float bw, float bh, float bd, const Mat& m, bool outward) {
    // face: 0 = +Z, 1 = -Z, 2 = +X, 3 = -X
    return std::array<float, 4>{static_cast<float>(face), static_cast<float>(bayCount),
                                static_cast<float>(bayIndex), ly};
  };
  (void)faceBlock;

  auto facePos = [&](int face, float lx, float lz) -> std::pair<float, float> {
    if (face == 0) return {lx, d * 0.5f + lz};
    if (face == 1) return {-lx, -d * 0.5f - lz};
    if (face == 2) return {w * 0.5f + lz, lx};
    return {-w * 0.5f - lz, -lx};
  };
  auto faceYaw = [&](int face) -> float {
    if (face == 0) return 0.0f;
    if (face == 1) return kPi;
    if (face == 2) return kPi * 0.5f;
    return -kPi * 0.5f;
  };

  const float detailTop = 0.88f + bodyH;
  for (int face = 0; face < 4; ++face) {
    const bool longFace = (face < 2);
    const int bays = longFace ? baysX : baysZ;
    const float span = (longFace ? w : d) - 0.4f;
    const float bayW = span / static_cast<float>(bays);
    const float fyaw = faceYaw(face);
    // vertical piers at each bay boundary, running the full shaft height
    for (int bi = 0; bi <= bays; ++bi) {
      const float lx = -span * 0.5f + bayW * static_cast<float>(bi);
      const auto [px, pz] = facePos(face, lx, 0.0f);
      B.lbox(o, yaw, px, 0.88f + bodyH * 0.5f, pz, pierW, bodyH, pierW * 1.4f, matShade(s.wall, 1.06f), fyaw);
    }
    // per-floor spandrel band + recessed glazing + sill/lintel per bay
    for (int fl = 0; fl < floors; ++fl) {
      const float fy = 0.88f + static_cast<float>(fl) * fh;
      const bool ground = (fl == 0);
      const float spandrelH = std::max(0.55f, fh * 0.30f);
      {
        const auto [px, pz] = facePos(face, 0.0f, 0.10f);
        B.lbox(o, yaw, px, fy + spandrelH * 0.5f, pz, span + 0.10f, spandrelH, 0.22f,
               (fl % 2 == 0) ? wallDk : matShade(s.wall, 0.92f), fyaw);
      }
      const float winH = std::max(0.8f, fh - spandrelH - 0.34f);
      for (int bi = 0; bi < bays; ++bi) {
        const float lx = -span * 0.5f + bayW * (static_cast<float>(bi) + 0.5f);
        const float cw = std::max(0.7f, bayW - pierW * 2.1f);
        const bool lit = hashf(s.seed + static_cast<uint32_t>(face * 977 + fl * 37 + bi * 7)) < 0.30f;
        if (ground && s.storefront) {
          // shopfront: bulkhead, full-height glazing, transom, mullion
          const auto [px, pz] = facePos(face, lx, 0.10f);
          B.lbox(o, yaw, px, fy + 0.30f, pz, cw, 0.60f, 0.34f, s.trim, fyaw);
          const auto [gx, gz] = facePos(face, lx, -0.06f);
          B.lbox(o, yaw, gx, fy + 1.55f, gz, cw - 0.10f, 2.30f, 0.08f, lit ? kGlassLit : glassDk, fyaw);
          const auto [mx, mz] = facePos(face, lx, 0.04f);
          B.lbox(o, yaw, mx, fy + 1.55f, mz, 0.07f, 2.30f, 0.16f, kSteelDark, fyaw);
          const auto [tx, tz] = facePos(face, lx, 0.12f);
          B.lbox(o, yaw, tx, fy + 2.86f, tz, cw + 0.12f, 0.30f, 0.22f, s.trim, fyaw);
        } else {
          const float wy = fy + spandrelH + winH * 0.5f;
          const auto [gx, gz] = facePos(face, lx, -0.07f);
          B.lbox(o, yaw, gx, wy, gz, cw, winH, 0.07f, lit ? kGlassLit : glassDk, fyaw);
          const auto [sx, sz] = facePos(face, lx, 0.05f);
          B.lbox(o, yaw, sx, fy + spandrelH + 0.04f, sz, cw + 0.20f, 0.14f, 0.26f, trimSoft, fyaw);
          B.lbox(o, yaw, sx, fy + spandrelH + winH + 0.04f, sz, cw + 0.18f, 0.16f, 0.22f, trimSoft, fyaw);
          // recessed reveal jambs
          B.lbox(o, yaw, sx - cw * 0.5f - 0.07f, wy, sz, 0.10f, winH, 0.18f, wallLt, fyaw);
          B.lbox(o, yaw, sx + cw * 0.5f + 0.07f, wy, sz, 0.10f, winH, 0.18f, wallLt, fyaw);
        }
      }
    }
  }

  // --- street-level entrance (front face = local +Z) ----------------------
  const float doorX = (s.storefront ? -w * 0.24f : 0.0f);
  {
    const auto [dx, dz] = facePos(0, doorX, 0.16f);
    B.lbox(o, yaw, dx, 1.28f, dz, 2.30f, 2.56f, 0.24f, s.trim);
    const auto [gx, gz] = facePos(0, doorX, -0.02f);
    B.lbox(o, yaw, gx, 1.30f, gz, 1.94f, 2.34f, 0.10f, kGlass);
    B.lbox(o, yaw, gx - 0.94f, 1.30f, gz + 0.06f, 0.06f, 2.34f, 0.12f, kSteelDark);
    B.lbox(o, yaw, gx + 0.94f, 1.30f, gz + 0.06f, 0.06f, 2.34f, 0.12f, kSteelDark);
    // entrance canopy
    B.lbox(o, yaw, dx, 3.06f, dz + 0.55f, 3.10f, 0.20f, 1.50f, kSteelDark);
    for (float sx : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, dx + sx * 1.35f, 3.24f, dz + 1.18f, 0.07f, 0.40f, 0.07f, kSteelDark);
    }
    // address numerals on a cut-stone plate above the entrance
    const auto [nx, nz] = facePos(0, doorX, 0.20f);
    B.lbox(o, yaw, nx, 3.72f, nz, 1.34f, 0.62f, 0.07f, kCutStone);
    addAddressNumerals(B, o, yaw, nx, 3.50f, nz + 0.09f, s.number, 0.40f);
  }

  // --- cornice, dentils, parapet -----------------------------------------
  if (s.cornice) {
    B.lbox(o, yaw, 0.0f, detailTop - 0.22f, 0.0f, w + 0.72f, 0.30f, d + 0.72f, s.trim);
    B.lbox(o, yaw, 0.0f, detailTop + 0.02f, 0.0f, w + 0.46f, 0.16f, d + 0.46f, matShade(s.trim, 1.1f));
    const int dents = std::max(4, static_cast<int>((w + d) * 1.1f));
    for (int i = 0; i < dents; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(std::max(1, dents - 1));
      const float perim = 2.0f * (w + d);
      const float dist = t * perim;
      float lx = 0.0f, lz = 0.0f;
      float fyaw = 0.0f;
      if (dist < w) { lx = -w * 0.5f + dist; lz = d * 0.5f; fyaw = 0.0f; }
      else if (dist < w + d) { lx = w * 0.5f; lz = d * 0.5f - (dist - w); fyaw = kPi * 0.5f; }
      else if (dist < 2.0f * w + d) { lx = w * 0.5f - (dist - w - d); lz = -d * 0.5f; fyaw = kPi; }
      else { lx = -w * 0.5f; lz = -d * 0.5f + (dist - 2.0f * w - d); fyaw = -kPi * 0.5f; }
      B.lbox(o, yaw, lx, detailTop - 0.44f, lz, 0.18f, 0.22f, 0.18f, s.trim, fyaw);
    }
  }
  // parapet ring + roof deck
  {
    const float ph = 0.80f;
    B.lbox(o, yaw, 0.0f, detailTop + ph * 0.5f, d * 0.5f - 0.18f, w + 0.30f, ph, 0.36f, s.wall);
    B.lbox(o, yaw, 0.0f, detailTop + ph * 0.5f, -d * 0.5f + 0.18f, w + 0.30f, ph, 0.36f, s.wall);
    B.lbox(o, yaw, -w * 0.5f + 0.18f, detailTop + ph * 0.5f, 0.0f, 0.36f, ph, d + 0.30f, s.wall);
    B.lbox(o, yaw, w * 0.5f - 0.18f, detailTop + ph * 0.5f, 0.0f, 0.36f, ph, d + 0.30f, s.wall);
    const Mat roofDeck = (s.seed % 5u == 0u)   ? kRoofTar
                       : (s.seed % 5u == 1u)   ? kRoofMembrane
                       : (s.seed % 5u == 2u)   ? kRoofGravel
                       : (s.seed % 5u == 3u)   ? kRoofMembrane
                                                : kRoofRust;
    B.lbox(o, yaw, 0.0f, detailTop + 0.06f, 0.0f, w - 0.40f, 0.12f, d - 0.40f, roofDeck);
    // ballast/apron strip against the parapet, and a tar flashing line a little further in
    B.lbox(o, yaw, 0.0f, detailTop + 0.11f, 0.0f, w - 0.90f, 0.05f, d - 0.90f,
           matShade(roofDeck, (s.seed & 1u) ? 1.22f : 0.84f));
    B.lbox(o, yaw, 0.0f, detailTop + 0.135f, 0.0f, w - 1.6f, 0.04f, d - 1.6f, kRoofTarEdge);
    // corners: hatches and a pair of vents so every roof has something to read besides a lid
    B.lbox(o, yaw, w * 0.30f, detailTop + 0.35f, -d * 0.30f, 1.15f, 0.42f, 0.95f, kGalv);
    B.lbox(o, yaw, w * 0.30f, detailTop + 0.58f, -d * 0.30f, 1.25f, 0.08f, 1.05f, kSteel);
    for (int v = 0; v < 2; ++v) {
      B.cylinderY(o, yaw, -w * 0.30f + static_cast<float>(v) * 0.9f, detailTop + 0.36f,
                  d * 0.31f, 0.20f, 0.62f, kSteelDark, 6);
    }
    B.lbox(o, yaw, 0.0f, detailTop + ph + 0.05f, d * 0.5f - 0.18f, w + 0.46f, 0.10f, 0.50f, s.trim);
    B.lbox(o, yaw, 0.0f, detailTop + ph + 0.05f, -d * 0.5f + 0.18f, w + 0.46f, 0.10f, 0.50f, s.trim);
  }
  (void)wallLt;

  // --- cantilevered balconies (front face) --------------------------------
  if (s.balconies && floors >= 2 && w >= 7.0f) {
    const float bd = 1.30f;
    const int bw = (w >= 13.0f) ? 2 : 1;
    for (int fl = 1; fl < floors - (s.rooftop ? 0 : 1); ++fl) {
      const float fy = 0.88f + static_cast<float>(fl) * fh;
      for (int bi = 0; bi < bw; ++bi) {
        const float bx = (bw == 1) ? 0.0f : (-w * 0.24f + static_cast<float>(bi) * w * 0.48f);
        const auto [px, pz] = facePos(0, bx, 0.0f);
        const float bwid = std::min(3.2f, w * 0.34f);
        // slab + drip edge
        B.lbox(o, yaw, px, fy + 0.10f, pz + bd * 0.5f + 0.10f, bwid, 0.20f, bd, kConcrete);
        B.lbox(o, yaw, px, fy + 0.02f, pz + bd + 0.10f, bwid, 0.12f, 0.10f, s.trim);
        // railing: top rail + posts + glass infill
        B.lbox(o, yaw, px, fy + 1.06f, pz + bd + 0.10f, bwid, 0.07f, 0.07f, kSteelDark);
        for (int rp = 0; rp < 4; ++rp) {
          const float rx = px - bwid * 0.5f + bwid * (static_cast<float>(rp) + 0.5f) / 4.0f;
          B.lbox(o, yaw, rx, fy + 0.62f, pz + bd + 0.10f, 0.05f, 0.90f, 0.05f, kSteelDark);
        }
        B.lbox(o, yaw, px, fy + 0.62f, pz + bd + 0.10f, bwid - 0.10f, 0.78f, 0.03f, kGlass);
        // french door behind
        B.lbox(o, yaw, px, fy + 0.95f, pz + 0.10f, bwid * 0.72f, 1.75f, 0.10f, kGlassLit);
      }
    }
  }

  // --- zig-zag steel fire escape (side face) ------------------------------
  // Fully attached to the flank: landings sit flush on the wall, the cage has real rails and
  // posts, and the stair flights run along the wall instead of poking out into open air.
  // The old version used a 1.70 m deep landing with 0.06 m black rails and stair "stringers"
  // that were rotated about the wrong axis, so at street level it read as black plates hanging
  // off the facade with bars floating in the sky.
  if (s.fireEscape && floors >= 3 && d >= 8.0f) {
    const float span = std::min(d - 1.20f, 7.0f);
    const float depth = 1.25f;
    const float wallX = w * 0.5f;
    const float cxr = wallX + depth * 0.5f;
    const float outX = wallX + depth;
    for (int fl = 1; fl < floors; ++fl) {
      const float fy = 0.88f + static_cast<float>(fl) * fh;
      // landing slab + toe board + wall brackets
      B.lbox(o, yaw, cxr, fy, 0.0f, depth, 0.10f, span, kSteel);
      B.lbox(o, yaw, outX, fy + 0.09f, 0.0f, 0.07f, 0.20f, span, kSteelDark);
      for (float bz : {-span * 0.38f, 0.0f, span * 0.38f}) {
        B.boxLocalQ(o, yaw, wallX + depth * 0.34f, fy - 0.40f, bz, 0.09f, 0.10f, depth * 0.88f,
                    glm::angleAxis(-0.62f, glm::vec3(0.0f, 0.0f, 1.0f)), kSteelDark);
      }
      // outer cage: two rails, posts, and return rails at both ends
      for (float ry : {0.52f, 1.02f}) {
        B.lbox(o, yaw, outX, fy + ry, 0.0f, 0.06f, 0.06f, span, kSteelDark);
      }
      const int posts = std::max(2, static_cast<int>(span / 1.10f));
      for (int rp = 0; rp <= posts; ++rp) {
        const float bz = -span * 0.5f + span * static_cast<float>(rp) / static_cast<float>(posts);
        B.lbox(o, yaw, outX, fy + 0.55f, bz, 0.05f, 1.10f, 0.05f, kSteelDark);
      }
      for (float bz : {-span * 0.5f, span * 0.5f}) {
        B.lbox(o, yaw, cxr, fy + 0.52f, bz, depth, 0.05f, 0.05f, kSteelDark);
        B.lbox(o, yaw, cxr, fy + 1.02f, bz, depth, 0.05f, 0.05f, kSteelDark);
      }
      // inclined flight up to the landing above, zig-zagging along the flank
      if (fl + 1 < floors) {
        const float dir = (fl % 2 == 0) ? 1.0f : -1.0f;
        const float runZ = std::min(span * 0.46f, fh * 0.92f);
        const float len = std::sqrt(fh * fh + runZ * runZ);
        const float tilt = std::atan2(runZ, fh);
        for (float sx : {-0.46f, 0.46f}) {
          B.boxLocalQ(o, yaw, cxr + sx, fy + fh * 0.5f, dir * runZ * 0.5f, 0.08f, len, 0.14f,
                      glm::angleAxis(dir * tilt, glm::vec3(1.0f, 0.0f, 0.0f)), kSteelDark);
        }
        constexpr int kSteps = 7;
        for (int st = 1; st < kSteps; ++st) {
          const float t = static_cast<float>(st) / static_cast<float>(kSteps);
          B.lbox(o, yaw, cxr, fy + fh * t, dir * runZ * t, 0.92f, 0.05f, 0.30f, kSteel);
        }
        // hand rail alongside the flight
        B.boxLocalQ(o, yaw, outX - 0.10f, fy + fh * 0.5f + 0.92f, dir * runZ * 0.5f, 0.06f,
                    len, 0.06f, glm::angleAxis(dir * tilt, glm::vec3(1.0f, 0.0f, 0.0f)), kSteelDark);
      }
    }
    // drop ladder to grade from the lowest landing
    {
      const float fy = 0.88f + fh;
      for (float sx : {-0.42f, 0.42f}) {
        B.lbox(o, yaw, cxr + sx, fy * 0.5f + 0.05f, -span * 0.30f, 0.07f, fy, 0.07f, kSteelDark);
      }
      const int rungs = std::max(3, static_cast<int>(fy / 0.34f));
      for (int r = 1; r < rungs; ++r) {
        B.lbox(o, yaw, cxr, fy * static_cast<float>(r) / static_cast<float>(rungs), -span * 0.30f,
               0.86f, 0.05f, 0.05f, kSteelDark);
      }
    }
  }

  // --- rooftop mechanical plant ------------------------------------------
  if (s.rooftop && w >= 8.0f && d >= 8.0f) {
    const float ry = detailTop + 0.12f;
    const float uw = std::min(4.2f, w * 0.28f);
    const float ud = std::min(3.4f, d * 0.26f);
    // stair penthouse
    B.lbox(o, yaw, -w * 0.18f, ry + 1.45f, -d * 0.14f, uw, 2.90f, ud, s.wall);
    B.lbox(o, yaw, -w * 0.18f, ry + 2.92f, -d * 0.14f, uw + 0.24f, 0.16f, ud + 0.24f, s.trim);
    B.lbox(o, yaw, -w * 0.18f, ry + 1.55f, -d * 0.14f + ud * 0.5f + 0.02f, 1.05f, 2.10f, 0.08f, kSteel);
    // chiller / air handlers on isolation rails
    for (int i = 0; i < 3; ++i) {
      const float px = w * 0.10f + static_cast<float>(i) * (uw * 0.52f + 1.15f);
      const float pz = d * 0.10f - static_cast<float>(i) * 1.35f;
      B.lbox(o, yaw, px, ry + 0.10f, pz, 1.70f, 0.20f, 1.20f, kSteelDark);
      B.lbox(o, yaw, px, ry + 0.62f, pz, 1.55f, 0.90f, 1.05f, kGalv);
      B.cylinderY(o, yaw, px, ry + 1.14f, pz, 0.42f, 0.14f, kSteelDark, 6);
    }
    // exhaust stacks & vent
    for (int i = 0; i < 2; ++i) {
      B.cylinderY(o, yaw, w * 0.34f, ry + 1.05f, -d * 0.30f + static_cast<float>(i) * 1.2f, 0.22f, 2.10f, kSteelDark, 6);
    }
    if (s.waterTower) {
      const float wx = w * 0.26f;
      const float wz = d * 0.26f;
      for (float sx : {-1.0f, 1.0f}) {
        for (float sz : {-1.0f, 1.0f}) {
          B.lbox(o, yaw, wx + sx * 0.85f, ry + 1.35f, wz + sz * 0.85f, 0.16f, 2.70f, 0.16f, kSteelDark);
          B.boxLocalQ(o, yaw, wx + sx * 0.45f, ry + 1.20f, wz + sz * 1.25f, 0.09f, 2.30f, 0.09f,
                      glm::angleAxis(sx * 0.26f, glm::vec3(0.0f, 0.0f, 1.0f)), kSteelDark);
        }
      }
      B.cylinderY(o, yaw, wx, ry + 4.05f, wz, 1.45f, 2.60f, kWood, 10);
      B.cylinderY(o, yaw, wx, ry + 5.42f, wz, 1.55f, 0.22f, kSteelDark, 10);
      B.cylinderY(o, yaw, wx, ry + 5.72f, wz, 0.45f, 0.40f, kSteelDark, 6);
    }
    // lightning rod / antenna: matte mast, banded, with an obstruction beacon
    B.cylinderY(o, yaw, w * 0.06f, ry + 4.60f, -d * 0.06f, 0.16f, 5.70f, kMastSteel, 6);
    B.cylinderY(o, yaw, w * 0.06f, ry + 6.70f, -d * 0.06f, 0.17f, 0.40f, kAviationRed, 6);
    B.lbox(o, yaw, w * 0.06f, ry + 7.50f, -d * 0.06f, 0.24f, 0.24f, 0.24f, kBeaconRed);
  }
}

// ---------------------------------------------------------------------------
// Shared lot components
// ---------------------------------------------------------------------------
Mat kbrickOrStucco(uint32_t seed) {
  switch (seed % 5u) {
    case 0: return kBrick;
    case 1: return matHex(0xd8cfbb, 0.90f, 0.02f, 0);
    case 2: return matHex(0xa8a196, 0.88f, 0.02f, 2);
    case 3: return kBrickBuff;
    default: return matHex(0xc4b9a6, 0.90f, 0.02f, 0);
  }
}

void addPavedLot(Builder& B, const glm::vec3& o, float yaw, float w, float d, const Mat& surf, bool stripes) {
  const float gy = o.y;
    B.lbox(o, yaw, 0.0f, 0.03f, 0.0f, w, 0.07f, d, surf);
  // concrete curb ring
  B.lbox(o, yaw, 0.0f, 0.10f, d * 0.5f, w + 0.30f, 0.22f, 0.30f, kConcrete);
  B.lbox(o, yaw, 0.0f, 0.10f, -d * 0.5f, w + 0.30f, 0.22f, 0.30f, kConcrete);
  B.lbox(o, yaw, -w * 0.5f, 0.10f, 0.0f, 0.30f, 0.22f, d + 0.30f, kConcrete);
  B.lbox(o, yaw, w * 0.5f, 0.10f, 0.0f, 0.30f, 0.22f, d + 0.30f, kConcrete);
  if (stripes) {
    const int stalls = std::max(2, static_cast<int>((w - 6.0f) / 2.85f));
    for (int i = 0; i <= stalls; ++i) {
      const float lx = -w * 0.5f + 3.0f + static_cast<float>(i) * 2.85f;
      if (lx > w * 0.5f - 2.0f) break;
      B.lbox(o, yaw, lx, gy + 0.075f, d * 0.5f - 3.0f, 0.12f, 0.006f, 5.0f, kMarkerWhite);
    }
    for (int i = 0; i <= stalls; ++i) {
      const float lx = -w * 0.5f + 3.0f + static_cast<float>(i) * 2.85f;
      if (lx > w * 0.5f - 2.0f) break;
      B.lbox(o, yaw, lx, gy + 0.075f, -d * 0.5f + 3.0f, 0.12f, 0.006f, 5.0f, kMarkerWhite);
      B.lbox(o, yaw, lx + 1.42f, gy + 0.32f, d * 0.5f - 5.1f, 0.22f, 0.14f, 0.22f, kConcrete);
      B.lbox(o, yaw, lx + 1.42f, gy + 0.32f, -d * 0.5f + 5.1f, 0.22f, 0.14f, 0.22f, kConcrete);
    }
  }
}

void addRollUpDoor(Builder& B, const glm::vec3& o, float yaw, float lx, float ly, float lz, float w, float h, const Mat& m) {
  B.lbox(o, yaw, lx, ly + h * 0.5f, lz, w, h, 0.14f, m);
  const int ribs = std::max(3, static_cast<int>(h / 0.36f));
  for (int i = 0; i <= ribs; ++i) {
    B.lbox(o, yaw, lx, ly + h * (static_cast<float>(i) / static_cast<float>(ribs)), lz + 0.09f,
           w - 0.06f, 0.045f, 0.03f, matShade(m, 0.72f));
  }
  B.lbox(o, yaw, lx, ly + h + 0.16f, lz + 0.12f, w + 0.34f, 0.32f, 0.30f, kConcreteDk);
}

void addCanopy(Builder& B, const glm::vec3& o, float yaw, float lx, float lz, float w, float d, float h,
               int cols, const Mat& slab, const Mat& fascia) {
  for (int i = 0; i < cols; ++i) {
    const float t = (cols == 1) ? 0.5f : (static_cast<float>(i) / static_cast<float>(cols - 1));
    const float px = lx - w * 0.42f + w * 0.84f * t;
    for (float sz : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, px, h * 0.5f, lz + sz * (d * 0.5f - 0.9f), 0.46f, h, 0.46f, kSteelDark);
      B.lbox(o, yaw, px, 0.16f, lz + sz * (d * 0.5f - 0.9f), 0.62f, 0.32f, 0.62f, kConcreteDk);
    }
  }
  B.lbox(o, yaw, lx, h + 0.30f, lz, w, 0.60f, d, slab);
  B.lbox(o, yaw, lx, h + 0.90f, lz, w + 0.30f, 0.46f, 0.34f, fascia);
  B.lbox(o, yaw, lx, h + 0.90f, lz, w + 0.30f, 0.46f, 0.34f, fascia);
  // soffit light panels
  const int lights = std::max(2, static_cast<int>(w / 3.0f));
  for (int i = 0; i < lights; ++i) {
    const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(lights);
    B.lbox(o, yaw, lx - w * 0.42f + w * 0.84f * t, h - 0.06f, lz, 1.20f, 0.10f, d * 0.62f, kLampCool);
  }
}

void addPriceTotem(Builder& B, const glm::vec3& o, float yaw, float lx, float lz, const char* brand,
                   const char* price) {
  B.lbox(o, yaw, lx, 0.30f, lz, 2.10f, 0.60f, 1.30f, kConcreteDk);
  B.lbox(o, yaw, lx, 3.30f, lz, 0.80f, 5.60f, 0.80f, kGalv);
  B.lbox(o, yaw, lx, 6.35f, lz, 2.60f, 2.60f, 0.42f, kSignRed);
  B.text(glm::vec3(o.x, o.y, o.z), yaw, brand, 0.42f, lx - Builder::textWidth(brand, 0.42f) * 0.5f,
         5.85f, 0.26f, kWhite, 0.05f, 0.0f, 0.16f);
  B.lbox(o, yaw, lx, 4.55f, lz + 0.04f, 2.20f, 0.90f, 0.36f, kWhite);
  B.text(glm::vec3(o.x, o.y, o.z), yaw, price, 0.34f, lx - Builder::textWidth(price, 0.34f) * 0.5f,
         4.30f, 0.28f, kBlack, 0.04f, 0.0f, 0.18f);
}

// --- Mid-block infill: the missing street wall -----------------------------
// A downtown of four towers in a meadow is not a downtown. This builds the
// in-between fabric - 6 to 14 storey commercial blocks with podium storefronts,
// pier-and-spandrel shafts and stepped crowns - so every block closes onto its
// street line the way a real core does.
void buildInfillBlock(Builder& B, float x, float z, float yaw, uint32_t seed, District d) {
  const float gy = B.groundAt(x, z);
  if (gy < 1.9f) return;
  const glm::vec3 o(x, gy, z);
  const auto rot = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));

  float w = 15.0f + 8.0f * hashf(seed);
  float dd = 13.0f + 6.0f * hashf(seed * 3u);
  int floors = 4;
  Mat wall = kbrickOrStucco(seed);
  Mat glass = kGlass;
  int podiumFloors = 1;
  if (d == District::Downtown) {
    floors = 7 + static_cast<int>(hashf(seed * 5u) * 9.0f);   // 7..15
    wall = (hashf(seed * 7u) > 0.55f) ? kConcrete : kbrickOrStucco(seed * 11u);
    if (hashf(seed * 13u) > 0.72f) glass = kGlassLit;
    podiumFloors = 2;
  } else if (d == District::Midtown) {
    floors = 5 + static_cast<int>(hashf(seed * 5u) * 6.0f);   // 5..10
  } else if (d == District::OldQuarter) {
    floors = 4 + static_cast<int>(hashf(seed * 5u) * 4.0f);
    wall = (hashf(seed * 17u) > 0.4f) ? kBrick : kBrickBuff;
  } else if (d == District::Coastal) {
    floors = 3 + static_cast<int>(hashf(seed * 5u) * 5.0f);
    wall = matHex(0xd8cfbb, 0.90f, 0.02f, 0);
  } else {
    floors = 3 + static_cast<int>(hashf(seed * 5u) * 4.0f);
  }
  const float floorH = 3.55f;
  const float h = static_cast<float>(floors) * floorH + 0.9f;

  // podium: wider, storefront-lit base that meets the sidewalk
  BldgSpec pod{};
  pod.pos = o; pod.yaw = yaw;
  pod.w = w + 1.6f; pod.d = dd + 1.6f;
  pod.h = static_cast<float>(podiumFloors) * floorH + 0.6f;
  pod.floors = podiumFloors;
  pod.wall = matShade(wall, 1.06f); pod.trim = kCutStone; pod.accent = kBrick;
  pod.glass = kGlass; pod.storefront = true; pod.fireEscape = false;
  pod.cornice = true; pod.rooftop = false;
  pod.number = 100 + static_cast<int>((seed / 7u) % 880u);
  pod.seed = seed ^ 0x5bf03635u;
  buildTectonicBuilding(B, pod);

  // shaft above the podium
  const float podH = pod.h;
  BldgSpec sh{};
  sh.pos = o + rot * glm::vec3(0.0f, podH, 0.0f);
  sh.yaw = yaw;
  sh.w = w; sh.d = dd;
  sh.h = h - podH;
  sh.floors = std::max(2, floors - podiumFloors);
  sh.wall = wall; sh.trim = kCutStone; sh.accent = kBrick; sh.glass = glass;
  sh.storefront = false;
  sh.balconies = (floors <= 8);
  sh.fireEscape = (floors >= 7 && hashf(seed * 19u) > 0.5f);
  sh.cornice = true; sh.rooftop = true;
  sh.waterTower = (d == District::OldQuarter && hashf(seed * 23u) > 0.6f);
  sh.number = 0;
  sh.seed = seed * 2654435761u;
  buildTectonicBuilding(B, sh);

  // stepped crown on the taller blocks
  if (floors >= 10) {
    BldgSpec cap{};
    cap.pos = o + rot * glm::vec3(0.0f, h, 0.0f);
    cap.yaw = yaw;
    cap.w = w * 0.62f; cap.d = dd * 0.62f;
    cap.h = 5.4f; cap.floors = 1;
    cap.wall = matShade(wall, 0.92f); cap.trim = kCutStone; cap.glass = glass;
    cap.storefront = false; cap.fireEscape = false; cap.cornice = true; cap.rooftop = true;
    cap.seed = seed ^ 0x9e3779b9u;
    buildTectonicBuilding(B, cap);
  }

  // sidewalk-level canopy over the shop doors on the street face
  // A bare 0.16 m black slab with a red stripe on its lip read as a plate hovering off the
  // facade, so the canopy is now a paler deck with a fascia band, wall brackets and posts.
  if (hashf(seed * 29u) > 0.45f) {
    const float cw = std::min(w * 0.8f, 11.0f);
    const float cz = dd * 0.5f + 0.8f;
    B.lbox(o, yaw, 0.0f, 3.05f, cz, cw, 0.16f, 1.6f, kSteel);
    B.lbox(o, yaw, 0.0f, 3.20f, cz, cw + 0.10f, 0.12f, 1.70f, matShade(kSteel, 1.12f));
    B.lbox(o, yaw, 0.0f, 3.10f, cz + 0.78f, cw, 0.30f, 0.10f, kSignRed);
    for (float sx : {-0.5f, 0.0f, 0.5f}) {
      B.boxLocalQ(o, yaw, sx * (cw - 0.5f), 2.72f, cz + 0.45f, 0.09f, 0.09f, 1.10f,
                  glm::angleAxis(-0.72f, glm::vec3(1.0f, 0.0f, 0.0f)), kSteelDark);
    }
    if (cw > 6.0f) {
      for (float sx : {-0.5f, 0.5f}) {
        B.lbox(o, yaw, sx * (cw - 0.9f), 1.52f, cz + 0.70f, 0.10f, 3.04f, 0.10f, kSteelDark);
      }
    }
  }
  B.markRect(x, z, yaw, w + 3.0f, dd + 3.0f);
  B.markMassRect(x, z, yaw, w + 4.0f, dd + 4.0f);
}

// --- Gas station -----------------------------------------------------------
void buildGasStation(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 34.0f, 26.0f, kAsphalt, false);
  // kiosk / convenience store at the rear
  BldgSpec k{};
  k.pos = o; k.yaw = yaw; k.w = 11.0f; k.h = 4.6f; k.d = 7.5f;
  k.wall = matShade(kConcrete, 1.02f); k.trim = kCutStone; k.glass = kGlass;
  k.floors = 1; k.storefront = true; k.fireEscape = false; k.cornice = false; k.rooftop = false;
  k.number = 100 + static_cast<int>(seed % 800u);
  k.seed = seed;
  B.lbox(o, yaw, -8.0f, 0.0f, -7.0f, 0.1f, 0.1f, 0.1f, kConcrete); // anchor no-op
  const glm::vec3 kioskO = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(-9.5f, 0.0f, -7.5f);
  k.pos = kioskO;
  buildTectonicBuilding(B, k);
  // canopy over the pump islands
  addCanopy(B, o, yaw, 2.0f, 1.0f, 14.0f, 9.0f, 5.30f, 2, kWhite, kSignRed);
  B.text(o, yaw, "FUEL", 0.52f, 2.0f - 1.3f, 6.05f, 1.28f, kWhite, 0.05f, 0.0f, 0.16f);
  // pump islands
  for (int isl = 0; isl < 2; ++isl) {
    const float iz = -2.0f + static_cast<float>(isl) * 5.2f;
    B.lbox(o, yaw, 2.0f, 0.22f, iz, 6.40f, 0.36f, 1.30f, kConcrete);
    B.lbox(o, yaw, 2.0f, 0.40f, iz, 6.10f, 0.10f, 1.10f, kConcreteDk);
    for (int p = 0; p < 2; ++p) {
      const float px = 2.0f - 2.0f + static_cast<float>(p) * 4.0f;
      B.lbox(o, yaw, px, 1.20f, iz, 0.62f, 1.60f, 0.90f, kWhite);
      B.lbox(o, yaw, px, 1.95f, iz, 0.70f, 0.36f, 0.98f, kSignRed);
      B.lbox(o, yaw, px, 1.62f, iz + 0.48f, 0.34f, 0.26f, 0.06f, kLampCool);
      for (float sz : {-0.52f, 0.52f}) {
        B.lbox(o, yaw, px, 1.05f, iz + sz, 0.22f, 0.80f, 0.14f, kSteelDark);
        B.lbox(o, yaw, px, 0.55f, iz + sz, 0.16f, 0.30f, 0.10f, kBlack);
      }
    }
    for (float bx : {-5.6f, 5.6f}) {
      B.lbox(o, yaw, 2.0f + bx, 0.32f, iz, 0.24f, 0.64f, 0.24f, kSignYellow);
    }
  }
  addPriceTotem(B, o, yaw, -13.5f, 9.5f, "WESTGATE", "3.89");
  // air & water, bollards, dumpster enclosure
  B.lbox(o, yaw, 13.5f, 0.70f, -9.0f, 0.90f, 1.40f, 0.90f, kGalv);
  B.lbox(o, yaw, 13.5f, 1.55f, -9.0f, 0.60f, 0.30f, 0.60f, kSteelDark);
  for (int i = 0; i < 5; ++i) {
    B.lbox(o, yaw, -14.0f + static_cast<float>(i) * 3.2f, 0.55f, 12.4f, 0.18f, 1.10f, 0.18f, kSignYellow);
  }
  B.lbox(o, yaw, 12.0f, 1.15f, 12.0f, 4.20f, 2.30f, 2.30f, kBrick);
  B.prop("dumpster", x + 12.0f, gy, z + 10.0f, yaw, 1.0f);
  B.prop("trashcan", x - 4.0f, gy, z + 11.0f, yaw, 1.0f);
  B.markRect(x, z, yaw, 34.0f, 26.0f);
}

// --- Drive-thru restaurant -------------------------------------------------
void buildDriveThru(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 32.0f, 25.0f, kAsphalt, false);
  // restaurant mass with glazing + big fascia band
  BldgSpec r{};
  r.pos = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(-1.0f, 0.0f, -7.0f);
  r.yaw = yaw; r.w = 14.0f; r.h = 6.4f; r.d = 10.0f;
  r.wall = kbrickOrStucco(seed); r.trim = kCutStone; r.glass = kGlass;
  r.floors = 1; r.storefront = true; r.fireEscape = false; r.cornice = true; r.rooftop = true;
  r.number = 100 + static_cast<int>((seed / 3u) % 800u);
  r.seed = seed;
  buildTectonicBuilding(B, r);
  // fascia sign band
  B.lbox(o, yaw, 0.0f, 6.10f, -1.72f, 13.6f, 1.30f, 0.34f, kSignRed);
  B.text(o, yaw, "WESTGATE GRILL", 0.58f, -Builder::textWidth("WESTGATE GRILL", 0.58f) * 0.5f,
         5.66f, -1.52f, kWhite, 0.05f, 0.0f, 0.15f);
  // drive-thru lane: canopy over the pickup window + menu board + speaker
  addCanopy(B, o, yaw, 10.0f, 2.0f, 8.0f, 6.0f, 4.40f, 2, kWhite, kSignYellow);
  for (int i = 0; i < 4; ++i) {
    B.lbox(o, yaw, 14.2f, 0.03f, -8.0f + static_cast<float>(i) * 4.6f, 12.0f, 0.05f, 0.14f, kMarkerWhite);
  }
  B.lbox(o, yaw, 15.0f, 1.30f, -8.5f, 1.20f, 2.20f, 0.30f, kSteelDark);
  B.lbox(o, yaw, 14.9f, 1.55f, -8.5f, 1.00f, 1.30f, 0.14f, kLampCool);
  B.lbox(o, yaw, 15.0f, 0.55f, -11.8f, 0.70f, 0.90f, 0.60f, kSteelDark);
  // outdoor seating: tables and umbrellas
  for (int i = 0; i < 4; ++i) {
    const float tx = -11.0f + static_cast<float>(i) * 3.4f;
    B.lbox(o, yaw, tx, 0.72f, 8.2f, 0.90f, 0.08f, 0.90f, kCutStone);
    B.cylinderY(o, yaw, tx, 0.36f, 8.2f, 0.07f, 0.70f, kSteelDark, 5);
    B.lbox(o, yaw, tx, 2.30f, 8.2f, 2.10f, 0.12f, 2.10f, kSignRed);
    B.cylinderY(o, yaw, tx, 1.30f, 8.2f, 0.06f, 1.90f, kSteelDark, 4);
  }
  B.prop("trashcan", x - 12.0f, gy, z + 6.0f, 0.0f, 1.0f);
  B.markRect(x, z, yaw, 32.0f, 25.0f);
}

// --- Active construction site with lattice tower crane ---------------------
void addTowerCrane(Builder& B, const glm::vec3& o, float yaw, float mastH, float jibLen, float jibYaw) {
  // concrete footing
  B.lbox(o, yaw, 0.0f, 0.55f, 0.0f, 4.60f, 1.10f, 4.60f, kConcreteDk);
  // lattice mast: 4 legs + horizontal ties + X bracing
  const float half = 0.85f;
  for (float sx : {-1.0f, 1.0f}) {
    for (float sz : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, sx * half, mastH * 0.5f + 1.1f, sz * half, 0.17f, mastH, 0.17f, kSignYellow);
    }
  }
  const int lifts = std::max(3, static_cast<int>(mastH / 3.0f));
  for (int i = 0; i <= lifts; ++i) {
    const float ly = 1.1f + mastH * static_cast<float>(i) / static_cast<float>(lifts);
    for (float sz : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, 0.0f, ly, sz * half, half * 2.0f, 0.10f, 0.10f, kSignYellow);
      B.boxLocalQ(o, yaw, 0.0f, ly - mastH / static_cast<float>(lifts) * 0.5f, sz * half,
                  mastH / static_cast<float>(lifts) * 0.9f, 0.09f, 0.09f,
                  glm::angleAxis(0.7f, glm::vec3(0.0f, 0.0f, 1.0f)), kSignYellow);
    }
    for (float sx : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, sx * half, ly, 0.0f, 0.10f, 0.10f, half * 2.0f, kSignYellow);
      B.boxLocalQ(o, yaw, sx * half, ly - mastH / static_cast<float>(lifts) * 0.5f, 0.0f,
                  0.09f, 0.09f, mastH / static_cast<float>(lifts) * 0.9f,
                  glm::angleAxis(0.7f, glm::vec3(1.0f, 0.0f, 0.0f)), kSignYellow);
    }
  }
  const float topY = mastH + 1.1f;
  // slewing unit + operator cab
  B.lbox(o, yaw, 0.0f, topY + 0.35f, 0.0f, 2.30f, 0.70f, 2.30f, kSteelDark);
  B.lbox(o, jibYaw, 2.10f, topY + 0.20f, 0.0f, 1.90f, 1.60f, 1.50f, kSignYellow);
  B.lbox(o, jibYaw, 2.55f, topY + 0.35f, 0.0f, 0.10f, 1.10f, 1.20f, kGlass);
  // jib: triangular lattice boom
  const int jibSegs = std::max(4, static_cast<int>(jibLen / 3.4f));
  for (int i = 0; i < jibSegs; ++i) {
    const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(jibSegs);
    const float px = jibLen * t;
    const float segLen = jibLen / static_cast<float>(jibSegs);
    // top chord + two bottom chords
    B.lbox(o, jibYaw, px, topY + 1.15f, 0.0f, segLen, 0.13f, 0.13f, kSignYellow);
    B.lbox(o, jibYaw, px, topY + 0.42f, 0.62f, segLen, 0.12f, 0.12f, kSignYellow);
    B.lbox(o, jibYaw, px, topY + 0.42f, -0.62f, segLen, 0.12f, 0.12f, kSignYellow);
    // diagonal lattice web
    B.boxLocalQ(o, jibYaw, px, topY + 0.78f, 0.62f, segLen * 0.92f, 0.08f, 0.08f,
                glm::angleAxis(0.62f, glm::vec3(0.0f, 0.0f, 1.0f)), kSignYellow);
    B.boxLocalQ(o, jibYaw, px, topY + 0.78f, -0.62f, segLen * 0.92f, 0.08f, 0.08f,
                glm::angleAxis(-0.62f, glm::vec3(0.0f, 0.0f, 1.0f)), kSignYellow);
    B.lbox(o, jibYaw, px, topY + 0.42f, 0.0f, 0.09f, 0.09f, 1.30f, kSignYellow);
  }
  // counter-jib + counterweight stacks + hoist machinery
  const float cj = jibLen * 0.32f;
  for (int i = 0; i < 3; ++i) {
    const float t = (static_cast<float>(i) + 0.5f) / 3.0f;
    B.lbox(o, jibYaw + kPi, cj * t, topY + 0.95f, 0.0f, cj / 3.0f, 0.14f, 0.14f, kSignYellow);
    B.lbox(o, jibYaw + kPi, cj * t, topY + 0.35f, 0.0f, cj / 3.0f, 0.14f, 1.10f, kSignYellow);
  }
  for (int i = 0; i < 3; ++i) {
    B.lbox(o, jibYaw + kPi, cj * 0.86f, topY + 0.10f - static_cast<float>(i) * 0.34f, 0.0f, 2.40f, 0.32f, 1.30f, kConcreteDk);
  }
  B.lbox(o, jibYaw + kPi, cj * 0.44f, topY + 0.55f, 0.0f, 1.60f, 0.90f, 1.00f, kSteelDark);
  // apex + pendant tie bars
  B.lbox(o, yaw, 0.0f, topY + 2.60f, 0.0f, 0.55f, 3.60f, 0.55f, kSignYellow);
  B.boxLocalQ(o, jibYaw, jibLen * 0.42f, topY + 2.10f, 0.0f, jibLen * 0.52f, 0.07f, 0.07f,
              glm::angleAxis(-0.10f, glm::vec3(0.0f, 0.0f, 1.0f)), kSteelDark);
  B.boxLocalQ(o, jibYaw + kPi, cj * 0.48f, topY + 1.90f, 0.0f, cj * 0.55f, 0.07f, 0.07f,
              glm::angleAxis(0.22f, glm::vec3(0.0f, 0.0f, 1.0f)), kSteelDark);
  // trolley + hoist cable + block + hook
  const float trolleyX = jibLen * 0.58f;
  B.lbox(o, jibYaw, trolleyX, topY + 0.34f, 0.0f, 0.80f, 0.30f, 1.20f, kSteelDark);
  const float cableLen = std::min(topY * 0.62f, 16.0f);
  B.lbox(o, jibYaw, trolleyX, topY - cableLen * 0.5f, 0.0f, 0.05f, cableLen, 0.05f, kSteelDark);
  B.lbox(o, jibYaw, trolleyX, topY - cableLen, 0.0f, 0.60f, 0.50f, 0.40f, kSteelDark);
  B.lbox(o, jibYaw, trolleyX, topY - cableLen - 0.55f, 0.0f, 0.20f, 0.60f, 0.20f, kSignYellow);
}

void buildConstructionSite(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  // graded dirt + gravel apron
  B.lbox(o, yaw, 0.0f, 0.03f, 0.0f, 34.0f, 0.08f, 30.0f, matHex(0x6b5a44, 0.95f, 0.0f, 7));
  B.lbox(o, yaw, 0.0f, 0.06f, 0.0f, 12.0f, 0.05f, 10.0f, matHex(0x8a8378, 0.94f, 0.02f, 1));
  // chain-link fence with posts, rails and mesh panels
  auto fenceRun = [&](float x0, float z0, float x1, float z1) {
    const float len = std::hypot(x1 - x0, z1 - z0);
    const int posts = std::max(1, static_cast<int>(len / 3.2f));
    const float dx = (x1 - x0) / len, dz = (z1 - z0) / len;
    const float fyaw = std::atan2(dx, dz);
    for (int i = 0; i <= posts; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(posts);
      const float px = x0 + (x1 - x0) * t;
      const float pz = z0 + (z1 - z0) * t;
      B.box(px, B.groundAt(px, pz) + 1.15f, pz, 0.10f, 2.30f, 0.10f, 0.0f, kGalv);
    }
    B.box((x0 + x1) * 0.5f, B.groundAt((x0 + x1) * 0.5f, (z0 + z1) * 0.5f) + 2.05f,
          (z0 + z1) * 0.5f, len, 0.07f, 0.07f, fyaw, kGalv);
    B.box((x0 + x1) * 0.5f, B.groundAt((x0 + x1) * 0.5f, (z0 + z1) * 0.5f) + 0.35f,
          (z0 + z1) * 0.5f, len, 0.07f, 0.07f, fyaw, kGalv);
    B.box((x0 + x1) * 0.5f, B.groundAt((x0 + x1) * 0.5f, (z0 + z1) * 0.5f) + 1.20f,
          (z0 + z1) * 0.5f, len, 1.65f, 0.03f, fyaw, matHex(0x9aa0a6, 0.70f, 0.45f, 6, 0.0f, 150));
  };
  const glm::quat rq = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
  auto toWorld = [&](float lx, float lz) { const glm::vec3 wv = o + rq * glm::vec3(lx, 0.0f, lz); return std::pair<float, float>{wv.x, wv.z}; };
  {
    auto a = toWorld(-17.0f, -15.0f), b = toWorld(17.0f, -15.0f);
    fenceRun(a.first, a.second, b.first, b.second);
    auto c = toWorld(17.0f, 15.0f);
    fenceRun(b.first, b.second, c.first, c.second);
    auto d = toWorld(-17.0f, 15.0f);
    fenceRun(c.first, c.second, d.first, d.second);
    fenceRun(d.first, d.second, a.first, a.second);
  }
  B.W.addMapBuilding(o,10.0f,10.4f,9.0f,yaw);
  // partially completed concrete frame under construction
  for (int fl = 0; fl < 3; ++fl) {
    const float fy = 0.2f + static_cast<float>(fl) * 3.4f;
    for (int cxi = 0; cxi < 3; ++cxi) {
      for (int czi = 0; czi < 3; ++czi) {
        if (fl == 2 && (cxi + czi) % 2 == 0) continue;
        B.lbox(o, yaw, -4.0f + static_cast<float>(cxi) * 4.2f, fy + 1.70f, -3.0f + static_cast<float>(czi) * 3.6f,
               0.42f, 3.40f, 0.42f, kConcrete);
        // rebar starter bars
        if (fl == 2) {
          for (float rx : {-0.1f, 0.1f}) {
            B.lbox(o, yaw, -4.0f + static_cast<float>(cxi) * 4.2f + rx, fy + 3.80f, -3.0f + static_cast<float>(czi) * 3.6f,
                   0.03f, 0.90f, 0.03f, kSignOrange);
          }
        }
      }
    }
    if (fl < 2) {
      B.lbox(o, yaw, 0.1f, fy + 3.55f, -0.4f, 9.6f, 0.30f, 8.4f, kConcreteDk);
    } else {
      B.lbox(o, yaw, 0.1f, fy + 3.55f, -0.4f, 5.4f, 0.30f, 4.2f, kConcreteDk);
    }
  }
  // scaffold along the street face
  for (int i = 0; i < 6; ++i) {
    const float sx = -8.5f + static_cast<float>(i) * 3.4f;
    B.lbox(o, yaw, sx, 2.20f, 7.6f, 0.09f, 4.40f, 0.09f, kGalv);
    B.lbox(o, yaw, sx, 4.30f, 7.6f, 0.09f, 0.09f, 1.20f, kGalv);
  }
  B.lbox(o, yaw, 0.0f, 4.35f, 7.0f, 17.5f, 0.10f, 1.30f, kWood);
  B.lbox(o, yaw, 0.0f, 2.20f, 7.0f, 17.5f, 0.10f, 1.30f, kWood);
  B.lbox(o, yaw, 0.0f, 5.35f, 7.9f, 17.5f, 0.06f, 0.06f, kGalv);
  // tower crane
  addTowerCrane(B, o + rq * glm::vec3(9.0f, 0.0f, -8.0f), yaw, 26.0f, 24.0f, yaw + 1.15f);
  // material stacks, pipe bundles, brick pallets, formwork
  for (int i = 0; i < 3; ++i) {
    B.lbox(o, yaw, -12.5f, 0.45f + static_cast<float>(i) * 0.5f, 6.0f, 3.20f, 0.44f, 2.20f, kWood);
  }
  for (int i = 0; i < 2; ++i) {
    B.lbox(o, yaw, -13.0f, 0.40f + static_cast<float>(i) * 0.42f, 10.5f, 4.20f, 0.36f, 1.60f, matHex(0xb8613c, 0.9f, 0.0f, 4));
  }
  for (int i = 0; i < 4; ++i) {
    B.cylinderY(o, yaw, 12.0f + static_cast<float>(i) * 0.55f, 0.30f, 8.0f, 0.28f, 5.60f, kGalv, 5);
  }
  B.lbox(o, yaw, 13.5f, 1.05f, -9.5f, 2.60f, 2.10f, 2.20f, kConcreteDk);
  B.lbox(o, yaw, 13.5f, 2.20f, -9.5f, 2.70f, 0.18f, 2.30f, kSteelDark);
  // site trailer office with steps & AC
  B.lbox(o, yaw, -11.0f, 1.45f, -11.5f, 7.20f, 2.90f, 3.00f, kWhite);
  B.lbox(o, yaw, -11.0f, 2.95f, -11.5f, 7.40f, 0.18f, 3.20f, kSteelDark);
  for (int i = 0; i < 3; ++i) {
    B.lbox(o, yaw, -13.6f + static_cast<float>(i) * 2.2f, 1.80f, -9.94f, 1.30f, 1.00f, 0.10f, kGlass);
  }
  B.lbox(o, yaw, -9.4f, 0.55f, -9.2f, 1.10f, 0.30f, 1.30f, kGalv);
  B.prop("traffic_cone", x + 8.0f, B.groundAt(x + 8.0f, z + 12.0f), z + 12.0f, 0.0f, 1.0f);
  B.prop("traffic_cone", x + 10.0f, B.groundAt(x + 10.0f, z + 12.0f), z + 12.0f, 0.0f, 1.0f);
  // construction notice sign
  B.lbox(o, yaw, 0.0f, 1.30f, 15.6f, 3.40f, 1.80f, 0.14f, kSignOrange);
  B.text(o, yaw, "CONSTRUCTION", 0.26f, -Builder::textWidth("CONSTRUCTION", 0.26f) * 0.5f,
         1.10f, 15.70f, kBlack, 0.04f, 0.0f, 0.16f);
  B.markRect(x, z, yaw, 34.0f, 30.0f);
}

// --- Open-deck parking garage ---------------------------------------------
void buildParkingGarage(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  const float W = 36.0f, D = 26.0f;
  const int levels = 4;
  const float lh = 3.05f;
  B.W.addMapBuilding(o,W,(levels-1)*lh+1.9f,D,yaw);
  B.lbox(o, yaw, 0.0f, 0.06f, 0.0f, W + 1.0f, 0.12f, D + 1.0f, kConcreteDk);
  for (int lv = 0; lv < levels; ++lv) {
    const float fy = 0.15f + static_cast<float>(lv) * lh;
    // deck slab
    B.lbox(o, yaw, 0.0f, fy + 0.16f, 0.0f, W, 0.32f, D, kConcrete);
    // perimeter spandrel beams with castellated openings (signature open-deck look)
    for (float sz : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, 0.0f, fy + 0.90f, sz * (D * 0.5f - 0.12f), W, 0.92f, 0.26f, kConcrete);
      B.lbox(o, yaw, 0.0f, fy + 1.62f, sz * (D * 0.5f - 0.12f), W, 0.32f, 0.30f, matShade(kConcrete, 1.06f));
    }
    for (float sx : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, sx * (W * 0.5f - 0.12f), fy + 0.90f, 0.0f, 0.26f, 0.92f, D, kConcrete);
    }
    // columns grid
    if (lv < levels - 1) {
      for (int ci = 0; ci < 5; ++ci) {
        for (int cj = 0; cj < 3; ++cj) {
          const float px = -W * 0.5f + 2.2f + static_cast<float>(ci) * ((W - 4.4f) / 4.0f);
          const float pz = -D * 0.5f + 2.4f + static_cast<float>(cj) * ((D - 4.8f) / 2.0f);
          B.lbox(o, yaw, px, fy + lh * 0.5f + 0.16f, pz, 0.62f, lh, 0.62f, kConcrete);
          B.lbox(o, yaw, px, fy + 0.16f + lh - 0.18f, pz, 0.78f, 0.36f, 0.78f, kConcreteDk);
        }
      }
    }
    // parked cars on each deck (blocked-out volumes with glass cabins)
    for (int pi = 0; pi < 9; ++pi) {
      if (hashf(seed + static_cast<uint32_t>(lv * 37 + pi * 11)) < 0.35f) continue;
      const float px = -W * 0.5f + 4.0f + static_cast<float>(pi) * 3.5f;
      for (float sz : {-1.0f, 1.0f}) {
        B.lbox(o, yaw, px, fy + 0.55f, sz * (D * 0.5f - 3.0f), 1.85f, 0.78f, 4.30f, kSteelDark);
        B.lbox(o, yaw, px, fy + 1.12f, sz * (D * 0.5f - 3.0f), 1.66f, 0.60f, 2.20f, kGlass);
      }
    }
    // ramps between decks
    if (lv < levels - 1) {
      B.boxLocalQ(o, yaw, W * 0.5f - 3.2f, fy + lh * 0.5f + 0.16f, -D * 0.5f + 5.0f, 4.20f, 0.28f, 9.0f,
                  glm::angleAxis(-0.34f, glm::vec3(1.0f, 0.0f, 0.0f)), kConcrete);
    }
  }
  // stair / elevator tower with glazed shaft
  B.lbox(o, yaw, -W * 0.5f - 2.4f, levels * lh * 0.5f, 0.0f, 6.0f, levels * lh, 7.0f, kConcrete);
  for (int lv = 0; lv < levels; ++lv) {
    B.lbox(o, yaw, -W * 0.5f - 2.4f, 1.05f + static_cast<float>(lv) * lh, 3.55f, 4.6f, 1.70f, 0.12f, kGlassLit);
  }
  B.lbox(o, yaw, -W * 0.5f - 2.4f, levels * lh + 0.20f, 0.0f, 6.3f, 0.40f, 7.3f, kConcreteDk);
  // entry / exit signage + clearance bar
  B.lbox(o, yaw, 6.0f, 2.30f, D * 0.5f + 0.30f, 5.0f, 0.90f, 0.18f, kSignGreen);
  B.text(o, yaw, "PUBLIC PARKING", 0.30f, 6.0f - Builder::textWidth("PUBLIC PARKING", 0.30f) * 0.5f,
         2.10f, D * 0.5f + 0.40f, kWhite, 0.04f, 0.0f, 0.15f);
  B.lbox(o, yaw, 6.0f, 2.30f, D * 0.5f + 0.42f, 0.60f, 1.20f, 0.10f, kSignBlue);
  B.lbox(o, yaw, 6.0f, 3.55f, D * 0.5f + 0.20f, 4.4f, 0.16f, 0.16f, kSignYellow);
  B.lbox(o, yaw, 6.0f, 3.30f, D * 0.5f + 0.20f, 4.4f, 0.40f, 0.10f, kWhite);
  B.lbox(o, yaw, 4.4f, 1.10f, D * 0.5f + 0.20f, 0.30f, 2.20f, 0.30f, kSteelDark);
  B.lbox(o, yaw, 7.6f, 1.10f, D * 0.5f + 0.20f, 0.30f, 2.20f, 0.30f, kSteelDark);
  B.markRect(x, z, yaw, W + 10.0f, D + 2.0f);
}

// --- Taxi dispatch depot ---------------------------------------------------
void addSimpleCar(Builder& B, const glm::vec3& o, float yaw, float lx, float lz, float carYaw,
                  const Mat& body, bool taxiLamp) {
  B.lbox(o, yaw, lx, 0.55f, lz, 1.86f, 0.72f, 4.30f, body, carYaw);
  B.lbox(o, yaw, lx, 1.06f, lz, 1.70f, 0.62f, 2.24f, kGlass, carYaw);
  B.lbox(o, yaw, lx, 1.36f, lz - 0.15f, 1.60f, 0.10f, 2.10f, body, carYaw);
  B.lbox(o, yaw, lx, 0.96f, lz, 1.90f, 0.16f, 4.34f, matShade(body, 0.7f), carYaw);
  for (float sx : {-1.0f, 1.0f}) {
    for (float sz : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, lx + sx * 0.92f, 0.33f, lz + sz * 1.45f, 0.22f, 0.62f, 0.62f, kBlack, carYaw);
    }
  }
  B.lbox(o, yaw, lx, 0.62f, lz + 2.14f, 1.40f, 0.18f, 0.10f, kLampWarm, carYaw);
  if (taxiLamp) {
    B.lbox(o, yaw, lx, 1.48f, lz, 0.82f, 0.22f, 0.36f, kLampAmber, carYaw);
  }
}

void buildTaxiDepot(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 28.0f, 22.0f, kAsphalt, false);
  BldgSpec d{};
  d.pos = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(-8.0f, 0.0f, -6.0f);
  d.yaw = yaw; d.w = 11.0f; d.h = 5.2f; d.d = 8.0f;
  d.wall = kBrickBuff; d.trim = kCutStone; d.glass = kGlass;
  d.floors = 1; d.storefront = true; d.fireEscape = false; d.rooftop = true;
  d.number = 100 + static_cast<int>(seed % 700u); d.seed = seed;
  buildTectonicBuilding(B, d);
  // dispatch canopy + ranks
  addCanopy(B, o, yaw, 4.0f, 0.0f, 10.0f, 8.0f, 4.10f, 3, kWhite, kSignYellow);
  for (int i = 0; i < 4; ++i) {
    addSimpleCar(B, o, yaw, -6.0f + static_cast<float>(i) * 4.4f, 6.5f, kPi * 0.5f, kSignYellow, true);
    B.lbox(o, yaw, -6.0f + static_cast<float>(i) * 4.4f, 0.03f, 6.5f, 2.60f, 0.06f, 5.20f, kAsphaltDk);
    B.lbox(o, yaw, -6.0f + static_cast<float>(i) * 4.4f - 1.3f, 0.07f, 6.5f, 0.12f, 0.01f, 5.00f, kMarkerWhite);
  }
  // radio mast with dish + yard lighting
  B.lbox(o, yaw, 11.0f, 0.40f, -8.0f, 0.90f, 0.80f, 0.90f, kConcreteDk);
  B.cylinderY(o, yaw, 11.0f, 6.0f, -8.0f, 0.20f, 11.6f, kMastSteel, 6);
  B.boxLocalQ(o, yaw, 11.0f, 11.2f, -8.0f, 1.10f, 1.10f, 0.12f,
              glm::angleAxis(0.6f, glm::vec3(1.0f, 0.0f, 0.0f)), kWhite);
  B.lbox(o, yaw, 11.0f, 11.9f, -8.0f, 0.14f, 1.40f, 0.14f, kSignRed, 0.0f);
  // sign band
  B.lbox(o, yaw, -8.0f, 5.35f, -2.0f, 10.0f, 1.20f, 0.30f, kSignYellow);
  B.text(o, yaw, "CITY TAXI", 0.62f, -8.0f - Builder::textWidth("CITY TAXI", 0.62f) * 0.5f,
         5.18f, -1.72f, kBlack, 0.05f, 0.0f, 0.17f);
  B.markRect(x, z, yaw, 28.0f, 22.0f);
}

// --- Firehouse -------------------------------------------------------------
void buildFirehouse(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 30.0f, 24.0f, kConcrete, false);
  BldgSpec f{};
  f.pos = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(0.0f, 0.0f, -6.5f);
  f.yaw = yaw; f.w = 18.0f; f.h = 9.0f; f.d = 13.0f;
  f.wall = kBrick; f.trim = kCutStone; f.glass = kGlass;
  f.floors = 2; f.storefront = false; f.fireEscape = false; f.cornice = true; f.rooftop = true;
  f.number = 100 + static_cast<int>((seed / 5u) % 600u); f.seed = seed;
  buildTectonicBuilding(B, f);
  // three apparatus bay doors facing the street (+Z)
  for (int i = 0; i < 3; ++i) {
    const float bx = -5.6f + static_cast<float>(i) * 5.6f;
    B.lbox(o, yaw, bx, 2.70f, 0.35f, 4.70f, 5.00f, 0.30f, matShade(kCutStone, 0.92f));
    addRollUpDoor(B, o, yaw, bx, 0.22f, 0.52f, 4.30f, 4.60f, kSignRed);
    B.lbox(o, yaw, bx, 5.35f, 0.60f, 5.00f, 0.42f, 0.42f, kSteelDark);
    B.lbox(o, yaw, bx - 2.15f, 2.70f, 0.60f, 0.30f, 5.10f, 0.30f, kCutStone);
    B.lbox(o, yaw, bx + 2.15f, 2.70f, 0.60f, 0.30f, 5.10f, 0.30f, kCutStone);
  }
  // apparatus apron bollards
  for (int i = 0; i < 6; ++i) {
    B.lbox(o, yaw, -7.0f + static_cast<float>(i) * 2.9f, 0.45f, 7.6f, 0.22f, 0.90f, 0.22f, kSignYellow);
  }
  // hose drying tower
  B.lbox(o, yaw, 12.0f, 7.0f, -7.0f, 4.2f, 14.0f, 4.2f, kBrick);
  B.lbox(o, yaw, 12.0f, 14.25f, -7.0f, 4.8f, 0.50f, 4.8f, kCutStone);
  B.lbox(o, yaw, 12.0f, 11.0f, -4.86f, 3.0f, 0.60f, 0.16f, kSteel);
  // signage + civic marker
  B.lbox(o, yaw, 0.0f, 8.15f, 0.28f, 14.0f, 1.30f, 0.22f, kSignRed);
  B.text(o, yaw, "FIRE STATION", 0.46f, -Builder::textWidth("FIRE STATION", 0.46f) * 0.5f,
         7.72f, 0.42f, kWhite, 0.05f, 0.0f, 0.16f);
  char num[8];
  std::snprintf(num, sizeof(num), "%d", 1 + static_cast<int>(seed % 17u));
  B.text(o, yaw, num, 0.68f, 5.2f, 7.60f, 0.42f, kWhite, 0.05f, 0.0f, 0.18f);
  B.prop("hydrant", x + 9.0f, B.groundAt(x + 9.0f, z + 9.0f), z + 9.0f, 0.0f, 1.0f);
  B.markRect(x, z, yaw, 30.0f, 24.0f);
}

// --- Drive-up bank & civic branch ------------------------------------------
void buildDriveUpBank(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 28.0f, 22.0f, kPavers, false);
  BldgSpec b{};
  b.pos = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(-7.0f, 0.0f, -6.0f);
  b.yaw = yaw; b.w = 13.0f; b.h = 7.6f; b.d = 10.0f;
  b.wall = kCutStone; b.trim = kConcrete; b.glass = kGlass;
  b.floors = 2; b.storefront = true; b.fireEscape = false; b.cornice = true; b.rooftop = true;
  b.number = 100 + static_cast<int>((seed / 7u) % 800u); b.seed = seed;
  buildTectonicBuilding(B, b);
  // classical portico columns
  for (int i = 0; i < 4; ++i) {
    B.cylinderY(o, yaw, -7.0f - 4.2f + static_cast<float>(i) * 2.8f, 2.60f, 1.20f, 0.36f, 5.20f, kCutStone, 8);
  }
  B.lbox(o, yaw, -7.0f, 5.35f, 1.10f, 12.6f, 0.55f, 2.80f, kCutStone);
  B.lbox(o, yaw, -7.0f, 5.75f, 1.10f, 11.4f, 0.30f, 2.10f, kCutStone);
  // drive-up teller canopy with three lanes
  addCanopy(B, o, yaw, 6.0f, 2.0f, 12.0f, 9.0f, 3.90f, 3, kWhite, kSignBlue);
  for (int i = 0; i < 3; ++i) {
    const float lz = -2.4f + static_cast<float>(i) * 3.6f;
    B.lbox(o, yaw, 6.0f, 1.15f, lz, 8.0f, 0.20f, 0.24f, kConcrete);
    B.lbox(o, yaw, 6.0f, 2.20f, lz, 0.90f, 1.40f, 0.20f, kGlassLit);
    B.lbox(o, yaw, 6.0f, 3.05f, lz, 2.20f, 0.40f, 0.30f, kSteelDark);
    // lane edge markings
    B.lbox(o, yaw, 1.4f, 0.05f, lz - 1.6f, 9.0f, 0.01f, 0.12f, kMarkerWhite);
  }
  // ATM kiosks
  for (int i = 0; i < 2; ++i) {
    B.lbox(o, yaw, -11.0f + static_cast<float>(i) * 3.6f, 1.20f, 9.0f, 1.60f, 2.40f, 1.20f, kCutStone);
    B.lbox(o, yaw, -11.0f + static_cast<float>(i) * 3.6f, 1.50f, 8.38f, 1.10f, 0.80f, 0.12f, kBlack);
    B.lbox(o, yaw, -11.0f + static_cast<float>(i) * 3.6f, 2.30f, 8.36f, 1.20f, 0.40f, 0.14f, kSignBlue);
  }
  B.lbox(o, yaw, 13.0f, 2.10f, 4.0f, 0.80f, 4.20f, 0.80f, kCutStone);
  B.lbox(o, yaw, 13.0f, 4.45f, 4.0f, 3.60f, 1.40f, 0.30f, kSignBlue);
  B.text(o, yaw, "BAY BANK", 0.42f, 13.0f - Builder::textWidth("BAY BANK", 0.42f) * 0.5f,
         4.06f, 4.20f, kWhite, 0.04f, 0.0f, 0.16f);
  B.markRect(x, z, yaw, 28.0f, 22.0f);
}

// --- Auto repair + glazed tunnel car wash ----------------------------------
void buildAutoShopAndCarWash(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 30.0f, 24.0f, kAsphalt, true);
  BldgSpec s{};
  s.pos = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(-6.0f, 0.0f, -7.0f);
  s.yaw = yaw; s.w = 16.0f; s.h = 7.2f; s.d = 12.0f;
  s.wall = matHex(0x9aa0a3, 0.90f, 0.05f, 6); s.trim = kConcreteDk; s.glass = kGlass;
  s.floors = 1; s.storefront = false; s.fireEscape = false; s.cornice = false; s.rooftop = true;
  s.number = 100 + static_cast<int>((seed / 11u) % 800u); s.seed = seed;
  buildTectonicBuilding(B, s);
  for (int i = 0; i < 3; ++i) {
    const float bx = -5.2f + static_cast<float>(i) * 5.2f;
    addRollUpDoor(B, o, yaw, bx, 0.15f, 0.30f, 4.40f, 4.40f, kGalv);
    B.lbox(o, yaw, bx, 4.95f, 0.55f, 4.90f, 0.40f, 0.40f, kSteelDark);
    // oil stain patch
    B.lbox(o, yaw, bx, 0.05f, 2.2f, 3.2f, 0.01f, 2.2f, kAsphaltDk);
  }
  // glazed tunnel car wash
  const glm::vec3 cw = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(9.0f, 0.0f, 5.0f);
  for (int i = 0; i < 7; ++i) {
    const float lz = -6.0f + static_cast<float>(i) * 2.0f;
    for (float sx : {-2.2f, 2.2f}) {
      B.lbox(cw, yaw, sx, 1.85f, lz, 0.34f, 3.70f, 0.34f, kSteel);
    }
    // glazed arch
    for (int k = 0; k < 4; ++k) {
      const float a = kPi * (static_cast<float>(k) / 3.0f);
      const float ax = std::cos(a) * 2.4f;
      const float ay = 3.60f + std::sin(a) * 0.9f;
      B.lbox(cw, yaw, ax, ay, lz, 0.9f, 0.24f, 0.24f, kSteel);
    }
    B.lbox(cw, yaw, 0.0f, 2.10f, lz - 0.5f, 4.4f, 1.20f, 0.10f, kGlass);
  }
  B.lbox(cw, yaw, 0.0f, 4.40f, 0.0f, 6.0f, 0.30f, 14.4f, kSteel);
  B.lbox(cw, yaw, 0.0f, 5.10f, -7.4f, 6.4f, 1.50f, 0.32f, kSignBlue);
  B.text(cw, yaw, "CAR WASH", 0.60f, -Builder::textWidth("CAR WASH", 0.60f) * 0.5f,
         4.72f, -7.22f, kWhite, 0.05f, 0.0f, 0.16f);
  for (int i = 0; i < 3; ++i) {
    B.lbox(cw, yaw, -3.4f, 0.03f, -8.0f + static_cast<float>(i) * 4.0f, 0.12f, 0.01f, 12.0f, kMarkerWhite);
  }
  // vacuum bays + tire stacks
  for (int i = 0; i < 3; ++i) {
    B.lbox(o, yaw, 12.5f, 0.90f, -8.0f + static_cast<float>(i) * 3.0f, 0.80f, 1.80f, 0.80f, kSignBlue);
    B.lbox(o, yaw, 12.5f, 1.90f, -8.0f + static_cast<float>(i) * 3.0f, 0.90f, 0.30f, 0.90f, kSteelDark);
  }
  for (int i = 0; i < 4; ++i) {
    B.cylinderY(o, yaw, -13.2f, 0.22f, -4.0f + static_cast<float>(i) * 0.45f, 0.34f, 0.44f, kBlack, 8);
  }
  B.markRect(x, z, yaw, 30.0f, 24.0f);
}

// --- Hotel & motel ---------------------------------------------------------
void buildHotel(Builder& B, float x, float z, float yaw, uint32_t seed, bool motel) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 32.0f, 26.0f, kPavers, true);
  if (motel) {
    // two exterior-corridor wings with railings + parked cars
    for (int wing = 0; wing < 2; ++wing) {
      const float wz = -4.0f + static_cast<float>(wing) * 14.0f;
      B.W.addMapBuilding(o + glm::vec3(std::sin(yaw)*wz,0,std::cos(yaw)*wz),26,6.4f,8,yaw);
      for (int lv = 0; lv < 2; ++lv) {
        const float fy = 3.20f * static_cast<float>(lv);
        B.lbox(o, yaw, 0.0f, fy + 1.60f, wz, 26.0f, 3.20f, 8.0f, matShade(kbrickOrStucco(seed + static_cast<uint32_t>(wing)), 1.02f));
        // corridor slab + railing
        B.lbox(o, yaw, 0.0f, fy + 3.10f, wz + 4.6f, 26.0f, 0.24f, 1.60f, kConcrete);
        B.lbox(o, yaw, 0.0f, fy + 4.10f, wz + 5.34f, 26.0f, 0.08f, 0.08f, kSteelDark);
        for (int p = 0; p < 14; ++p) {
          B.lbox(o, yaw, -12.4f + static_cast<float>(p) * 1.9f, fy + 3.60f, wz + 5.34f, 0.06f, 1.00f, 0.06f, kSteelDark);
        }
        if (lv == 0) {
          B.lbox(o, yaw, 0.0f, 3.10f, wz + 4.6f, 26.0f, 0.18f, 1.60f, kConcreteDk);
        }
        // unit doors + windows
        for (int u = 0; u < 6; ++u) {
          const float ux = -10.6f + static_cast<float>(u) * 4.2f;
          B.lbox(o, yaw, ux, fy + 1.15f, wz + 4.02f, 1.00f, 2.10f, 0.12f, kWoodDark);
          B.lbox(o, yaw, ux, fy + 1.10f, wz + 4.10f, 0.72f, 1.10f, 0.06f, kGlassLit);
          B.lbox(o, yaw, ux + 1.70f, fy + 1.75f, wz + 4.02f, 1.70f, 1.10f, 0.12f, kGlass);
          B.lbox(o, yaw, ux + 1.70f, fy + 2.36f, wz + 4.08f, 1.90f, 0.14f, 0.26f, kWhite);
        }
      }
      // stair tower
      B.lbox(o, yaw, 13.4f, 3.20f, wz + 4.9f, 2.40f, 6.40f, 3.00f, kConcrete);
    }
    B.lbox(o, yaw, 0.0f, 7.40f, -2.0f, 6.0f, 2.20f, 0.60f, kSignRed);
    B.text(o, yaw, "MOTEL", 0.72f, -Builder::textWidth("MOTEL", 0.72f) * 0.5f, 6.95f, -1.66f, kWhite, 0.05f, 0.0f, 0.16f);
    B.lbox(o, yaw, 0.0f, 8.60f, -2.0f, 0.30f, 4.40f, 0.30f, kSteelDark);
    B.lbox(o, yaw, 0.0f, 10.80f, -2.0f, 4.2f, 1.30f, 0.24f, kSignYellow);
    // pool with deck
    B.lbox(o, yaw, -6.0f, 0.05f, 19.0f, 10.0f, 0.10f, 7.0f, kConcrete);
    B.lbox(o, yaw, -6.0f, 0.08f, 19.0f, 8.2f, 0.12f, 5.2f, kGlass);
    for (int i = 0; i < 4; ++i) {
      B.lbox(o, yaw, -9.4f + static_cast<float>(i) * 2.2f, 0.50f, 23.0f, 0.14f, 0.90f, 1.40f, kWhite);
    }
  } else {
    BldgSpec h{};
    h.pos = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(0.0f, 0.0f, -6.0f);
    h.yaw = yaw; h.w = 22.0f; h.h = 34.0f; h.d = 16.0f;
    h.wall = matShade(kbrickOrStucco(seed), 1.05f); h.trim = kCutStone; h.glass = kGlass;
    h.floors = 9; h.storefront = true; h.balconies = true; h.fireEscape = false;
    h.cornice = true; h.rooftop = true; h.waterTower = true;
    h.number = 100 + static_cast<int>((seed / 13u) % 800u); h.seed = seed;
    buildTectonicBuilding(B, h);
    // porte-cochere
    addCanopy(B, o, yaw, 0.0f, 4.0f, 12.0f, 8.0f, 4.60f, 3, kWhite, kSignGreen);
    B.lbox(o, yaw, 0.0f, 5.10f, 4.0f, 13.0f, 0.32f, 8.2f, kCutStone);
    for (int i = 0; i < 5; ++i) {
      B.cylinderY(o, yaw, -5.2f + static_cast<float>(i) * 2.6f, 2.30f, 8.0f, 0.26f, 4.60f, kCutStone, 8);
    }
    // flag poles + hotel sign
    for (int i = 0; i < 3; ++i) {
      B.cylinderY(o, yaw, -13.0f + static_cast<float>(i) * 1.6f, 4.50f, 12.0f, 0.09f, 9.0f, kGalv, 5);
      B.lbox(o, yaw, -13.0f + static_cast<float>(i) * 1.6f, 8.20f, 12.0f, 1.10f, 0.70f, 0.06f, kSignBlue);
    }
    B.lbox(o, yaw, 15.5f, 3.20f, 6.0f, 1.20f, 6.40f, 1.20f, kCutStone);
    B.lbox(o, yaw, 15.5f, 6.90f, 6.0f, 5.0f, 2.20f, 0.34f, kSignGreen);
    B.text(o, yaw, "HOTEL", 0.68f, 15.5f - Builder::textWidth("HOTEL", 0.68f) * 0.5f, 6.40f, 6.20f, kWhite, 0.05f, 0.0f, 0.16f);
  }
  B.markRect(x, z, yaw, 32.0f, 26.0f);
}

// --- Retail strip / deli / cafe -------------------------------------------
void buildRetailStrip(Builder& B, float x, float z, float yaw, uint32_t seed, int units, bool corner) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  const float unitW = 7.4f;
  const float W = unitW * static_cast<float>(units);
  const float D = 13.0f;
  addPavedLot(B, o, yaw, W + 4.0f, D + 12.0f, kConcrete, false);
  const glm::vec3 back = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(0.0f, 0.0f, -5.5f);
  const float h = 8.6f;
  const Mat wall = kbrickOrStucco(seed);
  BldgSpec s{};
  s.pos = back; s.yaw = yaw; s.w = W; s.h = h; s.d = D;
  s.wall = wall; s.trim = kCutStone; s.glass = kGlass;
  s.floors = 2; s.storefront = true; s.fireEscape = false; s.cornice = true; s.rooftop = true;
  s.number = 100 + static_cast<int>(seed % 900u); s.seed = seed;
  buildTectonicBuilding(B, s);
  // unit-by-unit awnings, sign bands, doors, outdoor seating
  const uint32_t shopColors[6] = {0xb3382f, 0x1f5f8b, 0x217345, 0x8c5a1e, 0x5a2f6b, 0xa8702a};
  for (int u = 0; u < units; ++u) {
    const float ux = -W * 0.5f + unitW * (static_cast<float>(u) + 0.5f);
    const Mat aw = matHex(shopColors[(seed + static_cast<uint32_t>(u) * 3u) % 6u], 0.86f, 0.02f, 11);
    B.lbox(o, yaw, ux, 3.42f, 1.06f, unitW - 0.30f, 0.72f, 0.30f, aw);
    B.ltilt(o, yaw, ux, 3.06f, 1.72f, unitW - 0.24f, 0.16f, 1.35f, aw, 0.24f);
    B.lbox(o, yaw, ux, 3.36f, 0.92f, unitW - 0.42f, 0.40f, 0.14f, kWhite);
    // cafe tables under the awning
    if ((u % 2) == 0) {
      B.lbox(o, yaw, ux, 0.72f, 2.55f, 0.86f, 0.07f, 0.86f, kCutStone);
      B.cylinderY(o, yaw, ux, 0.36f, 2.55f, 0.06f, 0.70f, kSteelDark, 5);
      B.lbox(o, yaw, ux, 1.00f, 2.55f, 1.10f, 0.10f, 1.10f, aw);
    }
  }
  if (corner) {
    // corner blade sign projecting over the sidewalk
    B.lbox(o, yaw, W * 0.5f + 0.55f, 5.60f, 1.40f, 0.24f, 3.40f, 0.24f, kSteelDark);
    B.lbox(o, yaw, W * 0.5f + 0.55f, 6.10f, 2.60f, 0.22f, 2.40f, 1.90f, kSignRed);
    B.text(o, yaw + kPi * 0.5f, "DELI", 0.52f, -Builder::textWidth("DELI", 0.52f) * 0.5f,
           5.72f, 3.58f, kWhite, 0.05f, 0.0f, 0.16f);
  }
  B.markRect(x, z, yaw, W + 4.0f, D + 12.0f);
}

// --- Rowhouse terrace ------------------------------------------------------
void buildRowhouses(Builder& B, float x, float z, float yaw, uint32_t seed, int units) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  const float unitW = 6.8f;
  const float W = unitW * static_cast<float>(units);
  const float D = 14.0f;
  const float h = 12.6f;
  addPavedLot(B, o, yaw, W + 2.0f, D + 6.0f, kConcrete, false);
  const glm::vec3 back = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(0.0f, 0.0f, -2.4f);
  BldgSpec s{};
  s.pos = back; s.yaw = yaw; s.w = W; s.h = h; s.d = D;
  s.wall = kBrick; s.trim = kCutStone; s.glass = kGlass;
  s.floors = 4; s.storefront = false; s.fireEscape = true; s.cornice = true; s.rooftop = true;
  s.number = 100 + static_cast<int>(seed % 700u); s.seed = seed;
  buildTectonicBuilding(B, s);
  for (int u = 0; u < units; ++u) {
    const float ux = -W * 0.5f + unitW * (static_cast<float>(u) + 0.5f);
    const Mat unitWall = matShade(kbrickOrStucco(seed + static_cast<uint32_t>(u) * 7u), 1.0f);
    // party-wall pilaster between units
    B.lbox(o, yaw, ux - unitW * 0.5f, h * 0.62f, 4.55f, 0.30f, h * 0.86f, 0.26f, kCutStone);
    // projecting bay window stack
    for (int fl = 1; fl < 4; ++fl) {
      const float fy = 3.15f * static_cast<float>(fl);
      B.lbox(o, yaw, ux, fy + 1.00f, 4.85f, 2.30f, 2.00f, 0.75f, unitWall);
      B.lbox(o, yaw, ux, fy + 1.00f, 5.24f, 1.86f, 1.62f, 0.10f, kGlass);
      B.lbox(o, yaw, ux, fy + 2.06f, 5.30f, 2.50f, 0.16f, 0.92f, kCutStone);
      B.lbox(o, yaw, ux, fy + 0.02f, 5.30f, 2.50f, 0.16f, 0.92f, kCutStone);
    }
    // stoop + bracketed door hood
    B.lbox(o, yaw, ux, 0.90f, 5.90f, 1.90f, 0.20f, 1.80f, kCutStone);
    for (int st = 0; st < 3; ++st) {
      B.lbox(o, yaw, ux, 0.30f + static_cast<float>(st) * 0.30f, 6.70f - static_cast<float>(st) * 0.28f,
             1.90f, 0.28f, 0.34f, kCutStone);
    }
    B.lbox(o, yaw, ux, 2.55f, 5.20f, 1.30f, 2.30f, 0.16f, kWoodDark);
    B.lbox(o, yaw, ux, 2.55f, 5.28f, 1.02f, 2.02f, 0.08f, kGlassLit);
    B.lbox(o, yaw, ux, 3.86f, 5.52f, 1.90f, 0.24f, 1.10f, kCutStone);
    for (float sx : {-0.7f, 0.7f}) {
      B.boxLocalQ(o, yaw, ux + sx, 3.62f, 5.90f, 0.14f, 0.56f, 0.14f,
                  glm::angleAxis(sx * 0.4f, glm::vec3(0.0f, 0.0f, 1.0f)), kCutStone);
    }
  }
  B.markRect(x, z, yaw, W + 2.0f, D + 6.0f);
}

// --- Industrial warehouse ------------------------------------------------
void buildWarehouse(Builder& B, float x, float z, float yaw, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  addPavedLot(B, o, yaw, 38.0f, 28.0f, kAsphalt, false);
  const float W = 30.0f, D = 20.0f, h = 9.5f;
  BldgSpec s{};
  s.pos = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(0.0f, 0.0f, -6.0f);
  s.yaw = yaw; s.w = W; s.h = h; s.d = D;
  s.wall = matHex(0xb3b0a6, 0.86f, 0.05f, 6); s.trim = kConcreteDk; s.glass = kGlass;
  s.floors = 1; s.storefront = false; s.fireEscape = false; s.cornice = false; s.rooftop = true;
  s.number = 100 + static_cast<int>((seed / 17u) % 900u); s.seed = seed;
  buildTectonicBuilding(B, s);
  // loading dock: raised platform, bumpers, roll-up doors, dock levelers
  B.lbox(o, yaw, 0.0f, 0.60f, 3.60f, W - 1.0f, 1.20f, 4.20f, kConcrete);
  for (int i = 0; i < 5; ++i) {
    const float dx = -W * 0.5f + 3.4f + static_cast<float>(i) * ((W - 6.8f) / 4.0f);
    addRollUpDoor(B, o, yaw, dx, 1.20f, 5.62f, 3.60f, 4.40f, matHex(0x6f777d, 0.7f, 0.4f, 6));
    B.lbox(o, yaw, dx, 0.75f, 5.75f, 2.00f, 0.16f, 1.20f, kSteelDark);
    for (float sx : {-1.9f, 1.9f}) {
      B.lbox(o, yaw, dx + sx, 0.85f, 5.78f, 0.34f, 0.44f, 0.26f, kBlack);
    }
    B.lbox(o, yaw, dx, 5.90f, 5.55f, 3.90f, 0.42f, 0.36f, kSteelDark);
  }
  // truck trailers at two docks
  for (int i = 0; i < 2; ++i) {
    const float dx = -W * 0.5f + 6.0f + static_cast<float>(i) * 10.5f;
    const glm::vec3 t = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(dx, 0.0f, 9.4f);
    B.lbox(t, yaw, 0.0f, 1.85f, 0.0f, 2.55f, 2.80f, 11.0f, kWhite);
    B.lbox(t, yaw, 0.0f, 1.85f, 5.55f, 2.45f, 2.62f, 0.20f, kGalv);
    for (float sx : {-1.0f, 1.0f}) {
      for (float sz : {-4.4f, -2.9f, 3.4f}) {
        B.lbox(t, yaw, sx * 1.22f, 0.42f, sz, 0.34f, 0.84f, 0.84f, kBlack);
      }
    }
  }
  // container stacks in the yard
  const uint32_t contCols[4] = {0x8f3a2d, 0x2f6f8f, 0x3f6f3a, 0x9a7a2a};
  for (int i = 0; i < 6; ++i) {
    const float cx = -14.0f + static_cast<float>(i % 3) * 6.6f;
    const float cz = -11.0f + static_cast<float>(i / 3) * 3.0f;
    const Mat cm = matHex(contCols[static_cast<size_t>(i) % 4u], 0.80f, 0.35f, 6);
    B.lbox(o, yaw, cx, 1.32f + static_cast<float>(i / 3) * 2.62f, cz, 6.10f, 2.60f, 2.44f, cm);
    for (int r = 0; r < 8; ++r) {
      B.lbox(o, yaw, cx - 2.9f + static_cast<float>(r) * 0.8f, 1.32f + static_cast<float>(i / 3) * 2.62f, cz + 1.24f,
             0.08f, 2.50f, 0.06f, matShade(cm, 0.75f));
    }
  }
  // office annex + signage
  B.lbox(o, yaw, 17.6f, 2.10f, -2.0f, 6.4f, 4.20f, 7.0f, kConcrete);
  B.lbox(o, yaw, 17.6f, 4.30f, -2.0f, 6.8f, 0.30f, 7.4f, kConcreteDk);
  for (int i = 0; i < 2; ++i) {
    B.lbox(o, yaw, 16.0f + static_cast<float>(i) * 3.0f, 2.40f, 1.52f, 1.60f, 1.40f, 0.12f, kGlass);
  }
  B.lbox(o, yaw, 0.0f, h + 0.30f, -D * 0.5f + 6.0f, 12.0f, 0.30f, 4.0f, kSteelDark);
  B.text(o, yaw, "WESTGATE FREIGHT", 0.72f, -Builder::textWidth("WESTGATE FREIGHT", 0.72f) * 0.5f,
         8.30f, 0.40f, kWhite, 0.05f, 0.0f, 0.14f);
  B.markRect(x, z, yaw, 38.0f, 28.0f);
}

// --- Dedicated landscaped urban park --------------------------------------
void buildUrbanPark(Builder& B, float x, float z, float yaw, float w, float d, uint32_t seed,
                    District dist, const char* name) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  const Mat lawn = (dist == District::Coastal) ? matHex(0x55893a, 0.94f, 0.0f, 7) : kGrass;
  // graded lawn platform with concrete curb edge
  B.lbox(o, yaw, 0.0f, 0.06f, 0.0f, w, 0.12f, d, lawn);
  B.lbox(o, yaw, 0.0f, 0.14f, d * 0.5f, w + 0.50f, 0.28f, 0.50f, kConcrete);
  B.lbox(o, yaw, 0.0f, 0.14f, -d * 0.5f, w + 0.50f, 0.28f, 0.50f, kConcrete);
  B.lbox(o, yaw, -w * 0.5f, 0.14f, 0.0f, 0.50f, 0.28f, d + 0.50f, kConcrete);
  B.lbox(o, yaw, w * 0.5f, 0.14f, 0.0f, 0.50f, 0.28f, d + 0.50f, kConcrete);

  // axial + perimeter walking paths (stone pavers, 3.2m wide)
  B.lbox(o, yaw, 0.0f, 0.11f, 0.0f, 3.20f, 0.06f, d - 2.0f, kPavers);
  B.lbox(o, yaw, 0.0f, 0.11f, 0.0f, w - 2.0f, 0.06f, 3.20f, kPavers);
  B.lbox(o, yaw, 0.0f, 0.11f, d * 0.5f - 2.6f, w - 2.0f, 0.06f, 2.60f, kPavers);
  B.lbox(o, yaw, 0.0f, 0.11f, -d * 0.5f + 2.6f, w - 2.0f, 0.06f, 2.60f, kPavers);
  // diagonal desire-line paths
  {
    const float len = std::hypot(w * 0.5f - 2.0f, d * 0.5f - 2.0f);
    const float ang = std::atan2(w * 0.5f - 2.0f, d * 0.5f - 2.0f);
    for (float sx : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, sx * (w * 0.25f - 1.0f), 0.105f, 0.0f, 2.40f, 0.05f, len, kPavers, ang * sx);
    }
  }

  // central fountain: octagonal cut-stone basin + tiered centrepiece + jet
  {
    const float R = 4.6f;
    for (int i = 0; i < 8; ++i) {
      const float a = static_cast<float>(i) * (2.0f * kPi / 8.0f);
      B.boxLocalQ(o, yaw, std::sin(a) * R, 0.42f, std::cos(a) * R, R * 0.82f, 0.72f, 0.34f,
                  glm::angleAxis(-a, glm::vec3(0.0f, 1.0f, 0.0f)), kCutStone);
      B.boxLocalQ(o, yaw, std::sin(a) * (R - 0.30f), 0.83f, std::cos(a) * (R - 0.30f), R * 0.78f, 0.14f, 0.44f,
                  glm::angleAxis(-a, glm::vec3(0.0f, 1.0f, 0.0f)), kCutStone);
    }
    B.lbox(o, yaw, 0.0f, 0.42f, 0.0f, R * 1.52f, 0.50f, R * 1.52f, kGlass);
    B.lbox(o, yaw, 0.0f, 0.72f, 0.0f, R * 1.70f, 0.10f, R * 1.70f, kConcreteDk);
    B.cylinderY(o, yaw, 0.0f, 1.30f, 0.0f, 1.10f, 1.60f, kCutStone, 8);
    B.cylinderY(o, yaw, 0.0f, 2.20f, 0.0f, 2.10f, 0.22f, kCutStone, 10);
    B.cylinderY(o, yaw, 0.0f, 2.90f, 0.0f, 0.50f, 1.20f, kCutStone, 6);
    B.cylinderY(o, yaw, 0.0f, 3.10f, 0.0f, 0.20f, 1.90f, kGlass, 5);
    B.lbox(o, yaw, 0.0f, 4.10f, 0.0f, 0.35f, 0.35f, 0.35f, kGlass);
  }

  // linear timber pergola with climbing vines
  {
    const float px = -w * 0.28f;
    const float pz = d * 0.22f;
    for (float sx : {-1.0f, 1.0f}) {
      for (float sz : {-1.0f, 1.0f}) {
        B.lbox(o, yaw, px + sx * 3.6f, 1.55f, pz + sz * 1.7f, 0.22f, 3.10f, 0.22f, kWood);
      }
    }
    for (float sz : {-1.0f, 1.0f}) {
      B.lbox(o, yaw, px, 3.20f, pz + sz * 1.7f, 7.8f, 0.24f, 0.24f, kWood);
    }
    for (int i = 0; i < 9; ++i) {
      B.lbox(o, yaw, px - 3.6f + static_cast<float>(i) * 0.9f, 3.42f, pz, 0.14f, 0.14f, 4.0f, kWoodDark);
    }
    for (int i = 0; i < 6; ++i) {
      B.prop("bush", x + px * 0.6f, B.groundAt(x + px * 0.6f, z + pz), z + pz + static_cast<float>(i % 2) * 2.0f,
             0.0f, 0.7f);
    }
    B.lbox(o, yaw, px, 0.20f, pz + 2.6f, 6.0f, 0.30f, 1.6f, kPavers);
  }

  // benches facing the paths, trash cans and globe lamps
  const int benchCount = std::max(4, static_cast<int>((w + d) / 22.0f));
  for (int i = 0; i < benchCount; ++i) {
    const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(benchCount);
    const float bx = -w * 0.5f + 4.0f + t * (w - 8.0f);
    for (float sz : {-1.0f, 1.0f}) {
      const glm::vec3 bp = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(bx, 0.0f, sz * 3.9f);
      addBench(B, bp.x, bp.z, yaw + (sz > 0 ? kPi : 0.0f));
    }
    if (i % 2 == 0) {
      const glm::vec3 tp = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(bx + 1.6f, 0.0f, 2.9f);
      B.prop("trashcan", tp.x, B.groundAt(tp.x, tp.z), tp.z, yaw, 1.0f);
    }
    // globe lamp posts on the path edge
    const glm::vec3 lp = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(bx - 1.8f, 0.0f, -2.9f);
    const float lgy = B.groundAt(lp.x, lp.z);
    B.cylinderY(glm::vec3(lp.x, lgy, lp.z), 0.0f, 0.0f, 1.95f, 0.0f, 0.085f, 3.90f, kSteelDark, 6);
    B.lbox(glm::vec3(lp.x, lgy, lp.z), 0.0f, 0.0f, 4.10f, 0.0f, 0.44f, 0.44f, 0.44f, kLampWarm);
    B.lbox(glm::vec3(lp.x, lgy, lp.z), 0.0f, 0.0f, 4.36f, 0.0f, 0.24f, 0.14f, 0.24f, kSteelDark);
  }

  // tree clusters (canopy shade) and hedge rows along the perimeter
  for (int i = 0; i < 10; ++i) {
    const float tx = -w * 0.5f + 5.0f + hashf(seed + static_cast<uint32_t>(i) * 31u) * (w - 10.0f);
    const float tz = -d * 0.5f + 5.0f + hashf(seed + static_cast<uint32_t>(i) * 71u + 5u) * (d - 10.0f);
    if (std::fabs(tx) < 3.0f || std::fabs(tz) < 3.0f) continue;
    addTree(B, x + tx, z + tz, dist, 1.0f + 0.35f * hashf(seed + static_cast<uint32_t>(i) * 13u));
  }
  for (float sz : {-1.0f, 1.0f}) {
    const glm::vec3 e0 = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(-w * 0.5f + 2.0f, 0.0f, sz * (d * 0.5f - 1.0f));
    const glm::vec3 e1 = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(w * 0.5f - 2.0f, 0.0f, sz * (d * 0.5f - 1.0f));
    addBushRow(B, e0.x, e0.z, e1.x, e1.z, 3.4f, dist);
  }
  // playground: sand pit, climbing frame, slide
  {
    const float px = w * 0.30f;
    const float pz = -d * 0.28f;
    B.lbox(o, yaw, px, 0.09f, pz, 9.0f, 0.10f, 7.0f, matHex(0xcbb78c, 0.96f, 0.0f, 2));
    for (float sx : {-1.0f, 1.0f}) {
      for (float sz : {-1.0f, 1.0f}) {
        B.lbox(o, yaw, px + sx * 2.0f, 1.20f, pz + sz * 1.6f, 0.18f, 2.40f, 0.18f, kSignBlue);
      }
    }
    B.lbox(o, yaw, px, 2.35f, pz, 4.4f, 0.18f, 3.6f, kSignYellow);
    B.boxLocalQ(o, yaw, px + 2.9f, 0.90f, pz, 0.30f, 1.70f, 4.2f,
                glm::angleAxis(-0.62f, glm::vec3(0.0f, 0.0f, 1.0f)), kSignRed);
    B.lbox(o, yaw, px - 1.0f, 1.30f, pz + 2.6f, 5.0f, 0.08f, 0.08f, kGalv);
  }
  // park identity sign at the entrance
  {
    const float sy = d * 0.5f + 1.4f;
    B.lbox(o, yaw, 0.0f, 1.10f, sy, 4.60f, 1.90f, 0.24f, kWood);
    B.lbox(o, yaw, 0.0f, 1.10f, sy + 0.14f, 4.30f, 1.62f, 0.06f, kSignGreen);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%s", name);
    B.text(o, yaw, buf, 0.34f, -Builder::textWidth(buf, 0.34f) * 0.5f, 0.92f, sy + 0.20f, kWhite, 0.04f, 0.0f, 0.16f);
    for (float sx : {-2.1f, 2.1f}) {
      B.lbox(o, yaw, sx, 0.75f, sy, 0.22f, 1.50f, 0.22f, kWoodDark);
    }
  }
  B.markRect(x, z, yaw, w, d);
}

// --- Paved urban plaza / forecourt ---------------------------------------
void buildUrbanPlaza(Builder& B, float x, float z, float yaw, float w, float d, uint32_t seed) {
  const float gy = B.groundAt(x, z);
  const glm::vec3 o(x, gy, z);
  B.lbox(o, yaw, 0.0f, 0.04f, 0.0f, w, 0.09f, d, kPavers);
  // scored paving grid + border band
  const int gx = std::max(2, static_cast<int>(w / 4.0f));
  const int gz = std::max(2, static_cast<int>(d / 4.0f));
  for (int i = 1; i < gx; ++i) {
    B.lbox(o, yaw, -w * 0.5f + w * static_cast<float>(i) / static_cast<float>(gx), 0.056f, 0.0f,
           0.10f, 0.012f, d, kConcreteDk);
  }
  for (int i = 1; i < gz; ++i) {
    B.lbox(o, yaw, 0.0f, 0.056f, -d * 0.5f + d * static_cast<float>(i) / static_cast<float>(gz),
           w, 0.012f, 0.10f, kConcreteDk);
  }
  B.lbox(o, yaw, 0.0f, 0.072f, d * 0.5f - 0.7f, w - 1.4f, 0.02f, 0.30f, kCutStone);
  B.lbox(o, yaw, 0.0f, 0.072f, -d * 0.5f + 0.7f, w - 1.4f, 0.02f, 0.30f, kCutStone);
  // corner planters with trees + hedges
  for (float sx : {-1.0f, 1.0f}) {
    for (float sz : {-1.0f, 1.0f}) {
      const float px = sx * (w * 0.5f - 3.4f);
      const float pz = sz * (d * 0.5f - 3.4f);
      B.lbox(o, yaw, px, 0.35f, pz, 4.2f, 0.70f, 4.2f, kCutStone);
      B.lbox(o, yaw, px, 0.72f, pz, 3.7f, 0.10f, 3.7f, kGrassDeep);
      const glm::vec3 tp = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(px, 0.0f, pz);
      addTree(B, tp.x, tp.z, District::Downtown, 1.05f);
      addBushRow(B, tp.x - 1.6f, tp.z - 1.6f, tp.x + 1.6f, tp.z - 1.6f, 1.7f, District::Downtown);
    }
  }
  // central sculpture plinth
  B.lbox(o, yaw, 0.0f, 0.40f, 0.0f, 3.2f, 0.80f, 3.2f, kCutStone);
  B.cylinderY(o, yaw, 0.0f, 2.20f, 0.0f, 0.70f, 3.00f, kGalv, 8);
  B.boxLocalQ(o, yaw, 0.0f, 4.40f, 0.0f, 2.2f, 2.2f, 0.30f, glm::angleAxis(0.6f, glm::vec3(0.0f, 0.0f, 1.0f)), kGalv);
  // benches around the plaza, bollard ring, litter bins
  for (int i = 0; i < 4; ++i) {
    const float a = static_cast<float>(i) * kPi * 0.5f + 0.78f;
    const float bx = std::sin(a) * (std::min(w, d) * 0.30f + 2.0f);
    const float bz = std::cos(a) * (std::min(w, d) * 0.30f + 2.0f);
    const glm::vec3 bp = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(bx, 0.0f, bz);
    addBench(B, bp.x, bp.z, yaw + a);
  }
  for (int i = 0; i < 12; ++i) {
    const float t = static_cast<float>(i) / 12.0f;
    const float px = -w * 0.5f + 1.2f + t * (w - 2.4f);
    const glm::vec3 bp = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::vec3(px, 0.0f, d * 0.5f - 1.0f);
    addBollard(B, bp.x, bp.z);
  }
  for (int i = 0; i < 2; ++i) {
    const glm::vec3 tp = o + glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
      glm::vec3((i == 0 ? -1.0f : 1.0f) * (w * 0.5f - 6.0f), 0.0f, -d * 0.5f + 5.0f);
    B.prop("trashcan", tp.x, B.groundAt(tp.x, tp.z), tp.z, 0.0f, 1.0f);
    addStreetlight(B, tp.x + 3.0f, tp.z, 0.0f, District::Downtown);
  }
  (void)seed;
  B.markRect(x, z, yaw, w, d);
}

// ---------------------------------------------------------------------------
// Roadway markings (thermoplastic geometry: crisp, alias-free, shadowed)
// ---------------------------------------------------------------------------
void addRoadMarkingRun(Builder& B, const RoadSample& a, const RoadSample& b, float width,
                       bool centreYellow, bool laneDashes, bool edges) {
  const float dx = b.pos.x - a.pos.x;
  const float dz = b.pos.z - a.pos.z;
  const float len = std::hypot(dx, dz);
  if (len < 0.4f || len > 60.0f) return;
  const float yaw = std::atan2(dx, dz);
  const float cx = (a.pos.x + b.pos.x) * 0.5f;
  const float cz = (a.pos.z + b.pos.z) * 0.5f;
  const float cy = (a.pos.y + b.pos.y) * 0.5f;
  const float rx = a.rx, rz = a.rz;
  auto strip = [&](float lateral, float wdt, const Mat& m, float extraLen = 0.0f) {
    B.box(cx + rx * lateral, cy + 0.022f, cz + rz * lateral, wdt, 0.02f, len + extraLen, yaw, m);
  };
  if (centreYellow) {
    const float off = 0.19f;
    strip(off, 0.13f, kMarkerYellow, 0.5f);
    strip(-off, 0.13f, kMarkerYellow, 0.5f);
  }
  if (laneDashes) {
    for (float side : {-1.0f, 1.0f}) {
      const float l = side * width * 0.245f;
      // 3m stripe, 6m gap pattern approximated across the run length
      const int reps = std::max(1, static_cast<int>(len / 9.0f));
      for (int i = 0; i < reps; ++i) {
        const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(reps);
        const float px = a.pos.x + dx * t + rx * l;
        const float pz = a.pos.z + dz * t + rz * l;
        B.box(px, cy + 0.022f, pz, 0.12f, 0.02f, std::min(3.0f, len / static_cast<float>(reps)), yaw, kMarkerWhite);
      }
    }
  }
  if (edges) {
    strip(width * 0.465f, 0.14f, kMarkerWhite, 0.4f);
    strip(-width * 0.465f, 0.14f, kMarkerWhite, 0.4f);
  }
}

// ---------------------------------------------------------------------------
// Intersection discovery (identical rules to the gameplay signal registry)
// ---------------------------------------------------------------------------
struct XNode {
  float x = 0.0f;
  float z = 0.0f;
  float yawA = 0.0f;
  float yawB = 0.0f;
  float wA = 12.0f;
  float wB = 12.0f;
  size_t ia = 0;
  size_t ib = 0;
  size_t sa = 0;
  size_t sb = 0;
};

std::vector<XNode> findIntersections(const WorldData& W, size_t limit) {
  std::vector<XNode> out;
  const size_t cap = (limit == 0) ? 100000 : limit;
  for (size_t i = 0; i < W.roads.size() && out.size() < cap; ++i) {
    const auto& rA = W.roads[i];
    if (rA.isBridge || rA.samples.size() < 3) continue;
    for (size_t j = i + 1; j < W.roads.size() && out.size() < cap; ++j) {
      const auto& rB = W.roads[j];
      if (rB.isBridge || rB.samples.size() < 3) continue;
      for (size_t sa = 0; sa < rA.samples.size(); sa += 2) {
        const glm::vec3 pA = rA.samples[sa].pos;
        for (size_t sb = 0; sb < rB.samples.size(); sb += 2) {
          const glm::vec3 pB = rB.samples[sb].pos;
          const float dx = pA.x - pB.x;
          const float dz = pA.z - pB.z;
          if (dx * dx + dz * dz > 11.5f * 11.5f) continue;
          const size_t saN = std::min(sa + 1, rA.samples.size() - 1);
          const size_t saP = (sa > 0) ? sa - 1 : 0;
          const size_t sbN = std::min(sb + 1, rB.samples.size() - 1);
          const size_t sbP = (sb > 0) ? sb - 1 : 0;
          glm::vec2 dA(rA.samples[saN].pos.x - rA.samples[saP].pos.x,
                       rA.samples[saN].pos.z - rA.samples[saP].pos.z);
          glm::vec2 dB(rB.samples[sbN].pos.x - rB.samples[sbP].pos.x,
                       rB.samples[sbN].pos.z - rB.samples[sbP].pos.z);
          if (glm::length(dA) < 1e-3f || glm::length(dB) < 1e-3f) continue;
          dA = glm::normalize(dA);
          dB = glm::normalize(dB);
          if (std::abs(glm::dot(dA, dB)) > 0.78f) continue;
          XNode nd;
          nd.x = 0.5f * (pA.x + pB.x);
          nd.z = 0.5f * (pA.z + pB.z);
          nd.yawA = std::atan2(dA.x, dA.y);
          nd.yawB = std::atan2(dB.x, dB.y);
          nd.wA = rA.width;
          nd.wB = rB.width;
          nd.ia = i;
          nd.ib = j;
          nd.sa = sa;
          nd.sb = sb;
          bool dup = false;
          for (const auto& e : out) {
            if ((e.x - nd.x) * (e.x - nd.x) + (e.z - nd.z) * (e.z - nd.z) < 18.0f * 18.0f) { dup = true; break; }
          }
          if (!dup) out.push_back(nd);
        }
      }
    }
  }
  return out;
}

} // namespace

// ---------------------------------------------------------------------------
// District helpers (public)
// ---------------------------------------------------------------------------
const char* districtLabelAt(float x, float z) {
  switch (districtAt(x, z)) {
    case District::Downtown: return "DOWNTOWN CORE";
    case District::Midtown: return "MIDTOWN";
    case District::OldQuarter: return "OLD QUARTER";
    case District::Coastal: return "COASTAL STRIP";
    case District::Hillside: return "FOOTHILLS";
    case District::Industrial: return "SEAPORT INDUSTRIAL";
    case District::Airport: return "AIRPORT DISTRICT";
    default: return "OUTER SUBURBS";
  }
}

float districtTrafficDensity(float x, float z) {
  switch (districtAt(x, z)) {
    case District::Downtown: return 1.0f;
    case District::Midtown: return 0.90f;
    case District::OldQuarter: return 0.66f;
    case District::Coastal: return 0.60f;
    case District::Airport: return 0.52f;
    case District::Industrial: return 0.34f;
    case District::Suburb: return 0.30f;
    default: return 0.16f;
  }
}

namespace {

// ---------------------------------------------------------------------------
// Details applied to the pre-authored FacadeGrammar buildings
// ---------------------------------------------------------------------------
struct FaceFrame {
  float yawOff = 0.0f;   // rotation offset of the outward normal
  float halfSpan = 0.0f; // half width along the facade
  float outDist = 0.0f;  // distance from centre to the facade plane
  // map (u along facade, v outward) to local coords
  float lx(float u, float v) const { return u; }
  float lz(float u, float v) const { return outDist + v; }
  bool swap = false;
};

FaceFrame pickStreetFace(const WorldData& W, const GrammarBuildingSpec& gb, glm::vec3* outRoadPoint) {
  float best = 1e9f;
  glm::vec3 bestPt = gb.pos;
  for (const auto& seg : W.roads) {
    for (const auto& s : seg.samples) {
      const float d = (s.pos.x - gb.pos.x) * (s.pos.x - gb.pos.x) + (s.pos.z - gb.pos.z) * (s.pos.z - gb.pos.z);
      if (d < best) { best = d; bestPt = s.pos; }
    }
  }
  if (outRoadPoint) *outRoadPoint = bestPt;
  const glm::quat inv = glm::angleAxis(-gb.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::vec3 local = inv * glm::vec3(bestPt.x - gb.pos.x, 0.0f, bestPt.z - gb.pos.z);
  FaceFrame f;
  if (std::fabs(local.x) > std::fabs(local.z)) {
    f.swap = true;
    f.halfSpan = gb.d * 0.5f;
    f.outDist = gb.w * 0.5f;
    f.yawOff = (local.x > 0.0f) ? (kPi * 0.5f) : (-kPi * 0.5f);
  } else {
    f.swap = false;
    f.halfSpan = gb.w * 0.5f;
    f.outDist = gb.d * 0.5f;
    f.yawOff = (local.z > 0.0f) ? 0.0f : kPi;
  }
  return f;
}

// Convert a facade-local (u, y, v) into the building's local building frame.
glm::vec3 faceToLocal(const FaceFrame& f, float u, float y, float v) {
  if (!f.swap) {
    if (f.yawOff > 0.5f) return glm::vec3(-u, y, -(f.outDist + v)); // local -Z face
    return glm::vec3(u, y, f.outDist + v);                          // local +Z face
  }
  if (f.yawOff > 0.0f) return glm::vec3(f.outDist + v, y, -u);      // local +X face
  return glm::vec3(-(f.outDist + v), y, u);                         // local -X face
}

void detailExistingBuilding(Builder& B, const WorldData& W, const GrammarBuildingSpec& gb, uint32_t index) {
  const glm::vec3 o = gb.pos;
  const float yaw = gb.yaw;
  glm::vec3 roadPt;
  const FaceFrame f = pickStreetFace(W, gb, &roadPt);
  const float faceYaw = yaw + f.yawOff;
  const float span = f.halfSpan * 2.0f;
  const uint32_t seed = gb.seed ^ (index * 2654435761u);
  const bool tall = gb.h > 26.0f;

  // Address numerals on a stone plate beside the entrance
  const int number = 100 + static_cast<int>((hashf(seed) * 880.0f)) + (index % 2) * 2;
  {
    const float u = (hashf(seed * 7u) > 0.5f) ? -span * 0.16f : span * 0.16f;
    const glm::vec3 l = faceToLocal(f, u, 3.42f, 0.09f);
    B.lbox(o, yaw, l.x, l.y, l.z, 1.36f, 0.62f, 0.08f, kCutStone, faceYaw);
    const glm::vec3 lf = faceToLocal(f, u, 3.42f, 0.10f);
    (void)lf;
    addAddressNumerals(B, o, faceYaw, u, 3.24f, f.outDist + 0.17f, number, 0.40f);
  }
  // Projecting shop awning / sign band on the street face
  if (gb.storefrontOverride != 0 && gb.h >= 6.5f) {
    const Mat aw = matHex(0xb34a2f + (seed % 6u) * 0x0a0a10u, 0.86f, 0.02f, 11);
    const glm::vec3 l = faceToLocal(f, 0.0f, 3.55f, 0.75f);
    B.lbox(o, yaw, l.x, l.y, l.z, span * 0.86f, 0.18f, 1.45f, aw, faceYaw);
    const glm::vec3 l2 = faceToLocal(f, 0.0f, 3.72f, 0.18f);
    B.lbox(o, yaw, l2.x, l2.y, l2.z, span * 0.90f, 0.52f, 0.16f, kWhite, faceYaw);
    const glm::vec3 l3 = faceToLocal(f, 0.0f, 3.98f, 0.24f);
    B.lbox(o, yaw, l3.x, l3.y, l3.z, 0.9f, 0.30f, 0.10f, kSteelDark, faceYaw);
  }
  // --- Street-level shopfronts ------------------------------------------------
  // Only lots flagged `storefrontOverride` used to get retail geometry, so most blocks met the
  // sidewalk with a blank wall. Dense-district buildings close to their street now get a glazed
  // base: stone plinth, mullioned shop windows (a share lit at night), a fascia and an awning.
  {
    const District shopDist = districtAt(o.x, o.z);
    const bool shopDense = (shopDist == District::Downtown || shopDist == District::Midtown ||
                            shopDist == District::OldQuarter);
    const float roadDist = glm::length(glm::vec2(roadPt.x - o.x, roadPt.z - o.z));
    if (shopDense && gb.storefrontOverride == 0 && gb.h >= 6.5f && roadDist < 26.0f && span >= 6.0f) {
      const float glassW = span * 0.92f;
      const bool litShop = hashf(seed * 3u) > 0.62f;
      glm::vec3 l = faceToLocal(f, 0.0f, 1.78f, 0.13f);
      B.lbox(o, yaw, l.x, l.y, l.z, glassW, 2.60f, 0.10f, litShop ? kGlassLit : kGlass, faceYaw);
      l = faceToLocal(f, 0.0f, 0.24f, 0.18f);
      B.lbox(o, yaw, l.x, l.y, l.z, glassW + 0.60f, 0.48f, 0.34f, kCutStone, faceYaw);
      const int mull = std::max(2, static_cast<int>(glassW / 2.55f) + 1);
      for (int m = 0; m < mull; ++m) {
        const float u = -glassW * 0.5f + glassW * static_cast<float>(m) / static_cast<float>(mull - 1);
        l = faceToLocal(f, u, 1.78f, 0.20f);
        B.lbox(o, yaw, l.x, l.y, l.z, 0.12f, 2.60f, 0.16f, kSteelDark, faceYaw);
      }
      // fascia band, colour-varied per shop
      const Mat fasciaMat = (hashf(seed * 5u) > 0.66f) ? kSignRed
                          : (hashf(seed * 5u) > 0.33f) ? kSignGreen : kSignBlue;
      l = faceToLocal(f, 0.0f, 3.34f, 0.26f);
      B.lbox(o, yaw, l.x, l.y, l.z, glassW + 0.70f, 0.56f, 0.30f, fasciaMat, faceYaw);
      // awning: shallow canopy over the shopfront, some folded back
      if (hashf(seed * 7u) > 0.35f) {
        l = faceToLocal(f, 0.0f, 3.86f, 0.80f);
        B.lbox(o, yaw, l.x, l.y, l.z, glassW * 0.86f, 0.16f, 1.44f, matShade(fasciaMat, 1.05f), faceYaw);
        l = faceToLocal(f, 0.0f, 3.74f, 1.52f);
        B.lbox(o, yaw, l.x, l.y, l.z, glassW * 0.86f, 0.42f, 0.10f, matShade(fasciaMat, 0.82f), faceYaw);
      }
      // projecting blade sign
      l = faceToLocal(f, glassW * 0.5f - 0.75f, 4.55f, 0.62f);
      B.lbox(o, yaw, l.x, l.y, l.z, 0.14f, 0.94f, 1.16f, kSignYellow, faceYaw);
    }
  }
  // Cornice + dentil band (upper terminus)
  {
    const glm::vec3 l = faceToLocal(f, 0.0f, gb.h - 0.30f, 0.14f);
    B.lbox(o, yaw, l.x, l.y, l.z, span + 0.70f, 0.34f, 0.30f, kCutStone, faceYaw);
    const glm::vec3 l2 = faceToLocal(f, 0.0f, gb.h - 0.62f, 0.10f);
    B.lbox(o, yaw, l2.x, l2.y, l2.z, span + 0.40f, 0.18f, 0.22f, kCutStone, faceYaw);
    const int dents = std::max(6, static_cast<int>(span / 0.9f));
    for (int i = 0; i < dents; ++i) {
      const float u = -span * 0.5f + span * (static_cast<float>(i) + 0.5f) / static_cast<float>(dents);
      const glm::vec3 d = faceToLocal(f, u, gb.h - 0.52f, 0.16f);
      B.lbox(o, yaw, d.x, d.y, d.z, 0.16f, 0.20f, 0.16f, kCutStone, faceYaw);
    }
  }
  // Cantilevered balconies on the street elevation
  if (gb.h >= 9.0f && gb.h <= 34.0f && span >= 8.0f) {
    const int floorCount = std::max(2, std::min(gb.maxFloors, static_cast<int>(gb.h / 3.6f)));
    const float fh = gb.h / static_cast<float>(floorCount);
    const int cols = (span >= 15.0f) ? 2 : 1;
    for (int fl = 1; fl < floorCount; ++fl) {
      if (hashf(seed + static_cast<uint32_t>(fl) * 13u) < 0.25f) continue;
      const float fy = static_cast<float>(fl) * fh;
      if (fy > gb.h - 3.0f) break;
      for (int c = 0; c < cols; ++c) {
        const float u = (cols == 1) ? 0.0f : (-span * 0.24f + static_cast<float>(c) * span * 0.48f);
        const float bw = std::min(2.9f, span * 0.34f);
        // Slab, then a solid balustrade with a coping: a thin floating glass pane with three
        // hairline posts read as debris stuck to the wall rather than a balcony.
        const glm::vec3 l = faceToLocal(f, u, fy + 0.08f, 0.68f);
        B.lbox(o, yaw, l.x, l.y, l.z, bw, 0.18f, 1.36f, matShade(kConcrete, 0.94f), faceYaw);
        // soffit shadow line under the slab
        const glm::vec3 lu = faceToLocal(f, u, fy - 0.02f, 0.68f);
        B.lbox(o, yaw, lu.x, lu.y, lu.z, bw - 0.16f, 0.06f, 1.24f, kConcreteDk, faceYaw);
        // balustrade panel + coping + slim corner returns
        const glm::vec3 l2 = faceToLocal(f, u, fy + 0.68f, 1.30f);
        B.lbox(o, yaw, l2.x, l2.y, l2.z, bw, 0.94f, 0.12f, (hashf(seed * 11u) > 0.5f) ? kSteelDark : kConcrete, faceYaw);
        const glm::vec3 l3 = faceToLocal(f, u, fy + 1.19f, 1.30f);
        B.lbox(o, yaw, l3.x, l3.y, l3.z, bw + 0.10f, 0.09f, 0.22f, kCutStone, faceYaw);
        for (int sr = 0; sr < 2; ++sr) {
          const float su = (sr == 0 ? -1.0f : 1.0f) * (bw * 0.5f - 0.07f);
          const glm::vec3 ls = faceToLocal(f, u + su, fy + 0.68f, 0.78f);
          B.lbox(o, yaw, ls.x, ls.y, ls.z, 0.12f, 0.94f, 1.10f, (hashf(seed * 11u) > 0.5f) ? kSteelDark : kConcrete, faceYaw);
        }
        // recessed balcony door and window behind
        const glm::vec3 ld = faceToLocal(f, u, fy + 1.28f, 0.05f);
        B.lbox(o, yaw, ld.x, ld.y, ld.z, bw * 0.52f, 2.10f, 0.08f, kGlass, faceYaw);
        const glm::vec3 lw = faceToLocal(f, u + bw * 0.30f, fy + 1.35f, 0.05f);
        B.lbox(o, yaw, lw.x, lw.y, lw.z, bw * 0.30f, 1.30f, 0.08f, kGlass, faceYaw);
      }
    }
  }
  // Zig-zag steel fire escape on the flank (never the street elevation)
  if (gb.h >= 11.0f && gb.h <= 46.0f && index % 2u == 0u) {
    const float flankYaw = faceYaw + kPi * 0.5f;
    const float flankHalf = (f.swap ? gb.w : gb.d) * 0.5f;
    const float ex = std::cos(flankYaw) * (flankHalf + 0.85f);
    const float ez = -std::sin(flankYaw) * (flankHalf + 0.85f);
    const float spanF = std::min((f.swap ? gb.d : gb.w) * 0.7f, 7.5f);
    const int floors = std::max(3, std::min(gb.maxFloors, static_cast<int>(gb.h / 3.5f)));
    const float fh = gb.h / static_cast<float>(floors);
    for (int fl = 1; fl < floors; ++fl) {
      const float fy = static_cast<float>(fl) * fh;
      B.lbox(o, yaw, ex, fy + 0.05f, ez, 1.60f, 0.10f, spanF, kSteelDark, flankYaw);
      B.lbox(o, yaw, ex + std::cos(flankYaw) * 0.78f, fy + 0.55f, ez - std::sin(flankYaw) * 0.78f,
             0.05f, 0.05f, spanF, kSteelDark, flankYaw);
      B.lbox(o, yaw, ex + std::cos(flankYaw) * 0.78f, fy + 0.55f, ez - std::sin(flankYaw) * 0.78f + spanF * 0.5f,
             0.05f, 1.00f, 0.05f, kSteelDark, flankYaw);
      B.lbox(o, yaw, ex + std::cos(flankYaw) * 0.78f, fy + 0.55f, ez - std::sin(flankYaw) * 0.78f - spanF * 0.5f,
             0.05f, 1.00f, 0.05f, kSteelDark, flankYaw);
      if (fl + 1 < floors) {
        const float dir = (fl % 2 == 0) ? 1.0f : -1.0f;
        B.boxLocalQ(o, yaw, ex, fy + fh * 0.5f, ez + dir * spanF * 0.24f, 0.08f, 0.12f, fh * 1.1f,
                    glm::angleAxis(dir * 0.42f, glm::vec3(0.0f, 1.0f, 0.0f)), kSteelDark);
        for (int st = 0; st < 6; ++st) {
          const float t = (static_cast<float>(st) + 0.5f) / 6.0f;
          B.lbox(o, yaw, ex, fy + fh * t, ez + dir * spanF * (0.24f - 0.48f * t), 1.34f, 0.05f, 0.30f, kSteel, flankYaw);
        }
      }
    }
  }
  // Crown: a tall tower gets a stepped upper mass. Without it the skyline is a field of flat
  // lids at roughly the same height, which reads as extruded boxes rather than buildings.
  if (gb.h >= 26.0f) {
    const float cw = gb.w * (0.58f + 0.10f * hashf(seed * 5u));
    const float cd = gb.d * (0.58f + 0.10f * hashf(seed * 7u));
    const float ch = 2.2f + 2.8f * hashf(seed * 13u);
    B.lbox(o, yaw, 0.0f, gb.h + ch * 0.5f, 0.0f, cw, ch, cd, kConcreteDk);
    B.lbox(o, yaw, 0.0f, gb.h + ch + 0.16f, 0.0f, cw + 0.52f, 0.32f, cd + 0.52f, kCutStone);
    // crown plant room + parapet rail so the step is not a bare slab
    B.lbox(o, yaw, cw * 0.18f, gb.h + ch + 1.15f, -cd * 0.16f, cw * 0.42f, 1.70f, cd * 0.40f, kConcrete);
    B.lbox(o, yaw, cw * 0.18f, gb.h + ch + 2.08f, -cd * 0.16f, cw * 0.48f, 0.16f, cd * 0.46f, kCutStone);
    if (hashf(seed * 17u) > 0.45f) {
      B.cylinderY(o, yaw, -cw * 0.26f, gb.h + ch + 2.30f, cd * 0.22f, 0.17f, 4.20f, kMastSteel, 6);
      B.cylinderY(o, yaw, -cw * 0.26f, gb.h + ch + 3.60f, cd * 0.22f, 0.18f, 0.34f, kAviationRed, 6);
      B.lbox(o, yaw, -cw * 0.26f, gb.h + ch + 4.45f, cd * 0.22f, 0.26f, 0.26f, 0.26f, kBeaconRed);
    }
  }
  // Rooftop plant additions (mechanical penthouse / water tank)
  if (gb.h >= 14.0f && index % 3u == 0u) {
    const float ry = gb.h + 0.20f;
    const float uw = std::min(4.0f, gb.w * 0.26f);
    const float ud = std::min(3.2f, gb.d * 0.24f);
    const glm::vec3 l = faceToLocal(f, -span * 0.12f, ry + 1.35f, -0.2f);
    B.lbox(o, yaw, l.x, l.y, l.z, uw, 2.70f, ud, kConcrete, 0.0f);
    const glm::vec3 l2 = faceToLocal(f, -span * 0.12f, ry + 2.78f, -0.2f);
    B.lbox(o, yaw, l2.x, l2.y, l2.z, uw + 0.24f, 0.16f, ud + 0.24f, kCutStone);
    if (tall) {
      B.cylinderY(o, yaw, gb.w * 0.22f, ry + 4.20f, -gb.d * 0.10f, 0.18f, 7.40f, kMastSteel, 6);
      B.cylinderY(o, yaw, gb.w * 0.22f, ry + 6.60f, -gb.d * 0.10f, 0.19f, 0.42f, kAviationRed, 6);
      B.lbox(o, yaw, gb.w * 0.22f, gb.h + 8.2f, -gb.d * 0.10f, 0.34f, 0.34f, 0.34f, kBeaconRed);
    }
  }
}

// ---------------------------------------------------------------------------
// Parcel infill driver
// ---------------------------------------------------------------------------
enum class LotType {
  GasStation, DriveThru, Construction, ParkingGarage, TaxiDepot, Firehouse, Bank,
  AutoShop, Hotel, Motel, Retail, Rowhouses, Warehouse, Park, Plaza
};

const char* parkName(uint32_t seed) {
  static const char* kParks[8] = {
    "PALISADE COMMONS", "MIRROR PARK GREEN", "BAYFRONT MEADOW",
    "HARBOR LANDING PARK", "VINE HILL GARDENS", "CIVIC PLAZA GARDENS",
    "SEAPORT TIDELANDS", "FOOTHILLS RIDGE PARK"
  };
  return kParks[seed % 8u];
}

struct MastFrame {
  float x = 0.0f;
  float z = 0.0f;
  float faceYaw = 0.0f;
  float armLen = 10.0f;
  glm::vec2 along{0.0f, 1.0f};
  glm::vec2 perp{1.0f, 0.0f};
};

MastFrame approachMast(const StreetSignalNode& n, int axis, bool positive) {
  const float yaw = (axis == 0) ? n.yawA : n.yawB;
  const float wOwn = (axis == 0) ? n.widthA : n.widthB;
  const float wCross = (axis == 0) ? n.widthB : n.widthA;
  glm::vec2 d(std::sin(yaw), std::cos(yaw));
  if (!positive) d = -d;
  const glm::vec2 p(-d.y, d.x);
  MastFrame f;
  f.along = d;
  f.perp = p;
  const float off = wOwn * 0.5f + 2.4f;
  const float along = wCross * 0.5f + 2.0f;
  f.x = n.pos.x - p.x * off + d.x * along;
  f.z = n.pos.z - p.y * off + d.y * along;
  f.faceYaw = std::atan2(-d.x, -d.y);
  f.armLen = wOwn * 0.5f + 2.2f;
  return f;
}

} // namespace

void collectSignalLamps(const StreetSignalNode& node, int axis, bool positive, std::vector<SignalLampMarker>& out) {
  const MastFrame f = approachMast(node, axis, positive);
  const float headPos[3] = { 0.34f, 0.66f, 0.96f };
  const float cy = std::cos(f.faceYaw);
  const float sy = std::sin(f.faceYaw);
  for (int hi = 0; hi < 3; ++hi) {
    const float armLen = f.armLen * headPos[hi];
    // arm extends along local +X (right-hand arm) => world direction +perp
    const float hx = f.x + f.perp.x * armLen;
    const float hz = f.z + f.perp.y * armLen;
    const float hy = (hi == 2) ? 5.30f : 5.62f;
    const float baseY = 0.0f; // caller offsets by terrain height
    (void)cy;
    (void)sy;
    for (int li = 0; li < 3; ++li) {
      const float ly = baseY + hy - 0.48f - static_cast<float>(li) * 0.50f;
      SignalLampMarker m;
      // lens faces local +Z (toward the approach) => world direction (-along)
      m.pos = glm::vec3(hx + (-f.along.x) * 0.19f, ly, hz + (-f.along.y) * 0.19f);
      m.lamp = li;
      out.push_back(m);
    }
  }
}

std::string WorldData::nearestStreetInfoAt(float x, float z, int* outAddressNum, int* outSpeedMph) const {
  float best = 1e18f;
  size_t bestRoad = 0;
  float bestAlong = 0.0f;
  float bestSide = 1.0f;
  for (size_t ri = 0; ri < roads.size(); ++ri) {
    const auto& seg = roads[ri];
    float along = 0.0f;
    for (size_t i = 0; i + 1 < seg.samples.size(); ++i) {
      const RoadSample& a = seg.samples[i];
      const RoadSample& b = seg.samples[i + 1];
      const float dx = b.pos.x - a.pos.x;
      const float dz = b.pos.z - a.pos.z;
      const float segLen2 = dx * dx + dz * dz;
      if (segLen2 < 1e-4f) continue;
      float t = ((x - a.pos.x) * dx + (z - a.pos.z) * dz) / segLen2;
      t = std::clamp(t, 0.0f, 1.0f);
      const float px = a.pos.x + dx * t;
      const float pz = a.pos.z + dz * t;
      const float d2 = (x - px) * (x - px) + (z - pz) * (z - pz);
      if (d2 < best) {
        best = d2;
        bestRoad = ri;
        bestAlong = along + std::sqrt(segLen2) * t;
        const float cross = (x - a.pos.x) * a.rz - (z - a.pos.z) * a.rx;
        bestSide = (cross >= 0.0f) ? 1.0f : -1.0f;
      }
      along += std::sqrt(segLen2);
    }
  }
  if (roads.empty()) return std::string();
  const RoadSegmentData& seg = roads[bestRoad];
  const uint32_t seed = roadSeed(seg.id);
  if (outSpeedMph) *outSpeedMph = speedLimitMph(seg.tier);
  if (outAddressNum) {
    const int base = 100 + static_cast<int>(seed % 9u) * 100;
    const int block = static_cast<int>(bestAlong / 130.0f);
    const int withinBlock = static_cast<int>(bestAlong) % 130;
    const int parity = (bestSide > 0.0f) ? 0 : 1;
    *outAddressNum = base + block * 100 + 2 * (withinBlock / 11) + parity;
  }
  if (best > 110.0f * 110.0f) {
    return seg.name;
  }
  return seg.name;
}

namespace {

// Parcel placement: tries a lot type on a roadside parcel.
bool placeParcelLot(Builder& B, const WorldData& W, LotType type, float x, float z, float yaw,
                    uint32_t seed, int/*already-marked*/) {
  (void)W;
  float fw = 24.0f, fd = 24.0f, setback = 3.2f;
  switch (type) {
    case LotType::GasStation:     fw = 34.0f; fd = 26.0f; setback = 8.0f; break;
    case LotType::DriveThru:      fw = 32.0f; fd = 25.0f; setback = 8.0f; break;
    case LotType::Construction:   fw = 34.0f; fd = 30.0f; setback = 6.0f; break;
    case LotType::ParkingGarage:  fw = 44.0f; fd = 30.0f; setback = 4.0f; break;
    case LotType::TaxiDepot:      fw = 28.0f; fd = 22.0f; setback = 5.0f; break;
    case LotType::Firehouse:      fw = 30.0f; fd = 24.0f; setback = 5.0f; break;
    case LotType::Bank:           fw = 28.0f; fd = 22.0f; setback = 5.0f; break;
    case LotType::AutoShop:       fw = 30.0f; fd = 24.0f; setback = 5.0f; break;
    case LotType::Hotel:          fw = 32.0f; fd = 26.0f; setback = 6.0f; break;
    case LotType::Motel:          fw = 32.0f; fd = 30.0f; setback = 8.0f; break;
    case LotType::Retail:         fw = 24.0f; fd = 25.0f; setback = 4.0f; break;
    case LotType::Rowhouses:      fw = 27.0f; fd = 20.0f; setback = 4.0f; break;
    case LotType::Warehouse:      fw = 38.0f; fd = 28.0f; setback = 6.0f; break;
    case LotType::Park:           fw = 40.0f; fd = 34.0f; setback = 4.0f; break;
    case LotType::Plaza:          fw = 30.0f; fd = 26.0f; setback = 4.0f; break;
  }
  // centre the lot in the parcel: frontage runs along the road, depth away from it.
  const glm::quat rq = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::vec3 away = rq * glm::vec3(0.0f, 0.0f, -1.0f); // rear of the lot (front faces the road)
  const glm::vec3 centre = glm::vec3(x, 0.0f, z) + away * (fd * 0.5f);
  const float terrainPad = (type == LotType::Park || type == LotType::Plaza) ? 4.0f : 2.0f;
  if (!B.terrainFlat(centre.x, centre.z, yaw, fw, fd, 3.2f + terrainPad)) return false;
  if (!B.rectFree(centre.x, centre.z, yaw, fw, fd, 1.2f)) return false;
  const float gy = B.groundAt(centre.x, centre.z);
  const glm::vec3 o(centre.x, gy, centre.z);
  switch (type) {
    case LotType::GasStation:    buildGasStation(B, centre.x, centre.z, yaw, seed); break;
    case LotType::DriveThru:     buildDriveThru(B, centre.x, centre.z, yaw, seed); break;
    case LotType::Construction:  buildConstructionSite(B, centre.x, centre.z, yaw, seed); break;
    case LotType::ParkingGarage: buildParkingGarage(B, centre.x, centre.z, yaw, seed); break;
    case LotType::TaxiDepot:     buildTaxiDepot(B, centre.x, centre.z, yaw, seed); break;
    case LotType::Firehouse:     buildFirehouse(B, centre.x, centre.z, yaw, seed); break;
    case LotType::Bank:          buildDriveUpBank(B, centre.x, centre.z, yaw, seed); break;
    case LotType::AutoShop:      buildAutoShopAndCarWash(B, centre.x, centre.z, yaw, seed); break;
    case LotType::Hotel:         buildHotel(B, centre.x, centre.z, yaw, seed, false); break;
    case LotType::Motel:         buildHotel(B, centre.x, centre.z, yaw, seed, true); break;
    case LotType::Retail:        buildRetailStrip(B, centre.x, centre.z, yaw, seed, 3 + static_cast<int>(seed % 2u), true); break;
    case LotType::Rowhouses:     buildRowhouses(B, centre.x, centre.z, yaw, seed, 4); break;
    case LotType::Warehouse:     buildWarehouse(B, centre.x, centre.z, yaw, seed); break;
    case LotType::Park:          buildUrbanPark(B, centre.x, centre.z, yaw, fw, fd, seed, districtAt(centre.x, centre.z), parkName(seed)); break;
    case LotType::Plaza:         buildUrbanPlaza(B, centre.x, centre.z, yaw, fw, fd, seed); break;
  }
  (void)o;
  (void)setback;
  B.markMassRect(centre.x, centre.z, yaw, fw + 2.0f, fd + 2.0f);
  return true;
}

} // namespace


// ---------------------------------------------------------------------------
// Suburban fabric: detached houses with pitched roofs, garages, picket fences,
// driveways and planted front gardens. The outlying districts were bare lawn;
// this fills them the way real sprawl is built, plot by plot.
// ---------------------------------------------------------------------------
void buildSuburbanHouse(Builder& B, float x, float z, float yaw, uint32_t seed, District d) {
  const float g = B.groundAt(x, z);
  const float h1 = hashf(seed), h2 = hashf(seed * 7u + 13u), h3 = hashf(seed * 31u + 5u);
  const float w = 8.5f + 3.2f * h1;              // body width (local X)
  const float dd = 8.0f + 2.6f * h2;             // body depth (local Z)
  const int storeys = (h3 > 0.42f) ? 2 : 1;
  const float floorH = 2.95f;
  const float h = 0.35f + floorH * static_cast<float>(storeys);

  // palettes: warm siding, shingle roofs — never white boxes
  const Mat sidingChoices[6] = {
    matHex(0xd9cfbe, 0.86f, 0.02f, 5), matHex(0x9fb4c4, 0.84f, 0.03f, 5),
    matHex(0xc9b18f, 0.87f, 0.02f, 5), matHex(0xb7c9a8, 0.86f, 0.02f, 5),
    matHex(0xd6b7a6, 0.85f, 0.02f, 5), matHex(0x8f9aa3, 0.84f, 0.04f, 5)};
  const Mat roofChoices[4] = {
    matHex(0x3b3f45, 0.90f, 0.03f, 4), matHex(0x5a3a2e, 0.90f, 0.03f, 4),
    matHex(0x44484d, 0.90f, 0.03f, 4), matHex(0x2f3338, 0.90f, 0.03f, 4)};
  const Mat siding = sidingChoices[static_cast<size_t>(h1 * 5.99f)];
  const Mat roof = roofChoices[static_cast<size_t>(h2 * 3.99f)];
  const Mat trim = matHex(0xf0ece2, 0.80f, 0.02f, 5);
  const glm::vec3 o(x, g, z);

  // lot ground: mown lawn + kerbed edge, so the plot reads as private land
  const float lawnY = 0.018f + 0.006f * hashf(seed * 9u);
  B.lbox(o, yaw, 0.0f, lawnY, -1.4f, w + 8.6f, 0.04f, dd + 13.0f, kGrass);
  if (hashf(seed * 3u) > 0.4f) {
    B.lbox(o, yaw, 0.0f, lawnY + 0.005f, -1.4f, w + 7.4f, 0.04f, dd + 11.6f, kGrassDeep);
  }

  // foundation skirt + body
  B.lbox(o, yaw, 0.0f, 0.16f, 0.0f, w + 0.5f, 0.32f, dd + 0.5f, kConcreteDk);
  B.lbox(o, yaw, 0.0f, 0.35f + h * 0.5f, 0.0f, w, h, dd, siding);
  // corner boards
  for (int sx = -1; sx <= 1; sx += 2) {
    for (int sz = -1; sz <= 1; sz += 2) {
      B.lbox(o, yaw, static_cast<float>(sx) * (w * 0.5f - 0.06f), 0.35f + h * 0.5f,
             static_cast<float>(sz) * (dd * 0.5f - 0.06f), 0.22f, h, 0.22f, trim);
    }
  }
  // floor band between storeys
  if (storeys == 2) {
    B.lbox(o, yaw, 0.0f, 0.35f + floorH, 0.0f, w + 0.18f, 0.16f, dd + 0.18f, trim);
  }

  // gable roof: two pitched slabs meeting at a ridge along local X
  const float rise = 1.70f + 1.10f * h2;
  const float overhang = 0.55f;
  const float halfD = dd * 0.5f + overhang;
  const float slope = std::sqrt(halfD * halfD + rise * rise);
  const float pitch = std::atan2(rise, halfD);
  const float eaveY = 0.35f + h + 0.10f;
  const float ridgeY = eaveY + rise;
  B.W.addMapBuilding(o,w,eaveY,dd,yaw,rise);
  for (int side = -1; side <= 1; side += 2) {
    const float midZ = static_cast<float>(side) * halfD * 0.5f;
    const float midY = eaveY + rise * 0.5f;
    B.ltilt(o, yaw, 0.0f, midY, midZ, w + 2.0f * overhang, 0.22f, slope, roof,
            static_cast<float>(side) * pitch);
  }
  // gable end walls (triangular prism approximated by stepped slabs)
  // 4 fat steps read as a single dark diagonal band slapped across the facade, so the triangle is
  // stepped finely enough to resolve as a slope from the street.
  constexpr int kGableSteps = 18;
  for (int sx = -1; sx <= 1; sx += 2) {
    for (int k = 0; k < kGableSteps; ++k) {
      const float t0 = static_cast<float>(k) / static_cast<float>(kGableSteps);
      const float t1 = static_cast<float>(k + 1) / static_cast<float>(kGableSteps);
      const float segH = rise / static_cast<float>(kGableSteps);
      const float segD = dd * (1.0f - 0.5f * (t0 + t1)) + 0.05f;
      if (segD < 0.10f) continue;
      B.lbox(o, yaw, static_cast<float>(sx) * (w * 0.5f - 0.12f),
             eaveY + segH * (static_cast<float>(k) + 0.5f), 0.0f,
             0.24f, segH * 1.04f, segD, siding);
    }
  }
  B.lbox(o, yaw, 0.0f, ridgeY + 0.06f, 0.0f, w + 2.0f * overhang, 0.14f, 0.30f, matShade(roof, 0.86f));
  // chimney
  const float chX = (h1 > 0.5f ? 1.0f : -1.0f) * (w * 0.32f);
  B.lbox(o, yaw, chX, ridgeY + 0.55f, dd * 0.18f, 0.62f, 1.90f, 0.62f, kBrick);
  B.lbox(o, yaw, chX, ridgeY + 1.52f, dd * 0.18f, 0.78f, 0.14f, 0.78f, kConcreteDk);

  // garage wing on one side, with a ribbed door facing the street
  const float gw = 5.4f, gd = dd * 0.82f, gh = 3.05f;
  const float gx = (h3 > 0.5f ? 1.0f : -1.0f) * (w * 0.5f + gw * 0.5f - 0.05f);
  const auto garageOffset = glm::angleAxis(yaw,glm::vec3(0,1,0)) * glm::vec3(gx,0,.35f);
  B.W.addMapBuilding(o+garageOffset,gw,gh+.5f,gd,yaw);
  B.lbox(o, yaw, gx, 0.35f + gh * 0.5f, 0.35f, gw, gh, gd, siding);
  B.lbox(o, yaw, gx, 0.35f + gh + 0.16f, 0.35f, gw + 0.5f, 0.30f, gd + 0.5f, matShade(roof, 1.05f));
  B.lbox(o, yaw, gx, 0.35f + 1.25f, 0.35f + gd * 0.5f + 0.02f, gw - 0.9f, 2.25f, 0.10f, kGalv);
  for (int r = 0; r < 6; ++r) {
    B.lbox(o, yaw, gx, 0.50f + 0.34f * static_cast<float>(r), 0.35f + gd * 0.5f + 0.08f, gw - 1.0f, 0.05f, 0.06f,
           matShade(kGalv, 0.72f));
  }

  // windows: dark glass, white surrounds, shutters where the style fits
  auto window2 = [&](float lx, float ly, float lz, float ww, float wh, bool shutters) {
    B.lbox(o, yaw, lx, ly, lz, ww, wh, 0.10f, kGlass);
    B.lbox(o, yaw, lx, ly + wh * 0.5f + 0.08f, lz, ww + 0.22f, 0.16f, 0.20f, trim);
    B.lbox(o, yaw, lx, ly - wh * 0.5f - 0.07f, lz, ww + 0.30f, 0.14f, 0.26f, trim);
    for (int sx = -1; sx <= 1; sx += 2) {
      B.lbox(o, yaw, lx + static_cast<float>(sx) * (ww * 0.5f + 0.09f), ly, lz, 0.16f, wh, 0.16f, trim);
      if (shutters) {
        B.lbox(o, yaw, lx + static_cast<float>(sx) * (ww * 0.5f + 0.30f), ly, lz - 0.04f, 0.30f, wh, 0.09f,
               matShade(siding, 0.78f));
      }
    }
    // muntin bars
    B.lbox(o, yaw, lx, ly, lz + 0.03f, ww, 0.05f, 0.05f, trim);
    B.lbox(o, yaw, lx, ly, lz + 0.03f, 0.05f, wh, 0.05f, trim);
  };
  const bool shutters = hashf(seed * 5u) > 0.45f;
  const int bayCols = (w > 10.0f) ? 3 : 2;
  for (int st = 0; st < storeys; ++st) {
    const float ly = 0.35f + static_cast<float>(st) * floorH + 1.55f;
    for (int b = 0; b < bayCols; ++b) {
      const float lx = (static_cast<float>(b) - static_cast<float>(bayCols - 1) * 0.5f) * (w / static_cast<float>(bayCols + 1) + 1.0f);
      window2(lx, ly, dd * 0.5f + 0.03f, 1.25f, 1.45f, shutters);
      window2(lx * 0.85f, ly, -dd * 0.5f - 0.03f, 1.10f, 1.35f, shutters);
    }
    // side elevations get fewer, smaller openings
    window2(w * 0.5f + 0.03f, ly, 0.0f, 0.09f, 1.20f, false);
    window2(-w * 0.5f - 0.03f, ly, 0.0f, 0.09f, 1.20f, false);
  }

  // front door, steps and porch canopy
  const float dx = -gx * 0.55f;
  B.lbox(o, yaw, dx, 0.35f + 1.05f, dd * 0.5f + 0.03f, 1.10f, 2.10f, 0.14f, matHex(0x53332a, 0.72f, 0.03f, 5));
  B.lbox(o, yaw, dx, 0.35f + 2.20f, dd * 0.5f + 0.06f, 1.45f, 0.16f, 0.26f, trim);
  B.lbox(o, yaw, dx, 0.22f, dd * 0.5f + 0.55f, 1.75f, 0.44f, 0.85f, kConcrete);
  B.lbox(o, yaw, dx, 0.05f, dd * 0.5f + 1.05f, 1.90f, 0.22f, 0.60f, kConcrete);
  B.lbox(o, yaw, dx, 2.62f, dd * 0.5f + 0.80f, 2.60f, 0.16f, 1.50f, roof);
  for (int px2 = -1; px2 <= 1; px2 += 2) {
    B.lbox(o, yaw, dx + static_cast<float>(px2) * 1.10f, 1.45f, dd * 0.5f + 1.35f, 0.14f, 2.30f, 0.14f, trim);
  }

  // driveway from the garage to the kerb, in asphalt with a concrete apron
  B.lbox(o, yaw, gx, 0.03f, gd * 0.5f + 5.4f, gw - 1.0f, 0.07f, 10.6f, kAsphalt);
  B.lbox(o, yaw, gx, 0.035f, gd * 0.5f + 0.55f, gw + 0.4f, 0.08f, 1.30f, kConcrete);
  // front path in pavers
  B.lbox(o, yaw, dx, 0.03f, dd * 0.5f + 4.2f, 1.30f, 0.06f, 7.4f, kPavers);

  // picket fence along the front boundary, with a gap for the path
  const float fenceZ = dd * 0.5f + 9.2f;
  for (float lx = -(w * 0.5f + 3.6f); lx <= (w * 0.5f + 3.6f); lx += 0.34f) {
    if (std::fabs(lx - dx) < 1.05f) continue;
    if (hashf(seed + static_cast<uint32_t>(lx * 53.0f + 900.0f)) < 0.06f) continue;   // weather-beaten gaps
    B.lbox(o, yaw, lx, 0.60f, fenceZ, 0.11f, 1.05f, 0.06f, trim);
  }
  B.lbox(o, yaw, 0.0f, 0.94f, fenceZ, w + 7.2f, 0.09f, 0.10f, trim);
  B.lbox(o, yaw, 0.0f, 0.46f, fenceZ, w + 7.2f, 0.09f, 0.10f, trim);
  // shrub row against the facade
  for (int b = -1; b <= 1; b += 2) {
    B.lbox(o, yaw, static_cast<float>(b) * (w * 0.5f - 0.9f), 0.55f, dd * 0.5f + 0.55f, 1.60f, 0.70f, 0.80f, kHedge);
  }

  // mailbox on a post at the kerb
  const float mbX = dx + 1.9f;
  B.lbox(o, yaw, mbX, 0.62f, fenceZ + 0.35f, 0.10f, 1.24f, 0.10f, kWhite);
  B.lbox(o, yaw, mbX, 1.34f, fenceZ + 0.35f, 0.30f, 0.28f, 0.46f, kSteel);

  B.markRect(x, z, yaw, w + gw + 3.0f, dd + 2.0f);
  B.markMassRect(x, z, yaw, w + gw, dd);
}

void buildRealUrbanArchitecture(WorldData& world) {
  if (world.chunks.empty() || world.roads.empty()) return;
  Builder B(world);
  constexpr float walkBack = 3.30f;   // sidewalk width used by the frontage pass
  UrbanArchitectureStats& st = world.urbanStats;
  st = UrbanArchitectureStats{};

  // --- 1. Every street gets a name ---------------------------------------
  const char* rampNames[4] = { "Crosstown Connector Ramp", "Civic Center Off-Ramp",
                               "Seaport Freight On-Ramp", "Terminal Interchange Ramp" };
  for (size_t i = 0; i < world.roads.size(); ++i) {
    auto& r = world.roads[i];
    if (r.name.empty()) {
      if (r.tier == "ramp") r.name = rampNames[i % 4u];
      else r.name = "Westgate Service Road " + std::to_string(i + 1);
    }
  }

  // --- 2. Occupancy seed from existing authored geometry ------------------
  for (const auto& ch : world.chunks) {
    for (const auto& b : ch.nearBoxes) {
      if (b.family == 3 || b.family == 8) continue;
      if (b.hy < 0.32f) continue;
      if (b.hy < 0.75f && (b.hx < 2.2f || b.hz < 2.2f)) continue; // kerbs, sills, rails
      const float ex = std::fabs(b.hx) + std::fabs(b.hz) * 0.35f;
      const float ez = std::fabs(b.hz) + std::fabs(b.hx) * 0.35f;
      B.markRect(b.cx, b.cz, 0.0f, ex * 2.0f, ez * 2.0f);
      if (b.hy >= 2.5f && std::fabs(b.hx) * std::fabs(b.hz) >= 6.0f) {
        B.markMassRect(b.cx, b.cz, 0.0f, ex * 2.0f, ez * 2.0f);
      }
    }
    for (const auto& b : ch.lodBoxes) {
      if (b.family == 3) continue;
      B.markRect(b.cx, b.cz, 0.0f, b.hx * 2.0f, b.hz * 2.0f);
    }
  }
  for (const auto& gb : world.grammarBuildings) {
    B.markRect(gb.pos.x, gb.pos.z, gb.yaw, gb.w + 1.0f, gb.d + 1.0f);
    B.markMassRect(gb.pos.x, gb.pos.z, gb.yaw, gb.w + 2.0f, gb.d + 2.0f);
  }
  for (const auto& kd : world.kitDetails) {
    B.markRect(kd.pos.x, kd.pos.z, kd.yaw, kd.w, kd.d);
    B.markMassRect(kd.pos.x, kd.pos.z, kd.yaw, kd.w, kd.d);
  }
  for (const auto& g : world.glbPlacements) B.markCircle(g.pos.x, g.pos.z, std::max(2.0f, g.fitMaxWdh.x * 0.5f));
  for (const auto& t : world.teleports) B.markCircle(t.pos.x, t.pos.z, 8.0f);
  for (const auto& p : world.props) {
    if (p.proto == "oak_tree" || p.proto == "pine_tree" || p.proto == "palm_tree") B.markCircle(p.pos.x, p.pos.z, 2.4f);
  }
  B.markCircle(world.spawnPos.x, world.spawnPos.z, 26.0f);
  B.markCircle(world.fightPitPos.x, world.fightPitPos.z, 40.0f);
  // Roads: keep carriageways, shoulders and sidewalks buildable-free.
  for (const auto& seg : world.roads) {
    for (size_t i = 0; i + 1 < seg.samples.size(); ++i) {
      const auto& a = seg.samples[i];
      const auto& b = seg.samples[i + 1];
      const float dx = b.pos.x - a.pos.x, dz = b.pos.z - a.pos.z;
      const float len = std::hypot(dx, dz);
      if (len < 0.2f) continue;
      const int steps = std::max(1, static_cast<int>(len / 5.0f));
      const float mYaw = std::atan2(dx, dz);
      for (int k = 0; k < steps; ++k) {
        const float t = (static_cast<float>(k) + 0.5f) / static_cast<float>(steps);
        B.markRect(a.pos.x + dx * t, a.pos.z + dz * t, mYaw, seg.width + 7.0f, len / static_cast<float>(steps) + 1.0f);
        B.markMassRect(a.pos.x + dx * t, a.pos.z + dz * t, mYaw, seg.width + 7.0f, len / static_cast<float>(steps) + 1.0f);
      }
    }
  }
  // Protect the open-sky stealth clearings used by the gameplay tests.
  for (float gx = -420.0f; gx <= 420.0f; gx += 68.0f) {
    for (float gz = -420.0f; gz <= 420.0f; gz += 68.0f) {
      if (glm::distance(glm::vec2(gx, gz), glm::vec2(world.spawnPos.x, world.spawnPos.z)) < 200.0f) continue;
      float bestRoad = 1e9f;
      for (const auto& seg : world.roads) {
        for (const auto& s : seg.samples) {
          const float d2 = (s.pos.x - gx) * (s.pos.x - gx) + (s.pos.z - gz) * (s.pos.z - gz);
          bestRoad = std::min(bestRoad, d2);
        }
      }
      if (bestRoad > 30.0f * 30.0f) B.markSoftCircle(gx, gz, 20.0f);
    }
  }

  // --- 3. Intersections: signals, blades, crossings -----------------------
  std::vector<XNode> xs = findIntersections(world, 64);
  world.streetSignalNodes.clear();
  // Not every crossing deserves a signal head: freeway ramps are YIELD/STOP
  // controlled and quiet residential cross-streets are all-way STOP junctions.
  // Those are left out of the signal registry so section 6 can post STOP signs there.
  std::vector<XNode> xsSig;
  xsSig.reserve(xs.size());
  for (size_t i = 0; i < xs.size(); ++i) {
    const auto& rA = world.roads[xs[i].ia];
    const auto& rB = world.roads[xs[i].ib];
    const bool rampX = (rA.tier == "ramp" || rB.tier == "ramp");
    const bool majorX = (rA.tier == "arterial" || rB.tier == "arterial" ||
                         rA.tier == "freeway" || rB.tier == "freeway");
    const bool wideX = (xs[i].wA >= 12.0f && xs[i].wB >= 12.0f);
    const bool freewayX2 = (rA.tier == "freeway" && rB.tier == "freeway");
    if (rampX) continue;          // ramp terminals are YIELD/STOP controlled
    if (freewayX2) continue;      // freeway-to-freeway merges carry no control device
    if (!majorX && !wideX) continue;
    StreetSignalNode n;
    n.pos = glm::vec3(xs[i].x, world.heightfield.sampleHeight(xs[i].x, xs[i].z), xs[i].z);
    n.yawA = xs[i].yawA;
    n.yawB = xs[i].yawB;
    n.widthA = xs[i].wA;
    n.widthB = xs[i].wB;
    n.phaseOffset = static_cast<int32_t>(xsSig.size() % 4u);
    world.streetSignalNodes.push_back(n);
    xsSig.push_back(xs[i]);
  }

  const float spawnX = world.spawnPos.x;
  const float spawnZ = world.spawnPos.z;
  for (size_t i = 0; i < xsSig.size(); ++i) {
    const StreetSignalNode& n = world.streetSignalNodes[i];
    const float distSpawn = std::hypot(n.pos.x - spawnX, n.pos.z - spawnZ);
    const bool detail = distSpawn < 620.0f;
    const auto& rA = world.roads[xsSig[i].ia];
    const auto& rB = world.roads[xsSig[i].ib];
    const bool freewayX = (rA.tier == "freeway" || rB.tier == "freeway");

    // 3a. Cantilevered mast arms on all four approaches
    for (int axis = 0; axis < 2; ++axis) {
      for (int sgn = 0; sgn < 2; ++sgn) {
        if (freewayX) break;
        const MastFrame f = approachMast(n, axis, sgn == 0);
        B.markCircle(f.x, f.z, 0.9f);
        addSignalMast(B, f.x, f.z, f.faceYaw, f.armLen, false);
        ++st.signalGantryCount;
      }
    }

    // 3b. Street-name blades on the near corners
    {
      const float cornerOff = std::max(n.widthA, n.widthB) * 0.5f + 3.4f;
      const glm::vec2 dA(std::sin(n.yawA), std::cos(n.yawA));
      const glm::vec2 dB(std::sin(n.yawB), std::cos(n.yawB));
      for (int c = 0; c < 2; ++c) {
        const float sx = (c == 0) ? 1.0f : -1.0f;
        const float px = n.pos.x + (dA.x + dB.x * sx) * cornerOff * 0.72f;
        const float pz = n.pos.z + (dA.y + dB.y * sx) * cornerOff * 0.72f;
        const float gy = world.heightfield.sampleHeight(px, pz);
        if (gy < 1.9f) continue;
        addStreetNamePost(B, px, pz, n.yawA, rA.name.c_str(), n.yawB, rB.name.c_str());
        st.streetNameSignCount += 2;
      }
      if (detail) {
          // 3c. Crosswalk zebra bars + stop bars on each approach
          for (int axis = 0; axis < 2; ++axis) {
            const float yaw = (axis == 0) ? n.yawA : n.yawB;
            const float wOwn = (axis == 0) ? n.widthA : n.widthB;
            const float wCross = (axis == 0) ? n.widthB : n.widthA;
            const glm::vec2 d(std::sin(yaw), std::cos(yaw));
            const glm::vec2 p(-d.y, d.x);
            for (int dir = 0; dir < 2; ++dir) {
              const float s = (dir == 0) ? 1.0f : -1.0f;
              const float cxp = n.pos.x + d.x * s * (wCross * 0.5f + 4.2f);
              const float czp = n.pos.z + d.y * s * (wCross * 0.5f + 4.2f);
              const float cy = world.heightfield.sampleHeight(cxp, czp) + 0.022f;
              const float barYaw = yaw;
              const int bars = std::max(4, static_cast<int>((wOwn - 1.0f) / 1.15f));
              for (int b2 = 0; b2 < bars; ++b2) {
                const float off = -wOwn * 0.5f + 0.7f + static_cast<float>(b2) * ((wOwn - 1.4f) / static_cast<float>(std::max(1, bars - 1)));
                B.box(cxp + p.x * off, cy, czp + p.y * off, 0.55f, 0.02f, 2.60f, barYaw, kMarkerWhite);
              }
              // stop bar
              const float sbx = n.pos.x + d.x * s * (wCross * 0.5f + 1.4f);
              const float sbz = n.pos.z + d.y * s * (wCross * 0.5f + 1.4f);
              B.box(sbx + p.x * (wOwn * 0.25f * s), cy, sbz + p.y * (wOwn * 0.25f * s),
                    0.55f, 0.02f, wOwn * 0.5f - 0.6f, barYaw, kMarkerWhite);
              // lane arrows 12 m upstream of the stop bar
              const int lanes = std::max(2, static_cast<int>(std::lround(wOwn / 3.5f)));
              for (int ln = 0; ln < lanes; ++ln) {
                const float laneOff = (static_cast<float>(ln) + 0.5f) * (wOwn / static_cast<float>(lanes)) - wOwn * 0.5f;
                const float ax = n.pos.x + d.x * s * (wCross * 0.5f + 13.0f) + p.x * laneOff;
                const float az = n.pos.z + d.y * s * (wCross * 0.5f + 13.0f) + p.y * laneOff;
                const float agy = world.heightfield.sampleHeight(ax, az);
                const glm::vec2 travelDir(d.x * s, d.y * s);
                const glm::vec2 rightV(travelDir.y, -travelDir.x);
                const float laneRightAmt = laneOff * (p.x * rightV.x + p.y * rightV.y);
                int kind = 0;
                if (laneRightAmt < -wOwn * 0.22f) kind = 2;
                else if (laneRightAmt > wOwn * 0.22f) kind = 1;
                addGroundArrow(B, ax, az, std::atan2(d.x * s, d.y * s), agy, kind);
              }
            }
          }
      }
    }
  }

  // --- 4. Roadside markings along every carriageway ----------------------
  for (const auto& seg : world.roads) {
    if (seg.samples.size() < 3) continue;
    const bool freeway = (seg.tier == "freeway");
    const bool arterial = (seg.tier == "arterial" || seg.tier == "secondary");
    const float dashStep = 2.0f;
    for (size_t i = 0; i + 1 < seg.samples.size(); ++i) {
      const auto& a = seg.samples[i];
      const auto& b = seg.samples[i + 1];
      const float len = std::hypot(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
      if (len < 0.3f) continue;
      bool nearX = false;
      for (const auto& xn : xs) {
        if ((xn.x - a.pos.x) * (xn.x - a.pos.x) + (xn.z - a.pos.z) * (xn.z - a.pos.z) < 15.0f * 15.0f) { nearX = true; break; }
      }
      if (nearX) continue;
      const bool centre = !freeway && seg.width < 18.0f;
      addRoadMarkingRun(B, a, b, seg.width, centre, arterial && seg.width >= 12.0f, true);
      (void)dashStep;
      if (freeway && (i % 6) == 0) {
        // concrete median barrier with delineator tabs
        const float yaw = std::atan2(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
        const float cy = a.pos.y;
        B.box(a.pos.x, cy + 0.45f, a.pos.z, 0.60f, 0.90f, len + 0.6f, yaw, kConcrete);
        B.box(a.pos.x, cy + 0.98f, a.pos.z, 0.34f, 0.20f, len + 0.6f, yaw, kConcreteDk);
      }
    }
  }

  auto roadDeckY = [&world](float px, float pz, float fb) -> float {
    float best = 1e9f;
    float y = fb;
    for (const auto& seg : world.roads) {
      for (const auto& smp : seg.samples) {
        const float dx = smp.pos.x - px;
        const float dz = smp.pos.z - pz;
        const float d2 = dx * dx + dz * dz;
        if (d2 < best) { best = d2; y = smp.pos.y; }
      }
    }
    return y;
  };

  // --- 4b. Intersection approaches: crosswalks, stop bars & lane arrows ---
  // Real junctions carry a marked pedestrian crossing, a stop bar behind it, and
  // per-lane arrows telling drivers which movements are allowed from that lane.
  for (const auto& xn : xs) {
    const float gy = roadDeckY(xn.x, xn.z, world.heightfield.sampleHeight(xn.x, xn.z));
    if (gy < 1.9f) continue;
    for (int axis = 0; axis < 2; ++axis) {
      const float roadYaw = (axis == 0) ? xn.yawA : xn.yawB;
      const float wOwn = (axis == 0) ? xn.wA : xn.wB;
      const float wCross = (axis == 0) ? xn.wB : xn.wA;
      if (wOwn < 9.0f) continue;
      const glm::vec2 d(std::sin(roadYaw), std::cos(roadYaw));
      const glm::vec2 right(d.y, -d.x);
      const int lanes = std::clamp(static_cast<int>(wOwn / 3.6f), 1, 4);
      const float laneW = (wOwn * 0.5f) / static_cast<float>(lanes);
      for (int sgn = 0; sgn < 2; ++sgn) {
        const float s = (sgn == 0) ? 1.0f : -1.0f;
        const glm::vec2 dir = d * s;
        const glm::vec2 rt = right * s;
        // own carriageway centre (right-hand traffic)
        const glm::vec2 laneOrigin = glm::vec2(xn.x, xn.z) + rt * (wOwn * 0.25f) - dir * (wCross * 0.5f);
        // stop bar 3.0 m behind the crossing
        const glm::vec2 barPos = laneOrigin - dir * 3.0f;
        paintStopBar(B, barPos.x, barPos.y, gy, roadYaw + (sgn == 0 ? kPi : 0.0f),
                     wOwn * 0.5f - 0.5f, 0.45f);
        // crosswalk just inside the junction mouth
        const glm::vec2 cwPos = laneOrigin - dir * 0.9f;
        paintCrosswalk(B, cwPos.x, cwPos.y, gy, roadYaw + (sgn == 0 ? kPi : 0.0f),
                       wOwn * 0.5f - 0.4f, 3.0f);
        // per-lane arrows, repeated twice so they read at speed
        const bool arterial = (wOwn >= 14.0f);
        for (int lane = 0; lane < lanes; ++lane) {
          // lane 0 = innermost (next to the centreline)
          const float inward = wOwn * 0.25f - laneW * (static_cast<float>(lane) + 0.5f);
          const glm::vec2 lp = laneOrigin - rt * inward;
          int kind = 0;
          if (arterial && lane == 0) kind = 3;                  // through + left
          else if (arterial && lane == lanes - 1 && lanes > 1) kind = 2;   // right turn
          for (int row = 0; row < 3; ++row) {
            const glm::vec2 ap = lp - dir * (6.0f + static_cast<float>(row) * 6.5f);
            paintLaneArrow(B, ap.x, ap.y, gy, roadYaw + (sgn == 0 ? kPi : 0.0f), kind);
            ++st.laneArrowCount;
          }
        }
        // pedestrian crossing warning diamond on the approach verge
        if (arterial) {
          const float px = xn.x + rt.x * (wOwn * 0.5f + 4.6f) - dir.x * (wCross * 0.5f + 26.0f);
          const float pz = xn.z + rt.y * (wOwn * 0.5f + 4.6f) - dir.y * (wCross * 0.5f + 26.0f);
          if (world.heightfield.sampleHeight(px, pz) > 1.9f) {
            addWarningDiamond(B, px, pz, std::atan2(-dir.x, -dir.y), 0);
          }
        }
      }
    }
  }

  // Road-coverage grid: lets the streetscape passes refuse to pave a sidewalk or
  // plant a median across *another* carriageway (which used to leave concrete
  // sheets slicing through junctions).
  struct RoadCoverCell { float x, z, halfW; const RoadSegmentData* seg; };
  std::unordered_map<int64_t, std::vector<RoadCoverCell>> roadCover;
  auto coverKey = [](int ix, int iz) {
    return (static_cast<int64_t>(ix) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(iz));
  };
  for (const auto& rs : world.roads) {
    const float halfW = rs.width * 0.5f;
    for (const auto& smp : rs.samples) {
      const int ix = static_cast<int>(std::floor(smp.pos.x / 8.0f));
      const int iz = static_cast<int>(std::floor(smp.pos.z / 8.0f));
      roadCover[coverKey(ix, iz)].push_back({smp.pos.x, smp.pos.z, halfW, &rs});
    }
  }
  auto onCarriageway = [&](float px, float pz, const RoadSegmentData* skip) -> bool {
    const int ix = static_cast<int>(std::floor(px / 8.0f));
    const int iz = static_cast<int>(std::floor(pz / 8.0f));
    for (int dz = -1; dz <= 1; ++dz) {
      for (int dx = -1; dx <= 1; ++dx) {
        auto it = roadCover.find(coverKey(ix + dx, iz + dz));
        if (it == roadCover.end()) continue;
        for (const auto& rc : it->second) {
          if (rc.seg == skip) continue;
          const float ddx = rc.x - px;
          const float ddz = rc.z - pz;
          if (ddx * ddx + ddz * ddz < (rc.halfW + 1.6f) * (rc.halfW + 1.6f)) return true;
        }
      }
    }
    return false;
  };

  // --- 5. Raised grass median islands, verges, lights & signs ------------
  // Kerbside parking budget: a boulevard with empty gutters reads as a diorama no matter how
  // good the facades are. Cars are cheap proxy meshes, so cap them and prioritise the core.
  int parkedCarsLeft = 460;
  int sidewalkFurniturePlaced = 0;
  const Mat curbMat = kConcrete;
  for (const auto& seg : world.roads) {
    if (seg.samples.size() < 3 || seg.isBridge) continue;
    const bool wide = seg.width >= 18.0f;
    const District dist = districtAt(seg.samples[0].pos.x, seg.samples[0].pos.z);
    const int streetlightDesign = static_cast<int>(dist);
    float sinceLight = 0.0f;
    float sinceSpeed = 0.0f;
    float sinceWarn = 0.0f;
    for (size_t i = 0; i + 3 < seg.samples.size(); ++i) {
      const auto& a = seg.samples[i];
      const auto& b = seg.samples[i + 3];
      const float dx = b.pos.x - a.pos.x;
      const float dz = b.pos.z - a.pos.z;
      const float len = std::hypot(dx, dz);
      if (len < 0.6f) continue;
      const float yaw = std::atan2(dx, dz);
      const glm::vec2 d(dx / len, dz / len);
      const glm::vec2 p(-d.y, d.x);
      if (onCarriageway(a.pos.x, a.pos.z, &seg)) continue;
      bool nearX = false;
      for (const auto& xn : xs) {
        if ((xn.x - a.pos.x) * (xn.x - a.pos.x) + (xn.z - a.pos.z) * (xn.z - a.pos.z) < 26.0f * 26.0f) { nearX = true; break; }
      }
      sinceLight += len;
      sinceSpeed += len;
      sinceWarn += len;

      if (wide && !nearX) {
        // median island: kerbed nose, grass top, hedge + boulevard tree
        const float cy = a.pos.y;
        B.box(a.pos.x, cy + 0.10f, a.pos.z, 2.70f, 0.20f, len + 0.8f, yaw, curbMat);
        B.box(a.pos.x, cy + 0.24f, a.pos.z, 2.20f, 0.14f, len + 0.8f, yaw, (i % 9 < 4) ? kGrass : kGrassDeep);
        B.box(a.pos.x, cy + 0.31f, a.pos.z, 1.90f, 0.05f, len + 0.8f, yaw, kHedge);
        ++st.medianIslandCount;
        if ((i % 9) == 0) {
          const glm::vec3 tp(a.pos.x, 0.0f, a.pos.z);
          addTree(B, tp.x, tp.z, dist, 0.95f);
        }
        // median planting: clipped shrub run along the island, flowers at the nose
        for (int mi = 0; mi < 2; ++mi) {
          const float ml = (static_cast<float>(mi) - 0.5f) * 0.55f;
          B.box(a.pos.x + p.x * ml, cy + 0.36f, a.pos.z + p.y * ml, 0.30f, 0.26f, len * 0.92f, yaw, kHedge);
        }
        if ((i % 3) == 0) {
          const float bx = a.pos.x + p.x * 0.55f;
          const float bz = a.pos.z + p.y * 0.55f;
          B.prop("bush", bx, world.heightfield.sampleHeight(bx, bz), bz, yaw, 0.8f);
        }
        if ((i % 5) == 2) {
          for (int f = 0; f < 4; ++f) {
            const float fl = (static_cast<float>(f) - 1.5f) * 0.42f;
            B.box(a.pos.x + p.y * fl, cy + 0.40f, a.pos.z - p.x * fl, 0.26f, 0.18f, 0.26f, yaw,
                  (f % 2 == 0) ? kSignYellow : matHex(0xc23f6a, 0.80f, 0.02f, 7));
          }
        }
      } else if (wide && (i % 4) == 0) {
        // yellow KEEP RIGHT bullnose at the island nose
        const float nx = a.pos.x + p.x * 1.9f;
        const float nz = a.pos.z + p.y * 1.9f;
        if (world.heightfield.sampleHeight(nx, nz) > 1.9f) {
          addKeepRightSign(B, nx, nz, yaw + kPi);
          ++st.trafficSignCount;
        }
      }

      // continuous concrete sidewalks + kerbs on both frontages (kills green voids)
      for (int side = -1; side <= 1; side += 2) {
        const float innerOff = seg.width * 0.5f + 0.10f;
        const float walkW = 3.30f;
        const float midOff = innerOff + walkW * 0.5f;
        const float wx = a.pos.x + p.x * midOff * static_cast<float>(side);
        const float wz = a.pos.z + p.y * midOff * static_cast<float>(side);
        if (world.heightfield.sampleHeight(wx, wz) < 1.9f) continue;
        if (onCarriageway(wx, wz, &seg)) continue;
        const float wy = a.pos.y;
        B.box(wx, wy + 0.045f, wz, walkW, 0.09f, len + 0.5f, yaw, kSidewalk);
        // kerb face
        B.box(a.pos.x + p.x * (innerOff - 0.06f) * static_cast<float>(side),
              wy + 0.075f, a.pos.z + p.y * (innerOff - 0.06f) * static_cast<float>(side),
              0.22f, 0.15f, len + 0.5f, yaw, kConcreteDk);
        // gutter: the strip against the kerb stays wet, dirty asphalt on every real street
        B.box(a.pos.x + p.x * (innerOff - 0.34f) * static_cast<float>(side),
              wy + 0.022f, a.pos.z + p.y * (innerOff - 0.34f) * static_cast<float>(side),
              0.40f, 0.05f, len + 0.5f, yaw, kGutter);
        // paving joints every few metres
        if ((i % 2) == 0) {
          B.box(wx, wy + 0.095f, wz, walkW - 0.3f, 0.02f, 0.09f, yaw, kConcreteDk);
        }
        // Kerbside parked cars in the parking lane, aligned with the kerb, with colour variance
        const bool coreDistrict = (dist == District::Downtown || dist == District::Midtown ||
                                   dist == District::OldQuarter || dist == District::Coastal);
        if (coreDistrict && parkedCarsLeft > 0 && (i % 3) == 1 && !nearX) {
          const float pkOff = innerOff - 1.32f;
          const float px2 = a.pos.x + p.x * pkOff * static_cast<float>(side);
          const float pz2 = a.pos.z + p.y * pkOff * static_cast<float>(side);
          // The parking lane sits on reserved roadway cells, so no occupancy test can pass here;
          // spacing comes from the sample rhythm and a hashed gap instead.
          const float gapRoll = hashf(static_cast<uint32_t>(i * 53 + side * 11 + 7));
          if (world.heightfield.sampleHeight(px2, pz2) > 1.9f && gapRoll > 0.34f) {
            static const uint32_t kCarPaint[8] = {0x9d1f24, 0x1c1f26, 0xb9bcc0, 0x2b4a7d,
                                                  0x86321f, 0x3d5c46, 0xd8d3c6, 0x6b6f76};
            const uint32_t pick = static_cast<uint32_t>(
              hashf(static_cast<uint32_t>(i * 17 + side * 5 + static_cast<int>(seg.width * 3.0f))) * 7.99f);
            const Mat body = matHex(kCarPaint[pick & 7u], 0.34f, 0.46f, 6);
            addSimpleCar(B, glm::vec3(px2, wy, pz2), 0.0f, 0.0f, 0.0f, yaw, body, false);
            B.markRect(px2, pz2, yaw, 2.15f, 4.65f);
            --parkedCarsLeft;
            ++st.kerbsideParkedCarCount;
          }
        }
        // --- sidewalk furniture -------------------------------------------
        // Kerbside cars gave the street its first sense of occupancy, but the walk itself was
        // still bare: no bins, no benches, nowhere to lock a bike. Everything sits tight to the
        // property line so the walking lane stays clear, on a hashed rotation so the same object
        // never repeats down the block.
        if (coreDistrict && (i % 7) == 5 && !nearX) {
          const float fOff = innerOff + walkW - 0.68f;
          const float fx = a.pos.x + p.x * fOff * static_cast<float>(side);
          const float fz = a.pos.z + p.y * fOff * static_cast<float>(side);
          const float fy = world.heightfield.sampleHeight(fx, fz);
          if (fy > 1.9f) {
            const uint32_t roll = static_cast<uint32_t>(
              hashf(static_cast<uint32_t>(i * 37 + side * 19 + static_cast<int>(seg.width * 5.0f))) * 6.99f);
            switch (roll % 7u) {
              case 0: {  // slatted bench facing the street
                B.box(fx, fy + 0.44f, fz, 1.78f, 0.07f, 0.48f, yaw, kWood);
                B.box(fx, fy + 0.70f, fz - 0.19f, 1.78f, 0.42f, 0.06f, yaw, kWood);
                for (int sx = -1; sx <= 1; sx += 2) {
                  B.box(fx + d.x * 0.68f * static_cast<float>(sx), fy + 0.22f,
                        fz + d.y * 0.68f * static_cast<float>(sx), 0.08f, 0.44f, 0.44f, yaw, kSteelDark);
                }
                B.markRect(fx, fz, yaw, 1.90f, 0.60f);
                ++sidewalkFurniturePlaced;
                break;
              }
              case 1: {  // municipal litter bin
                B.box(fx, fy + 0.46f, fz, 0.52f, 0.92f, 0.52f, yaw, kSteelDark);
                B.box(fx, fy + 0.95f, fz, 0.58f, 0.08f, 0.58f, yaw, kSteel);
                B.box(fx, fy + 0.10f, fz, 0.30f, 0.20f, 0.30f, yaw, kSteelDark);
                B.markRect(fx, fz, yaw, 0.70f, 0.70f);
                ++sidewalkFurniturePlaced;
                break;
              }
              case 2: {  // concrete planter with clipped shrub
                B.box(fx, fy + 0.26f, fz, 1.06f, 0.52f, 0.52f, yaw, kConcrete);
                B.box(fx, fy + 0.53f, fz, 0.94f, 0.06f, 0.42f, yaw, kWoodDark);
                B.box(fx, fy + 0.72f, fz, 0.86f, 0.36f, 0.36f, yaw, kHedge);
                B.markRect(fx, fz, yaw, 1.20f, 0.70f);
                ++sidewalkFurniturePlaced;
                break;
              }
              case 3: {  // inverted-U bike rack
                for (int sz = -1; sz <= 1; sz += 2) {
                  B.box(fx + d.x * 0.62f * static_cast<float>(sz), fy + 0.44f,
                        fz + d.y * 0.62f * static_cast<float>(sz), 0.07f, 0.88f, 0.07f, yaw, kGalv);
                }
                B.box(fx, fy + 0.86f, fz, 1.34f, 0.07f, 0.07f, yaw, kGalv);
                B.markRect(fx, fz, yaw, 1.50f, 0.40f);
                ++sidewalkFurniturePlaced;
                break;
              }
              default: {  // newspaper boxes in a row
                static const Mat kBoxPaint[3] = {matHex(0x8e2226, 0.62f, 0.08f, 2),
                                                 matHex(0x1c3d63, 0.62f, 0.08f, 2),
                                                 matHex(0x6d5a1c, 0.62f, 0.08f, 2)};
                for (int nb = 0; nb < 3; ++nb) {
                  const float bo = (static_cast<float>(nb) - 1.0f) * 0.46f;
                  B.box(fx + d.x * bo, fy + 0.52f, fz + d.y * bo, 0.42f, 1.04f, 0.42f, yaw,
                        kBoxPaint[(roll + static_cast<uint32_t>(nb)) % 3u]);
                }
                B.markRect(fx, fz, yaw, 1.50f, 0.60f);
                ++sidewalkFurniturePlaced;
                break;
              }
            }
          }
        }
        // street trees in the planting strip behind the kerb, every ~11 m
        if ((i % 4) == 1) {
          const float trOff = innerOff + walkW + 0.85f;
          const float tx = a.pos.x + p.x * trOff * static_cast<float>(side);
          const float tz = a.pos.z + p.y * trOff * static_cast<float>(side);
          if (world.heightfield.sampleHeight(tx, tz) > 1.9f &&
              B.rectFree(tx, tz, 0.0f, 1.2f, 1.2f, 0.1f)) {
            addTree(B, tx, tz, dist, 0.85f + 0.25f * hashf(static_cast<uint32_t>(i * 31 + side + 7)));
            ++st.roadsideFoliageAdded;
          }
        }
        // low shrub hedge along the property line, broken for driveways
        if ((i % 2) == 0 && dist != District::Industrial) {
          const float hx = a.pos.x + p.x * (innerOff + walkW + 2.1f) * static_cast<float>(side);
          const float hz = a.pos.z + p.y * (innerOff + walkW + 2.1f) * static_cast<float>(side);
          if (world.heightfield.sampleHeight(hx, hz) > 1.9f &&
              B.rectFree(hx, hz, yaw, 0.8f, len * 0.7f, 0.05f)) {
            B.box(hx, world.heightfield.sampleHeight(hx, hz) + 0.30f, hz, 0.80f, 0.60f, len * 0.7f, yaw, kHedge);
            ++st.roadsideFoliageAdded;
          }
        }
        // landscaped yard / forecourt behind the walk, where nothing is built
        const float yardOff = innerOff + walkW + 4.0f;
        const float yx = a.pos.x + p.x * yardOff * static_cast<float>(side);
        const float yz = a.pos.z + p.y * yardOff * static_cast<float>(side);
        if (world.heightfield.sampleHeight(yx, yz) > 1.9f &&
            B.rectFree(yx, yz, yaw, 7.0f, len + 0.4f, 0.2f)) {
          const bool pavedYard = (dist == District::Downtown || dist == District::Midtown);
          B.box(yx, world.heightfield.sampleHeight(yx, yz) + 0.03f, yz, 7.4f, 0.07f, len + 0.4f, yaw,
                pavedYard ? kPavers : kGrass);
          if (!pavedYard && (i % 3) == 0) {
            addTree(B, yx, yz, dist, 0.95f);
            ++st.roadsideFoliageAdded;
          }
        }
      }

      // streetlights: alternate sides, design by district
      if (sinceLight > 42.0f) {
        sinceLight = 0.0f;
        const int side = (static_cast<int>(i / 3) % 2 == 0) ? 1 : -1;
        const float off = seg.width * 0.5f + 4.4f;
        const float lx = a.pos.x + p.x * off * static_cast<float>(side);
        const float lz = a.pos.z + p.y * off * static_cast<float>(side);
        if (world.heightfield.sampleHeight(lx, lz) > 1.9f && B.rectFree(lx, lz, 0.0f, 1.6f, 1.6f, 0.2f)) {
          addStreetlight(B, lx, lz, yaw + (side > 0 ? kPi * 0.5f : -kPi * 0.5f), dist);
          ++st.customStreetlightCount;
          st.streetlightDesignMask |= (1u << static_cast<uint32_t>(streetlightDesign & 7));
        }
      }
      // posted speed limit plates
      if (sinceSpeed > 240.0f) {
        sinceSpeed = 0.0f;
        const int side = (static_cast<int>(i / 5) % 2 == 0) ? 1 : -1;
        const float off = seg.width * 0.5f + 4.2f;
        const float sx = a.pos.x + p.x * off * static_cast<float>(side);
        const float sz = a.pos.z + p.y * off * static_cast<float>(side);
        if (world.heightfield.sampleHeight(sx, sz) > 1.9f && B.rectFree(sx, sz, 0.0f, 1.2f, 1.2f, 0.1f)) {
          addSpeedLimitSign(B, sx, sz, yaw + (side > 0 ? kPi : 0.0f), speedLimitMph(seg.tier));
          ++st.trafficSignCount;
        }
      }
      // warning diamonds approaching intersections & on sharp bends
      if (sinceWarn > 150.0f) {
        sinceWarn = 0.0f;
        const int side = (static_cast<int>(i / 7) % 2 == 0) ? 1 : -1;
        const float off = seg.width * 0.5f + 4.2f;
        const float sx = a.pos.x + p.x * off * static_cast<float>(side);
        const float sz = a.pos.z + p.y * off * static_cast<float>(side);
        if (nearX && world.heightfield.sampleHeight(sx, sz) > 1.9f && B.rectFree(sx, sz, 0.0f, 1.2f, 1.2f, 0.1f)) {
          addWarningDiamond(B, sx, sz, yaw + (side > 0 ? kPi : 0.0f), 2);
          ++st.trafficSignCount;
        }
      }
    }

    // freeway overhead guide gantries
    if (seg.tier == "freeway" && seg.samples.size() > 20) {
      for (size_t i = 10; i + 2 < seg.samples.size(); i += 34) {
        const auto& a = seg.samples[i];
        const auto& b = seg.samples[i + 1];
        const float yaw = std::atan2(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
        const District d = districtAt(a.pos.x, a.pos.z);
        const char* dest = "DOWNTOWN";
        if (d == District::Coastal) dest = "PACIFIC COAST";
        else if (d == District::Industrial) dest = "SEAPORT";
        else if (d == District::Airport) dest = "AIRPORT";
        else if (d == District::OldQuarter) dest = "OLD QUARTER";
        else if (d == District::Hillside) dest = "FOOTHILLS";
        if (world.heightfield.sampleHeight(a.pos.x, a.pos.z) < 2.0f) continue;
        addGuideGantry(B, a.pos.x, a.pos.z, yaw, "WESTGATE BAY", dest);
        ++st.trafficSignCount;
      }
    }
  }

  // --- 6. Stop / yield / one-way signs at unsignalised junctions ---------
  std::vector<XNode> allXs = findIntersections(world, 0);
  for (const auto& xn : allXs) {
    bool signalised = false;
    for (const auto& sn : world.streetSignalNodes) {
      if ((sn.pos.x - xn.x) * (sn.pos.x - xn.x) + (sn.pos.z - xn.z) * (sn.pos.z - xn.z) < 20.0f * 20.0f) { signalised = true; break; }
    }
    if (signalised) continue;
    const auto& rA = world.roads[xn.ia];
    const auto& rB = world.roads[xn.ib];
    // minor road stops for the major road; equal-rank junctions stop on both
    const bool aMajor = (rA.tier == "arterial" || rA.tier == "freeway");
    const bool bMajor = (rB.tier == "arterial" || rB.tier == "freeway");
    for (int which = 0; which < 2; ++which) {
      const bool onA = (which == 0);
      if (aMajor && bMajor) continue;
      if (onA && aMajor) continue;
      if (!onA && bMajor) continue;
      const float yaw = onA ? xn.yawA : xn.yawB;
      const float wOwn = onA ? xn.wA : xn.wB;
      const float wCross = onA ? xn.wB : xn.wA;
      const glm::vec2 d(std::sin(yaw), std::cos(yaw));
      const glm::vec2 p(-d.y, d.x);
      for (int dir = 0; dir < 2; ++dir) {
        const float s = (dir == 0) ? 1.0f : -1.0f;
        const float sx = xn.x - d.x * s * (wCross * 0.5f + 3.2f) + p.x * (wOwn * 0.5f + 2.6f);
        const float sz = xn.z - d.y * s * (wCross * 0.5f + 3.2f) + p.y * (wOwn * 0.5f + 2.6f);
        if (world.heightfield.sampleHeight(sx, sz) < 1.9f) continue;
        const float faceYaw = std::atan2(d.x * s, d.y * s) + kPi;
        addStopSign(B, sx, sz, faceYaw);
        world.stopSignStops.push_back(glm::vec3(sx, world.heightfield.sampleHeight(sx, sz), sz));
        ++st.trafficSignCount;
      }
    }
  }
  // Yield signs & one-ways on ramps
  for (const auto& seg : world.roads) {
    if (seg.tier != "ramp" || seg.samples.size() < 6) continue;
    const auto& a = seg.samples.front();
    const auto& b = seg.samples[1];
    const float yaw = std::atan2(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
    const glm::vec2 d(std::sin(yaw), std::cos(yaw));
    const glm::vec2 p(-d.y, d.x);
    const float sx = a.pos.x + p.x * (seg.width * 0.5f + 2.4f);
    const float sz = a.pos.z + p.y * (seg.width * 0.5f + 2.4f);
    if (world.heightfield.sampleHeight(sx, sz) > 1.9f) {
      addYieldSign(B, sx, sz, yaw + kPi);
      addOneWaySign(B, sx + p.x * 1.2f, sz + p.y * 1.2f, yaw + kPi, false);
      st.trafficSignCount += 2;
    }
  }

  // --- 7. Roadside parcels: every real city building typology ------------
  struct TypePick { LotType t; int weight; };
  uint32_t placed = 0;
  const float parcelStep = 17.0f;
  for (size_t ri = 0; ri < world.roads.size() && placed < 136; ++ri) {
    const auto& seg = world.roads[ri];
    if (seg.samples.size() < 4 || seg.isBridge) continue;
    if (seg.tier == "freeway") continue;
    float acc = 0.0f;
    for (size_t i = 0; i + 1 < seg.samples.size(); ++i) {
      const auto& a = seg.samples[i];
      const auto& b = seg.samples[i + 1];
      const float len = std::hypot(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
      acc += len;
      if (acc < parcelStep) continue;
      acc = 0.0f;
      const float yaw = std::atan2(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
      const District d = districtAt(a.pos.x, a.pos.z);
      const uint32_t seed = roadSeed(seg.id) + static_cast<uint32_t>(i) * 2654435761u;
      for (int side = -1; side <= 1; side += 2) {
        if (placed >= 136) break;
        // local +Z faces the road: yaw such that front is toward the centreline
        const glm::vec2 right(std::cos(yaw), -std::sin(yaw));
        const glm::vec2 toRoad(-right.x * static_cast<float>(side), -right.y * static_cast<float>(side));
        const float faceYaw = std::atan2(toRoad.x, toRoad.y);
        // parcel frontage must clear the marked carriageway+sidewalk corridor
        const float setback = seg.width * 0.5f + 6.4f;
        const float px = a.pos.x + right.x * static_cast<float>(side) * setback;
        const float pz = a.pos.z + right.y * static_cast<float>(side) * setback;
        if (world.heightfield.sampleHeight(px, pz) < 1.9f) continue;
        // choose a type appropriate for the district
        LotType pick;
        const uint32_t r = static_cast<uint32_t>(hashf(seed + static_cast<uint32_t>(side + 2) * 977u) * 1000.0f);
        if (d == District::Industrial) {
          pick = (r < 420u) ? LotType::Warehouse : (r < 560u) ? LotType::Construction
               : (r < 700u) ? LotType::AutoShop : (r < 800u) ? LotType::ParkingGarage
               : (r < 880u) ? LotType::TaxiDepot : (r < 940u) ? LotType::GasStation : LotType::Park;
        } else if (d == District::Downtown) {
          pick = (r < 240u) ? LotType::Retail : (r < 360u) ? LotType::ParkingGarage
               : (r < 460u) ? LotType::Bank : (r < 540u) ? LotType::Hotel
               : (r < 600u) ? LotType::Plaza : (r < 660u) ? LotType::Construction
               : (r < 740u) ? LotType::Rowhouses : (r < 800u) ? LotType::Park
               : (r < 870u) ? LotType::DriveThru : (r < 930u) ? LotType::AutoShop : LotType::TaxiDepot;
        } else if (d == District::Coastal) {
          pick = (r < 280u) ? LotType::Retail : (r < 400u) ? LotType::Motel
               : (r < 510u) ? LotType::DriveThru : (r < 620u) ? LotType::GasStation
               : (r < 700u) ? LotType::Park : (r < 780u) ? LotType::Plaza
               : (r < 850u) ? LotType::Rowhouses : (r < 910u) ? LotType::AutoShop : LotType::ParkingGarage;
        } else if (d == District::Hillside || d == District::Suburb) {
          pick = (r < 380u) ? LotType::Rowhouses : (r < 520u) ? LotType::Retail
               : (r < 620u) ? LotType::Park : (r < 700u) ? LotType::GasStation
               : (r < 780u) ? LotType::Construction : (r < 860u) ? LotType::Motel : LotType::Plaza;
        } else {
          pick = (r < 220u) ? LotType::Retail : (r < 340u) ? LotType::Rowhouses
               : (r < 430u) ? LotType::Hotel : (r < 500u) ? LotType::DriveThru
               : (r < 570u) ? LotType::GasStation : (r < 640u) ? LotType::Bank
               : (r < 700u) ? LotType::Firehouse : (r < 760u) ? LotType::Park
               : (r < 820u) ? LotType::TaxiDepot : (r < 880u) ? LotType::AutoShop : LotType::Construction;
        }
        // stay clear of the stealth clearings / anchors already marked
        if (!placeParcelLot(B, world, pick, px, pz, faceYaw, seed, 0)) {
          if (!placeParcelLot(B, world, LotType::Rowhouses, px, pz, faceYaw, seed, 0)) continue;
        }
        ++placed;
        ++st.totalInfillParcels;
        switch (pick) {
          case LotType::GasStation: ++st.gasStationCount; break;
          case LotType::DriveThru: ++st.driveThruRestaurantCount; break;
          case LotType::Construction: ++st.constructionSiteCount; break;
          case LotType::ParkingGarage: ++st.parkingGarageCount; break;
          case LotType::TaxiDepot: ++st.taxiCompanyCount; break;
          case LotType::Firehouse: ++st.firehouseCount; break;
          case LotType::Bank: ++st.bankAndCivicCount; break;
          case LotType::AutoShop: ++st.autoShopAndCarWashCount; break;
          case LotType::Hotel: case LotType::Motel: ++st.hotelAndMotelCount; break;
          case LotType::Retail: ++st.commercialInfillCount; break;
          case LotType::Rowhouses: ++st.rowhouseTerraceCount; break;
          case LotType::Warehouse: ++st.industrialFacilityCount; break;
          case LotType::Park: ++st.landscapedParkCount; break;
          case LotType::Plaza: ++st.urbanPlazaAndApronCount; break;
        }
      }
    }
  }

  // --- 8. Fill remaining barren voids with parks, plazas & courts --------
  int parksLeft = 12;
  int plazasLeft = 12;
  for (float gx = -520.0f; gx <= 520.0f && (parksLeft > 0 || plazasLeft > 0); gx += 46.0f) {
    for (float gz = -520.0f; gz <= 520.0f && (parksLeft > 0 || plazasLeft > 0); gz += 46.0f) {
      const float jx = gx + (hashf(static_cast<uint32_t>(gx * 3.7f + 11.0f)) - 0.5f) * 22.0f;
      const float jz = gz + (hashf(static_cast<uint32_t>(gz * 5.3f + 29.0f)) - 0.5f) * 22.0f;
      if (world.heightfield.sampleHeight(jx, jz) < 2.4f) continue;
      const District d = districtAt(jx, jz);
      if (d == District::Hillside) continue;
      const uint32_t seed = static_cast<uint32_t>(gx * 131.0f + gz * 17.0f) ^ 0x9e3779b9u;
      if (parksLeft > 0) {
        const float yaw = (hashf(seed) > 0.5f) ? 0.0f : kPi * 0.5f;
        if (B.terrainFlat(jx, jz, yaw, 38.0f, 30.0f, 4.0f) && B.rectFree(jx, jz, yaw, 38.0f, 30.0f, 1.0f)) {
          buildUrbanPark(B, jx, jz, yaw, 40.0f, 32.0f, seed, d, parkName(seed));
          ++st.landscapedParkCount;
          --parksLeft;
          continue;
        }
      }
      if (plazasLeft > 0) {
        const float yaw = (hashf(seed * 3u) > 0.5f) ? 0.0f : kPi * 0.5f;
        if (B.terrainFlat(jx, jz, yaw, 28.0f, 24.0f, 3.6f) && B.rectFree(jx, jz, yaw, 28.0f, 24.0f, 1.0f)) {
          buildUrbanPlaza(B, jx, jz, yaw, 30.0f, 26.0f, seed);
          ++st.urbanPlazaAndApronCount;
          --plazasLeft;
        }
      }
    }
  }

  // --- 9. Tectonic detail upgrades on every authored building -----------
  for (size_t i = 0; i < world.grammarBuildings.size(); ++i) {
    const auto& gb = world.grammarBuildings[i];
    if (gb.h < 4.0f) continue;
    detailExistingBuilding(B, world, gb, static_cast<uint32_t>(i));
    ++st.grammarUpgradedCount;
    st.numberedBuildingCount += 1;
    if (gb.h >= 9.0f) { ++st.balconyAssemblyCount; }
    if (gb.h >= 11.0f) { ++st.fireEscapeBuildingCount; }
    if (gb.h >= 26.0f) { ++st.setbackTowerCount; }
  }

  // --- 10. Surface parking courts for the last open urban blocks ----------
  // Candidates are ranked by district priority and proximity to the existing
  // fabric, so the fill lands in the dense core instead of out at the map edge.
  struct LotCand { float x, z, yaw, score; };
  auto nearestBuildingGap = [&world](float px, float pz) {
    // distance to the nearest authored block, measured from its footprint edge
    float best = 1e9f;
    for (const auto& gb : world.grammarBuildings) {
      const float dx = std::max(0.0f, std::fabs(gb.pos.x - px) - gb.w * 0.5f);
      const float dz = std::max(0.0f, std::fabs(gb.pos.z - pz) - gb.d * 0.5f);
      const float d2 = dx * dx + dz * dz;
      if (d2 < best) best = d2;
    }
    return std::sqrt(best);
  };
  std::vector<LotCand> lotCands;
  for (float gx = -560.0f; gx <= 560.0f; gx += 17.0f) {
    for (float gz = -560.0f; gz <= 560.0f; gz += 17.0f) {
      const float jx = gx + (hashf(static_cast<uint32_t>(gx * 2.9f + 7.0f)) - 0.5f) * 8.0f;
      const float jz = gz + (hashf(static_cast<uint32_t>(gz * 4.1f + 19.0f)) - 0.5f) * 8.0f;
      const District d = districtAt(jx, jz);
      if (d == District::Hillside || d == District::Suburb) continue;
      if (world.heightfield.sampleHeight(jx, jz) < 2.4f) continue;
      const float dsx = jx - world.spawnPos.x;
      const float dsz = jz - world.spawnPos.z;
      if (dsx * dsx + dsz * dsz < 70.0f * 70.0f) continue;
      float roadYaw = 0.0f;
      float roadDist = 1e9f;
      for (const auto& seg : world.roads) {
        if (seg.isBridge || seg.samples.size() < 3) continue;
        for (size_t i = 0; i + 1 < seg.samples.size(); ++i) {
          const float mx = 0.5f * (seg.samples[i].pos.x + seg.samples[i + 1].pos.x);
          const float mz = 0.5f * (seg.samples[i].pos.z + seg.samples[i + 1].pos.z);
          const float dd2 = (mx - jx) * (mx - jx) + (mz - jz) * (mz - jz);
          if (dd2 < roadDist) {
            roadDist = dd2;
            roadYaw = std::atan2(seg.samples[i + 1].pos.x - seg.samples[i].pos.x,
                                 seg.samples[i + 1].pos.z - seg.samples[i].pos.z);
          }
        }
      }
      if (roadDist > 42.0f * 42.0f) continue;
      const float bldGap = nearestBuildingGap(jx, jz);
      if (bldGap > 78.0f) continue;
      const float dPri = (d == District::Downtown) ? 0.0f : (d == District::Midtown) ? 1.0f
                       : (d == District::OldQuarter) ? 2.0f : 3.0f;
      lotCands.push_back({jx, jz, roadYaw, dPri * 400.0f + bldGap});
    }
  }
  std::sort(lotCands.begin(), lotCands.end(),
            [](const LotCand& a, const LotCand& b) { return a.score < b.score; });
  int lotsLeft = 54;
  for (size_t i = 0; i < lotCands.size() && lotsLeft > 0; ++i) {
    const LotCand& c = lotCands[i];
    const District d = districtAt(c.x, c.z);
    const uint32_t seed = static_cast<uint32_t>(c.x * 131.0f + c.z * 17.0f) ^ 0x51ed270bu;
    const float w = 17.0f + 11.0f * hashf(seed);
    const float dd = 13.0f + 8.0f * hashf(seed * 7u);
    if (!B.terrainFlat(c.x, c.z, c.yaw, w, dd, 3.4f)) continue;
    if (!B.rectFreeMass(c.x, c.z, c.yaw, w, dd, 0.9f)) continue;
    buildVacantLot(B, c.x, c.z, c.yaw, w, dd, seed, d);
    ++st.surfaceParkingLotCount;
    --lotsLeft;
  }

  // --- 11. Block aprons: pave the urban ground plane around every tower --
  // Towers floating in a green sea is the tell of a half-authored city. Each
  // building gets a kerbed apron/plaza skirt that ties it to its street wall.
  auto nearestRoadGap = [&world](float px, float pz, float& halfW) {
    float best = 1e9f;
    halfW = 6.0f;
    for (const auto& seg : world.roads) {
      if (seg.samples.size() < 3) continue;
      for (const auto& smp : seg.samples) {
        const float dx = smp.pos.x - px;
        const float dz = smp.pos.z - pz;
        const float d2 = dx * dx + dz * dz;
        if (d2 < best) { best = d2; halfW = seg.width * 0.5f; }
      }
    }
    return std::sqrt(best);
  };
  for (size_t i = 0; i < world.grammarBuildings.size(); ++i) {
    const auto& gb = world.grammarBuildings[i];
    if (gb.h < 4.0f) continue;
    const District d = districtAt(gb.pos.x, gb.pos.z);
    if (d == District::Hillside || d == District::Suburb) continue;
    if (gb.pos.y < 1.9f) continue;
    const bool dense = (d == District::Downtown || d == District::Midtown || d == District::OldQuarter);
    const Mat apron = dense ? kPavers : kConcrete;
    const glm::vec3 o(gb.pos.x, gb.pos.y, gb.pos.z);
    const float w = gb.w;
    const float dd = gb.d;
    // An 11 m apron on every side made each building sit in a stone plateau; on a slope the slab
    // was also held at the building's base height, so it hung out over the falling ground as a
    // thin floating plate. Real aprons are a couple of metres, and they follow the ground.
    const float band = dense ? 4.6f : 3.6f;
    // front / back bands run the full width; side bands run only the depth so
    // the four slabs never share a coplanar face (no z-fighting at the corners)
    // Test the band at three stations along its length: a single centre probe
    // lets a long skirt reach across a road that converges further down the block.
    const float cosY = std::cos(gb.yaw);
    const float sinY = std::sin(gb.yaw);
    auto bandClear = [&](float lx, float lz, float halfLen, float halfPerp) -> bool {
      for (int k = -1; k <= 1; ++k) {
        const float ox = lx + static_cast<float>(k) * halfLen * 0.92f;
        const float px = o.x + cosY * ox + sinY * lz;
        const float pz = o.z - sinY * ox + cosY * lz;
        float roadHalf = 6.0f;
        const float gap = nearestRoadGap(px, pz, roadHalf);
        if (gap < roadHalf + halfPerp + 1.2f) return false;
      }
      return true;
    };
    const float halfLenFB = (w + band * 2.0f) * 0.5f - band * 0.5f;
    const float halfLenLR = dd * 0.5f - band * 0.5f;
    // Slabs are cut into short segments, each dropped onto the ground it covers, and segments whose
    // ground has fallen away from the building base are skipped. Flat lots get a flush apron; a
    // hillside no longer gets a paper-thin plate cantilevered out over the slope.
    const float cosYaw = std::cos(gb.yaw);
    const float sinYaw = std::sin(gb.yaw);
    auto apronRun = [&](bool alongZ, float lx0, float lz0, float len, float bandW, bool kerb) {
      const int segs = std::max(1, static_cast<int>(std::ceil(len / 3.0f)));
      const float segLen = len / static_cast<float>(segs);
      for (int si = 0; si < segs; ++si) {
        const float u = -len * 0.5f + segLen * (static_cast<float>(si) + 0.5f);
        const float lx = alongZ ? lx0 : u;
        const float lz = alongZ ? u : lz0;
        const float wx = o.x + cosYaw * lx + sinYaw * lz;
        const float wz = o.z - sinYaw * lx + cosYaw * lz;
        const float gy = world.heightfield.sampleHeight(wx, wz);
        if (std::fabs(gy - gb.pos.y) > 1.35f) continue;
        const glm::vec3 segO(o.x, gy, o.z);
        if (alongZ) {
          B.lbox(segO, gb.yaw, lx, 0.045f, lz, bandW, 0.09f, segLen + 0.06f, apron);
        } else {
          B.lbox(segO, gb.yaw, lx, 0.045f, lz, segLen + 0.06f, 0.09f, bandW, apron);
        }
        if (kerb) {
          const float kSign = (lz0 >= 0.0f) ? 1.0f : -1.0f;
          const float kOff = lz0 + kSign * (bandW * 0.5f);
          B.lbox(segO, gb.yaw, lx, 0.10f, kOff, segLen + 0.06f, 0.14f, 0.20f, kConcreteDk);
        }
      }
    };
    for (int fb = 0; fb < 2; ++fb) {
      const float lz = (fb == 0 ? 1.0f : -1.0f) * (dd * 0.5f + band * 0.5f - 0.30f);
      if (!bandClear(0.0f, lz, halfLenFB, band * 0.5f)) continue;
      if (onCarriageway(o.x + sinY * lz, o.z + cosY * lz, nullptr)) continue;
      apronRun(false, 0.0f, lz, w + band * 2.0f, band, true);
    }
    for (int lr = 0; lr < 2; ++lr) {
      const float lx = (lr == 0 ? 1.0f : -1.0f) * (w * 0.5f + band * 0.5f - 0.30f);
      if (!bandClear(lx, 0.0f, halfLenLR, band * 0.5f)) continue;
      if (onCarriageway(o.x + cosY * lx, o.z - sinY * lx, nullptr)) continue;
      apronRun(true, lx, 0.0f, dd, band, false);
    }
  }

  // --- 12. Mid-block infill: close the street wall across the dense core --
  struct BldCand { float x, z, yaw, score; };
  std::vector<BldCand> bldCands;
  for (float gx = -620.0f; gx <= 620.0f; gx += 12.0f) {
    for (float gz = -620.0f; gz <= 620.0f; gz += 12.0f) {
      const float jx = gx + (hashf(static_cast<uint32_t>(gx * 5.3f + 3.0f)) - 0.5f) * 7.0f;
      const float jz = gz + (hashf(static_cast<uint32_t>(gz * 3.1f + 23.0f)) - 0.5f) * 7.0f;
      const District d = districtAt(jx, jz);
      if (d != District::Downtown && d != District::Midtown && d != District::OldQuarter &&
          d != District::Coastal) continue;
      if (world.heightfield.sampleHeight(jx, jz) < 2.2f) continue;
      const float sdx = jx - world.spawnPos.x;
      const float sdz = jz - world.spawnPos.z;
      if (sdx * sdx + sdz * sdz < 45.0f * 45.0f) continue;
      if (std::hypot(jx - world.fightPitPos.x, jz - world.fightPitPos.z) < 55.0f) continue;
      float roadYaw = 0.0f;
      float roadDist = 1e9f;
      float roadHalf = 6.0f;
      for (const auto& seg : world.roads) {
        if (seg.isBridge || seg.samples.size() < 3) continue;
        for (size_t i = 0; i + 1 < seg.samples.size(); ++i) {
          const float mx = 0.5f * (seg.samples[i].pos.x + seg.samples[i + 1].pos.x);
          const float mz = 0.5f * (seg.samples[i].pos.z + seg.samples[i + 1].pos.z);
          const float d2 = (mx - jx) * (mx - jx) + (mz - jz) * (mz - jz);
          if (d2 < roadDist) {
            roadDist = d2;
            roadHalf = seg.width * 0.5f;
            roadYaw = std::atan2(seg.samples[i + 1].pos.x - seg.samples[i].pos.x,
                                 seg.samples[i + 1].pos.z - seg.samples[i].pos.z);
          }
        }
      }
      const float gap = std::sqrt(roadDist);
      // the whole footprint has to clear the carriageway + sidewalk corridor,
      // so measure from the building centre with its half-depth included
      if (gap < roadHalf + 13.0f || gap > 68.0f) continue;
      // target genuine holes: near existing fabric, not the empty outskirts
      const float bldGap = nearestBuildingGap(jx, jz);
      if (bldGap < 5.0f || bldGap > 60.0f) continue;
      const float dPri = (d == District::Downtown) ? 0.0f : (d == District::Midtown) ? 1.0f
                       : (d == District::OldQuarter) ? 2.0f : 3.0f;
      bldCands.push_back({jx, jz, roadYaw, dPri * 300.0f + bldGap});
    }
  }
  std::sort(bldCands.begin(), bldCands.end(),
            [](const BldCand& a, const BldCand& b) { return a.score < b.score; });
  // A core needs fabric, not landmarks: the old budget left whole block interiors empty.
  int infillLeft = 420;
  for (size_t i = 0; i < bldCands.size() && infillLeft > 0; ++i) {
    const BldCand& c = bldCands[i];
    const District d = districtAt(c.x, c.z);
    const uint32_t seed = static_cast<uint32_t>(c.x * 73.0f + c.z * 151.0f) ^ 0x2f13a7b5u;
    const float bw = 16.0f + 8.0f * hashf(seed);
    const float bd = 14.0f + 6.0f * hashf(seed * 3u);
    if (!B.terrainFlat(c.x, c.z, c.yaw, bw, bd, 3.2f)) { continue; }
    if (!B.rectFreeMass(c.x, c.z, c.yaw, bw + 2.0f, bd + 2.0f, 1.4f)) { continue; }
    buildInfillBlock(B, c.x, c.z, c.yaw, seed, d);
    ++st.commercialInfillCount;
    --infillLeft;
  }

  // --- 13. Urban ground plane: pave the last lawns inside the dense core ---
  // Grass between two downtown towers reads as a vacant lot, not a city block.
  // Every open cell close to a street becomes a paved court: concrete apron,
  // plaza pavers or asphalt service yard, chosen by hashed district tone.
  int paveLeft = 2600;
  for (float gx = -600.0f; gx <= 600.0f && paveLeft > 0; gx += 17.0f) {
    for (float gz = -600.0f; gz <= 600.0f && paveLeft > 0; gz += 17.0f) {
      const float jx = gx + (hashf(static_cast<uint32_t>(gx * 7.1f + 5.0f)) - 0.5f) * 5.0f;
      const float jz = gz + (hashf(static_cast<uint32_t>(gz * 2.7f + 31.0f)) - 0.5f) * 5.0f;
      const District d = districtAt(jx, jz);
      if (d != District::Downtown && d != District::Midtown && d != District::OldQuarter &&
          d != District::Coastal && d != District::Industrial) continue;
      const float gy = world.heightfield.sampleHeight(jx, jz);
      if (gy < 2.0f) continue;
      // stay off the carriageway, sidewalks and forecourts
      float bestRoad = 1e9f;
      float halfW = 6.0f;
      for (const auto& seg : world.roads) {
        for (const auto& smp : seg.samples) {
          const float dx = smp.pos.x - jx;
          const float dz = smp.pos.z - jz;
          const float d2 = dx * dx + dz * dz;
          if (d2 < bestRoad) { bestRoad = d2; halfW = seg.width * 0.5f; }
        }
      }
      const float gap = std::sqrt(bestRoad);
      const uint32_t seed = static_cast<uint32_t>(gx * 37.0f + gz * 91.0f) ^ 0x7ac31f29u;
      const float sz = 15.0f + 4.0f * hashf(seed);
      // clearance is measured from the slab centre, so the slab's own half-diagonal
      // has to be included or the paving reaches out over the asphalt
      if (gap < halfW + 3.2f + sz * 0.72f || gap > 54.0f) continue;
      const float yawP = (hashf(seed * 3u) > 0.5f) ? 0.0f : kPi * 0.5f;
      if (!B.terrainFlat(jx, jz, yawP, sz, sz, 2.2f)) continue;
      if (!B.rectFreeMass(jx, jz, yawP, sz, sz, 0.4f)) continue;
      const float r = hashf(seed * 11u);
      const Mat surf = (r < 0.50f) ? kYardAsphalt : (r < 0.82f) ? kYardConcrete : kYardPavers;
      B.box(jx, gy + 0.035f, jz, sz, 0.07f, sz, yawP, surf);
      // joint/kerb line so neighbouring cells read as separate parcels
      if (hashf(seed * 13u) > 0.45f) {
        B.box(jx, gy + 0.09f, jz + sz * 0.5f - 0.16f, sz, 0.12f, 0.22f, yawP, kConcreteDk);
      }
      B.markRect(jx, jz, yawP, sz, sz);
      ++st.urbanPlazaAndApronCount;
      --paveLeft;
    }
  }

  // --- 14. Suburban fabric: fill the outlying districts with real houses ----
  // Districts beyond the core were bare mown lawn. Real sprawl is plot after
  // plot along every residential street: picket fences, pitched roofs, garages,
  // driveways, front paths and street trees.
  {
    int housesLeft = 760;
    int dbgSubTry = 0, dbgSubSkip = 0, dbgSubDist = 0, dbgSubWater = 0, dbgSubSlope = 0,
        dbgSubFlat = 0, dbgSubOcc = 0, dbgSubMass = 0;
    for (size_t ri = 0; ri < world.roads.size() && housesLeft > 0; ++ri) {
      const auto& seg = world.roads[ri];
      if (seg.samples.size() < 4 || seg.isBridge || seg.tier == "freeway") continue;
      float acc = 0.0f;
      for (size_t i = 0; i + 1 < seg.samples.size() && housesLeft > 0; ++i) {
        const auto& a = seg.samples[i];
        const auto& b = seg.samples[i + 1];
        const float segLen = std::hypot(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
        acc += segLen;
        if (acc < 23.0f) continue;
        acc = 0.0f;
        const District sd = districtAt(a.pos.x, a.pos.z);
        if (sd != District::Suburb && sd != District::Hillside && sd != District::Airport &&
            sd != District::Midtown) continue;
        const float yaw = std::atan2(b.pos.x - a.pos.x, b.pos.z - a.pos.z);
        const glm::vec2 right(std::cos(yaw), -std::sin(yaw));
        const glm::vec2 fwd((b.pos.x - a.pos.x) / std::max(0.001f, segLen),
                            (b.pos.z - a.pos.z) / std::max(0.001f, segLen));
        // two rows of lots per frontage: a street-facing row and a back row
        for (int row = 0; row < 2; ++row) {
          if (housesLeft <= 0) break;
          const float setback = seg.width * 0.5f + (row == 0 ? 19.5f : (row == 1 ? 41.0f : 63.0f));
          for (int side = -1; side <= 1; side += 2) {
            if (housesLeft <= 0) break;
            const uint32_t seed = roadSeed(seg.id) + static_cast<uint32_t>(i) * 2654435761u +
                                  static_cast<uint32_t>(row * 7 + side + 3) * 40503u;
            ++dbgSubTry;
            if (hashf(seed) < 0.18f) { ++dbgSubSkip; continue; }   // not every lot is built
            const float jitter = (hashf(seed * 3u) - 0.5f) * 6.0f;
            const float faceYaw = std::atan2(right.x * static_cast<float>(-side), right.y * static_cast<float>(-side));
            const float baseX = a.pos.x + right.x * static_cast<float>(side) * setback + fwd.x * jitter;
            const float baseZ = a.pos.z + right.y * static_cast<float>(side) * setback + fwd.y * jitter;
            // Nudge the lot along the street and in depth before giving up: existing
            // authored geometry leaves ragged gaps that a fixed offset always misses.
            const float nudgeAlong[5] = {0.0f, 9.0f, -9.0f, 17.0f, -17.0f};
            const float nudgeDeep[3] = {0.0f, 6.0f, -4.0f};
            float px = baseX, pz = baseZ;
            bool found = false;
            for (int na = 0; na < 5 && !found; ++na) {
              for (int nd = 0; nd < 3 && !found; ++nd) {
                px = baseX + fwd.x * nudgeAlong[na] + right.x * static_cast<float>(side) * nudgeDeep[nd];
                pz = baseZ + fwd.y * nudgeAlong[na] + right.y * static_cast<float>(side) * nudgeDeep[nd];
                const District dd2 = districtAt(px, pz);
                if (dd2 != District::Suburb && dd2 != District::Hillside && dd2 != District::Airport &&
                    dd2 != District::Midtown) continue;
                if (world.heightfield.sampleHeight(px, pz) < 2.1f) continue;
                if (world.heightfield.sampleNormal(px, pz).y < 0.95f) continue;
                if (onCarriageway(px, pz, nullptr)) continue;
                if (!B.terrainFlat(px, pz, faceYaw, 15.0f, 16.0f, 3.4f)) continue;
                // The authored occupancy grid is coarse and grossly conservative out
                // here; measure real clearance to authored blocks instead.
                if (nearestBuildingGap(px, pz) < 9.0f) continue;
                found = true;
              }
            }
            if (!found) {
              if (!B.terrainFlat(baseX, baseZ, faceYaw, 15.0f, 16.0f, 3.2f)) { ++dbgSubFlat; continue; }
              ++dbgSubOcc;
              continue;
            }
            const District d = districtAt(px, pz);
            if (d != District::Suburb && d != District::Hillside && d != District::Airport &&
                d != District::Midtown) { ++dbgSubDist; continue; }
            // front faces the street
            buildSuburbanHouse(B, px, pz, faceYaw, seed, d);
            addTree(B, px - std::sin(faceYaw) * 14.0f, pz - std::cos(faceYaw) * 14.0f, d, 0.92f);
            if (hashf(seed * 11u) > 0.55f) {
              addTree(B, px + std::cos(faceYaw) * 11.0f, pz - std::sin(faceYaw) * 11.0f, d, 0.82f);
            }
            ++st.suburbanHouseCount;
            --housesLeft;
          }
        }
      }
    }
    if (std::getenv("WESTGATE_URBAN_STATS")) {
      std::fprintf(stderr, "[suburb] try=%d skip=%d dist=%d water=%d slope=%d flat=%d occ=%d mass=%d built=%u\n",
                   dbgSubTry, dbgSubSkip, dbgSubDist, dbgSubWater, dbgSubSlope, dbgSubFlat, dbgSubOcc,
                   dbgSubMass, st.suburbanHouseCount);
    }
  }

  if (std::getenv("WESTGATE_URBAN_STATS")) {
    std::fprintf(stderr, "[street] kerbside parked cars=%u sidewalk furniture=%d\n",
                 st.kerbsideParkedCarCount, sidewalkFurniturePlaced);
  }
}

} // namespace westgate
