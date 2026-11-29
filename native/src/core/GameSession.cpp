#include "westgate/GameSession.hpp"
#include "westgate/UrbanArchitecture.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace westgate {

namespace {
float hashfStatic(uint32_t v) {
  v ^= 2747636419u;
  v *= 2654435761u;
  v ^= v >> 16;
  v *= 2654435761u;
  v ^= v >> 16;
  return static_cast<float>(v & 0xFFFFFFu) / 16777216.0f;
}
} // namespace

namespace {

float raySphereHit(const glm::vec3& orig, const glm::vec3& dir, const glm::vec3& center, float radius) {
  const glm::vec3 oc = orig - center;
  const float b = glm::dot(oc, dir);
  const float c = glm::dot(oc, oc) - radius * radius;
  const float disc = b * b - c;
  if (disc < 0.0f) return -1.0f;
  const float t = -b - std::sqrt(disc);
  return t >= 0.0f ? t : -1.0f;
}

float rayCapsuleHit(const glm::vec3& orig, const glm::vec3& dir, const glm::vec3& a, const glm::vec3& b, float r) {
  const glm::vec3 ba = b - a;
  const glm::vec3 oa = orig - a;
  const float baba = glm::dot(ba, ba);
  if (baba < 1e-6f) return raySphereHit(orig, dir, a, r);
  const float bard = glm::dot(ba, dir);
  const float baoa = glm::dot(ba, oa);
  const float rdoa = glm::dot(dir, oa);
  const float oaoa = glm::dot(oa, oa);
  const float A = baba - bard * bard;
  const float B = baba * rdoa - baoa * bard;
  const float C = baba * oaoa - baoa * baoa - r * r * baba;
  if (std::abs(A) > 1e-6f) {
    const float h = B * B - A * C;
    if (h >= 0.0f) {
      const float t = (-B - std::sqrt(h)) / A;
      const float y = baoa + t * bard;
      if (y > 0.0f && y < baba && t >= 0.0f) return t;
    }
  }
  const float tA = raySphereHit(orig, dir, a, r);
  const float tB = raySphereHit(orig, dir, b, r);
  if (tA >= 0.0f && tB >= 0.0f) return std::min(tA, tB);
  return (tA >= 0.0f) ? tA : tB;
}

float rayObbHit(
  const glm::vec3& orig,
  const glm::vec3& dir,
  const glm::vec3& boxOrigin,
  const glm::quat& boxRot,
  const glm::vec3& localOffset,
  const glm::vec3& halfExtents,
  glm::vec3* outNormal = nullptr
) {
  const glm::quat qInv = glm::conjugate(boxRot);
  const glm::vec3 ro = (qInv * (orig - boxOrigin)) - localOffset;
  const glm::vec3 rd = qInv * dir;
  float tMin = -1e30f;
  float tMax = 1e30f;
  glm::vec3 localN(0.0f, 1.0f, 0.0f);

  for (int axis = 0; axis < 3; ++axis) {
    const float o = ro[axis];
    const float d = rd[axis];
    const float h = halfExtents[axis];
    if (std::abs(d) < 1e-6f) {
      if (std::abs(o) > h) return -1.0f;
    } else {
      float t1 = (-h - o) / d;
      float t2 = (h - o) / d;
      float sign = -1.0f;
      if (t1 > t2) {
        std::swap(t1, t2);
        sign = 1.0f;
      }
      if (t1 > tMin) {
        tMin = t1;
        localN = glm::vec3(0.0f);
        localN[axis] = sign;
      }
      tMax = std::min(tMax, t2);
      if (tMin > tMax) return -1.0f;
    }
  }
  if (tMax < 0.0f) return -1.0f;
  const float tHit = (tMin >= 0.0f) ? tMin : tMax;
  if (outNormal) {
    *outNormal = glm::normalize(boxRot * localN);
  }
  return tHit;
}

bool intersectObb2D(
  const glm::vec2& c1, float yaw1, float hw1, float hl1,
  const glm::vec2& c2, float yaw2, float hw2, float hl2,
  glm::vec2& outNormal1From2,
  float& outPenetration,
  glm::vec2& outContactXZ
) {
  const glm::vec2 axes[4] = {
    {std::cos(yaw1), -std::sin(yaw1)}, // left1
    {std::sin(yaw1),  std::cos(yaw1)}, // fwd1
    {std::cos(yaw2), -std::sin(yaw2)}, // left2
    {std::sin(yaw2),  std::cos(yaw2)}, // fwd2
  };
  const glm::vec2 d = c1 - c2;
  float minOverlap = 1e30f;
  glm::vec2 bestAxis(0.0f, 1.0f);

  for (int i = 0; i < 4; ++i) {
    const glm::vec2 ax = axes[i];
    const float proj1 = hw1 * std::abs(glm::dot(ax, axes[0])) + hl1 * std::abs(glm::dot(ax, axes[1]));
    const float proj2 = hw2 * std::abs(glm::dot(ax, axes[2])) + hl2 * std::abs(glm::dot(ax, axes[3]));
    const float dist = std::abs(glm::dot(d, ax));
    const float overlap = (proj1 + proj2) - dist;
    if (overlap <= 0.0f) return false;
    if (overlap < minOverlap) {
      minOverlap = overlap;
      bestAxis = (glm::dot(d, ax) >= 0.0f) ? ax : -ax;
    }
  }
  outNormal1From2 = bestAxis;
  outPenetration = minOverlap;
  outContactXZ = 0.5f * (c1 + c2) - bestAxis * (0.25f * minOverlap);
  return true;
}

// Signed distance from point `p` to 2D OBB (< 0 means inside OBB); `outPushDir` points outward from OBB to `p`
float signedDistPointToObb2D(
  const glm::vec2& p,
  const glm::vec2& c,
  float yaw,
  float hw,
  float hl,
  glm::vec2& outPushDir
) {
  const glm::vec2 left(std::cos(yaw), -std::sin(yaw));
  const glm::vec2 fwd(std::sin(yaw), std::cos(yaw));
  const glm::vec2 rel = p - c;
  const float lx = glm::dot(rel, left);
  const float lz = glm::dot(rel, fwd);
  const float dx = std::abs(lx) - hw;
  const float dz = std::abs(lz) - hl;

  if (dx > 0.0f || dz > 0.0f) {
    const float ox = std::max(dx, 0.0f) * (lx >= 0.0f ? 1.0f : -1.0f);
    const float oz = std::max(dz, 0.0f) * (lz >= 0.0f ? 1.0f : -1.0f);
    const glm::vec2 outVec = left * ox + fwd * oz;
    const float len = glm::length(outVec);
    outPushDir = (len > 1e-5f) ? (outVec / len) : fwd;
    return len;
  }
  // Inside OBB: push out along nearest face
  if (dx > dz) {
    outPushDir = (lx >= 0.0f) ? left : -left;
    return dx; // negative
  }
  outPushDir = (lz >= 0.0f) ? fwd : -fwd;
  return dz; // negative
}

float wrapAnglePi(float a) {
  constexpr float kPi = 3.14159265359f;
  while (a > kPi) a -= 2.0f * kPi;
  while (a < -kPi) a += 2.0f * kPi;
  return a;
}

float moveTowardAngle(float current, float target, float maxStep) {
  const float diff = wrapAnglePi(target - current);
  if (std::abs(diff) <= maxStep) return target;
  return wrapAnglePi(current + (diff > 0.0f ? maxStep : -maxStep));
}

constexpr float kPi = 3.14159265359f;

const std::array<VehicleSpec, kVehicleModelCount> kVehicleSpecs = {{
  // 0: PoliceCruiser (+Z)
  {VehicleModelKind::PoliceCruiser, "police_cruiser", "WSPD Interceptor V8", "models/police_cruiser.glb", "Emergency",
   0.0f, 1.14f, 2.24f, 1.56f, 4.78f, 2.86f, 46.0f, 23.5f, 32.0f, 1.04f, 0.42f, 6, 820.0f, 6600.0f, 12.2f, 0.42f, 0.0038f, 0.0048f, 18500, false, true, false, false},
  // 1: Taxi (+Z)
  {VehicleModelKind::Taxi, "taxi", "Westgate Yellow Cab", "models/taxi.glb", "Sedan",
   0.0f, 1.0f, 1.88f, 1.44f, 4.48f, 2.74f, 36.0f, 18.0f, 27.0f, 0.96f, 0.32f, 6, 780.0f, 6200.0f, 11.2f, 0.36f, 0.0044f, 0.0056f, 7500, false, false, false, false},
  // 2: Sedan (+Z)
  {VehicleModelKind::Sedan, "sedan", "Bavaria 330i Saloon", "models/sedan.glb", "Sedan",
   0.0f, 1.0f, 2.00f, 1.39f, 4.49f, 2.76f, 40.0f, 20.5f, 29.0f, 1.00f, 0.45f, 7, 780.0f, 6800.0f, 11.8f, 0.38f, 0.0040f, 0.0052f, 950, true, false, false, false},
  // 3: Mustang (-Z -> pi)
  {VehicleModelKind::Mustang, "mustang", "GT500 Fastback V8", "models/mustang.glb", "Muscle",
   kPi, 1.0f, 1.87f, 1.33f, 4.78f, 2.72f, 47.0f, 25.0f, 31.0f, 0.98f, 0.78f, 6, 850.0f, 7200.0f, 12.0f, 0.39f, 0.0042f, 0.0054f, 2200, true, false, false, false},
  // 4: Ferrari (+Z)
  {VehicleModelKind::Ferrari, "ferrari", "Scuderia 458 GTB", "models/ferrari.glb", "Supercar",
   0.0f, 1.0f, 1.84f, 1.12f, 4.11f, 2.65f, 56.0f, 31.0f, 36.0f, 1.14f, 0.62f, 7, 980.0f, 8900.0f, 14.2f, 0.45f, 0.0026f, 0.0036f, 5800, true, false, false, false},
  // 5: RangeRover (+Z)
  {VehicleModelKind::RangeRover, "rangerover", "Autobiography SVR", "models/rangerover.glb", "SUV",
   0.0f, 1.0f, 2.29f, 1.82f, 4.96f, 2.92f, 41.0f, 21.0f, 28.0f, 1.02f, 0.30f, 8, 760.0f, 6500.0f, 9.8f, 0.35f, 0.0052f, 0.0068f, 2400, true, false, false, false},
  // 6: Speedboat (+Z)
  {VehicleModelKind::Speedboat, "speedboat", "Del Sol Cigarette 32", "models/speedboat.glb", "Marine",
   0.0f, 1.0f, 1.97f, 1.71f, 6.20f, 3.80f, 40.0f, 22.0f, 20.0f, 1.0f, 0.25f, 1, 900.0f, 5800.0f, 8.0f, 0.35f, 0.004f, 0.006f, 2600, true, false, true, false},
  // 7: CruiserBoat (+Z)
  {VehicleModelKind::CruiserBoat, "cruiser_boat", "Harbor Patrol RIB", "models/cruiser_boat.glb", "Marine",
   0.0f, 1.0f, 4.26f, 2.03f, 9.50f, 5.40f, 32.0f, 16.5f, 18.0f, 1.0f, 0.20f, 1, 850.0f, 5400.0f, 7.5f, 0.35f, 0.004f, 0.006f, 3100, false, true, true, false},
  // 8: Helicopter (+Z)
  {VehicleModelKind::Helicopter, "heli", "Bell 407 Executive", "models/heli.glb", "Aircraft",
   0.0f, 1.0f, 8.70f, 2.83f, 10.84f, 4.20f, 54.0f, 25.0f, 20.0f, 1.0f, 0.0f, 1, 1200.0f, 9200.0f, 8.0f, 0.5f, 0.0f, 0.0f, 6500, true, true, false, true},
  // 9: Ambulance (+Z — upgraded VW LT EMS)
  {VehicleModelKind::Ambulance, "ambulance", "VW LT Paramedic Unit", "models/ambulance.glb", "Emergency",
   0.0f, 1.0f, 2.16f, 2.38f, 5.33f, 3.25f, 35.0f, 16.5f, 25.0f, 0.92f, 0.22f, 6, 760.0f, 5200.0f, 9.6f, 0.35f, 0.0054f, 0.0070f, 15000, false, true, false, false},
  // 10: Firetruck (+Z)
  {VehicleModelKind::Firetruck, "firetruck", "Westgate Engine Co. 4", "models/firetruck.glb", "Emergency",
   0.0f, 1.85f, 2.75f, 3.10f, 6.05f, 3.85f, 31.0f, 14.0f, 23.0f, 0.88f, 0.18f, 6, 700.0f, 4400.0f, 9.2f, 0.36f, 0.0050f, 0.0065f, 20000, false, true, false, false},
  // 11: Delivery (+Z)
  {VehicleModelKind::Delivery, "delivery", "Bay Freight Box Van", "models/delivery.glb", "Heavy",
   0.0f, 1.65f, 2.45f, 2.70f, 5.40f, 3.35f, 32.0f, 14.5f, 23.5f, 0.90f, 0.20f, 6, 740.0f, 4800.0f, 9.5f, 0.35f, 0.0052f, 0.0068f, 12000, false, false, false, false},
  // 12: Semi (-Z -> pi)
  {VehicleModelKind::Semi, "semi", "Peterbilt Hauler 6x4", "models/semi.glb", "Heavy",
   kPi, 1.0f, 1.98f, 2.87f, 15.20f, 6.40f, 29.0f, 11.5f, 21.0f, 0.86f, 0.18f, 8, 650.0f, 2800.0f, 8.8f, 0.36f, 0.0045f, 0.0060f, 28000, false, false, false, false},
  // 13: Audi (+Z)
  {VehicleModelKind::Audi, "audi", "RS7 Sportback Quattro", "models/audi.glb", "Supercar",
   0.0f, 1.0f, 2.11f, 1.49f, 4.99f, 2.93f, 49.0f, 27.5f, 33.5f, 1.10f, 0.34f, 8, 820.0f, 7100.0f, 13.4f, 0.43f, 0.0030f, 0.0040f, 3400, true, false, false, false},
  // 14: Challenger (+Z)
  {VehicleModelKind::Challenger, "challenger", "SRT Hellcat Widebody", "models/challenger.glb", "Muscle",
   0.0f, 1.0f, 2.20f, 1.48f, 5.03f, 2.95f, 48.5f, 26.5f, 30.5f, 0.95f, 0.84f, 8, 860.0f, 6600.0f, 11.6f, 0.38f, 0.0044f, 0.0056f, 2600, true, false, false, false},
  // 15: R8 (+Z)
  {VehicleModelKind::R8, "r8", "R8 V10 Performance", "models/r8.glb", "Supercar",
   0.0f, 1.0f, 2.12f, 1.20f, 4.43f, 2.65f, 55.0f, 31.5f, 36.0f, 1.15f, 0.40f, 7, 950.0f, 8700.0f, 14.0f, 0.44f, 0.0028f, 0.0038f, 4900, true, false, false, false},
  // 16: Golf (-Z -> pi)
  {VehicleModelKind::Golf, "golf", "VW Golf R Turbo AWD", "models/golf.glb", "Compact",
   kPi, 1.0f, 1.83f, 1.50f, 4.15f, 2.63f, 41.5f, 23.0f, 31.0f, 1.06f, 0.35f, 7, 800.0f, 6900.0f, 12.4f, 0.40f, 0.0036f, 0.0048f, 0, true, false, false, false},
  // 17: Mercedes (-Z -> pi)
  {VehicleModelKind::Mercedes, "mercedes", "S63 AMG Biturbo", "models/mercedes.glb", "Sedan",
   kPi, 1.0f, 2.11f, 1.48f, 5.25f, 3.16f, 46.5f, 24.5f, 32.0f, 1.03f, 0.48f, 7, 760.0f, 6600.0f, 11.0f, 0.40f, 0.0038f, 0.0048f, 2900, true, false, false, false},
  // 18: Offroad (+Z)
  {VehicleModelKind::Offroad, "offroad", "Baja Trail 4x4", "models/offroad.glb", "SUV",
   0.0f, 1.0f, 2.22f, 1.87f, 4.60f, 2.85f, 39.0f, 21.5f, 27.5f, 1.02f, 0.40f, 6, 780.0f, 6200.0f, 9.4f, 0.34f, 0.0056f, 0.0072f, 1450, true, false, false, false},
  // 19: Kraz (-Z -> pi)
  {VehicleModelKind::Kraz, "kraz", "KrAZ-255 6x6 Heavy", "models/kraz.glb", "Heavy",
   kPi, 1.0f, 2.55f, 3.16f, 8.00f, 4.60f, 30.5f, 14.0f, 23.0f, 0.94f, 0.22f, 6, 680.0f, 3200.0f, 9.0f, 0.35f, 0.0048f, 0.0062f, 3200, true, false, false, false},
  // 20: PropPlane (+Z, wingspan 11.6m, length 7.9m)
  {VehicleModelKind::PropPlane, "prop_plane", "Westgate Skyhawk 172", "models/plane.glb", "Air",
   0.0f, 1.0f, 3.20f, 2.73f, 7.92f, 2.40f, 64.0f, 24.0f, 18.0f, 1.0f, 0.20f, 1, 900.0f, 2900.0f, 7.5f, 0.30f, 0.003f, 0.004f, 4800, true, false, false, true, true},
  // 21: ExecutiveJet (+Z, wingspan 9.8m, length 15.1m)
  {VehicleModelKind::ExecutiveJet, "exec_jet", "Sovereign G650 Jet", "models/jet.glb", "Air",
   0.0f, 1.0f, 3.80f, 5.39f, 15.06f, 5.40f, 92.0f, 34.0f, 22.0f, 1.0f, 0.20f, 1, 1800.0f, 9500.0f, 6.8f, 0.35f, 0.002f, 0.003f, 9800, true, false, false, true, true},
}};

struct CustomPaintPreset {
  const char* name;
  glm::vec3 rgb;
};

const std::array<CustomPaintPreset, GameSession::kCustomPaintCount> kCustomPaintPresets = {{
  {"Pearl Glacier",      {0.93f, 0.95f, 0.98f}},
  {"Obsidian Black",     {0.11f, 0.12f, 0.15f}},
  {"Crimson Corsa",      {0.86f, 0.14f, 0.17f}},
  {"Midnight Cobalt",    {0.15f, 0.44f, 0.92f}},
  {"Solar Amber",        {0.96f, 0.72f, 0.14f}},
  {"Emerald Venom",      {0.12f, 0.74f, 0.44f}},
  {"Titanium Silver",    {0.68f, 0.71f, 0.76f}},
  {"Violet Dusk",        {0.56f, 0.24f, 0.90f}},
  {"Westgate Cyan",      {0.14f, 0.78f, 0.96f}},
  {"Champagne Gold",     {0.84f, 0.69f, 0.30f}},
  {"Stealth Olive",      {0.25f, 0.34f, 0.22f}},
  {"Sunset Copper",      {0.84f, 0.40f, 0.18f}},
}};

KinematicVehicleColliderDesc buildVehicleColliderDesc(const VehicleEntity& v, const VehicleSpec& sp) {
  KinematicVehicleColliderDesc d{};
  d.id = static_cast<uint32_t>(std::max(1, v.id));
  d.shapeClass = static_cast<uint8_t>(v.kind);
  d.active = !v.occupiedByPlayer;
  d.position = v.pos + glm::vec3(0.0f, v.suspHeave, 0.0f);
  d.rotation = glm::angleAxis(v.yawRad, glm::vec3(0.0f, 1.0f, 0.0f)) *
               glm::angleAxis(v.pitchRad, glm::vec3(1.0f, 0.0f, 0.0f)) *
               glm::angleAxis(v.rollRad, glm::vec3(0.0f, 0.0f, 1.0f));

  if (v.kind == VehicleModelKind::Helicopter) {
    // Fuselage + tail boom (excludes 8.70m spinning main rotor disc so players walk right up to cabin doors)
    d.hullHalfExtents = glm::vec3(1.06f, 1.16f, 4.35f);
    d.hullOffset = glm::vec3(0.0f, 1.28f, 0.20f);
    d.hasUpperBox = false;
  } else if (v.kind == VehicleModelKind::PropPlane) {
    // Skyhawk 172 fuselage + high-wing crossbar (11.59m wingspan)
    d.hullHalfExtents = glm::vec3(0.84f, 0.96f, 3.88f);
    d.hullOffset = glm::vec3(0.0f, 1.14f, 0.0f);
    d.hasUpperBox = true;
    d.upperHalfExtents = glm::vec3(5.68f, 0.14f, 0.78f);
    d.upperOffset = glm::vec3(0.0f, 2.02f, 0.32f);
  } else if (v.kind == VehicleModelKind::ExecutiveJet) {
    // Sovereign G650 fuselage + swept low wing (9.84m wingspan, 15.06m length)
    d.hullHalfExtents = glm::vec3(1.18f, 1.38f, 7.35f);
    d.hullOffset = glm::vec3(0.0f, 1.72f, 0.0f);
    d.hasUpperBox = true;
    d.upperHalfExtents = glm::vec3(4.85f, 0.18f, 1.65f);
    d.upperOffset = glm::vec3(0.0f, 1.12f, -0.35f);
  } else if (v.kind == VehicleModelKind::Ambulance || v.kind == VehicleModelKind::Firetruck ||
             v.kind == VehicleModelKind::Delivery || v.kind == VehicleModelKind::Semi ||
             v.kind == VehicleModelKind::Kraz) {
    // Box vans & heavy trucks: lower bumper/wheel skirt + full-height cargo/cab box
    d.hullHalfExtents = glm::vec3(sp.width * 0.49f, sp.height * 0.25f, sp.length * 0.49f);
    d.hullOffset = glm::vec3(0.0f, sp.height * 0.29f, 0.0f);
    d.hasUpperBox = true;
    d.upperHalfExtents = glm::vec3(sp.width * 0.47f, sp.height * 0.28f, sp.length * 0.46f);
    d.upperOffset = glm::vec3(0.0f, sp.height * 0.72f, -sp.length * 0.02f);
  } else if (sp.isBoat) {
    d.hullHalfExtents = glm::vec3(sp.width * 0.47f, sp.height * 0.34f, sp.length * 0.48f);
    d.hullOffset = glm::vec3(0.0f, sp.height * 0.36f, 0.0f);
    d.hasUpperBox = true;
    d.upperHalfExtents = glm::vec3(sp.width * 0.38f, sp.height * 0.20f, sp.length * 0.22f);
    d.upperOffset = glm::vec3(0.0f, sp.height * 0.74f, -sp.length * 0.05f);
  } else {
    // Sedans, Coupes, Muscle, Supercars, Hatchbacks & SUVs:
    // Lower hull (hood/bumpers/doors/trunk) + recessed upper cabin greenhouse so players can jump onto hoods & roofs!
    const float beltH = sp.height * 0.57f;
    const float cabH = sp.height * 0.41f;
    d.hullHalfExtents = glm::vec3(sp.width * 0.49f, beltH * 0.46f, sp.length * 0.49f);
    d.hullOffset = glm::vec3(0.0f, beltH * 0.54f, 0.0f);
    d.hasUpperBox = true;
    d.upperHalfExtents = glm::vec3(sp.width * 0.42f, cabH * 0.50f, sp.length * 0.27f);
    d.upperOffset = glm::vec3(0.0f, beltH + cabH * 0.48f, -sp.length * 0.04f);
  }
  return d;
}

float rayVehicleCompoundObb(
  const glm::vec3& orig,
  const glm::vec3& dir,
  const VehicleEntity& v,
  const VehicleSpec& sp,
  glm::vec3* outNormal = nullptr
) {
  const KinematicVehicleColliderDesc d = buildVehicleColliderDesc(v, sp);
  glm::vec3 n0(0.0f, 1.0f, 0.0f);
  float bestT = rayObbHit(orig, dir, d.position, d.rotation, d.hullOffset, d.hullHalfExtents, &n0);
  glm::vec3 bestN = n0;

  if (d.hasUpperBox) {
    glm::vec3 n1(0.0f, 1.0f, 0.0f);
    const float t1 = rayObbHit(orig, dir, d.position, d.rotation, d.upperOffset, d.upperHalfExtents, &n1);
    if (t1 >= 0.0f && (bestT < 0.0f || t1 < bestT)) {
      bestT = t1;
      bestN = n1;
    }
  }
  if (bestT >= 0.0f && outNormal) *outNormal = bestN;
  return bestT;
}

// Anatomical 3-zone human hitbox (2 = Head, 1 = Torso OBB, 0 = Pelvis/Legs Capsule)
float rayCharacterAnatomicalHit(
  const glm::vec3& orig,
  const glm::vec3& dir,
  const glm::vec3& footPos,
  float yawRad,
  float heightScale,
  bool cowering,
  int& outZone
) {
  const float s = std::clamp(heightScale, 0.85f, 1.18f);
  // Cowering civilians hunch shoulders slightly (~8% dip), keeping cranium aligned with rendered animation
  const float crouchK = cowering ? 0.92f : 1.0f;
  const glm::quat qYaw = glm::angleAxis(yawRad, glm::vec3(0.0f, 1.0f, 0.0f));

  // 1. Head capsule (anatomical cranium + jaw across 1.68m-1.81m character rigs)
  const glm::vec3 headA = footPos + glm::vec3(0.0f, 1.46f * s * crouchK, 0.0f);
  const glm::vec3 headB = footPos + glm::vec3(0.0f, 1.68f * s * crouchK, 0.0f);
  const float tHead = rayCapsuleHit(orig, dir, headA, headB, 0.19f * s);

  // 2. Oriented Torso OBB (chest/shoulders/ribs rotated by character facing yaw)
  const float tTorso = rayObbHit(
    orig, dir, footPos, qYaw,
    glm::vec3(0.0f, 1.16f * s * crouchK, 0.0f),
    glm::vec3(0.23f * s, 0.28f * s * crouchK, 0.16f * s)
  );

  // 3. Pelvis & Legs vertical capsule
  const glm::vec3 legA = footPos + glm::vec3(0.0f, 0.14f * s, 0.0f);
  const glm::vec3 legB = footPos + glm::vec3(0.0f, 0.86f * s * crouchK, 0.0f);
  const float tLimb = rayCapsuleHit(orig, dir, legA, legB, 0.20f * s);

  float bestT = 1e9f;
  outZone = 1;
  if (tHead > 0.35f) {
    bestT = tHead;
    outZone = 2;
  }
  if (tTorso > 0.35f && tTorso < bestT - 0.03f) {
    bestT = tTorso;
    outZone = 1;
  }
  if (tLimb > 0.35f && tLimb < bestT) {
    bestT = tLimb;
    outZone = 0;
  }
  return (bestT < 1e8f) ? bestT : -1.0f;
}

inline glm::vec2 vehicleFootprintHalfWL(const VehicleEntity& v, const VehicleSpec& sp) {
  if (v.kind == VehicleModelKind::Helicopter) return glm::vec2(1.08f, 4.35f);
  if (v.kind == VehicleModelKind::PropPlane)  return glm::vec2(0.88f, 3.88f);
  if (v.kind == VehicleModelKind::ExecutiveJet) return glm::vec2(1.22f, 7.35f);
  return glm::vec2(sp.width * 0.49f, sp.length * 0.49f);
}

} // namespace

const VehicleSpec& GameSession::vehicleSpec(VehicleModelKind kind) {
  const size_t idx = std::min<size_t>(static_cast<size_t>(kind), kVehicleModelCount - 1);
  return kVehicleSpecs[idx];
}

const glm::vec3& GameSession::customPaintColor(int paintIdx, const char** outName) {
  const int idx = ((paintIdx % kCustomPaintCount) + kCustomPaintCount) % kCustomPaintCount;
  if (outName) *outName = kCustomPaintPresets[static_cast<size_t>(idx)].name;
  return kCustomPaintPresets[static_cast<size_t>(idx)].rgb;
}

const char* GameSession::carPaintFinishName(CarPaintFinish finish) {
  switch (finish) {
    case CarPaintFinish::Metallic: return "Metallic";
    case CarPaintFinish::Gloss:    return "Deep Gloss";
    case CarPaintFinish::Matte:    return "Stealth Matte";
    case CarPaintFinish::Chrome:   return "Mirror Chrome";
  }
  return "Metallic";
}

bool GameSession::ownsVehicle(VehicleModelKind kind) const {
  const size_t idx = static_cast<size_t>(kind);
  return idx < kVehicleModelCount && ownedVehicles_[idx];
}

void GameSession::signalAspects(const SignalIntersection& node, TrafficSignalAspect& nsAxis,
                                TrafficSignalAspect& ewAxis) const {
  // True six-stage NEMA-style cycle with protected all-red clearance intervals:
  //   1 NS green 12s -> 2 NS amber 3s -> 3 all-red 2s
  //   4 EW green 12s -> 5 EW amber 3s -> 6 all-red 2s          (34s total)
  constexpr float kGreen = 12.0f;
  constexpr float kAmber = 3.0f;
  constexpr float kClear = 2.0f;
  constexpr float kHalf = kGreen + kAmber + kClear;
  constexpr float kCycle = kHalf * 2.0f;
  const float t = std::fmod(animClock_ + static_cast<float>(node.phaseOffset) * 8.5f + 512.0f, kCycle);
  nsAxis = TrafficSignalAspect::Red;
  ewAxis = TrafficSignalAspect::Red;
  if (t < kGreen) {
    nsAxis = TrafficSignalAspect::Green;
  } else if (t < kGreen + kAmber) {
    nsAxis = TrafficSignalAspect::Amber;
  } else if (t >= kHalf && t < kHalf + kGreen) {
    ewAxis = TrafficSignalAspect::Green;
  } else if (t >= kHalf + kGreen && t < kHalf + kGreen + kAmber) {
    ewAxis = TrafficSignalAspect::Amber;
  }
  // stage 3 (kGreen+kAmber .. kHalf) and stage 6 (kHalf+kGreen+kAmber .. kCycle)
  // hold every approach at red: the standard all-red clearance interval.
}

TrafficSignalAspect GameSession::signalAspectForHeading(const SignalIntersection& node, const glm::vec2& headingXZ) const {
  TrafficSignalAspect ns = TrafficSignalAspect::Red;
  TrafficSignalAspect ew = TrafficSignalAspect::Red;
  signalAspects(node, ns, ew);
  return (std::abs(headingXZ.y) >= std::abs(headingXZ.x)) ? ns : ew;
}

void GameSession::pushToast(const std::string& msg, float duration) {
  toastText_ = msg;
  toastTimer_ = duration;
}

void GameSession::triggerCommsLine(
  const std::string& speaker,
  const std::string& subtitle,
  const std::string& relMp3,
  AudioEngine* audio,
  const glm::vec3* spatialPos
) {
  commsSpeaker_ = speaker;
  commsSubtitle_ = subtitle;
  commsTimer_ = std::max(3.8f, static_cast<float>(subtitle.size()) * 0.055f);
  if (audio && !relMp3.empty()) {
    if (spatialPos) {
      audio->playSpatialComms(relMp3, *spatialPos, 0.92f);
    } else {
      audio->playVoiceClip(relMp3, 0.95f);
    }
  }
}

void GameSession::triggerNpcBark(
  NpcEntity& npc,
  NpcReactionEvent event,
  AudioEngine* audio,
  bool forceInterrupt
) {
  if (!npc.alive) return;
  if (!forceInterrupt && npc.barkCooldown > 0.0f) return;

  const uint32_t seed = static_cast<uint32_t>(npc.id * 747796405u) ^
                        static_cast<uint32_t>(animClock_ * 19.0f) ^
                        (rng_ += 0x9E3779B9u);
  const NpcBarkSelection sel = pickNpcReactionLine(npc.personality, event, seed);
  if (!sel.line || sel.line[0] == '\0') return;

  npc.barkText = sel.line;
  npc.barkSpeakerTag = sel.speakerTag ? sel.speakerTag : "CITIZEN";
  npc.barkTone = sel.tone;
  const float readSec = std::clamp(2.6f + static_cast<float>(npc.barkText.size()) * 0.042f, 2.8f, 4.8f);
  npc.barkTimer = readSec;
  npc.barkCooldown = forceInterrupt ? 2.4f : (5.5f + static_cast<float>(seed % 50u) * 0.10f);

  const bool isAmbient = (event == NpcReactionEvent::AmbientChatter ||
                          event == NpcReactionEvent::SocialReply ||
                          event == NpcReactionEvent::WeatherComment);
  if (!isAmbient || streetBarkTimer_ <= 0.15f) {
    streetBarkSpeaker_ = npc.barkSpeakerTag;
    streetBarkText_ = npc.barkText;
    streetBarkTimer_ = readSec;
    streetBarkTone_ = sel.tone;
  }

  if (audio) {
    audio->playSpatialNpcVoice(npc.pos + glm::vec3(0.0f, 1.58f, 0.0f), npc.voicePitch, sel.tone, seed);
  }
}

void GameSession::weaponFinishPalette(WeaponFinishKind finish, glm::vec3& outBody, glm::vec3& outAccent, const char** outName) {
  switch (finish) {
    case WeaponFinishKind::Obsidian:
      outBody = {0.14f, 0.15f, 0.17f};
      outAccent = {0.26f, 0.28f, 0.31f};
      if (outName) *outName = "Obsidian Anodized";
      break;
    case WeaponFinishKind::Coyote:
      outBody = {0.54f, 0.44f, 0.30f};
      outAccent = {0.22f, 0.19f, 0.16f};
      if (outName) *outName = "FDE Coyote Tan";
      break;
    case WeaponFinishKind::Arctic:
      outBody = {0.78f, 0.81f, 0.85f};
      outAccent = {0.18f, 0.21f, 0.25f};
      if (outName) *outName = "Arctic Ghost";
      break;
    case WeaponFinishKind::Crimson:
      outBody = {0.54f, 0.12f, 0.15f};
      outAccent = {0.16f, 0.16f, 0.18f};
      if (outName) *outName = "Crimson Cerakote";
      break;
    case WeaponFinishKind::Gold:
      outBody = {0.88f, 0.69f, 0.22f};
      outAccent = {0.15f, 0.15f, 0.17f};
      if (outName) *outName = "24K Syndicate Gold";
      break;
    case WeaponFinishKind::Titanium:
      outBody = {0.52f, 0.56f, 0.62f};
      outAccent = {0.20f, 0.23f, 0.27f};
      if (outName) *outName = "Brushed Titanium";
      break;
    case WeaponFinishKind::Olive:
      outBody = {0.27f, 0.34f, 0.23f};
      outAccent = {0.17f, 0.19f, 0.16f};
      if (outName) *outName = "OD Ranger Olive";
      break;
    case WeaponFinishKind::Cobalt:
      outBody = {0.17f, 0.32f, 0.52f};
      outAccent = {0.16f, 0.19f, 0.24f};
      if (outName) *outName = "Cobalt Tactical";
      break;
  }
}

void GameSession::weaponFinishPbr(
  WeaponFinishKind finish,
  float sheen,
  glm::vec3& outColor,
  float& outRoughness,
  float& outMetallic,
  const char** outName
) {
  glm::vec3 dummyAcc(0.2f);
  weaponFinishPalette(finish, outColor, dummyAcc, outName);
  const float s = std::clamp(sheen, 0.0f, 1.0f);
  float baseRough = 0.42f;
  float baseMetal = 0.85f;
  switch (finish) {
    case WeaponFinishKind::Obsidian: baseRough = 0.40f; baseMetal = 0.86f; break;
    case WeaponFinishKind::Coyote:   baseRough = 0.58f; baseMetal = 0.22f; break;
    case WeaponFinishKind::Arctic:   baseRough = 0.44f; baseMetal = 0.48f; break;
    case WeaponFinishKind::Crimson:  baseRough = 0.36f; baseMetal = 0.62f; break;
    case WeaponFinishKind::Gold:     baseRough = 0.22f; baseMetal = 0.96f; break;
    case WeaponFinishKind::Titanium: baseRough = 0.28f; baseMetal = 0.92f; break;
    case WeaponFinishKind::Olive:    baseRough = 0.62f; baseMetal = 0.18f; break;
    case WeaponFinishKind::Cobalt:   baseRough = 0.35f; baseMetal = 0.70f; break;
  }
  outRoughness = std::clamp(baseRough * glm::mix(1.32f, 0.56f, s), 0.08f, 0.92f);
  outMetallic = std::clamp(baseMetal + (s - 0.5f) * 0.22f, 0.05f, 0.99f);
}

glm::vec3 GameSession::weaponReticleColor(uint8_t idx, const char** outName) {
  switch (idx % kWeaponReticleColorCount) {
    case 0: if (outName) *outName = "Cyan";    return {0.13f, 0.83f, 0.94f};
    case 1: if (outName) *outName = "Crimson"; return {1.00f, 0.23f, 0.19f};
    case 2: if (outName) *outName = "Emerald"; return {0.18f, 0.84f, 0.62f};
    case 3: if (outName) *outName = "Amber";   return {0.95f, 0.68f, 0.20f};
    default:if (outName) *outName = "Violet";  return {0.68f, 0.36f, 0.98f};
  }
}

glm::vec4 GameSession::suitTintColor(PlayerSuitPreset suit, const char** outName) {
  switch (suit) {
    case PlayerSuitPreset::VanguardObsidian:
      if (outName) *outName = "Signature Noir Suit";
      return {0.14f, 0.15f, 0.19f, 1.0f};
    case PlayerSuitPreset::VanguardUrban:
      if (outName) *outName = "Savile Midnight Navy";
      return {0.16f, 0.25f, 0.42f, 1.0f};
    case PlayerSuitPreset::VanguardCoyote:
      if (outName) *outName = "Espresso Tailored";
      return {0.32f, 0.22f, 0.17f, 1.0f};
    case PlayerSuitPreset::VanguardArctic:
      if (outName) *outName = "Riviera Ivory Linen";
      return {0.86f, 0.83f, 0.76f, 1.0f};
    case PlayerSuitPreset::VanguardCrimson:
      if (outName) *outName = "Imperial Burgundy";
      return {0.42f, 0.14f, 0.20f, 1.0f};
    case PlayerSuitPreset::IronPitBrawler:
      if (outName) *outName = "Iron Pit Athletic";
      return {0.84f, 0.22f, 0.22f, 1.0f};
    case PlayerSuitPreset::MidnightExecutive:
      if (outName) *outName = "Continental Charcoal";
      return {0.26f, 0.29f, 0.35f, 1.0f};
    case PlayerSuitPreset::EmeraldRanger:
      if (outName) *outName = "Forest Syndicate";
      return {0.15f, 0.30f, 0.23f, 1.0f};
  }
  return {0.16f, 0.17f, 0.21f, 1.0f};
}

const char* GameSession::vossSuitPresetId(PlayerSuitPreset suit) {
  switch (suit) {
    case PlayerSuitPreset::VanguardObsidian: return "noir";
    case PlayerSuitPreset::VanguardUrban:    return "midnight_navy";
    case PlayerSuitPreset::VanguardCoyote:   return "espresso";
    case PlayerSuitPreset::VanguardArctic:   return "ivory";
    case PlayerSuitPreset::VanguardCrimson:  return "burgundy";
    case PlayerSuitPreset::IronPitBrawler:   return "noir";
    case PlayerSuitPreset::MidnightExecutive:return "charcoal";
    case PlayerSuitPreset::EmeraldRanger:    return "emerald";
  }
  return "noir";
}

int GameSession::suitPriceUsd(PlayerSuitPreset suit) {
  switch (suit) {
    case PlayerSuitPreset::VanguardObsidian: return 0;
    case PlayerSuitPreset::IronPitBrawler:   return 0;
    case PlayerSuitPreset::VanguardUrban:    return 650;
    case PlayerSuitPreset::VanguardCoyote:   return 850;
    case PlayerSuitPreset::EmeraldRanger:    return 950;
    case PlayerSuitPreset::MidnightExecutive:return 1250;
    case PlayerSuitPreset::VanguardArctic:   return 1500;
    case PlayerSuitPreset::VanguardCrimson:  return 1850;
  }
  return 750;
}

bool GameSession::buyOrEquipSuit(PlayerSuitPreset suit, AudioEngine* audio) {
  const size_t idx = static_cast<size_t>(suit);
  if (idx >= kPlayerSuitCount) return false;
  const char* sName = "Outfit";
  suitTintColor(suit, &sName);
  if (ownedSuits_[idx]) {
    playerSuit_ = suit;
    if (audio) audio->playFootstep(0.45f, false);
    pushToast(std::string("EQUIPPED OUTFIT: ") + sName, 2.5f);
    return true;
  }
  const int cost = suitPriceUsd(suit);
  if (playerCash_ < cost) {
    pushToast("Need $" + std::to_string(cost) + " to purchase " + sName, 2.6f);
    return false;
  }
  playerCash_ -= cost;
  recordBankEntry(-cost, std::string("Tailor Boutique: ") + sName);
  ownedSuits_[idx] = true;
  playerSuit_ = suit;
  if (audio) audio->playCashChime();
  pushToast(std::string("PURCHASED & EQUIPPED: ") + sName + " (-$" + std::to_string(cost) + ")", 3.2f);
  return true;
}

void GameSession::setWardrobeOpen(bool open) {
  if (wardrobeOpen_ == open) return;
  wardrobeOpen_ = open;
  if (open) {
    gunsmithOpen_ = false;
    aiming_ = false;
    wardrobeYaw_ = 0.25f;
    wardrobePitch_ = 0.05f;
    wardrobeZoom_ = 2.82f;
  }
}

void GameSession::orbitWardrobe(float dYawRad, float dPitchRad, float dZoom) {
  wardrobeYaw_ += dYawRad;
  wardrobePitch_ = std::clamp(wardrobePitch_ + dPitchRad, -0.22f, 0.42f);
  wardrobeZoom_ = std::clamp(wardrobeZoom_ + dZoom, 1.55f, 3.65f);
}

std::string GameSession::currentClockString() const {
  const int hh = static_cast<int>(timeOfDayHours_) % 24;
  const int mm = static_cast<int>((timeOfDayHours_ - std::floor(timeOfDayHours_)) * 60.0f) % 60;
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%02d:%02d", std::max(0, hh), std::max(0, mm));
  return buf;
}

void GameSession::recordBankEntry(int amountUsd, const std::string& description) {
  if (amountUsd == 0) return;
  bankLedger_.insert(bankLedger_.begin(), BankTransaction{description, amountUsd, currentClockString()});
  if (bankLedger_.size() > 28) {
    bankLedger_.resize(28);
  }
}

void GameSession::grantCash(int dollars, const std::string& label) {
  playerCash_ = std::max(0, playerCash_ + dollars);
  if (dollars != 0 && !label.empty()) {
    recordBankEntry(dollars, label);
  }
}

void GameSession::pushPhoneMessage(const std::string& sender, const std::string& subtitle, const std::string& body, uint32_t avatarHex) {
  phoneMessages_.insert(phoneMessages_.begin(), PhoneSmsItem{sender, subtitle, body, currentClockString(), avatarHex, true});
  if (phoneMessages_.size() > 24) {
    phoneMessages_.resize(24);
  }
}

int GameSession::unreadPhoneMessageCount() const {
  int c = 0;
  for (const auto& m : phoneMessages_) {
    if (m.unread) ++c;
  }
  return c;
}

void GameSession::markPhoneMessagesRead() {
  for (auto& m : phoneMessages_) m.unread = false;
}

bool GameSession::callBribePolice(AudioEngine* audio) {
  if (wantedStars_ <= 0) {
    pushToast("No active WSPD warrant on your record.", 2.4f);
    return false;
  }
  const int cost = wantedStars_ * 500;
  if (playerCash_ < cost) {
    pushToast("Need $" + std::to_string(cost) + " for Fixer WSPD Dispatch Scrub!", 2.8f);
    return false;
  }
  playerCash_ -= cost;
  recordBankEntry(-cost, "Fixer Dispatch Scrub (" + std::to_string(wantedStars_) + "-Star)");
  wantedStars_ = 0;
  wantedHeat_ = 0.0f;
  for (auto& n : npcs_) {
    if (n.isPolice) {
      n.alerted = false;
      n.suspicion = 0.0f;
    }
  }
  for (auto& v : vehicles_) {
    if (v.isPolicePursuit) {
      v.isPolicePursuit = false;
      v.sirenActive = false;
    }
  }
  if (audio) audio->playCashChime();
  pushPhoneMessage("Fixer Rico", "WSPD Clean", "APBs scrubbed from precinct terminals. Keep a low profile.", 0x10B981u);
  pushToast("WSPD HEAT CLEARED (-$" + std::to_string(cost) + ")", 3.2f);
  return true;
}

bool GameSession::callFieldMedic(AudioEngine* audio) {
  constexpr int kCost = 250;
  if (playerHp_ >= playerMaxHp_ - 0.5f && playerArmor_ >= 99.5f) {
    pushToast("Vitals & Body Armor already at 100%!", 2.2f);
    return false;
  }
  if (playerCash_ < kCost) {
    pushToast("Need $250 for St. Jude Mobile Trauma Response!", 2.6f);
    return false;
  }
  playerCash_ -= kCost;
  recordBankEntry(-kCost, "St. Jude Mobile Paramedic");
  playerHp_ = playerMaxHp_;
  playerArmor_ = std::max(playerArmor_, 75.0f);
  if (audio) audio->playCashChime();
  pushToast("TRAUMA KIT DELIVERED: Full HP + Armor (-$250)", 3.0f);
  return true;
}

bool GameSession::callTaxiCab(const glm::vec3& destPos, float yawDeg, const std::string& destName, PlayerController& player, AudioEngine* audio) {
  if (activeMission_.active || activeSurveillance_.active) {
    pushToast("Westgate Cab unavailable during active operation!", 2.6f);
    return false;
  }
  constexpr int kFare = 120;
  if (playerCash_ < kFare) {
    pushToast("Need $120 for Westgate Express Cab fare!", 2.5f);
    return false;
  }
  if (inVehicle()) {
    activeVehicleIdx_ = -1;
  }
  if (activeApartmentIdx_ >= 0) {
    activeApartmentIdx_ = -1;
  }
  playerCash_ -= kFare;
  recordBankEntry(-kFare, "Westgate Cab -> " + destName);
  teleportTo(destPos, yawDeg, player);
  if (audio) audio->playCashChime();
  pushToast("CAB ARRIVED: " + destName + " (-$120)", 3.0f);
  return true;
}

bool GameSession::shouldUseBareKnuckleRig(const WorldData& world, const glm::vec3& playerPos) const {
  if (playerSuit_ == PlayerSuitPreset::IronPitBrawler) return true;
  if (!weapons_.empty() && weapons_[static_cast<size_t>(activeWeapon_)].isMelee) {
    const float dPit = glm::distance(glm::vec2(playerPos.x, playerPos.z), glm::vec2(world.fightPitPos.x, world.fightPitPos.z));
    if (dPit < 14.5f) return true;
  }
  return false;
}

void GameSession::configureWeaponSlot(
  int slotIdx,
  WeaponOpticKind optic,
  WeaponMuzzleKind muzzle,
  WeaponUnderbarrelKind underbarrel,
  WeaponMagKind mag,
  WeaponFinishKind finish
) {
  if (slotIdx < 1 || slotIdx >= static_cast<int>(weapons_.size())) return;
  auto& w = weapons_[static_cast<size_t>(slotIdx)];
  const bool finishChanged = (w.finish != finish);
  w.optic = optic;
  w.muzzle = muzzle;
  w.underbarrel = underbarrel;
  w.mag = mag;
  w.finish = finish;
  if (finishChanged) {
    w.bodyFinish = finish;
  }
  w.suppressed = (muzzle == WeaponMuzzleKind::Suppressor ||
                  muzzle == WeaponMuzzleKind::Osprey ||
                  muzzle == WeaponMuzzleKind::Wrapped);
  w.noiseRadius = w.suppressed ? (w.id == "pistol" ? 3.8f : 6.8f) : 38.0f;

  const int baseMag = std::max(4, w.baseMagSize);
  if (mag == WeaponMagKind::Extended) {
    w.magSize = std::max(baseMag + 2, static_cast<int>(std::round(static_cast<float>(baseMag) * 1.4f)));
  } else if (mag == WeaponMagKind::Drum) {
    w.magSize = baseMag * 2;
  } else {
    w.magSize = baseMag;
  }
  w.magAmmo = std::min(w.magAmmo, w.magSize);
}

void GameSession::configureWeaponZones(
  int slotIdx,
  WeaponFinishKind bodyFin,
  WeaponFinishKind accentFin,
  WeaponFinishKind hwFin,
  float sheen,
  uint8_t reticleColorIdx
) {
  if (slotIdx < 1 || slotIdx >= static_cast<int>(weapons_.size())) return;
  auto& w = weapons_[static_cast<size_t>(slotIdx)];
  w.finish = bodyFin;
  w.bodyFinish = bodyFin;
  w.accentFinish = accentFin;
  w.hardwareFinish = hwFin;
  w.surfaceSheen = std::clamp(sheen, 0.0f, 1.0f);
  w.reticleColorIdx = static_cast<uint8_t>(reticleColorIdx % kWeaponReticleColorCount);
}

void GameSession::resetWeaponSlotDefaults(int slotIdx) {
  if (slotIdx < 1 || slotIdx >= static_cast<int>(weapons_.size())) return;
  auto& w = weapons_[static_cast<size_t>(slotIdx)];
  if (w.id == "pistol") {
    configureWeaponSlot(slotIdx, WeaponOpticKind::RedDot, WeaponMuzzleKind::Suppressor, WeaponUnderbarrelKind::LaserSight, WeaponMagKind::Standard, WeaponFinishKind::Obsidian);
    configureWeaponZones(slotIdx, WeaponFinishKind::Obsidian, WeaponFinishKind::Obsidian, WeaponFinishKind::Titanium, 0.52f, 0);
  } else if (w.id == "carbine") {
    configureWeaponSlot(slotIdx, WeaponOpticKind::Holo, WeaponMuzzleKind::Suppressor, WeaponUnderbarrelKind::VerticalGrip, WeaponMagKind::Standard, WeaponFinishKind::Obsidian);
    configureWeaponZones(slotIdx, WeaponFinishKind::Obsidian, WeaponFinishKind::Coyote, WeaponFinishKind::Titanium, 0.50f, 0);
  } else if (w.id == "smg") {
    configureWeaponSlot(slotIdx, WeaponOpticKind::RedDot, WeaponMuzzleKind::Osprey, WeaponUnderbarrelKind::LaserSight, WeaponMagKind::Extended, WeaponFinishKind::Titanium);
    configureWeaponZones(slotIdx, WeaponFinishKind::Titanium, WeaponFinishKind::Obsidian, WeaponFinishKind::Obsidian, 0.58f, 2);
  } else if (w.id == "shotgun") {
    configureWeaponSlot(slotIdx, WeaponOpticKind::RedDot, WeaponMuzzleKind::Compensator, WeaponUnderbarrelKind::AngledGrip, WeaponMagKind::Standard, WeaponFinishKind::Coyote);
    configureWeaponZones(slotIdx, WeaponFinishKind::Obsidian, WeaponFinishKind::Coyote, WeaponFinishKind::Titanium, 0.45f, 1);
  } else {
    configureWeaponSlot(slotIdx, WeaponOpticKind::SniperScope, WeaponMuzzleKind::Wrapped, WeaponUnderbarrelKind::LaserSight, WeaponMagKind::Standard, WeaponFinishKind::Coyote);
    configureWeaponZones(slotIdx, WeaponFinishKind::Coyote, WeaponFinishKind::Olive, WeaponFinishKind::Obsidian, 0.44f, 3);
  }
}

float GameSession::reloadProgress01() const {
  if (reloadTimer_ <= 0.0f || activeWeapon_ < 0 || activeWeapon_ >= static_cast<int>(weapons_.size())) return 0.0f;
  const float dur = std::max(0.15f, weapons_[static_cast<size_t>(activeWeapon_)].reloadTime);
  return std::clamp(1.0f - (reloadTimer_ / dur), 0.0f, 1.0f);
}

void GameSession::setGunsmithOpen(bool open) {
  gunsmithOpen_ = open;
  if (open) {
    if (activeWeapon_ >= 1 && activeWeapon_ < static_cast<int>(weapons_.size())) {
      gunsmithSlot_ = activeWeapon_;
    } else if (gunsmithSlot_ < 1 || gunsmithSlot_ >= static_cast<int>(weapons_.size())) {
      gunsmithSlot_ = 1;
    }
    setGunsmithCameraPreset(0);
  }
}

void GameSession::setGunsmithSlot(int slotIdx) {
  if (slotIdx < 1 || slotIdx >= static_cast<int>(weapons_.size())) return;
  gunsmithSlot_ = slotIdx;
  if (weapons_[static_cast<size_t>(slotIdx)].unlocked) {
    activeWeapon_ = slotIdx;
  }
}

void GameSession::orbitGunsmith(float dYawRad, float dPitchRad, float dZoom) {
  gunsmithYaw_ += dYawRad;
  gunsmithPitch_ = std::clamp(gunsmithPitch_ + dPitchRad, -0.72f, 0.78f);
  gunsmithZoom_ = std::clamp(gunsmithZoom_ + dZoom, 0.24f, 1.65f);
}

void GameSession::setGunsmithCameraPreset(int preset) {
  gunsmithPreset_ = std::clamp(preset, 0, 3);
  const auto& w = weapons_[static_cast<size_t>(std::clamp(gunsmithSlot_, 1, static_cast<int>(weapons_.size()) - 1))];
  const bool isPistol = (w.id == "pistol" || w.id == "pistol_sd");
  const bool isLongRifle = (w.id == "dmr" || w.id == "shotgun");
  switch (gunsmithPreset_) {
    case 0: // 3/4 Full-Weapon Studio Showcase
      gunsmithYaw_ = 1.12f;
      gunsmithPitch_ = 0.17f;
      gunsmithZoom_ = isPistol ? 0.50f : (isLongRifle ? 1.28f : 1.12f);
      gunsmithTargetOffset_ = isPistol ? glm::vec3(0.0f, 0.025f, 0.065f) : glm::vec3(0.0f, 0.032f, 0.225f);
      break;
    case 1: // Clean Orthogonal Full Side Profile
      gunsmithYaw_ = 1.5708f;
      gunsmithPitch_ = 0.04f;
      gunsmithZoom_ = isPistol ? 0.48f : (isLongRifle ? 1.34f : 1.18f);
      gunsmithTargetOffset_ = isPistol ? glm::vec3(0.0f, 0.025f, 0.065f) : glm::vec3(0.0f, 0.032f, 0.225f);
      break;
    case 2: // Zoom Optic, Mount & Glowing Reticle
      gunsmithYaw_ = 0.48f;
      gunsmithPitch_ = 0.12f;
      gunsmithZoom_ = 0.30f;
      gunsmithTargetOffset_ = isPistol ? glm::vec3(0.0f, 0.072f, 0.035f) : glm::vec3(0.0f, 0.112f, 0.095f);
      break;
    default: // Zoom Muzzle, Fluted Barrel & Forend Rail
      gunsmithYaw_ = 1.05f;
      gunsmithPitch_ = 0.12f;
      gunsmithZoom_ = isPistol ? 0.32f : 0.46f;
      gunsmithTargetOffset_ = isPistol ? glm::vec3(0.0f, 0.045f, 0.185f) : glm::vec3(0.0f, 0.052f, 0.485f);
      break;
  }
}

glm::vec3 GameSession::gunsmithAnchorPos(const PlayerController& player) const {
  const glm::vec3 p = player.position();
  return glm::vec3(p.x, 318.0f, p.z);
}

void GameSession::triggerGunsmithTestFire(AudioEngine* audio) {
  recoilImpulse_ = 1.0f;
  muzzleFlashTimer_ = 0.075f;
  if (audio) {
    const auto& w = weapons_[static_cast<size_t>(std::clamp(gunsmithSlot_, 1, static_cast<int>(weapons_.size()) - 1))];
    audio->playWeaponFire(w.id, w.suppressed);
  }
}

void GameSession::appendHeldWeaponMarkers(
  const glm::vec3& handWorldPos,
  float yawRad,
  float pitchRad,
  const WeaponSlotState& w,
  float recoil01,
  std::vector<WorldMarkerBox>& out
) {
  if (w.isMelee) return;

  glm::vec3 bodyCol, accCol;
  weaponFinishPalette(w.finish, bodyCol, accCol, nullptr);
  const glm::vec3 darkSteel(0.11f, 0.12f, 0.14f);

  const float kickPitch = pitchRad - recoil01 * 0.14f;
  const glm::quat qGun = glm::angleAxis(yawRad, glm::vec3(0.0f, 1.0f, 0.0f)) *
                         glm::angleAxis(kickPitch, glm::vec3(1.0f, 0.0f, 0.0f));

  auto emitPart = [&](const glm::vec3& localOff, const glm::vec3& sz, const glm::vec3& col, float rough = 0.28f, float metal = 0.78f, float em = 0.0f) {
    WorldMarkerBox m;
    m.pos = handWorldPos + qGun * localOff;
    m.scale = sz;
    m.color = col;
    m.emissive = em;
    m.roughness = rough;
    m.metallic = metal;
    m.useQuat = true;
    m.rot = qGun;
    out.push_back(m);
  };

  if (w.id == "pistol" || w.id == "pistol_sd") {
    // Grip + Frame + Slide + Modular Muzzle + Reflex Dot + Rail Laser
    emitPart({0.0f, -0.02f, 0.02f}, {0.032f, 0.105f, 0.044f}, accCol, 0.55f, 0.15f);
    emitPart({0.0f, 0.042f, 0.095f}, {0.034f, 0.036f, 0.195f}, bodyCol, 0.25f, 0.85f);
    if (w.muzzle == WeaponMuzzleKind::Suppressor) {
      emitPart({0.0f, 0.042f, 0.265f}, {0.030f, 0.030f, 0.155f}, darkSteel, 0.34f, 0.72f);
    } else if (w.muzzle == WeaponMuzzleKind::Compensator) {
      emitPart({0.0f, 0.042f, 0.212f}, {0.035f, 0.036f, 0.048f}, accCol, 0.22f, 0.90f);
    }
    if (w.optic != WeaponOpticKind::IronSights) {
      emitPart({0.0f, 0.072f, 0.055f}, {0.028f, 0.026f, 0.038f}, darkSteel, 0.22f, 0.80f);
      emitPart({0.0f, 0.075f, 0.045f}, {0.009f, 0.009f, 0.006f}, {1.0f, 0.18f, 0.16f}, -1.0f, 0.0f, 2.8f);
    }
    if (w.underbarrel == WeaponUnderbarrelKind::LaserSight) {
      emitPart({0.0f, 0.015f, 0.145f}, {0.026f, 0.020f, 0.046f}, darkSteel, 0.30f, 0.70f);
    }
    if (w.mag != WeaponMagKind::Standard) {
      emitPart({0.0f, -0.088f, 0.012f}, {0.026f, 0.065f, 0.034f}, darkSteel, 0.35f, 0.65f);
    }
    return;
  }

  // Two-handed Rifles / SMG / Shotgun / DMR anchored at pistol grip (handWorldPos)
  const bool isSmg = (w.id == "smg");
  const bool isShotgun = (w.id == "shotgun");
  const bool isDmr = (w.id == "dmr");
  const float rxLen = isSmg ? 0.24f : (isDmr ? 0.36f : 0.30f);
  const float hgLen = isSmg ? 0.16f : (isDmr ? 0.34f : (isShotgun ? 0.36f : 0.26f));
  const float brlLen = isSmg ? 0.12f : (isDmr ? 0.28f : (isShotgun ? 0.24f : 0.18f));

  // Pistol grip, buttstock, receiver, handguard, and barrel
  emitPart({0.0f, -0.035f, 0.00f}, {0.034f, 0.11f, 0.046f}, accCol, 0.58f, 0.12f);
  emitPart({0.0f, 0.035f, -0.17f}, {0.040f, 0.095f, 0.22f}, accCol, 0.48f, 0.22f);
  emitPart({0.0f, 0.052f, 0.09f}, {0.048f, 0.076f, rxLen}, bodyCol, 0.26f, 0.84f);
  emitPart({0.0f, 0.052f, 0.09f + rxLen * 0.5f + hgLen * 0.5f - 0.01f}, {0.044f, 0.058f, hgLen}, bodyCol, 0.30f, 0.78f);
  const float muzzleBaseZ = 0.09f + rxLen * 0.5f + hgLen;
  emitPart({0.0f, 0.054f, muzzleBaseZ + brlLen * 0.45f}, {0.022f, 0.022f, brlLen}, darkSteel, 0.22f, 0.90f);
  if (isShotgun) {
    // Under-barrel tubular magazine
    emitPart({0.0f, 0.024f, muzzleBaseZ * 0.72f}, {0.024f, 0.024f, hgLen + 0.14f}, darkSteel, 0.28f, 0.82f);
  }

  // Modular Magazine (Standard / Extended / Drum)
  if (!isShotgun) {
    if (w.mag == WeaponMagKind::Drum) {
      emitPart({0.0f, -0.055f, 0.155f}, {0.115f, 0.115f, 0.068f}, darkSteel, 0.34f, 0.72f);
    } else {
      const float magH = (w.mag == WeaponMagKind::Extended) ? 0.19f : 0.135f;
      emitPart({0.0f, -0.035f - (magH - 0.135f) * 0.5f, 0.155f}, {0.030f, magH, 0.062f}, accCol, 0.38f, 0.55f);
    }
  }

  // Modular Muzzle (Suppressor / Compensator)
  const float tipZ = muzzleBaseZ + brlLen * 0.90f;
  if (w.muzzle == WeaponMuzzleKind::Suppressor) {
    emitPart({0.0f, 0.054f, tipZ + 0.09f}, {0.038f, 0.038f, 0.19f}, darkSteel, 0.32f, 0.75f);
  } else if (w.muzzle == WeaponMuzzleKind::Compensator) {
    emitPart({0.0f, 0.054f, tipZ + 0.03f}, {0.032f, 0.032f, 0.065f}, accCol, 0.20f, 0.92f);
  }

  // Modular Optic (Red Dot / Holo / ACOG / Variable Sniper Scope)
  switch (w.optic) {
    case WeaponOpticKind::IronSights:
      emitPart({0.0f, 0.098f, -0.01f}, {0.022f, 0.026f, 0.018f}, darkSteel);
      emitPart({0.0f, 0.098f, muzzleBaseZ - 0.02f}, {0.018f, 0.028f, 0.016f}, darkSteel);
      break;
    case WeaponOpticKind::RedDot:
      emitPart({0.0f, 0.106f, 0.09f}, {0.034f, 0.036f, 0.055f}, darkSteel);
      emitPart({0.0f, 0.110f, 0.075f}, {0.010f, 0.010f, 0.006f}, {1.0f, 0.16f, 0.14f}, -1.0f, 0.0f, 2.8f);
      break;
    case WeaponOpticKind::Holo:
      emitPart({0.0f, 0.110f, 0.095f}, {0.042f, 0.044f, 0.078f}, accCol);
      emitPart({0.0f, 0.114f, 0.072f}, {0.014f, 0.014f, 0.006f}, {0.18f, 1.0f, 0.42f}, -1.0f, 0.0f, 2.6f);
      break;
    case WeaponOpticKind::Acog:
      emitPart({0.0f, 0.114f, 0.085f}, {0.040f, 0.046f, 0.135f}, darkSteel);
      emitPart({0.0f, 0.116f, 0.022f}, {0.012f, 0.012f, 0.006f}, {1.0f, 0.35f, 0.12f}, -1.0f, 0.0f, 2.5f);
      break;
    case WeaponOpticKind::SniperScope:
      emitPart({0.0f, 0.120f, 0.105f}, {0.044f, 0.048f, 0.255f}, darkSteel);
      emitPart({0.0f, 0.120f, -0.018f}, {0.014f, 0.014f, 0.006f}, {0.22f, 0.92f, 1.0f}, -1.0f, 0.0f, 2.4f);
      break;
  }

  // Modular Underbarrel (Vertical Grip / Tactical Laser Box)
  if (w.underbarrel == WeaponUnderbarrelKind::VerticalGrip) {
    emitPart({0.0f, -0.012f, muzzleBaseZ - hgLen * 0.48f}, {0.028f, 0.088f, 0.032f}, accCol, 0.52f, 0.18f);
  } else if (w.underbarrel == WeaponUnderbarrelKind::LaserSight) {
    emitPart({0.026f, 0.058f, muzzleBaseZ - 0.06f}, {0.026f, 0.024f, 0.075f}, darkSteel, 0.28f, 0.72f);
    emitPart({0.028f, 0.058f, muzzleBaseZ - 0.02f}, {0.008f, 0.008f, 0.008f}, {0.15f, 1.0f, 0.38f}, -1.0f, 0.0f, 3.0f);
  }
}

void GameSession::init(const WorldData& world, PlayerController* player, PhysicsWorld* physics) {
  weapons_.clear();
  auto makeWep = [](
    const char* id, const char* name, const char* shortName,
    int price, int ammoPrice, float dmg, int pellets, float rpm,
    float spread, float adsSpread, float reloadT, float noiseR,
    bool autoFire, bool supp, bool melee, bool unlocked,
    int magSz, int resAmmo, int resMax,
    WeaponOpticKind optic, WeaponMuzzleKind muzzle, WeaponUnderbarrelKind under, WeaponMagKind mag, WeaponFinishKind fin
  ) {
    WeaponSlotState w;
    w.id = id; w.name = name; w.shortName = shortName;
    w.price = price; w.ammoPrice = ammoPrice; w.damage = dmg; w.pellets = pellets; w.rpm = rpm;
    w.spread = spread; w.adsSpread = adsSpread; w.reloadTime = reloadT; w.noiseRadius = noiseR;
    w.automatic = autoFire; w.suppressed = supp; w.isMelee = melee; w.unlocked = unlocked;
    w.magSize = magSz; w.baseMagSize = magSz; w.magAmmo = magSz;
    w.reserveAmmo = resAmmo; w.reserveMax = resMax;
    w.optic = optic; w.muzzle = muzzle; w.underbarrel = under; w.mag = mag; w.finish = fin;
    w.bodyFinish = fin;
    w.accentFinish = (fin == WeaponFinishKind::Obsidian) ? WeaponFinishKind::Coyote : WeaponFinishKind::Obsidian;
    w.hardwareFinish = WeaponFinishKind::Titanium;
    w.surfaceSheen = 0.50f;
    w.reticleColorIdx = 0;
    return w;
  };
  weapons_.push_back(makeWep("unarmed", "Iron Pit Boxing", "Fists", 0, 0, 18.0f, 1, 180.0f, 0.0f, 0.0f, 0.0f, 2.5f, false, true, true, true, 0, 0, 0, WeaponOpticKind::IronSights, WeaponMuzzleKind::Standard, WeaponUnderbarrelKind::None, WeaponMagKind::Standard, WeaponFinishKind::Obsidian));
  weapons_.push_back(makeWep("pistol", "Apex P226-SD", "P226-SD", 0, 45, 36.0f, 1, 420.0f, 0.008f, 0.002f, 1.45f, 4.0f, false, true, false, true, 15, 75, 120, WeaponOpticKind::RedDot, WeaponMuzzleKind::Suppressor, WeaponUnderbarrelKind::LaserSight, WeaponMagKind::Standard, WeaponFinishKind::Obsidian));
  weapons_.push_back(makeWep("carbine", "Vanguard M4A1-S", "M4A1-S", 850, 90, 38.0f, 1, 680.0f, 0.007f, 0.0015f, 2.1f, 7.5f, true, true, false, false, 30, 120, 210, WeaponOpticKind::Holo, WeaponMuzzleKind::Suppressor, WeaponUnderbarrelKind::VerticalGrip, WeaponMagKind::Standard, WeaponFinishKind::Obsidian));
  weapons_.push_back(makeWep("smg", "Spectre MP5-SD", "MP5-SD", 650, 75, 29.0f, 1, 780.0f, 0.011f, 0.003f, 1.85f, 5.5f, true, true, false, false, 30, 150, 240, WeaponOpticKind::RedDot, WeaponMuzzleKind::Suppressor, WeaponUnderbarrelKind::LaserSight, WeaponMagKind::Extended, WeaponFinishKind::Titanium));
  weapons_.push_back(makeWep("shotgun", "Breacher 870", "870 Tac", 700, 70, 19.0f, 8, 85.0f, 0.055f, 0.032f, 2.3f, 32.0f, false, false, false, false, 8, 40, 64, WeaponOpticKind::RedDot, WeaponMuzzleKind::Compensator, WeaponUnderbarrelKind::VerticalGrip, WeaponMagKind::Standard, WeaponFinishKind::Coyote));
  weapons_.push_back(makeWep("dmr", "MK14 EBR", "MK14", 1200, 110, 68.0f, 1, 240.0f, 0.005f, 0.0008f, 2.35f, 38.0f, false, false, false, false, 20, 80, 120, WeaponOpticKind::SniperScope, WeaponMuzzleKind::Compensator, WeaponUnderbarrelKind::LaserSight, WeaponMagKind::Standard, WeaponFinishKind::Coyote));
  firstPersonMode_ = false;
  adsBlend_ = 0.0f;
  gunsmithOpen_ = false;
  gunsmithSlot_ = 2;
  gunsmithAutoRotate_ = false;
  carriedNpcId_ = -1;
  bodiesDisposedCount_ = 0;
  oceanDisposalsCount_ = 0;
  totalHeadshots_ = 0;
  shotsFired_ = 0;
  shotsHit_ = 0;
  lastHitHeadshot_ = false;
  hasAimLaserDot_ = false;
  commsSpeaker_.clear();
  commsSubtitle_.clear();
  commsTimer_ = 0.0f;
  commsCooldown_ = 0.0f;
  streetBarkSpeaker_.clear();
  streetBarkText_.clear();
  streetBarkTimer_ = 0.0f;
  globalAmbientBarkCooldown_ = 0.0f;
  playerHornPulseTimer_ = 0.0f;
  playerCrashPulseTimer_ = 0.0f;

  activeWeapon_ = 0;
  vehicles_.clear();
  signalNodes_.clear();
  npcs_.clear();
  tracers_.clear();
  ownedVehicles_.fill(false);
  ownedVehicles_[static_cast<size_t>(VehicleModelKind::Golf)] = true; // Free starter car in Personal Garage!
  activePersonalVehicleId_ = -1;

  // Signalised intersections come from the world builder so the 3D mast arms,
  // the HUD, the lamp marker geometry and the AI phase all share one registry.
  signalGeo_.clear();
  if (!world.streetSignalNodes.empty()) {
    for (size_t i = 0; i < world.streetSignalNodes.size(); ++i) {
      const StreetSignalNode& g = world.streetSignalNodes[i];
      SignalIntersection node;
      node.id = static_cast<int>(i);
      node.pos = g.pos;
      node.phaseOffset = g.phaseOffset;
      signalNodes_.push_back(node);
      signalGeo_.push_back(g);
    }
  } else {
    for (size_t i = 0; i < world.roads.size(); ++i) {
      const auto& rA = world.roads[i];
      if (rA.isBridge || rA.samples.size() < 3) continue;
      for (size_t j = i + 1; j < world.roads.size(); ++j) {
        const auto& rB = world.roads[j];
        if (rB.isBridge || rB.samples.size() < 3) continue;
        for (size_t sa = 0; sa < rA.samples.size(); sa += 2) {
          const glm::vec3 pA = rA.samples[sa].pos;
          for (size_t sb = 0; sb < rB.samples.size(); sb += 2) {
            const glm::vec3 pB = rB.samples[sb].pos;
            if (glm::distance(glm::vec2(pA.x, pA.z), glm::vec2(pB.x, pB.z)) > 11.5f) continue;
            const size_t saNext = std::min(sa + 1, rA.samples.size() - 1);
            const size_t saPrev = sa > 0 ? sa - 1 : 0;
            const size_t sbNext = std::min(sb + 1, rB.samples.size() - 1);
            const size_t sbPrev = sb > 0 ? sb - 1 : 0;
            const glm::vec2 dA = glm::normalize(glm::vec2(rA.samples[saNext].pos.x - rA.samples[saPrev].pos.x,
                                                          rA.samples[saNext].pos.z - rA.samples[saPrev].pos.z) + glm::vec2(1e-5f, 0.0f));
            const glm::vec2 dB = glm::normalize(glm::vec2(rB.samples[sbNext].pos.x - rB.samples[sbPrev].pos.x,
                                                          rB.samples[sbNext].pos.z - rB.samples[sbPrev].pos.z) + glm::vec2(0.0f, 1e-5f));
            if (std::abs(glm::dot(dA, dB)) > 0.78f) continue;
            const glm::vec3 mid = 0.5f * (pA + pB);
            bool dup = false;
            for (const auto& existing : signalNodes_) {
              if (glm::distance(glm::vec2(existing.pos.x, existing.pos.z), glm::vec2(mid.x, mid.z)) < 34.0f) {
                dup = true;
                break;
              }
            }
            if (dup || signalNodes_.size() >= 64) continue;
            SignalIntersection node;
            node.id = static_cast<int>(signalNodes_.size());
            node.pos = glm::vec3(mid.x, world.heightfield.sampleHeight(mid.x, mid.z), mid.z);
            node.phaseOffset = static_cast<int>(signalNodes_.size() % 4);
            signalNodes_.push_back(node);
          }
        }
      }
    }
  }

  // Collect driveable & walkable road splines (including 2+ sample neighborhood avenues & crescents!)
  std::vector<size_t> longRoads;
  for (size_t ri = 0; ri < world.roads.size(); ++ri) {
    const auto& r = world.roads[ri];
    if (r.samples.size() >= 2 && glm::distance(r.samples.front().pos, r.samples.back().pos) >= 20.0f) {
      longRoads.push_back(ri);
    }
  }

  // 72 ambient traffic vehicles across all 17 road vehicle models (Golf, Mercedes, Offroad, Kraz, upgraded Ambulance, etc.)
  if (!longRoads.empty()) {
    const VehicleModelKind trafficKinds[18] = {
      VehicleModelKind::Golf,
      VehicleModelKind::Sedan,
      VehicleModelKind::Taxi,
      VehicleModelKind::Mercedes,
      VehicleModelKind::RangeRover,
      VehicleModelKind::PoliceCruiser,
      VehicleModelKind::Offroad,
      VehicleModelKind::Audi,
      VehicleModelKind::Challenger,
      VehicleModelKind::Delivery,
      VehicleModelKind::R8,
      VehicleModelKind::Golf,
      VehicleModelKind::Ambulance,
      VehicleModelKind::Firetruck,
      VehicleModelKind::Kraz,
      VehicleModelKind::Semi,
      VehicleModelKind::Mustang,
      VehicleModelKind::Ferrari,
    };
    const glm::vec3 trafficTints[8] = {
      {0.93f, 0.95f, 0.98f}, {0.18f, 0.44f, 0.88f}, {0.84f, 0.16f, 0.19f}, {0.17f, 0.19f, 0.23f},
      {0.18f, 0.66f, 0.42f}, {0.70f, 0.73f, 0.78f}, {0.92f, 0.68f, 0.15f}, {0.42f, 0.25f, 0.72f},
    };
    // 460 ambient vehicles, district-weighted: Downtown/Midtown/Freeway carry the
    // bulk of the city's traffic, while the hillside and seaport stay quiet.
    std::vector<float> roadWeight(longRoads.size(), 0.05f);
    float weightSum = 0.0f;
    for (size_t wi = 0; wi < longRoads.size(); ++wi) {
      const auto& wr = world.roads[longRoads[wi]];
      const auto& mid = wr.samples[wr.samples.size() / 2];
      const float dens = districtTrafficDensity(mid.pos.x, mid.pos.z);
      float tierBoost = 0.55f;
      if (wr.tier == "freeway") tierBoost = 1.35f;
      else if (wr.tier == "arterial") tierBoost = 1.15f;
      else if (wr.tier == "collector") tierBoost = 0.85f;
      roadWeight[wi] = 0.05f + dens * tierBoost;
      weightSum += roadWeight[wi];
    }
    std::vector<float> roadCum(longRoads.size(), 0.0f);
    {
      float acc = 0.0f;
      for (size_t wi = 0; wi < longRoads.size(); ++wi) {
        acc += roadWeight[wi] / std::max(1e-5f, weightSum);
        roadCum[wi] = acc;
      }
    }
    auto pickTrafficRoad = [&](uint32_t salt) -> size_t {
      const float r = hashfStatic(salt * 2654435761u + 97u);
      for (size_t wi = 0; wi < roadCum.size(); ++wi) {
        if (r <= roadCum[wi]) return longRoads[wi];
      }
      return longRoads.back();
    };
    for (int i = 0; i < 460; ++i) {
      VehicleEntity v;
      v.id = nextVehicleId_++;
      v.kind = trafficKinds[i % 18];
      const VehicleSpec& sp = vehicleSpec(v.kind);
      v.isAmbientTraffic = true;
      v.roadIdx = pickTrafficRoad(static_cast<uint32_t>(i * 37 + 11));
      const auto& seg = world.roads[v.roadIdx];
      const float maxS = static_cast<float>(seg.samples.size() - 1);
      v.samplePos = std::fmod(static_cast<float>(i) * 2.13f, std::max(1.0f, maxS - 0.1f));
      v.speed = (v.kind == VehicleModelKind::Semi || v.kind == VehicleModelKind::Firetruck || v.kind == VehicleModelKind::Kraz)
        ? 9.5f + static_cast<float>(i % 4)
        : 12.0f + static_cast<float>((i * 5) % 8);
      v.vxLocal = v.speed;
      v.forward = (i % 2) == 0;
      // lane index within the carriageway (curb lane = 0)
      const int laneCount = std::clamp(static_cast<int>(seg.width / 3.5f), 2, 6);
      v.aiLane = static_cast<int32_t>((i * 7 + (i / 18)) % laneCount);
      const float laneW = std::max(2.8f, std::min(3.6f, seg.width / static_cast<float>(laneCount)));
      v.laneOffset = std::min(1.7f + static_cast<float>(v.aiLane) * laneW, seg.width * 0.5f - 1.1f);
      v.aiLaneOffsetTarget = v.laneOffset;
      v.maxSpeed = sp.maxSpeed;
      v.accel = sp.accel;
      v.rpm = sp.idleRpm + 900.0f;
      if (v.kind == VehicleModelKind::Taxi) {
        v.colorTint = {0.98f, 0.78f, 0.14f};
      } else if (v.kind == VehicleModelKind::PoliceCruiser || v.kind == VehicleModelKind::Ambulance ||
                 v.kind == VehicleModelKind::Firetruck || v.kind == VehicleModelKind::Delivery) {
        v.colorTint = glm::vec3(1.0f);
      } else {
        v.colorTint = trafficTints[i % 8];
      }
      // Initialize initial world pose on road spline so frame 0 has exact positions
      const size_t i0 = std::min<size_t>(static_cast<size_t>(v.samplePos), seg.samples.size() - 2);
      const float f = std::clamp(v.samplePos - static_cast<float>(i0), 0.0f, 1.0f);
      const auto& s0 = seg.samples[i0];
      const auto& s1 = seg.samples[i0 + 1];
      const glm::vec3 p = glm::mix(s0.pos, s1.pos, f);
      const glm::vec3 delta = s1.pos - s0.pos;
      const float dLen = glm::length(delta);
      const glm::vec3 dir = (dLen > 1e-4f) ? ((v.forward ? 1.0f : -1.0f) * (delta / dLen)) : glm::vec3(0.0f, 0.0f, 1.0f);
      const glm::vec3 wp = p + glm::vec3(s0.rx, 0.0f, s0.rz) * (v.forward ? v.laneOffset : -v.laneOffset);
      const float roadY = seg.isBridge ? wp.y : world.heightfield.sampleHeight(wp.x, wp.z);
      v.pos = glm::vec3(wp.x, roadY + 0.03f, wp.z);
      v.yawRad = std::atan2(dir.x, dir.z);
      vehicles_.push_back(v);
    }
  }

  // Parked hero, Dealership showcase & district vehicles + 5 docked Boats + 3 flyable Helicopters
  struct ParkedSpec { VehicleModelKind kind; float x; float z; float yaw; glm::vec3 tint; };
  const ParkedSpec parked[] = {
    {VehicleModelKind::Mustang, world.spawnPos.x + 7.0f, world.spawnPos.z + 5.5f, 0.35f, {0.85f, 0.14f, 0.18f}},
    {VehicleModelKind::Golf, world.spawnPos.x - 9.0f, world.spawnPos.z + 6.5f, -0.4f, {0.15f, 0.44f, 0.92f}},
    {VehicleModelKind::R8, 34.0f, -86.0f, 1.57f, {0.92f, 0.88f, 0.90f}},
    // Westgate Luxury Motorsport Showroom (Downtown 56, -118)
    {VehicleModelKind::Ferrari, 52.0f, -118.0f, 0.45f, {0.88f, 0.12f, 0.15f}},
    {VehicleModelKind::Mercedes, 60.0f, -118.0f, -0.45f, {0.16f, 0.17f, 0.20f}},
    {VehicleModelKind::Ambulance, 188.0f, 44.0f, 1.57f, {1.0f, 1.0f, 1.0f}},
    {VehicleModelKind::PoliceCruiser, 196.0f, 44.0f, 1.57f, {1.0f, 1.0f, 1.0f}},
    {VehicleModelKind::Taxi, -402.0f, -74.0f, 0.0f, {0.98f, 0.78f, 0.14f}},
    {VehicleModelKind::Challenger, -692.0f, 36.0f, -1.57f, {0.18f, 0.42f, 0.88f}},
    {VehicleModelKind::Mustang, world.fightPitPos.x - 16.0f, world.fightPitPos.z - 8.0f, 0.7f, {0.12f, 0.48f, 0.88f}},
    {VehicleModelKind::Kraz, 625.0f, 425.0f, 0.0f, {0.28f, 0.36f, 0.24f}},
    {VehicleModelKind::Audi, -120.0f, 835.0f, 0.0f, {0.82f, 0.84f, 0.88f}},
    {VehicleModelKind::Offroad, -126.0f, -958.0f, 2.4f, {0.90f, 0.55f, 0.14f}}, // Foothills Observatory 4x4!
    {VehicleModelKind::RangeRover, -955.0f, 365.0f, 0.8f, {0.18f, 0.42f, 0.30f}}, // Pelican Key SUV!
    // Docked Speedboats & Cruisers
    {VehicleModelKind::Speedboat, -748.0f, 42.0f, -1.57f, {0.95f, 0.95f, 0.98f}},
    {VehicleModelKind::CruiserBoat, -752.0f, -12.0f, -1.45f, {0.92f, 0.94f, 0.96f}},
    {VehicleModelKind::Speedboat, 655.0f, 465.0f, 1.2f, {0.92f, 0.22f, 0.20f}},
    {VehicleModelKind::Speedboat, -912.0f, 305.0f, -0.7f, {0.20f, 0.65f, 0.95f}},
    {VehicleModelKind::CruiserBoat, -612.0f, 252.0f, 0.25f, {0.94f, 0.95f, 0.97f}}, // Venice Canals Marina
    // Flyable Helicopters (Downtown Plaza Helipad, Foothills Observatory & Westgate Airport)
    {VehicleModelKind::Helicopter, 32.0f, -108.0f, 0.0f, {0.20f, 0.24f, 0.30f}},
    {VehicleModelKind::Helicopter, -104.0f, -966.0f, 2.8f, {0.15f, 0.44f, 0.90f}},
    {VehicleModelKind::Helicopter, 24.0f, 935.0f, 3.14f, {0.85f, 0.22f, 0.18f}},
    // Flyable Fixed-Wing Aircraft (South Airport Runway & Seaport Cargo Strip)
    {VehicleModelKind::ExecutiveJet, -120.0f, 960.0f, 1.57f, {0.95f, 0.96f, 0.98f}},
    {VehicleModelKind::PropPlane,     -72.0f, 955.0f, 1.57f, {0.92f, 0.24f, 0.18f}},
    {VehicleModelKind::PropPlane,     595.0f, 360.0f, 0.0f,  {0.18f, 0.56f, 0.94f}},
  };
  for (const auto& ps : parked) {
    const VehicleSpec& sp = vehicleSpec(ps.kind);
    VehicleEntity v;
    v.id = nextVehicleId_++;
    v.kind = ps.kind;
    v.isBoat = sp.isBoat;
    v.isAircraft = sp.isAircraft;
    const float y = sp.isBoat
      ? (oceanWaveHeight(ps.x, ps.z, 0.0f) + 0.05f)
      : (world.heightfield.sampleHeight(ps.x, ps.z) + 0.03f);
    v.pos = glm::vec3(ps.x, y, ps.z);
    v.yawRad = ps.yaw;
    v.colorTint = ps.tint;
    v.maxSpeed = sp.maxSpeed;
    v.accel = sp.accel;
    v.rpm = sp.idleRpm;
    vehicles_.push_back(v);
  }

  // 1,320+ diverse district-aware civilians (10x density! Zero businessman clones — business.glb is exclusive to Julian Voss!)
  if (!longRoads.empty()) {
    auto hashU32 = [](uint32_t x) -> uint32_t {
      x ^= x >> 16;
      x *= 0x7feb352du;
      x ^= x >> 15;
      x *= 0x846ca68bu;
      x ^= x >> 16;
      return x;
    };

    auto configureDistrictCivilian = [&](NpcEntity& ped, float wx, float wz, uint32_t seed) {
      const uint32_t h1 = hashU32(seed * 747796405u + 2891336453u);
      const uint32_t h2 = hashU32(h1 + 0x9e3779b9u);
      const uint32_t h3 = hashU32(h2 + 0x85ebca6bu);

      const bool isCoastal    = (wx < -520.0f);
      const bool isDeepBeach  = (wx < -625.0f);
      const bool isIndustrial = (wx > 360.0f || wz > 420.0f);
      const bool isParkZone   = (wx > -340.0f && wx < 280.0f && wz < -240.0f);

      // Never spawn NpcModelKind::Business so no pedestrian ever looks like protagonist Julian Voss!
      const uint32_t roll = h1 % 100u;
      if (isCoastal) {
        if (roll < 36u) {
          ped.kind = NpcModelKind::Sports;
          ped.variantIdx = (isDeepBeach && (roll < 12u)) ? 0u : static_cast<uint8_t>(1u + (h2 % 3u));
        } else if (roll < 72u) {
          ped.kind = NpcModelKind::Civilian;
          ped.variantIdx = static_cast<uint8_t>(h2 % 6u);
        } else if (roll < 92u) {
          ped.kind = NpcModelKind::Delivery;
          ped.variantIdx = static_cast<uint8_t>(h2 % 4u);
        } else {
          ped.kind = NpcModelKind::Security;
          ped.variantIdx = 0u;
        }
      } else if (isIndustrial) {
        if (roll < 36u) {
          ped.kind = NpcModelKind::Construction;
          ped.variantIdx = static_cast<uint8_t>(h2 % 3u);
        } else if (roll < 70u) {
          ped.kind = NpcModelKind::Delivery;
          ped.variantIdx = static_cast<uint8_t>(h2 % 5u);
        } else if (roll < 84u) {
          ped.kind = NpcModelKind::Firefighter;
          ped.variantIdx = static_cast<uint8_t>(h2 % 2u);
        } else {
          ped.kind = NpcModelKind::Civilian;
          ped.variantIdx = static_cast<uint8_t>(h2 % 6u);
        }
      } else if (isParkZone) {
        if (roll < 34u) {
          ped.kind = NpcModelKind::Sports;
          ped.variantIdx = static_cast<uint8_t>(1u + (h2 % 3u));
        } else if (roll < 72u) {
          ped.kind = NpcModelKind::Civilian;
          ped.variantIdx = static_cast<uint8_t>(h2 % 6u);
        } else if (roll < 92u) {
          ped.kind = NpcModelKind::Delivery;
          ped.variantIdx = static_cast<uint8_t>(h2 % 5u);
        } else {
          ped.kind = NpcModelKind::Construction;
          ped.variantIdx = static_cast<uint8_t>(h2 % 3u);
        }
      } else {
        // Downtown / Sovereign Hills / Central Avenues
        if (roll < 42u) {
          ped.kind = NpcModelKind::Civilian;
          ped.variantIdx = static_cast<uint8_t>(h2 % 6u);
        } else if (roll < 70u) {
          ped.kind = NpcModelKind::Delivery;
          ped.variantIdx = static_cast<uint8_t>(h2 % 5u);
        } else if (roll < 84u) {
          ped.kind = NpcModelKind::Sports;
          ped.variantIdx = static_cast<uint8_t>(1u + (h2 % 3u));
        } else if (roll < 92u) {
          ped.kind = NpcModelKind::Construction;
          ped.variantIdx = static_cast<uint8_t>(h2 % 3u);
        } else if (roll < 96u) {
          ped.kind = NpcModelKind::Firefighter;
          ped.variantIdx = static_cast<uint8_t>(h2 % 2u);
        } else {
          ped.kind = NpcModelKind::Security;
          ped.variantIdx = 0u;
        }
      }

      assignNpcPersonalityAndVoice(
        seed,
        static_cast<uint8_t>(ped.kind),
        isIndustrial,
        isCoastal,
        ped.personality,
        ped.voicePitch
      );
      if (ped.personality == NpcPersonality::Tough || ped.personality == NpcPersonality::Hothead) {
        ped.maxHp = 105.0f;
        ped.hp = 105.0f;
      }

      // Natural human height diversity (0.92x .. 1.07x -> ~1.66m to 1.94m) & desynchronized animation clock
      ped.heightScale = 0.92f + (static_cast<float>(h3 & 0xFFu) / 255.0f) * 0.15f;
      ped.animTime = static_cast<float>((h3 >> 8) & 0xFFu) * 0.09f;
      ped.colorTint = glm::vec3(1.0f); // Pure PBR tailored albedo — zero unnatural skin tinting!

      // Assign authentic activity, gait speed & carried everyday prop
      const uint32_t propRoll = (h3 >> 16) % 100u;
      if (ped.kind == NpcModelKind::Sports && ped.variantIdx >= 1u) {
        ped.activity = CivilianActivity::Jogging;
        ped.walkSpeed = 2.95f + (static_cast<float>(h2 & 31u) / 31.0f) * 0.55f;
        ped.animClip = "Run";
        ped.carriedProp = CivilianPropKind::None;
      } else if (ped.kind == NpcModelKind::Delivery && ped.variantIdx == 4u) {
        ped.activity = CivilianActivity::BriskCommute;
        ped.walkSpeed = 1.68f + (static_cast<float>(h2 & 15u) / 15.0f) * 0.22f;
        ped.carriedProp = (propRoll < 72u) ? CivilianPropKind::Parcel : CivilianPropKind::Phone;
      } else if (ped.personality == NpcPersonality::Nosy) {
        ped.activity = CivilianActivity::Strolling;
        ped.walkSpeed = 1.30f + (static_cast<float>(h2 & 31u) / 31.0f) * 0.38f;
        ped.carriedProp = CivilianPropKind::Phone;
      } else if (ped.kind == NpcModelKind::Civilian) {
        ped.activity = (propRoll < 30u) ? CivilianActivity::BriskCommute : CivilianActivity::Strolling;
        ped.walkSpeed = 1.24f + (static_cast<float>(h2 & 31u) / 31.0f) * 0.48f;
        if (propRoll < 28u) ped.carriedProp = CivilianPropKind::Phone;
        else if (propRoll < 52u) ped.carriedProp = CivilianPropKind::Coffee;
        else if (propRoll < 74u) ped.carriedProp = CivilianPropKind::ShoppingBag;
      } else {
        ped.activity = CivilianActivity::Strolling;
        ped.walkSpeed = 1.32f + (static_cast<float>(h2 & 31u) / 31.0f) * 0.36f;
        if (ped.kind == NpcModelKind::Delivery && propRoll < 32u) ped.carriedProp = CivilianPropKind::Coffee;
      }
      ped.activityTimer = 5.0f + static_cast<float>(h1 % 14u);
      ped.barkCooldown = static_cast<float>((h2 >> 4) % 90u) * 0.10f;
    };

    npcs_.reserve(1400);

    // Gather road segments right around player's initial spawn neighborhood so streets are immediately lively!
    struct SpawnRoadSample {
      size_t roadIdx = 0;
      float samplePos = 0.0f;
    };
    // Subdivide ALL non-bridge roads (including 2-sample straight Downtown boulevards!) into ~14m arc-length sidewalk slots!
    std::vector<SpawnRoadSample> allCitySamples;
    std::vector<SpawnRoadSample> nearSpawnSamples;
    allCitySamples.reserve(2048);
    nearSpawnSamples.reserve(256);
    const glm::vec2 spawnXZ(world.spawnPos.x, world.spawnPos.z);
    for (size_t ri = 0; ri < world.roads.size(); ++ri) {
      const auto& seg = world.roads[ri];
      if (seg.isBridge || seg.samples.size() < 2) continue;
      for (size_t si = 0; si + 1 < seg.samples.size(); ++si) {
        const glm::vec3 p0 = seg.samples[si].pos;
        const glm::vec3 p1 = seg.samples[si + 1].pos;
        const float subLen = glm::length(glm::vec2(p1.x - p0.x, p1.z - p0.z));
        const int subSteps = std::clamp(static_cast<int>(subLen / 14.0f), 1, 64);
        for (int k = 0; k < subSteps; ++k) {
          const float frac = (static_cast<float>(k) + 0.5f) / static_cast<float>(subSteps);
          const glm::vec3 pm = glm::mix(p0, p1, frac);
          const float exactS = static_cast<float>(si) + frac;
          allCitySamples.push_back({ri, exactS});
          // Weight Downtown, Beachfront & Harbor avenues 2x so central districts feel bustling from frame 0
          if (std::abs(pm.x) < 280.0f && std::abs(pm.z) < 280.0f) {
            allCitySamples.push_back({ri, exactS});
          }
          const float d = glm::distance(glm::vec2(pm.x, pm.z), spawnXZ);
          if (d >= 28.0f && d <= 148.0f) {
            nearSpawnSamples.push_back({ri, exactS});
          }
        }
      }
    }

    auto isOpenSkySidewalk = [&](float x, float z, float& outGroundY) -> bool {
      const float terrY = world.heightfield.sampleHeight(x, z);
      if (terrY < 1.4f) return false;
      outGroundY = terrY;
      if (physics) {
        const RaycastHit skyHit = physics->raycastStatic({x, terrY + 75.0f, z}, {0.0f, -1.0f, 0.0f}, 78.0f);
        // Buildings are >= 7m tall; palm trees (~4.5m) & streetlamps (~5.5m) are fine to walk beneath!
        if (skyHit.hit && skyHit.position.y > terrY + 6.5f) return false;
        outGroundY = physics->groundHeightAt(x, z, terrY, 2.2f);
        if (std::abs(outGroundY - terrY) > 1.6f) return false;
      }
      return true;
    };

    // 4 guaranteed isolated scenic-park / coastal lookouts (> 32m clear of all roads & buildings for stealth takedowns)
    std::vector<glm::vec2> loneSpots;
    for (float lx = -420.0f; lx <= 420.0f && loneSpots.size() < 4; lx += 68.0f) {
      for (float lz = -420.0f; lz <= 420.0f && loneSpots.size() < 4; lz += 68.0f) {
        if (glm::distance(glm::vec2(lx, lz), spawnXZ) < 200.0f) continue;
        float gY = 0.0f, behindY = 0.0f;
        if (!isOpenSkySidewalk(lx, lz, gY) || gY < 2.4f || gY > 18.0f) continue;
        if (!isOpenSkySidewalk(lx, lz - 1.45f, behindY) || std::abs(behindY - gY) > 0.20f) continue;
        bool nearAnyRoad = false;
        for (const auto& cs : allCitySamples) {
          const auto& seg = world.roads[cs.roadIdx];
          const size_t si = std::min<size_t>(static_cast<size_t>(cs.samplePos), seg.samples.size() - 2);
          const float f = std::clamp(cs.samplePos - static_cast<float>(si), 0.0f, 1.0f);
          const glm::vec3 rp = glm::mix(seg.samples[si].pos, seg.samples[si + 1].pos, f);
          if (glm::distance(glm::vec2(lx, lz), glm::vec2(rp.x, rp.z)) < 34.0f) {
            nearAnyRoad = true;
            break;
          }
        }
        if (nearAnyRoad) continue;
        bool tooClose = false;
        for (const auto& prev : loneSpots) {
          if (glm::distance(prev, glm::vec2(lx, lz)) < 75.0f) tooClose = true;
        }
        if (tooClose) continue;

        NpcEntity lone;
        lone.id = nextNpcId_++;
        lone.role = EnemyRole::Civilian;
        lone.roadIdx = world.roads.size();
        lone.maxHp = lone.hp = 80.0f;
        lone.pos = glm::vec3(lx, gY + 0.05f, lz);
        lone.homePos = lone.pos;
        lone.yawRad = 0.0f;
        configureDistrictCivilian(lone, lx, lz, static_cast<uint32_t>(9000 + loneSpots.size()));
        lone.personality = NpcPersonality::Friendly;
        lone.activity = CivilianActivity::WindowShopping;
        lone.animClip = "Idle";
        npcs_.push_back(lone);
        loneSpots.push_back({lx, lz});
      }
    }
    auto nearLoneSpot = [&](float x, float z) {
      for (const auto& ls : loneSpots) {
        if (glm::distance(ls, glm::vec2(x, z)) < 32.0f) return true;
      }
      return false;
    };
    auto isLoneRoad = [&](size_t) { return false; };

    // 1,240 mobile sidewalk commuters, joggers, shoppers, couriers & street hotheads (10x+ the legacy 108!)
    for (int i = 0; i < 1240; ++i) {
      NpcEntity ped;
      ped.id = nextNpcId_++;
      ped.role = EnemyRole::Civilian;
      if (i < 120 && !nearSpawnSamples.empty()) {
        const auto& ns = nearSpawnSamples[static_cast<size_t>(i * 7 + 3) % nearSpawnSamples.size()];
        ped.roadIdx = ns.roadIdx;
        const float maxS = static_cast<float>(world.roads[ped.roadIdx].samples.size() - 1);
        ped.samplePos = std::clamp(ns.samplePos + static_cast<float>(i % 5 - 2) * 0.04f, 0.02f, std::max(0.05f, maxS - 0.02f));
      } else if (!allCitySamples.empty()) {
        const auto& cs = allCitySamples[static_cast<size_t>(hashU32(static_cast<uint32_t>(i * 2654435761u + 17u))) % allCitySamples.size()];
        ped.roadIdx = cs.roadIdx;
        const float maxS = static_cast<float>(world.roads[ped.roadIdx].samples.size() - 1);
        ped.samplePos = std::clamp(cs.samplePos, 0.02f, std::max(0.05f, maxS - 0.02f));
      } else {
        ped.roadIdx = longRoads[static_cast<size_t>(i * 11 + 3) % longRoads.size()];
        const auto& seg = world.roads[ped.roadIdx];
        const float maxS = static_cast<float>(seg.samples.size() - 1);
        ped.samplePos = std::fmod(static_cast<float>(i) * 0.73f + 0.21f, std::max(1.0f, maxS - 0.1f));
      }
      const auto& seg = world.roads[ped.roadIdx];
      if (isLoneRoad(ped.roadIdx)) continue;
      ped.forward = (i % 2) == 0;
      ped.sidewalkOffset = seg.width * 0.5f + 0.55f + static_cast<float>((i * 7) % 8) * 0.11f;
      ped.animClip = "Walk";
      ped.maxHp = 80.0f;
      ped.hp = 80.0f;
      const size_t si = std::min<size_t>(static_cast<size_t>(ped.samplePos), seg.samples.size() - 1);
      const size_t siNext = std::min<size_t>(si + 1, seg.samples.size() - 1);
      const float frac = std::clamp(ped.samplePos - static_cast<float>(si), 0.0f, 1.0f);
      const glm::vec3 baseP = glm::mix(seg.samples[si].pos, seg.samples[siNext].pos, frac);
      const auto& sp = seg.samples[si];
      float sideSgn = ped.forward ? 1.0f : -1.0f;
      float px = baseP.x + sp.rx * ped.sidewalkOffset * sideSgn;
      float pz = baseP.z + sp.rz * ped.sidewalkOffset * sideSgn;
      float groundY = 0.0f;
      if (!isOpenSkySidewalk(px, pz, groundY)) {
        // Try the opposite sidewalk of the street before skipping!
        sideSgn = -sideSgn;
        ped.forward = !ped.forward;
        px = baseP.x + sp.rx * ped.sidewalkOffset * sideSgn;
        pz = baseP.z + sp.rz * ped.sidewalkOffset * sideSgn;
        if (!isOpenSkySidewalk(px, pz, groundY)) continue;
      }
      if (nearLoneSpot(px, pz)) continue;
      if (glm::distance(glm::vec2(px, pz), spawnXZ) < 26.0f ||
          (std::abs(px - spawnXZ.x) < 14.0f && std::abs(pz - spawnXZ.y) < 85.0f)) continue;
      ped.pos = glm::vec3(px, groundY + 0.05f, pz);
      ped.homePos = ped.pos;
      configureDistrictCivilian(ped, px, pz, static_cast<uint32_t>(i + 101));
      npcs_.push_back(ped);
    }

    // 130 sidewalk & promenade conversational pairs (260 social civilians chatting — 10x+ the legacy 12 pairs!)
    for (int p = 0; p < 130; ++p) {
      const SpawnRoadSample pickedPair = (p < 22 && !nearSpawnSamples.empty())
        ? nearSpawnSamples[static_cast<size_t>(p * 5 + 1) % nearSpawnSamples.size()]
        : (!allCitySamples.empty()
            ? allCitySamples[static_cast<size_t>(hashU32(static_cast<uint32_t>(p * 747796405u + 91u))) % allCitySamples.size()]
            : SpawnRoadSample{longRoads[static_cast<size_t>(p * 7 + 2) % longRoads.size()], 0.5f});
      const size_t rIdx = pickedPair.roadIdx;
      const auto& seg = world.roads[rIdx];
      if (seg.samples.size() < 2 || isLoneRoad(rIdx)) continue;
      const size_t si = std::min<size_t>(static_cast<size_t>(pickedPair.samplePos), seg.samples.size() - 2);
      const float fracP = std::clamp(pickedPair.samplePos - static_cast<float>(si), 0.0f, 1.0f);
      const glm::vec3 pairBaseP = glm::mix(seg.samples[si].pos, seg.samples[si + 1].pos, fracP);
      const auto& sp = seg.samples[si];
      const float sideSgn = (p % 2 == 0) ? 1.0f : -1.0f;
      const float swOff = seg.width * 0.5f + 1.05f;
      const glm::vec2 centerXZ(pairBaseP.x + sp.rx * swOff * sideSgn, pairBaseP.z + sp.rz * swOff * sideSgn);
      // Keep clear of Legion Square contract center (0, 0), spawn driveway, lone stealth spots & water
      if (glm::length(centerXZ) < 38.0f || glm::distance(centerXZ, spawnXZ) < 26.0f || nearLoneSpot(centerXZ.x, centerXZ.y) ||
          (std::abs(centerXZ.x - spawnXZ.x) < 14.0f && std::abs(centerXZ.y - spawnXZ.y) < 85.0f)) {
        continue;
      }
      float pairGroundY = 0.0f;
      if (!isOpenSkySidewalk(centerXZ.x, centerXZ.y, pairGroundY)) continue;
      const glm::vec2 tang = glm::normalize(glm::vec2(-sp.rz, sp.rx));
      NpcEntity a{}, b{};
      a.id = nextNpcId_++;
      b.id = nextNpcId_++;
      a.role = b.role = EnemyRole::Civilian;
      a.roadIdx = b.roadIdx = rIdx;
      a.maxHp = a.hp = b.maxHp = b.hp = 80.0f;
      const glm::vec2 posA = centerXZ - tang * 0.56f;
      const glm::vec2 posB = centerXZ + tang * 0.56f;
      a.pos = glm::vec3(posA.x, world.heightfield.sampleHeight(posA.x, posA.y) + 0.05f, posA.y);
      b.pos = glm::vec3(posB.x, world.heightfield.sampleHeight(posB.x, posB.y) + 0.05f, posB.y);
      a.homePos = a.pos;
      b.homePos = b.pos;
      a.yawRad = std::atan2(posB.x - posA.x, posB.y - posA.y);
      b.yawRad = std::atan2(posA.x - posB.x, posA.y - posB.y);
      configureDistrictCivilian(a, a.pos.x, a.pos.z, static_cast<uint32_t>(5000 + p * 2));
      configureDistrictCivilian(b, b.pos.x, b.pos.z, static_cast<uint32_t>(5001 + p * 2));
      if (a.kind == NpcModelKind::Sports && a.variantIdx == 0u) a.variantIdx = 1u;
      if (b.kind == NpcModelKind::Sports && b.variantIdx == 0u) b.variantIdx = 2u;
      if (a.carriedProp == CivilianPropKind::Parcel) a.carriedProp = CivilianPropKind::Coffee;
      if (b.carriedProp == CivilianPropKind::Parcel) b.carriedProp = CivilianPropKind::Phone;
      a.activity = b.activity = CivilianActivity::Conversing;
      a.animClip = b.animClip = "Idle";
      a.socialPartnerId = b.id;
      b.socialPartnerId = a.id;
      npcs_.push_back(a);
      npcs_.push_back(b);
    }
  }

  // Iron Pit 8-fighter roster + 3-match fight card + Tier 1 spawn
  pitRoster_ = {
    {"\"Scrapyard\" Rico", "Brawler", "9-4", 0.92f, 0.95f, 0.90f, {0.78f, 0.58f, 0.44f}, {0.84f, 0.16f, 0.16f}, {0.09f, 0.07f, 0.06f}},
    {"Darius \"Brick\" Cole", "Slugger", "12-3", 1.15f, 0.85f, 1.05f, {0.42f, 0.28f, 0.20f}, {0.15f, 0.45f, 0.88f}, {0.06f, 0.05f, 0.05f}},
    {"Kaito \"Razor\" Sato", "Counter", "14-2", 0.96f, 1.24f, 1.08f, {0.88f, 0.72f, 0.58f}, {0.92f, 0.72f, 0.14f}, {0.07f, 0.07f, 0.09f}},
    {"\"Hammer\" Kowalski", "Heavyweight", "16-4", 1.28f, 0.80f, 1.12f, {0.90f, 0.72f, 0.62f}, {0.20f, 0.75f, 0.42f}, {0.32f, 0.24f, 0.14f}},
    {"Mateo \"El Diablo\" Cruz", "Champion", "21-1", 1.26f, 1.18f, 1.22f, {0.72f, 0.52f, 0.38f}, {0.88f, 0.18f, 0.55f}, {0.06f, 0.05f, 0.05f}},
    {"Viktor \"The Bear\" Volkov", "Grappler", "11-5", 1.20f, 0.82f, 1.02f, {0.88f, 0.70f, 0.60f}, {0.48f, 0.22f, 0.85f}, {0.22f, 0.16f, 0.11f}},
    {"\"Slick\" Eddie Morales", "Boxer-Puncher", "13-6", 0.94f, 1.16f, 0.96f, {0.76f, 0.56f, 0.42f}, {0.14f, 0.78f, 0.82f}, {0.08f, 0.07f, 0.06f}},
    {"Tariq \"Steel\" Mensah", "Pressure", "15-3", 1.12f, 1.08f, 1.06f, {0.36f, 0.24f, 0.17f}, {0.96f, 0.46f, 0.12f}, {0.05f, 0.05f, 0.05f}},
  };
  spectatorBout_ = SpectatorBoutState{};
  refreshFightCard();
  spawnIronPitTier(1, world);

  // Surveillance Hit Contracts
  contracts_.clear();
  contracts_.push_back({"hit_port_auditor", "H1", "The Port Auditor", "Marcus Bell", "Seaport Docks", {635.0f, world.heightfield.sampleHeight(635.0f, 432.0f), 432.0f}, 3000, 1000, false});
  contracts_.push_back({"hit_cartel_broker", "H2", "Cartel Broker", "Viktor Vance", "Legion Square", {38.0f, world.heightfield.sampleHeight(38.0f, -165.0f), -165.0f}, 4200, 1500, false});
  contracts_.push_back({"hit_harbor_syndicate", "H3", "Harbor Syndicate", "Nadia Kurosawa", "Del Sol Pier", {-706.0f, world.heightfield.sampleHeight(-706.0f, 40.0f), 40.0f}, 5500, 2000, false});

  // Street Races
  races_.clear();
  races_.push_back({
    "race_bayshore",
    "Bayshore Sprint",
    {16.0f, world.heightfield.sampleHeight(16.0f, -38.0f), -38.0f},
    3.14f,
    {
      {14.0f, world.heightfield.sampleHeight(14.0f, -180.0f), -180.0f},
      {-210.0f, world.heightfield.sampleHeight(-210.0f, -180.0f), -180.0f},
      {-450.0f, world.heightfield.sampleHeight(-450.0f, -130.0f), -130.0f},
      {-670.0f, world.heightfield.sampleHeight(-670.0f, -40.0f), -40.0f},
      {-695.0f, world.heightfield.sampleHeight(-695.0f, 110.0f), 110.0f},
    },
    1500,
    false,
  });
  races_.push_back({
    "race_skyline",
    "Downtown Skyline Circuit",
    {24.0f, world.heightfield.sampleHeight(24.0f, -82.0f), -82.0f},
    0.0f,
    {
      {196.0f, world.heightfield.sampleHeight(196.0f, 48.0f), 48.0f},
      {385.0f, world.heightfield.sampleHeight(385.0f, -56.0f), -56.0f},
      {112.0f, world.heightfield.sampleHeight(112.0f, -162.0f), -162.0f},
      {24.0f, world.heightfield.sampleHeight(24.0f, -82.0f), -82.0f},
    },
    1800,
    false,
  });
  races_.push_back({
    "race_seaport",
    "Seaport Freight Run",
    {370.0f, world.heightfield.sampleHeight(370.0f, 268.0f), 268.0f},
    0.0f,
    {
      {635.0f, world.heightfield.sampleHeight(635.0f, 432.0f), 432.0f},
      {350.0f, world.heightfield.sampleHeight(350.0f, 595.0f), 595.0f},
      {-120.0f, world.heightfield.sampleHeight(-120.0f, 850.0f), 850.0f},
    },
    2200,
    false,
  });

  // 6 Stunt Jumps
  stuntJumps_.clear();
  stuntJumps_.push_back({"stunt_pier", "Del Sol Boardwalk Leap", {-735.0f, world.heightfield.sampleHeight(-735.0f, -24.0f), -24.0f}, 4.71f, false});
  stuntJumps_.push_back({"stunt_downtown", "Civic Boulevard Overpass", {14.0f, world.heightfield.sampleHeight(14.0f, -135.0f), -135.0f}, 0.0f, false});
  stuntJumps_.push_back({"stunt_airport", "Runway Booster Ramp", {10.0f, world.heightfield.sampleHeight(10.0f, 960.0f), 960.0f}, 1.57f, false});
  stuntJumps_.push_back({"stunt_port", "Eastgate Cargo Launch", {585.0f, world.heightfield.sampleHeight(585.0f, 385.0f), 385.0f}, 3.14f, false});
  stuntJumps_.push_back({"stunt_canals", "Venice Canal Gap", {-505.0f, world.heightfield.sampleHeight(-505.0f, -315.0f), -315.0f}, 3.14f, false});
  stuntJumps_.push_back({"stunt_midtown", "Midtown Skyway Jump", {-335.0f, world.heightfield.sampleHeight(-335.0f, -140.0f), -140.0f}, 1.57f, false});

  // 4 Marts + 4 Westgate Customs Garages + 4 Open-World Gunsmith Armories + 4 Open-World Clothing Boutiques
  shops_.clear();
  shops_.push_back({"store_downtown",   "24/7 Westgate Mart (Civic)",        {-38.0f,  world.heightfield.sampleHeight(-38.0f, -125.0f),  -125.0f}, false, 0.0f, ShopKind::Mart});
  shops_.push_back({"store_delsol",     "24/7 Westgate Mart (Del Sol)",      {-692.0f, world.heightfield.sampleHeight(-692.0f, -72.0f),   -72.0f}, false, 0.0f, ShopKind::Mart});
  shops_.push_back({"store_oldquarter", "24/7 Westgate Mart (Old Quarter)",  {355.0f,  world.heightfield.sampleHeight(355.0f, -160.0f),  -160.0f}, false, 0.0f, ShopKind::Mart});
  shops_.push_back({"store_mirror",     "24/7 Westgate Mart (Mirror Park)",  {-162.0f, world.heightfield.sampleHeight(-162.0f, 295.0f),   295.0f}, false, 0.0f, ShopKind::Mart});

  shops_.push_back({"garage_downtown",  "Westgate Customs (Downtown)",       {112.0f,  world.heightfield.sampleHeight(112.0f, -135.0f),  -135.0f}, true,  0.0f, ShopKind::Garage});
  shops_.push_back({"garage_delsol",    "Westgate Customs (Del Sol)",        {-640.0f, world.heightfield.sampleHeight(-640.0f, 75.0f),     75.0f}, true,  0.0f, ShopKind::Garage});
  shops_.push_back({"garage_midtown",   "Westgate Customs (Midtown)",        {-350.0f, world.heightfield.sampleHeight(-350.0f, -165.0f), -165.0f}, true,  0.0f, ShopKind::Garage});
  shops_.push_back({"garage_seaport",   "Westgate Customs (Seaport)",        {615.0f,  world.heightfield.sampleHeight(615.0f, 345.0f),    345.0f}, true,  0.0f, ShopKind::Garage});

  // Physical Open-World Gun Shops & Armory Workbenches (Weapon Buying + 3D Gunsmith Customization)
  shops_.push_back({"armory_safehouse", "Safehouse Gunsmith Bench",          {-309.5f, world.heightfield.sampleHeight(-309.5f, 319.8f),   319.8f}, false, 0.0f, ShopKind::Armory});
  shops_.push_back({"armory_downtown",  "Westgate Tactical Armory (Civic)",  {74.0f,   world.heightfield.sampleHeight(74.0f, -118.0f),   -118.0f}, false, 0.0f, ShopKind::Armory});
  shops_.push_back({"armory_delsol",    "Del Sol Gun Club (West Coast)",     {-668.0f, world.heightfield.sampleHeight(-668.0f, -28.0f),   -28.0f}, false, 0.0f, ShopKind::Armory});
  shops_.push_back({"armory_ironpit",   "Iron Pit Underground Armory",       {704.0f,  world.heightfield.sampleHeight(704.0f, 108.0f),    108.0f}, false, 0.0f, ShopKind::Armory});

  // Physical Open-World Clothing Boutiques & Walk-In Closets (Character Outfit Customization)
  shops_.push_back({"boutique_safehouse","Safehouse Walk-In Closet",         {-318.8f, world.heightfield.sampleHeight(-318.8f, 314.2f),   314.2f}, false, 0.0f, ShopKind::Boutique});
  shops_.push_back({"boutique_downtown", "Vanguard Tailors (Legion Sq)",     {52.0f,   world.heightfield.sampleHeight(52.0f, -152.0f),   -152.0f}, false, 0.0f, ShopKind::Boutique});
  shops_.push_back({"boutique_midtown",  "Moda Westgate (Midtown Mall)",     {-392.0f, world.heightfield.sampleHeight(-392.0f, -82.0f),   -82.0f}, false, 0.0f, ShopKind::Boutique});
  shops_.push_back({"boutique_delsol",   "Del Sol Boardwalk Apparel",        {-696.0f, world.heightfield.sampleHeight(-696.0f, 28.0f),     28.0f}, false, 0.0f, ShopKind::Boutique});

  ownedSuits_ = {true, false, false, false, false, true, false, false};
  wardrobeOpen_ = false;
  bankLedger_.clear();
  recordBankEntry(playerCash_, "Initial Offshore Retainer");

  phoneMessages_.clear();
  pushPhoneMessage("Eddie's Valet", "Garage & Customs", "Your starter Golf R is ready. Order cars in Motorsports and tune them at Westgate Customs.", 0x3B82F6u);
  pushPhoneMessage("Fixer Rico", "BlackNet Contracts", "High-paying cash hits are live on BlackNet. Visit a Tactical Armory bench to kit your rifle.", 0xEF4444u);
  pushPhoneMessage("Mara Vance", "New Message", "Do you have time today? Check Ch 01 dossier when your gear is set at 420 Crescent.", 0x10B981u);

  hasWaypoint_ = true;
  waypointPos_ = world.fightPitPos;
  waypointLabel_ = "Iron Pit Arena (Tier 1)";
  physics_ = physics;
  playerDead_ = false;
  playerDeathTimer_ = 0.0f;
  respawnFadeTimer_ = 0.0f;
  diedDuringMission_ = false;
  diedChapter_ = -1;
  vfx_.init(world.assetsRoot);
  initCampaignAndProgression(world);
  initLivingWorld(world);
  initIronworksGym(world);
  initOpenWorldSandbox(world);
  initEmpireAndHeists(world);
  pushToast("Welcome to Westgate Bay! Press [P] to open Phone, [G] to Drive, [B] at Shops/Benches.", 5.0f);

  if (physics) {
    syncPhysicsColliders(*physics);
  }
  if (player) {
    player->teleport(world.spawnPos, world.spawnYawDeg);
  }
}

void GameSession::spawnIronPitTier(int tier, const WorldData& world) {
  if (ironPit_.betActive) {
    ironPit_.betProfit -= ironPit_.betWager;
    ironPit_.betActive = false;
    ironPit_.betWager = 0;
    ironPit_.winStreak = 0;
  }
  ironPit_.tier = std::clamp(tier, 1, 5);
  const float pitY = world.heightfield.sampleHeight(world.fightPitPos.x, world.fightPitPos.z) + 0.65f;
  ironPit_.pos = glm::vec3(world.fightPitPos.x, pitY, world.fightPitPos.z + 2.8f);
  ironPit_.yawRad = 3.14159f;
  ironPit_.animClip = "fight_idle";
  ironPit_.animTime = 0.0f;
  ironPit_.attackCooldown = 1.5f;
  ironPit_.hitFlash = 0.0f;
  ironPit_.hitApplied = false;
  ironPit_.defeated = false;

  static const int kTierPurses[5] = {500, 900, 1450, 2100, 3200};
  static const float kTierHps[5] = {105.0f, 145.0f, 185.0f, 230.0f, 290.0f};
  const size_t idx = static_cast<size_t>(ironPit_.tier - 1);
  if (idx < pitRoster_.size()) {
    const auto& f = pitRoster_[idx];
    ironPit_.opponentName = f.name;
    ironPit_.skinTint = f.skinTint;
    ironPit_.shortsTint = f.shortsTint;
    ironPit_.hairTint = f.hairTint;
  }
  ironPit_.maxHp = kTierHps[idx];
  ironPit_.purse = kTierPurses[idx];
  ironPit_.hp = ironPit_.maxHp;
}

void GameSession::refreshFightCard() {
  pitCard_.clear();
  if (pitRoster_.size() < 6) return;
  for (int m = 0; m < 3; ++m) {
    rng_ = rng_ * 1664525u + 1013904223u;
    const int r = static_cast<int>(rng_ % pitRoster_.size());
    rng_ = rng_ * 1664525u + 1013904223u;
    int b = static_cast<int>(rng_ % pitRoster_.size());
    if (b == r) b = (r + 1) % static_cast<int>(pitRoster_.size());

    const auto& fr = pitRoster_[static_cast<size_t>(r)];
    const auto& fb = pitRoster_[static_cast<size_t>(b)];
    const float ratingR = fr.power * 0.42f + fr.speed * 0.34f + fr.defense * 0.24f;
    const float ratingB = fb.power * 0.42f + fb.speed * 0.34f + fb.defense * 0.24f;
    const float pRed = std::clamp(0.5f + (ratingR - ratingB) * 0.65f, 0.22f, 0.78f);
    const float pBlue = 1.0f - pRed;
    const float rOdds = std::round((0.94f / pRed) * 100.0f) / 100.0f;
    const float bOdds = std::round((0.94f / pBlue) * 100.0f) / 100.0f;
    const float koOdds = std::round((1.75f + (fr.defense + fb.defense) * 0.45f) * 100.0f) / 100.0f;
    pitCard_.push_back({r, b, rOdds, bOdds, koOdds, false});
  }
}

bool GameSession::startSpectatorBout(int matchIdx, int pickCorner, int wager, bool quickKoProp, const WorldData& world, AudioEngine* audio) {
  if (spectatorBout_.active || matchIdx < 0 || matchIdx >= static_cast<int>(pitCard_.size())) return false;
  auto& card = pitCard_[static_cast<size_t>(matchIdx)];
  if (card.settled) return false;
  if (wager > 0 && playerCash_ < wager) {
    pushToast("Not enough cash for wager ($" + std::to_string(wager) + ")", 2.5f);
    return false;
  }
  if (wager > 0) playerCash_ -= wager;

  const float pitY = world.heightfield.sampleHeight(world.fightPitPos.x, world.fightPitPos.z) + 0.65f;
  spectatorBout_ = SpectatorBoutState{};
  spectatorBout_.active = true;
  spectatorBout_.matchIdx = matchIdx;
  spectatorBout_.betCorner = std::clamp(pickCorner, 0, 1);
  spectatorBout_.betWager = std::max(0, wager);
  spectatorBout_.quickKoProp = quickKoProp;

  const auto& fr = pitRoster_[static_cast<size_t>(card.redIdx)];
  const auto& fb = pitRoster_[static_cast<size_t>(card.blueIdx)];
  spectatorBout_.red.fighterIdx = card.redIdx;
  spectatorBout_.red.maxHp = 115.0f * fr.defense;
  spectatorBout_.red.hp = spectatorBout_.red.maxHp;
  spectatorBout_.red.pos = glm::vec3(world.fightPitPos.x - 2.3f, pitY, world.fightPitPos.z);
  spectatorBout_.red.yawRad = 1.5708f;
  spectatorBout_.red.attackCooldown = 0.7f;

  spectatorBout_.blue.fighterIdx = card.blueIdx;
  spectatorBout_.blue.maxHp = 115.0f * fb.defense;
  spectatorBout_.blue.hp = spectatorBout_.blue.maxHp;
  spectatorBout_.blue.pos = glm::vec3(world.fightPitPos.x + 2.3f, pitY, world.fightPitPos.z);
  spectatorBout_.blue.yawRad = -1.5708f;
  spectatorBout_.blue.attackCooldown = 0.85f;

  if (audio) audio->playPitBell(false);
  pushToast("CAGE BOUT LIVE: " + fr.name + " vs " + fb.name + "!", 3.5f);
  return true;
}

void GameSession::spawnSparks(const glm::vec3& pos, const glm::vec3& normal, const glm::vec3& color, int count) {
  if (count <= 0) return;
  // Route water splashes (high blue/cyan tint) vs arterial crimson vs metal/stone impacts into textured VfxSystem!
  if (color.b > 0.88f && color.g > 0.82f) {
    for (int i = 0; i < std::min(count, 6); ++i) {
      vfx_.spawnWaterSpray(pos, normal * 3.8f + glm::vec3(0.0f, 2.2f, 0.0f), 0.72f);
    }
  } else if (color.r > 0.85f && color.g < 0.36f && color.b < 0.32f) {
    vfx_.spawnBloodBurst(pos, normal, pos.y - 1.1f, false);
  } else {
    const bool hitMetal = (color.r > 0.82f && color.g > 0.55f);
    vfx_.spawnBulletImpact(pos, normal, hitMetal, false);
  }
}

void GameSession::setTimeOfDayPreset(TimeOfDayPreset preset) {
  switch (preset) {
    case TimeOfDayPreset::Afternoon: timeOfDayHours_ = 14.5f; break;
    case TimeOfDayPreset::Sunset: timeOfDayHours_ = 17.55f; break;
    case TimeOfDayPreset::Night: timeOfDayHours_ = 22.8f; break;
    case TimeOfDayPreset::Dawn: timeOfDayHours_ = 6.45f; break;
  }
}

void GameSession::cycleTimeOfDay() {
  if (timeOfDayHours_ < 11.0f) setTimeOfDayPreset(TimeOfDayPreset::Afternoon);
  else if (timeOfDayHours_ < 17.0f) setTimeOfDayPreset(TimeOfDayPreset::Sunset);
  else if (timeOfDayHours_ < 20.5f) setTimeOfDayPreset(TimeOfDayPreset::Night);
  else setTimeOfDayPreset(TimeOfDayPreset::Dawn);
}

std::string GameSession::timeOfDayLabel() const {
  if (timeOfDayHours_ >= 5.0f && timeOfDayHours_ < 9.5f) return "Dawn";
  if (timeOfDayHours_ >= 9.5f && timeOfDayHours_ < 17.0f) return "Afternoon";
  if (timeOfDayHours_ >= 17.0f && timeOfDayHours_ < 20.2f) return "Sunset";
  return "Night";
}

void GameSession::setWeatherPreset(WeatherPreset preset) {
  weatherPreset_ = preset;
  if (preset == WeatherPreset::Rain) {
    rainIntensity_ = std::max(rainIntensity_, 0.68f);
    wetness_ = std::max(wetness_, 0.92f);
    snowIntensity_ = 0.0f;
  } else if (preset == WeatherPreset::Thunderstorm) {
    rainIntensity_ = 1.0f;
    wetness_ = 1.0f;
    snowIntensity_ = 0.0f;
  } else if (preset == WeatherPreset::Snow) {
    rainIntensity_ = 0.0f;
    wetness_ = std::min(wetness_, 0.18f);
    snowIntensity_ = 0.88f;
    snowCover_ = std::max(snowCover_, 0.85f);
  } else if (preset == WeatherPreset::Overcast) {
    rainIntensity_ = 0.0f;
    snowIntensity_ = 0.0f;
    wetness_ = std::max(wetness_, 0.35f);
  } else {
    rainIntensity_ = 0.0f;
    snowIntensity_ = 0.0f;
    wetness_ = 0.0f;
    snowCover_ = 0.0f;
  }
  pushToast("Weather: " + weatherLabel(), 2.5f);
}

void GameSession::cycleWeather() {
  const int next = (static_cast<int>(weatherPreset_) + 1) % kWeatherPresetCount;
  setWeatherPreset(static_cast<WeatherPreset>(next));
}

std::string GameSession::weatherLabel() const {
  switch (weatherPreset_) {
    case WeatherPreset::Clear: return "Clear";
    case WeatherPreset::Overcast: return "Overcast";
    case WeatherPreset::Rain: return "Rain";
    case WeatherPreset::Thunderstorm: return "Thunderstorm";
    case WeatherPreset::Snow: return "Snow";
  }
  return "Clear";
}

float GameSession::oceanWaveHeight(float x, float z, float timeSec) {
  const float w1 = std::sin(x * 0.14f + timeSec * 1.55f) * std::cos(z * 0.13f - timeSec * 1.05f);
  const float w2 = std::sin(x * 0.31f - timeSec * 2.05f + z * 0.27f);
  return (w1 * 0.16f + w2 * 0.08f);
}

SkyLightingState GameSession::skyLighting() const {
  SkyLightingState s;
  const float h = timeOfDayHours_;
  const float sunAngle = (h - 6.0f) / 12.0f * 3.14159265f; // 6am=0, 12pm=pi/2, 6pm=pi
  const float sunY = std::sin(sunAngle);
  const float sunX = std::cos(sunAngle) * 0.78f;
  const float sunZ = 0.45f;

  if (sunY >= 0.25f) {
    // Day
    const float t = std::clamp((sunY - 0.25f) / 0.75f, 0.0f, 1.0f);
    s.clearColor = glm::mix(glm::vec3(0.84f, 0.54f, 0.36f), glm::vec3(0.42f, 0.65f, 0.85f), t);
    s.fogColor = glm::mix(glm::vec3(0.86f, 0.60f, 0.44f), glm::vec3(0.58f, 0.73f, 0.86f), t);
    s.sunColor = glm::mix(glm::vec3(1.0f, 0.68f, 0.42f), glm::vec3(1.0f, 0.96f, 0.88f), t);
    s.sunDir = glm::normalize(glm::vec3(sunX, std::max(0.28f, sunY), sunZ));
    s.nightFactor = 0.0f;
  } else if (sunY > -0.15f) {
    // Sunset / Dawn twilight
    const float t = std::clamp((sunY + 0.15f) / 0.40f, 0.0f, 1.0f);
    s.clearColor = glm::mix(glm::vec3(0.06f, 0.09f, 0.18f), glm::vec3(0.84f, 0.54f, 0.36f), t);
    s.fogColor = glm::mix(glm::vec3(0.08f, 0.11f, 0.20f), glm::vec3(0.86f, 0.60f, 0.44f), t);
    s.sunColor = glm::mix(glm::vec3(0.28f, 0.34f, 0.52f), glm::vec3(1.0f, 0.68f, 0.42f), t);
    s.sunDir = glm::normalize(glm::vec3(sunX, 0.22f, sunZ));
    s.nightFactor = 1.0f - t;
  } else {
    // Moonlit night
    s.clearColor = glm::vec3(0.04f, 0.06f, 0.13f);
    s.fogColor = glm::vec3(0.06f, 0.08f, 0.15f);
    s.sunColor = glm::vec3(0.28f, 0.36f, 0.56f);
    s.sunDir = glm::normalize(glm::vec3(-0.35f, 0.65f, -0.45f));
    s.nightFactor = 1.0f;
  }

  // Apply dynamic weather cloud darkening, storm haze, winter snow luminance, wetness & lightning flash
  const float cloudCover = (weatherPreset_ == WeatherPreset::Overcast) ? 0.45f
                         : (weatherPreset_ == WeatherPreset::Rain) ? 0.70f
                         : (weatherPreset_ == WeatherPreset::Thunderstorm) ? 0.90f
                         : (weatherPreset_ == WeatherPreset::Snow) ? 0.62f : 0.0f;
  const glm::vec3 stormGrey = (weatherPreset_ == WeatherPreset::Snow)
                            ? glm::vec3(0.56f, 0.63f, 0.73f)
                            : glm::vec3(0.18f, 0.21f, 0.26f);
  s.clearColor = glm::mix(s.clearColor, stormGrey * (1.0f - 0.6f * s.nightFactor), cloudCover);
  s.fogColor = glm::mix(s.fogColor, stormGrey * (1.0f - 0.55f * s.nightFactor), cloudCover * 0.85f);
  s.sunColor *= (1.0f - cloudCover * (weatherPreset_ == WeatherPreset::Snow ? 0.32f : 0.58f));
  s.sunColor += glm::vec3(0.85f, 0.92f, 1.0f) * (lightningFlash_ * 2.4f);
  s.clearColor += glm::vec3(0.45f, 0.52f, 0.68f) * lightningFlash_;
  s.rainIntensity = rainIntensity_;
  s.wetness = wetness_;
  s.lightningFlash = lightningFlash_;
  s.snowCover = snowCover_;
  if (inVehicle() && driveCamMode_ == 2) {
    if (const auto* cv = currentVehicle()) {
      s.cameraRollRad = std::clamp(-cv->rollRad * (cv->isAircraft ? 0.72f : 0.55f), -0.35f, 0.35f);
    }
  } else if (!anyStudioModalOpen()) {
    s.cameraRollRad = -leanAmount_ * 0.135f;
  }
  return s;
}

void GameSession::setGpsWaypoint(const glm::vec3& pos, const std::string& label) {
  hasWaypoint_ = true;
  waypointPos_ = pos;
  waypointLabel_ = label;
}

void GameSession::teleportTo(const glm::vec3& pos, float yawDeg, PlayerController& player) {
  if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
    vehicles_[static_cast<size_t>(activeVehicleIdx_)].occupiedByPlayer = false;
    activeVehicleIdx_ = -1;
  }
  player.teleport(pos, yawDeg);
}

void GameSession::acceptContract(int idx, const WorldData& world) {
  if (idx < 0 || idx >= static_cast<int>(contracts_.size())) return;
  // Clear previous contract NPCs
  npcs_.erase(std::remove_if(npcs_.begin(), npcs_.end(), [](const NpcEntity& n) {
    return n.isContractTarget || n.isContractGuard;
  }), npcs_.end());

  activeContractIdx_ = idx;
  contractSeenByWitness_ = false;
  const auto& c = contracts_[static_cast<size_t>(idx)];
  auto sampleContractSurfaceY = [&](float x, float z) -> float {
    float y = world.heightfield.sampleHeight(x, z);
    // Del Sol Pier wooden boardwalk deck spans x in [-760, -665], z in [16, 64] at y = 4.22m
    if (x >= -760.0f && x <= -665.0f && z >= 16.0f && z <= 64.0f) {
      y = std::max(y, 4.22f);
    }
    return y;
  };
  const float gy = sampleContractSurfaceY(c.targetPos.x, c.targetPos.z);

  NpcEntity target;
  target.id = nextNpcId_++;
  target.kind = NpcModelKind::Security;
  target.role = EnemyRole::Target;
  target.displayName = c.targetName;
  target.pos = glm::vec3(c.targetPos.x, gy + 0.05f, c.targetPos.z);
  target.homePos = target.pos;
  target.hp = 120.0f;
  target.maxHp = 120.0f;
  target.isContractTarget = true;
  target.contractIdx = idx;
  target.colorTint = glm::vec3(1.0f, 0.85f, 0.72f);
  npcs_.push_back(target);

  // Close-protection Security Guard + Armored Heavy Breacher (military.glb) + Overwatch Sniper
  {
    NpcEntity guard;
    guard.id = nextNpcId_++;
    guard.kind = NpcModelKind::Security;
    guard.role = EnemyRole::Guard;
    guard.displayName = "Syndicate Detail";
    const float gx = c.targetPos.x - 3.4f;
    const float gz = c.targetPos.z + 2.5f;
    guard.pos = glm::vec3(gx, sampleContractSurfaceY(gx, gz) + 0.05f, gz);
    guard.homePos = guard.pos;
    guard.hp = 110.0f;
    guard.maxHp = 110.0f;
    guard.isContractGuard = true;
    guard.contractIdx = idx;
    npcs_.push_back(guard);
  }
  {
    NpcEntity heavy;
    heavy.id = nextNpcId_++;
    heavy.kind = NpcModelKind::Military;
    heavy.role = EnemyRole::Heavy;
    heavy.displayName = "Armored Enforcer";
    const float hx = c.targetPos.x + 3.6f;
    const float hz = c.targetPos.z + 2.2f;
    heavy.pos = glm::vec3(hx, sampleContractSurfaceY(hx, hz) + 0.05f, hz);
    heavy.homePos = heavy.pos;
    heavy.hp = 185.0f;
    heavy.maxHp = 185.0f;
    heavy.isContractGuard = true;
    heavy.contractIdx = idx;
    heavy.colorTint = glm::vec3(0.84f, 0.88f, 0.82f);
    npcs_.push_back(heavy);
  }
  {
    NpcEntity sniper;
    sniper.id = nextNpcId_++;
    sniper.kind = NpcModelKind::Security;
    sniper.role = EnemyRole::Sniper;
    sniper.displayName = "Overwatch Marksman";
    const float sx = c.targetPos.x - 8.5f;
    const float sz = c.targetPos.z - 8.0f;
    sniper.pos = glm::vec3(sx, sampleContractSurfaceY(sx, sz) + 0.05f, sz);
    sniper.homePos = sniper.pos;
    sniper.hp = 95.0f;
    sniper.maxHp = 95.0f;
    sniper.isContractGuard = true;
    sniper.contractIdx = idx;
    sniper.colorTint = glm::vec3(0.65f, 0.72f, 0.68f);
    npcs_.push_back(sniper);
  }

  setGpsWaypoint(target.pos, c.code + ": " + c.targetName);
  pushToast("Contract Active: Eliminate " + c.targetName + " in " + c.district, 4.0f);
}

void GameSession::startStreetRace(int idx, PlayerController& player, const WorldData& world) {
  if (idx < 0 || idx >= static_cast<int>(races_.size())) return;
  // Clear prior race opponents
  vehicles_.erase(std::remove_if(vehicles_.begin(), vehicles_.end(), [](const VehicleEntity& v) {
    return v.isRacer;
  }), vehicles_.end());

  activeRaceIdx_ = idx;
  raceCheckpointIdx_ = 0;
  raceElapsed_ = 0.0f;
  racePlace_ = 1;

  const auto& race = races_[static_cast<size_t>(idx)];
  // Place player in a Ferrari if on foot
  if (activeVehicleIdx_ < 0) {
    VehicleEntity playerCar;
    playerCar.id = nextVehicleId_++;
    playerCar.kind = VehicleModelKind::Ferrari;
    playerCar.pos = glm::vec3(race.startPos.x, world.heightfield.sampleHeight(race.startPos.x, race.startPos.z) + 0.05f, race.startPos.z);
    playerCar.yawRad = race.startYaw;
    playerCar.colorTint = glm::vec3(0.95f, 0.16f, 0.14f);
    playerCar.maxSpeed = 52.0f;
    playerCar.accel = 30.0f;
    playerCar.occupiedByPlayer = true;
    vehicles_.push_back(playerCar);
    activeVehicleIdx_ = static_cast<int>(vehicles_.size() - 1);
  } else {
    auto& pv = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
    pv.pos = glm::vec3(race.startPos.x, world.heightfield.sampleHeight(race.startPos.x, race.startPos.z) + 0.05f, race.startPos.z);
    pv.yawRad = race.startYaw;
    pv.speed = 0.0f;
  }
  player.teleport(vehicles_[static_cast<size_t>(activeVehicleIdx_)].pos + glm::vec3(0.0f, 1.0f, 0.0f), glm::degrees(race.startYaw));

  // Spawn 3 AI rival racers
  const VehicleModelKind rivalKinds[3] = {VehicleModelKind::Mustang, VehicleModelKind::Ferrari, VehicleModelKind::Sedan};
  const glm::vec3 rivalColors[3] = {{0.12f, 0.55f, 0.96f}, {0.98f, 0.78f, 0.12f}, {0.16f, 0.85f, 0.42f}};
  for (int i = 0; i < 3; ++i) {
    VehicleEntity rv;
    rv.id = nextVehicleId_++;
    rv.kind = rivalKinds[i];
    const float offX = static_cast<float>((i - 1) * 4.2f);
    const float rx = race.startPos.x + offX;
    const float rz = race.startPos.z - 4.5f;
    rv.pos = glm::vec3(rx, world.heightfield.sampleHeight(rx, rz) + 0.05f, rz);
    rv.yawRad = race.startYaw;
    rv.colorTint = rivalColors[i];
    rv.isRacer = true;
    rv.racerCheckpoint = 0;
    rv.maxSpeed = 39.0f + static_cast<float>(i) * 2.8f;
    vehicles_.push_back(rv);
  }

  setGpsWaypoint(race.checkpoints[0], race.name + " CP 1");
  pushToast("RACE STARTED: " + race.name + "! Drive through the glowing gates!", 4.0f);
}

void GameSession::cancelRace() {
  activeRaceIdx_ = -1;
  vehicles_.erase(std::remove_if(vehicles_.begin(), vehicles_.end(), [](const VehicleEntity& v) {
    return v.isRacer;
  }), vehicles_.end());
}

bool GameSession::buyWeaponOrAmmo(int slotIdx, AudioEngine* audio) {
  if (slotIdx < 1 || slotIdx >= static_cast<int>(weapons_.size())) return false;
  auto& w = weapons_[static_cast<size_t>(slotIdx)];
  if (!w.unlocked) {
    if (playerCash_ < w.price) {
      pushToast("Need $" + std::to_string(w.price) + " for " + w.name, 2.5f);
      return false;
    }
    playerCash_ -= w.price;
    recordBankEntry(-w.price, "Armory Firearm: " + w.name);
    w.unlocked = true;
    w.magAmmo = w.magSize;
    w.reserveAmmo = w.reserveMax;
    activeWeapon_ = slotIdx;
    if (audio) audio->playCashChime();
    pushToast("Purchased " + w.name + " (-$" + std::to_string(w.price) + ")!", 3.0f);
    return true;
  }
  if (w.reserveAmmo >= w.reserveMax && w.magAmmo >= w.magSize) {
    pushToast(w.shortName + " ammo is full.", 2.0f);
    return false;
  }
  if (playerCash_ < w.ammoPrice) {
    pushToast("Need $" + std::to_string(w.ammoPrice) + " for ammo.", 2.5f);
    return false;
  }
  playerCash_ -= w.ammoPrice;
  recordBankEntry(-w.ammoPrice, "Armory Ammo: " + w.shortName);
  w.magAmmo = w.magSize;
  w.reserveAmmo = w.reserveMax;
  if (audio) audio->playCashChime();
  pushToast("Refilled " + w.shortName + " ammo (-$" + std::to_string(w.ammoPrice) + ").", 2.5f);
  return true;
}

bool GameSession::buyArmorAndMedkit(AudioEngine* audio) {
  constexpr int kCost = 150;
  if (playerHp_ >= playerMaxHp_ && playerArmor_ >= 100.0f) {
    pushToast("HP & Armor already full.", 2.0f);
    return false;
  }
  if (playerCash_ < kCost) {
    pushToast("Need $150 for Medkit + Armor.", 2.5f);
    return false;
  }
  playerCash_ -= kCost;
  recordBankEntry(-kCost, "24/7 Mart: Trauma & Kevlar");
  playerHp_ = playerMaxHp_;
  playerArmor_ = 100.0f;
  if (audio) audio->playCashChime();
  pushToast("Restored 100 HP & 100 Armor (-$150)", 3.0f);
  return true;
}

void GameSession::reportCrime(CrimeKind kind, const glm::vec3& pos, const WorldData& world, AudioEngine* audio) {
  if (glm::distance(glm::vec2(pos.x, pos.z), glm::vec2(world.fightPitPos.x, world.fightPitPos.z)) < 26.0f ||
      isInsideGymProtectedZone(pos)) {
    return;
  }
  float addHeat = 0.0f;
  switch (kind) {
    case CrimeKind::Gunfire: addHeat = 0.55f; break;
    case CrimeKind::Assault: addHeat = 0.75f; break;
    case CrimeKind::Carjack: addHeat = 1.0f; break;
    case CrimeKind::Robbery: addHeat = 1.8f; break;
    case CrimeKind::CopHit: addHeat = 1.4f; break;
  }
  wantedHeat_ = std::min(5.0f, wantedHeat_ + addHeat);
  const int newStars = std::clamp(static_cast<int>(std::ceil(wantedHeat_)), 0, 5);
  if (newStars > wantedStars_) {
    wantedStars_ = newStars;
    pushToast("WANTED LEVEL " + std::to_string(wantedStars_) + " STAR" + (wantedStars_ > 1 ? "S" : "") + "!", 3.0f);
    static const char* kDispatchLines[5] = {
      "All units: disturbance reported in Westgate sector. Patrol car responding.",
      "Dispatch: suspect is armed and dangerous - Code 3 pursuit authorized.",
      "Tactical Dispatch: deploy SWAT interceptors and roadblock units immediately!",
      "Metro Command: lethal force authorized - lock down all highway exits!",
      "FEDERAL ALERT: maximum containment protocol engaged across Westgate Bay!",
    };
    const int sIdx = std::clamp(wantedStars_ - 1, 0, 4);
    triggerCommsLine(
      "WGPD DISPATCH",
      kDispatchLines[sIdx],
      "audio/comms/dispatch_star" + std::to_string(wantedStars_) + ".mp3",
      audio,
      nullptr
    );
  }
  wantedEvadeTimer_ = 0.0f;

  // Alert nearby pedestrians & guards with personality-driven voice lines & behaviors
  int vocalizedCount = 0;
  const bool isLethalPanic = (kind == CrimeKind::Gunfire || kind == CrimeKind::CopHit);
  for (auto& npc : npcs_) {
    if (!npc.alive) continue;
    const float d = glm::distance(npc.pos, pos);
    if (npc.isPolice || npc.isContractGuard) {
      if (d < 42.0f) {
        npc.suspicion = 1.0f;
        npc.alerted = true;
      }
      continue;
    }
    if (d < 36.0f) {
      if (activeContractIdx_ >= 0 && !npc.isContractTarget) {
        contractSeenByWitness_ = true;
      }

      if (!isLethalPanic && kind == CrimeKind::Assault && !npc.isContractTarget &&
          !activeMission_.active && !activeSurveillance_.active && !isInsideGymProtectedZone(npc.pos)) {
        // Hothead & Tough bystanders right beside a street fight jump in; Nosy bystanders pull out PearPhones!
        if ((npc.personality == NpcPersonality::Hothead || npc.personality == NpcPersonality::Tough) && d < 8.5f && !npc.brawlingPlayer) {
          npc.brawlingPlayer = true;
          npc.fleeing = false;
          npc.attackCooldown = 0.65f;
          if (vocalizedCount < 2) {
            triggerNpcBark(npc, NpcReactionEvent::BrawlerStartFight, audio, true);
            ++vocalizedCount;
          }
          continue;
        }
        if (npc.personality == NpcPersonality::Nosy && d > 3.5f && d < 18.0f) {
          npc.fleeing = false;
          npc.carriedProp = CivilianPropKind::Phone;
          npc.activity = CivilianActivity::CheckingPhone;
          npc.activityTimer = 6.5f;
          npc.yawRad = std::atan2(pos.x - npc.pos.x, pos.z - npc.pos.z);
          if (vocalizedCount < 2) {
            triggerNpcBark(npc, NpcReactionEvent::MeleeBrawlWitness, audio, false);
            ++vocalizedCount;
          }
          continue;
        }
      }

      const NpcReactionEvent ev = isLethalPanic
        ? NpcReactionEvent::GunfirePanic
        : (kind == CrimeKind::Carjack ? NpcReactionEvent::CarjackWitness : NpcReactionEvent::MeleeBrawlWitness);
      if (vocalizedCount < 3 && d < 26.0f) {
        triggerNpcBark(npc, ev, audio, isLethalPanic);
        ++vocalizedCount;
      }

      // Varied civilian panic: Timid/most sprint away; ~24% duck & cower defensively in place on gunfire!
      if (!npc.isContractTarget && isLethalPanic && npc.personality != NpcPersonality::Timid &&
          ((npc.id * 2654435761u) % 100u) < 24u) {
        npc.brawlingPlayer = false;
        npc.fleeing = false;
        npc.activity = CivilianActivity::Cowering;
        npc.activityTimer = 7.5f;
        npc.animClip = "Idle";
      } else {
        npc.brawlingPlayer = false;
        npc.fleeing = true;
        if (npc.activity == CivilianActivity::Conversing || npc.activity == CivilianActivity::CheckingPhone ||
            npc.activity == CivilianActivity::WindowShopping) {
          npc.activity = CivilianActivity::Strolling;
        }
      }
    }
  }
  (void)world;
}

void GameSession::damagePlayer(float amount, const WorldData& world, PlayerController& player, AudioEngine* audio) {
  if (amount <= 0.0f || playerDodgeTimer_ > 0.14f || playerDead_) return;
  addBodyStatXp(BodyStatKind::Toughness, std::min(8.0f, amount * 0.22f));
  float rem = amount * upgradeDamageTakenMult();
  if (playerArmor_ > 0.0f) {
    const float absorbed = std::min(playerArmor_, rem * 0.7f);
    playerArmor_ -= absorbed;
    rem -= absorbed;
  }
  playerHp_ = std::max(0.0f, playerHp_ - rem);
  playerHitFlash_ = 1.0f;
  if (playerAttackClip_.empty() && amount >= 7.0f) {
    playerHitAnimTimer_ = 0.34f;
  }
  if (audio) audio->playImpact(0.7f);

  if (playerHp_ <= 0.0f) {
    // Enter dramatic Death Sequence instead of jarring 0-ms instant teleport!
    playerHp_ = 0.0f;
    playerDead_ = true;
    playerDeathTimer_ = 0.0f;
    diedDuringMission_ = (activeMission_.active || activeSurveillance_.active);
    diedChapter_ = activeMission_.active ? activeMission_.chapter : (activeSurveillance_.active ? activeSurveillance_.chapter : -1);
    deathCause_ = (amount >= 48.0f) ? "CATASTROPHIC BLAST TRAUMA"
                : (wantedStars_ > 0) ? "NEUTRALIZED BY WSPD PURSUIT"
                : "CRITICAL BALLISTIC TRAUMA";

    if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
      auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
      v.occupiedByPlayer = false;
      activeVehicleIdx_ = -1;
      const glm::vec3 side(-std::cos(v.yawRad), 0.0f, std::sin(v.yawRad));
      glm::vec3 dropPos = v.pos + side * 2.4f;
      dropPos.y = world.heightfield.sampleHeight(dropPos.x, dropPos.z) + 0.35f;
      player.teleport(dropPos, glm::degrees(v.yawRad));
    }
    gunsmithOpen_ = false;
    wardrobeOpen_ = false;
    aiming_ = false;
    inClinch_ = false;
    playerAttackClip_.clear();
    const glm::vec3 pPos = player.position();
    vfx_.spawnBloodBurst(pPos + glm::vec3(0.0f, 0.85f, 0.0f), glm::vec3(0.0f, -0.5f, 0.4f), world.heightfield.sampleHeight(pPos.x, pPos.z), true);
  }
}

void GameSession::respawnAtHospital(PlayerController& player, const PhysicsWorld& physics, const WorldData& world, AudioEngine* audio) {
  playerDead_ = false;
  playerDeathTimer_ = 0.0f;
  respawnFadeTimer_ = 1.1f;
  playerHp_ = playerMaxHp_;
  playerArmor_ = std::max(playerArmor_, 25.0f);
  playerStamina_ = 100.0f;
  playerHitFlash_ = 0.0f;
  wantedStars_ = 0;
  wantedHeat_ = 0.0f;
  wantedEvadeTimer_ = 0.0f;
  if (activeMission_.active || activeSurveillance_.active) {
    abortActiveMissionOrSurveillance();
  }
  npcs_.erase(std::remove_if(npcs_.begin(), npcs_.end(), [](const NpcEntity& n) { return n.isPolice; }), npcs_.end());
  for (auto& v : vehicles_) {
    if (v.isPolicePursuit) {
      v.isPolicePursuit = false;
      v.sirenActive = false;
    }
  }
  const int fee = std::min(playerCash_, 100);
  playerCash_ -= fee;
  if (fee > 0) {
    recordBankEntry(-fee, "St. Jude's Emergency Trauma Care");
  }
  // Spawn cleanly on the walkable sidewalk plaza outside St. Jude's Medical Center
  const float hx = -146.0f;
  const float hz = -194.0f;
  const float baseH = world.heightfield.sampleHeight(hx, hz);
  const float safeY = physics.groundHeightAt(hx, hz, baseH, 10.0f) + 0.25f;
  teleportTo({hx, safeY, hz}, 180.0f, player);
  if (audio) audio->playCashChime();
  pushToast("Discharged from St. Jude's Medical Center (-$" + std::to_string(fee) + ")", 4.2f);
}

void GameSession::retryMissionFromDeath(PlayerController& player, const PhysicsWorld& physics, const WorldData& world, AudioEngine* audio) {
  const int ch = diedChapter_;
  if (ch < 0 || ch >= static_cast<int>(storyChapters_.size())) {
    respawnAtHospital(player, physics, world, audio);
    return;
  }
  playerDead_ = false;
  playerDeathTimer_ = 0.0f;
  respawnFadeTimer_ = 0.95f;
  playerHp_ = playerMaxHp_;
  playerArmor_ = std::max(playerArmor_, 50.0f);
  playerStamina_ = 100.0f;
  playerHitFlash_ = 0.0f;
  wantedStars_ = 0;
  wantedHeat_ = 0.0f;
  abortActiveMissionOrSurveillance();
  startStoryChapter(ch, player, world, audio, true);
}

bool GameSession::buyDealershipVehicle(VehicleModelKind kind, AudioEngine* audio) {
  const VehicleSpec& sp = vehicleSpec(kind);
  const size_t idx = static_cast<size_t>(kind);
  if (idx >= kVehicleModelCount) return false;
  if (ownedVehicles_[idx]) {
    pushToast(std::string(sp.displayName) + " already in your Personal Garage!", 2.5f);
    return true;
  }
  if (!sp.purchasable || playerCash_ < sp.dealershipPrice) {
    pushToast("Need $" + std::to_string(sp.dealershipPrice) + " for " + sp.displayName, 2.5f);
    return false;
  }
  playerCash_ -= sp.dealershipPrice;
  recordBankEntry(-sp.dealershipPrice, std::string("Motorsports: ") + sp.displayName);
  ownedVehicles_[idx] = true;
  if (audio) audio->playCashChime();
  pushPhoneMessage("Legendary Motorsports", "Order Confirmed", std::string(sp.displayName) + " added to your Valet fleet.", 0x6366F1u);
  pushToast("PURCHASED: " + std::string(sp.displayName) + " (-$" + std::to_string(sp.dealershipPrice) + ")!", 3.5f);
  return true;
}

int GameSession::spawnPersonalVehicle(VehicleModelKind kind, int paintIdx, PlayerController& player, const WorldData& world, AudioEngine* audio, bool autoBoard) {
  const size_t kIdx = static_cast<size_t>(kind);
  if (kIdx >= kVehicleModelCount || !ownedVehicles_[kIdx]) {
    pushToast("Vehicle locked - purchase in Dealership first!", 2.5f);
    return -1;
  }
  const VehicleSpec& sp = vehicleSpec(kind);
  selectedPaintIdx_ = ((paintIdx % kCustomPaintCount) + kCustomPaintCount) % kCustomPaintCount;
  const glm::vec3 pPos = player.position();
  const float pYaw = player.yaw();
  const glm::vec3 fwd(std::sin(pYaw), 0.0f, std::cos(pYaw));
  const glm::vec3 right(fwd.z, 0.0f, -fwd.x);

  glm::vec3 spawnPos = pPos + fwd * 6.2f + right * 2.2f;
  float spawnYaw = pYaw;
  if (sp.isBoat) {
    // Deliver boat to nearest open water or Del SolMarina if player is inland
    if (world.heightfield.sampleHeight(spawnPos.x, spawnPos.z) > -0.2f) {
      spawnPos = glm::vec3(-746.0f, oceanWaveHeight(-746.0f, 34.0f, animClock_) + 0.05f, 34.0f);
      spawnYaw = -1.57f;
    } else {
      spawnPos.y = oceanWaveHeight(spawnPos.x, spawnPos.z, animClock_) + 0.05f;
    }
  } else {
    spawnPos.x = std::clamp(spawnPos.x, world.worldMin + 25.0f, world.worldMax - 25.0f);
    spawnPos.z = std::clamp(spawnPos.z, world.worldMin + 25.0f, world.worldMax - 25.0f);
    float groundY = world.heightfield.sampleHeight(spawnPos.x, spawnPos.z);
    if (pPos.y > groundY + 2.5f) {
      groundY = pPos.y - 1.0f; // elevated deck / Del Sol Pier / overpass
    } else if (!sp.isAircraft) {
      // Snap Valet road vehicles onto the nearest asphalt road centerline/curb lane within 32m so they never clip buildings
      float bestD2 = 32.0f * 32.0f;
      glm::vec3 bestRoadPos = spawnPos;
      float bestRoadYaw = spawnYaw;
      bool foundRoad = false;
      for (const auto& road : world.roads) {
        for (size_t si = 0; si + 1 < road.samples.size(); ++si) {
          const glm::vec3 a = road.samples[si].pos;
          const glm::vec3 b = road.samples[si + 1].pos;
          const glm::vec2 ab(b.x - a.x, b.z - a.z);
          const float len2 = glm::dot(ab, ab);
          if (len2 < 0.25f) continue;
          const float t = std::clamp(glm::dot(glm::vec2(spawnPos.x - a.x, spawnPos.z - a.z), ab) / len2, 0.0f, 1.0f);
          const glm::vec3 proj = glm::mix(a, b, t);
          const float dx = spawnPos.x - proj.x;
          const float dz = spawnPos.z - proj.z;
          const float d2 = dx * dx + dz * dz;
          if (d2 < bestD2) {
            bestD2 = d2;
            const glm::vec2 dir = ab / std::sqrt(len2);
            const float align = dir.x * fwd.x + dir.y * fwd.z;
            const glm::vec2 travelDir = (align >= 0.0f) ? dir : -dir;
            const glm::vec2 rightLane(travelDir.y, -travelDir.x);
            const float laneOff = std::min(road.width * 0.24f, 2.8f);
            bestRoadPos = glm::vec3(proj.x + rightLane.x * laneOff, proj.y, proj.z + rightLane.y * laneOff);
            bestRoadYaw = std::atan2(travelDir.x, travelDir.y);
            foundRoad = true;
          }
        }
      }
      if (foundRoad) {
        spawnPos.x = bestRoadPos.x;
        spawnPos.z = bestRoadPos.z;
        groundY = std::max(bestRoadPos.y, world.heightfield.sampleHeight(spawnPos.x, spawnPos.z));
        spawnYaw = bestRoadYaw;
      }
    }
    spawnPos.y = groundY + 0.05f;
  }

  // Reuse existing personal vehicle slot if not currently occupied by player, otherwise append
  int slot = -1;
  if (activePersonalVehicleId_ > 0) {
    for (size_t i = 0; i < vehicles_.size(); ++i) {
      if (vehicles_[i].id == activePersonalVehicleId_ && !vehicles_[i].occupiedByPlayer) {
        slot = static_cast<int>(i);
        break;
      }
    }
  }

  VehicleEntity v;
  v.id = (slot >= 0) ? vehicles_[static_cast<size_t>(slot)].id : nextVehicleId_++;
  v.kind = kind;
  v.pos = spawnPos;
  v.yawRad = spawnYaw;
  v.isBoat = sp.isBoat;
  v.isAircraft = sp.isAircraft;
  v.maxSpeed = sp.maxSpeed;
  v.accel = sp.accel;
  v.rpm = sp.idleRpm;
  v.hp = 100.0f;
  v.colorTint = (kind == VehicleModelKind::Taxi) ? glm::vec3(0.98f, 0.78f, 0.14f) : customPaintColor(selectedPaintIdx_);

  if (slot >= 0) {
    vehicles_[static_cast<size_t>(slot)] = v;
  } else {
    slot = static_cast<int>(vehicles_.size());
    vehicles_.push_back(v);
  }
  activePersonalVehicleId_ = v.id;

  if (autoBoard && !inVehicle()) {
    hasWaypoint_ = false;
    auto& spawned = vehicles_[static_cast<size_t>(slot)];
    spawned.occupiedByPlayer = true;
    if (spawned.isAircraft) spawned.rotorRpm01 = 0.65f;
    if (firstPersonMode_) driveCamMode_ = 2;
    activeVehicleIdx_ = slot;
    player.teleport(spawned.pos + glm::vec3(0.0f, 0.65f, 0.0f), glm::degrees(spawned.yawRad));
  } else {
    setGpsWaypoint(v.pos, std::string("Valet: ") + sp.displayName);
  }

  if (audio) audio->playCashChime();
  pushToast(std::string("VALET DELIVERED: ") + sp.displayName + "!", 3.2f);
  return slot;
}

bool GameSession::upgradeCurrentVehicleStage(AudioEngine* audio) {
  if (!inVehicle() || activeVehicleIdx_ < 0) return false;
  auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
  if (v.engineStage >= 3) {
    pushToast("Engine already at Max Stage 3 Twin-Turbo!", 2.5f);
    return false;
  }
  const int cost = 400 + v.engineStage * 300;
  if (playerCash_ < cost) {
    pushToast("Need $" + std::to_string(cost) + " for Stage " + std::to_string(v.engineStage + 1) + " Tune", 2.5f);
    return false;
  }
  playerCash_ -= cost;
  recordBankEntry(-cost, "Westgate Customs: Stage " + std::to_string(v.engineStage + 1) + " Tune");
  v.engineStage++;
  const VehicleSpec& sp = vehicleSpec(v.kind);
  const float mult = 1.0f + 0.10f * static_cast<float>(v.engineStage);
  v.maxSpeed = sp.maxSpeed * mult;
  v.accel = sp.accel * (1.0f + 0.12f * static_cast<float>(v.engineStage));
  v.hp = 100.0f;
  v.destroyed = false;
  v.damage.resetRepair();
  if (audio) audio->playCashChime();
  pushToast("WESTGATE CUSTOMS: Stage " + std::to_string(v.engineStage) + " ECU + Turbo Installed!", 3.2f);
  return true;
}

bool GameSession::upgradeVehicleTuningStat(int statKind, AudioEngine* audio) {
  int targetIdx = activeVehicleIdx_;
  if (targetIdx < 0 && activePersonalVehicleId_ > 0) {
    for (size_t i = 0; i < vehicles_.size(); ++i) {
      if (vehicles_[i].id == activePersonalVehicleId_) { targetIdx = static_cast<int>(i); break; }
    }
  }
  if (targetIdx < 0 || targetIdx >= static_cast<int>(vehicles_.size())) return false;
  auto& v = vehicles_[static_cast<size_t>(targetIdx)];
  int* stagePtr = (statKind == 1) ? &v.handlingStage : ((statKind == 2) ? &v.brakeStage : &v.engineStage);
  const char* statLabel = (statKind == 1) ? "Coilover & Tire Grip" : ((statKind == 2) ? "Carbon-Ceramic Brakes" : "ECU & Twin-Turbo");
  if (*stagePtr >= 3) {
    pushToast(std::string(statLabel) + " already at Max Stage 3!", 2.4f);
    return false;
  }
  const int cost = 450 + (*stagePtr) * 350;
  if (playerCash_ < cost) {
    pushToast("Need $" + std::to_string(cost) + " for Stage " + std::to_string(*stagePtr + 1) + " " + statLabel, 2.5f);
    return false;
  }
  playerCash_ -= cost;
  (*stagePtr)++;
  recordBankEntry(-cost, std::string("Westgate Customs: ") + statLabel + " Stage " + std::to_string(*stagePtr));

  const VehicleSpec& sp = vehicleSpec(v.kind);
  v.maxSpeed = sp.maxSpeed * (1.0f + 0.10f * static_cast<float>(v.engineStage));
  v.accel = sp.accel * (1.0f + 0.12f * static_cast<float>(v.engineStage));
  if (audio) audio->playCashChime();
  pushToast(std::string("INSTALLED: ") + statLabel + " Stage " + std::to_string(*stagePtr) + "!", 2.8f);
  return true;
}

bool GameSession::repairCurrentVehicle(AudioEngine* audio) {
  int targetIdx = activeVehicleIdx_;
  if (targetIdx < 0 && activePersonalVehicleId_ > 0) {
    for (size_t i = 0; i < vehicles_.size(); ++i) {
      if (vehicles_[i].id == activePersonalVehicleId_) { targetIdx = static_cast<int>(i); break; }
    }
  }
  if (targetIdx < 0 || targetIdx >= static_cast<int>(vehicles_.size())) return false;
  auto& v = vehicles_[static_cast<size_t>(targetIdx)];
  const bool needsRepair = (v.hp < 99.5f) || v.destroyed || v.damage.hasAnyVisualDamage();
  if (!needsRepair) {
    pushToast("Chassis, glass & powertrain already at 100% factory spec.", 2.2f);
    return false;
  }
  const int cost = 150;
  if (playerCash_ < cost) {
    pushToast("Need $150 for Full Chassis & Glass Restoration!", 2.4f);
    return false;
  }
  playerCash_ -= cost;
  recordBankEntry(-cost, "Westgate Customs: Full Body & Glass Restoration");
  v.hp = 100.0f;
  v.destroyed = false;
  v.wreckTimer = 0.0f;
  v.damage.resetRepair();
  if (audio) audio->playCashChime();
  pushToast("WESTGATE CUSTOMS: Bodywork, Glass & Engine Restored to 100%!", 2.8f);
  return true;
}

void GameSession::setVehiclePaintAndFinish(int paintIdx, CarPaintFinish finish) {
  selectedPaintIdx_ = ((paintIdx % kCustomPaintCount) + kCustomPaintCount) % kCustomPaintCount;
  selectedPaintFinish_ = finish;
  glm::vec3 baseCol = customPaintColor(selectedPaintIdx_);
  if (finish == CarPaintFinish::Chrome) {
    baseCol = glm::mix(baseCol, glm::vec3(0.92f, 0.95f, 0.99f), 0.45f);
  } else if (finish == CarPaintFinish::Matte) {
    baseCol *= 0.84f;
  } else if (finish == CarPaintFinish::Gloss) {
    baseCol = glm::min(glm::vec3(1.0f), baseCol * 1.06f);
  }
  if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
    auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
    v.colorTint = baseCol;
    v.paintFinish = finish;
  } else if (activePersonalVehicleId_ > 0) {
    for (auto& v : vehicles_) {
      if (v.id == activePersonalVehicleId_) {
        v.colorTint = baseCol;
        v.paintFinish = finish;
        break;
      }
    }
  }
}

void GameSession::setGarageOpen(bool open, PlayerController* player, const WorldData* world, AudioEngine* audio) {
  if (garageOpen_ == open) return;
  garageOpen_ = open;
  if (open) {
    gunsmithOpen_ = false;
    wardrobeOpen_ = false;
    bookieOpen_ = false;
    binocularsOpen_ = false;
    showcaseOrbitOpen_ = false;
    if (!inVehicle() && player && world) {
      // Ensure an owned personal car is sitting right in front of the bay for 3D turntable customization
      bool hasActivePersonal = false;
      for (const auto& v : vehicles_) {
        if (v.id == activePersonalVehicleId_ && !v.destroyed && glm::distance(v.pos, player->position()) < 22.0f) {
          hasActivePersonal = true;
          break;
        }
      }
      if (!hasActivePersonal) {
        VehicleModelKind firstOwned = VehicleModelKind::Golf;
        for (size_t ki = 0; ki < kVehicleModelCount; ++ki) {
          if (ownedVehicles_[ki]) { firstOwned = static_cast<VehicleModelKind>(ki); break; }
        }
        spawnPersonalVehicle(firstOwned, selectedPaintIdx_, *player, *world, audio, true);
      }
    }
  }
}

void GameSession::orbitGarage(float dYawRad, float dPitchRad, float dZoom) {
  garageYaw_ += dYawRad;
  garagePitch_ = std::clamp(garagePitch_ + dPitchRad, 0.05f, 0.78f);
  garageZoom_ = std::clamp(garageZoom_ + dZoom, 3.8f, 10.5f);
}

void GameSession::setBookieOpen(bool open) {
  bookieOpen_ = open;
  if (open) {
    gunsmithOpen_ = false;
    wardrobeOpen_ = false;
    garageOpen_ = false;
    binocularsOpen_ = false;
  }
}

bool GameSession::startSelfCageTier(int tier, int selfWager, const WorldData& world, AudioEngine* audio) {
  const int clampedTier = std::clamp(tier, 1, 5);
  spectatorBout_.active = false;
  spawnIronPitTier(clampedTier, world);
  if (selfWager > 0) {
    placeIronPitBet(selfWager);
  }
  bookieOpen_ = false;
  if (audio) audio->playCashChime();
  pushToast("IRON PIT TIER " + std::to_string(clampedTier) + ": Step into the cage & KO " + ironPit_.opponentName + "!", 3.2f);
  return true;
}

void GameSession::toggleHolster() {
  if (inVehicle()) return;
  if (activeWeapon_ != 0) {
    lastHolsteredWeapon_ = activeWeapon_;
    activeWeapon_ = 0;
    reloadTimer_ = 0.0f;
    aiming_ = false;
    leanSide_ = 0;
    pushToast("Weapon Holstered  [H to Draw]", 1.6f);
  } else {
    int target = std::clamp(lastHolsteredWeapon_, 1, static_cast<int>(weapons_.size()) - 1);
    if (!weapons_[static_cast<size_t>(target)].unlocked) target = 1;
    if (weapons_[static_cast<size_t>(target)].unlocked) {
      activeWeapon_ = target;
      reloadTimer_ = 0.0f;
      pushToast("Equipped " + weapons_[static_cast<size_t>(target)].name, 1.6f);
    }
  }
}

void GameSession::selectWeaponSlotDirect(int slotIdx) {
  if (slotIdx < 0 || slotIdx >= static_cast<int>(weapons_.size())) return;
  if (weapons_[static_cast<size_t>(slotIdx)].unlocked) {
    if (slotIdx > 0) lastHolsteredWeapon_ = slotIdx;
    activeWeapon_ = slotIdx;
    reloadTimer_ = 0.0f;
  } else {
    pushToast(weapons_[static_cast<size_t>(slotIdx)].name + " is locked — unlock at Armory or Gun Runner!", 2.2f);
  }
}

void GameSession::toggleLean(int dir) {
  if (inVehicle() || dir == 0) {
    leanSide_ = 0;
    return;
  }
  leanSide_ = (leanSide_ == dir) ? 0 : std::clamp(dir, -1, 1);
}

void GameSession::toggleTurnSignal(int side) {
  if (side < 0) {
    leftTurnSignal_ = !leftTurnSignal_;
    if (leftTurnSignal_) rightTurnSignal_ = false;
  } else if (side > 0) {
    rightTurnSignal_ = !rightTurnSignal_;
    if (rightTurnSignal_) leftTurnSignal_ = false;
  } else {
    leftTurnSignal_ = false;
    rightTurnSignal_ = false;
  }
}

void GameSession::setBinocularsOpen(bool open) {
  if (inVehicle() || anyStudioModalOpen()) {
    binocularsOpen_ = false;
    return;
  }
  binocularsOpen_ = open;
  if (open) showcaseOrbitOpen_ = false;
}

BinocularScanInfo GameSession::sampleBinocularScan(const PlayerController& player, const PhysicsWorld& physics) const {
  BinocularScanInfo info{};
  const glm::vec3 eye = cameraPosition(player);
  const glm::vec3 dir = glm::normalize(cameraTarget(player) - eye);
  const RaycastHit hit = physics.raycast(eye + dir * 0.35f, dir, 480.0f);
  info.hasHit = hit.hit;
  info.distanceM = hit.hit ? hit.distance : 480.0f;

  // Cone-scan live NPCs near optical sight axis
  float bestScore = 1e9f;
  for (const auto& n : npcs_) {
    if (!n.alive) continue;
    const glm::vec3 chest = n.pos + glm::vec3(0.0f, 1.15f, 0.0f);
    const glm::vec3 toN = chest - eye;
    const float dist = glm::length(toN);
    if (dist < 1.5f || dist > 320.0f) continue;
    const float cosAng = glm::dot(toN / dist, dir);
    if (cosAng < 0.992f) continue; // ~7.2 deg optical lock cone
    if (hit.hit && dist > hit.distance + 2.0f) continue;
    const float score = (1.0f - cosAng) * 400.0f + dist * 0.05f;
    if (score < bestScore) {
      bestScore = score;
      info.hasHit = true;
      info.distanceM = dist;
      info.npcId = n.id;
      info.hp = n.hp;
      info.maxHp = n.maxHp;
      info.alerted = n.alerted;
      info.hostile = (n.role != EnemyRole::Civilian && n.role != EnemyRole::Ally) || n.isPolice || n.isContractTarget || n.isContractGuard;
      if (!n.displayName.empty()) {
        info.name = n.displayName;
      } else if (n.isContractTarget) {
        info.name = "HIGH-VALUE CONTRACT TARGET";
      } else if (n.isPolice) {
        info.name = "WSPD Patrol Officer";
      } else if (n.isContractGuard) {
        info.name = "Syndicate Security Detail";
      } else {
        info.name = "Westgate Civilian";
      }
      switch (n.role) {
        case EnemyRole::Boss:     info.roleLabel = "BOSS // HVT"; break;
        case EnemyRole::Target:   info.roleLabel = "PRIMARY TARGET"; break;
        case EnemyRole::Sniper:   info.roleLabel = "OVERWATCH SNIPER"; break;
        case EnemyRole::Heavy:    info.roleLabel = "ARMORED ENFORCER"; break;
        case EnemyRole::Guard:    info.roleLabel = "ARMED GUARD"; break;
        case EnemyRole::Police:   info.roleLabel = "WSPD LAW ENFORCEMENT"; break;
        case EnemyRole::Ally:     info.roleLabel = "FRIENDLY OPERATIVE"; break;
        case EnemyRole::Civilian: info.roleLabel = "NON-COMBATANT"; break;
      }
    }
  }
  return info;
}

void GameSession::setShowcaseOrbitOpen(bool open) {
  if (anyStudioModalOpen()) {
    showcaseOrbitOpen_ = false;
    return;
  }
  showcaseOrbitOpen_ = open;
  if (open) binocularsOpen_ = false;
}

void GameSession::orbitShowcase(float dYawRad, float dPitchRad, float dZoom) {
  showcaseYaw_ += dYawRad;
  showcasePitch_ = std::clamp(showcasePitch_ + dPitchRad, -0.08f, 0.85f);
  showcaseZoom_ = std::clamp(showcaseZoom_ + dZoom, 1.8f, 11.0f);
}

void GameSession::computeGpsRouteXZ(
  const WorldData& world,
  const glm::vec3& fromPos,
  std::vector<glm::vec2>& outPoints,
  float* outTotalDistM
) const {
  outPoints.clear();
  if (outTotalDistM) *outTotalDistM = 0.0f;

  // Determine active navigation target: Active Mission / Surveillance / Custom Waypoint
  glm::vec2 destXZ(0.0f);
  bool hasDest = false;
  if (activeMission_.active) {
    bool allCoreDone = true;
    for (const auto& obj : activeMission_.objectives) {
      if (!obj.isExtraction && !obj.completed()) { allCoreDone = false; break; }
    }
    const glm::vec3 tgt = allCoreDone ? activeMission_.extractionPos : activeMission_.siteOrigin;
    destXZ = {tgt.x, tgt.z};
    hasDest = true;
  } else if (activeSurveillance_.active && activeSurveillance_.targetNpcId > 0) {
    for (const auto& n : npcs_) {
      if (n.id == activeSurveillance_.targetNpcId && n.alive) {
        destXZ = {n.pos.x, n.pos.z};
        hasDest = true;
        break;
      }
    }
  } else if (hasWaypoint_) {
    destXZ = {waypointPos_.x, waypointPos_.z};
    hasDest = true;
  }
  if (!hasDest) return;

  const glm::vec2 startXZ(fromPos.x, fromPos.z);
  if (glm::distance(startXZ, cachedGpsFromXZ_) < 6.5f &&
      glm::distance(destXZ, cachedGpsToXZ_) < 2.5f &&
      !cachedGpsRouteXZ_.empty()) {
    outPoints = cachedGpsRouteXZ_;
    if (outTotalDistM) *outTotalDistM = cachedGpsDistM_;
    return;
  }

  cachedGpsFromXZ_ = startXZ;
  cachedGpsToXZ_ = destXZ;
  cachedGpsRouteXZ_.clear();
  cachedGpsDistM_ = glm::distance(startXZ, destXZ);

  if (world.roads.empty() || cachedGpsDistM_ < 24.0f) {
    cachedGpsRouteXZ_ = {startXZ, destXZ};
    outPoints = cachedGpsRouteXZ_;
    if (outTotalDistM) *outTotalDistM = cachedGpsDistM_;
    return;
  }

  // Build coarse road-sample graph (every 4th sample + endpoints) for sub-0.2ms Dijkstra street routing
  struct RNode {
    glm::vec2 xz;
    std::vector<std::pair<int, float>> adj;
  };
  std::vector<RNode> nodes;
  nodes.reserve(world.roads.size() * 8);

  std::vector<int> endpointNodes;
  for (const auto& road : world.roads) {
    if (road.samples.size() < 2) continue;
    int prevIdx = -1;
    int firstNode = -1;
    auto pushRoadPt = [&](const glm::vec2& p) {
      int curIdx = -1;
      for (size_t ni = 0; ni < nodes.size(); ++ni) {
        if (glm::distance(nodes[ni].xz, p) < 16.0f) {
          curIdx = static_cast<int>(ni);
          break;
        }
      }
      if (curIdx < 0) {
        curIdx = static_cast<int>(nodes.size());
        nodes.push_back({p, {}});
      }
      if (firstNode < 0) firstNode = curIdx;
      if (prevIdx >= 0 && prevIdx != curIdx) {
        const float w = glm::distance(nodes[static_cast<size_t>(prevIdx)].xz, nodes[static_cast<size_t>(curIdx)].xz);
        nodes[static_cast<size_t>(prevIdx)].adj.push_back({curIdx, w});
        nodes[static_cast<size_t>(curIdx)].adj.push_back({prevIdx, w});
      }
      prevIdx = curIdx;
    };

    for (size_t si = 0; si + 1 < road.samples.size(); ++si) {
      const glm::vec2 a(road.samples[si].pos.x, road.samples[si].pos.z);
      const glm::vec2 b(road.samples[si + 1].pos.x, road.samples[si + 1].pos.z);
      const float segLen = glm::distance(a, b);
      const int steps = std::max(1, static_cast<int>(std::ceil(segLen / 24.0f)));
      if (si == 0) pushRoadPt(a);
      for (int st = 1; st <= steps; ++st) {
        pushRoadPt(glm::mix(a, b, static_cast<float>(st) / static_cast<float>(steps)));
      }
    }
    if (firstNode >= 0) endpointNodes.push_back(firstNode);
    if (prevIdx >= 0 && prevIdx != firstNode) endpointNodes.push_back(prevIdx);
  }

  // Bridge nearby road intersections (< 38m) + connect bridge/plaza endpoints to nearest avenue node (< 140m)
  for (size_t i = 0; i < nodes.size(); ++i) {
    for (size_t j = i + 1; j < nodes.size(); ++j) {
      const float d = glm::distance(nodes[i].xz, nodes[j].xz);
      if (d < 38.0f) {
        nodes[i].adj.push_back({static_cast<int>(j), d * 1.08f});
        nodes[j].adj.push_back({static_cast<int>(i), d * 1.08f});
      }
    }
  }
  for (int ep : endpointNodes) {
    int bestOther = -1;
    float bestD = 145.0f;
    for (size_t j = 0; j < nodes.size(); ++j) {
      if (static_cast<int>(j) == ep) continue;
      bool alreadyAdj = false;
      for (const auto& [nb, _] : nodes[static_cast<size_t>(ep)].adj) {
        if (nb == static_cast<int>(j)) { alreadyAdj = true; break; }
      }
      if (alreadyAdj) continue;
      const float d = glm::distance(nodes[static_cast<size_t>(ep)].xz, nodes[j].xz);
      if (d < bestD) { bestD = d; bestOther = static_cast<int>(j); }
    }
    if (bestOther >= 0) {
      nodes[static_cast<size_t>(ep)].adj.push_back({bestOther, bestD * 1.32f});
      nodes[static_cast<size_t>(bestOther)].adj.push_back({ep, bestD * 1.32f});
    }
  }

  int sNode = -1, tNode = -1;
  float bestSD = 1e9f, bestTD = 1e9f;
  for (size_t i = 0; i < nodes.size(); ++i) {
    const float ds = glm::distance(nodes[i].xz, startXZ);
    if (ds < bestSD) { bestSD = ds; sNode = static_cast<int>(i); }
    const float dt = glm::distance(nodes[i].xz, destXZ);
    if (dt < bestTD) { bestTD = dt; tNode = static_cast<int>(i); }
  }

  if (sNode < 0 || tNode < 0 || bestSD > 420.0f || bestTD > 420.0f) {
    cachedGpsRouteXZ_ = {startXZ, destXZ};
    outPoints = cachedGpsRouteXZ_;
    if (outTotalDistM) *outTotalDistM = cachedGpsDistM_;
    return;
  }

  const size_t N = nodes.size();
  std::vector<float> dist(N, 1e18f);
  std::vector<int> parent(N, -1);
  std::vector<uint8_t> vis(N, 0);
  dist[static_cast<size_t>(sNode)] = 0.0f;

  for (size_t iter = 0; iter < N; ++iter) {
    int u = -1;
    float best = 1e18f;
    for (size_t i = 0; i < N; ++i) {
      if (!vis[i] && dist[i] < best) { best = dist[i]; u = static_cast<int>(i); }
    }
    if (u < 0 || u == tNode) break;
    vis[static_cast<size_t>(u)] = 1;
    for (const auto& [v, w] : nodes[static_cast<size_t>(u)].adj) {
      const float nd = best + w;
      if (nd < dist[static_cast<size_t>(v)]) {
        dist[static_cast<size_t>(v)] = nd;
        parent[static_cast<size_t>(v)] = u;
      }
    }
  }

  if (parent[static_cast<size_t>(tNode)] < 0 && sNode != tNode) {
    cachedGpsRouteXZ_ = {startXZ, destXZ};
  } else {
    std::vector<glm::vec2> rev;
    for (int cur = tNode; cur >= 0; cur = parent[static_cast<size_t>(cur)]) {
      rev.push_back(nodes[static_cast<size_t>(cur)].xz);
      if (cur == sNode) break;
    }
    std::reverse(rev.begin(), rev.end());
    cachedGpsRouteXZ_.push_back(startXZ);
    for (const auto& pt : rev) cachedGpsRouteXZ_.push_back(pt);
    cachedGpsRouteXZ_.push_back(destXZ);

    float sum = 0.0f;
    for (size_t i = 0; i + 1 < cachedGpsRouteXZ_.size(); ++i) {
      sum += glm::distance(cachedGpsRouteXZ_[i], cachedGpsRouteXZ_[i + 1]);
    }
    cachedGpsDistM_ = sum;
  }
  outPoints = cachedGpsRouteXZ_;
  if (outTotalDistM) *outTotalDistM = cachedGpsDistM_;
}

void GameSession::damageVehicle(size_t vehIdx, float amount, const WorldData& world, PlayerController* player, AudioEngine* audio, bool fromPlayer) {
  if (vehIdx >= vehicles_.size() || amount <= 0.0f) return;
  auto& v = vehicles_[vehIdx];
  if (v.destroyed) return;

  v.hp = std::max(0.0f, v.hp - amount);
  v.damage.paintScrape = std::min(1.0f, v.damage.paintScrape + amount * 0.008f);
  if (fromPlayer && !v.damage.windshieldShattered) {
    v.damage.glassBulletHits = static_cast<uint8_t>(std::min<int>(8, v.damage.glassBulletHits + 1));
    if (v.damage.glassBulletHits >= 4) {
      v.damage.windshieldShattered = true;
      vfx_.spawnGlassShardBurst(v.pos + glm::vec3(0.0f, 1.15f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    }
  }
  if (v.hp > 0.0f) {
    if (v.hp < 25.0f && v.occupiedByPlayer) {
      pushToast("WARNING: ENGINE ON FIRE - EXIT VEHICLE [G]!", 1.8f);
    }
    return;
  }

  // Detonate vehicle: scorched & buckled wreck, multi-layer Effekseer/Flipbook blast, Jolt 3D shrapnel & chain-reaction!
  const glm::vec3 origTint = v.colorTint;
  v.destroyed = true;
  v.wreckTimer = 0.0f;
  v.speed *= 0.18f;
  v.vxLocal *= 0.18f;
  v.vyLocal = 0.0f;
  v.realPhys.vx *= 0.15f;
  v.realPhys.vz *= 0.15f;
  v.braking = false;
  v.sirenActive = false;
  v.headlightsOn = false;
  v.colorTint = glm::vec3(0.10f, 0.10f, 0.11f);
  v.damage.frontCrush = std::max(v.damage.frontCrush, 0.72f);
  v.damage.rearCrush = std::max(v.damage.rearCrush, 0.56f);
  v.damage.roofCrush = std::max(v.damage.roofCrush, 0.52f);
  v.damage.paintScrape = 1.0f;
  v.damage.windshieldShattered = true;
  v.damage.headlightBrokenL = true;
  v.damage.headlightBrokenR = true;
  v.damage.taillightBrokenL = true;
  v.damage.taillightBrokenR = true;
  v.suspHeaveVel = 6.2f;
  v.suspPitchVel = 1.8f;
  v.suspRollVel = 1.4f;

  const glm::vec3 blastPos = v.pos + glm::vec3(0.0f, 0.95f, 0.0f);
  vfx_.spawnExplosion(blastPos, v.pos.y, 1.30f);
  if (physics_) {
    physics_->spawnDebrisBurst(blastPos, 16, 8.5f, 22.0f, glm::vec3(0.24f, 0.07f, 0.34f), origTint * 0.36f + glm::vec3(0.06f), 1.9f);
    physics_->applyExplosionBlast(blastPos, 14.5f, 540.0f);
  }
  muzzleFlashPos_ = blastPos + glm::vec3(0.0f, 1.2f, 0.0f);
  muzzleFlashTimer_ = 0.28f;
  if (audio) audio->playExplosion(blastPos);

  if (v.occupiedByPlayer && player) {
    v.occupiedByPlayer = false;
    activeVehicleIdx_ = -1;
    const glm::vec3 leftDir(-std::cos(v.yawRad), 0.0f, std::sin(v.yawRad));
    glm::vec3 ejectPos = v.pos + leftDir * 3.0f;
    ejectPos.y = world.heightfield.sampleHeight(ejectPos.x, ejectPos.z) + 0.6f;
    player->teleport(ejectPos, glm::degrees(v.yawRad));
    damagePlayer(62.0f, world, *player, audio);
  } else if (player) {
    const float pDist = glm::distance(player->position(), blastPos);
    if (pDist < 13.0f) {
      damagePlayer((1.0f - pDist / 13.0f) * 58.0f, world, *player, audio);
    }
  }

  // Radial blast against nearby NPCs
  for (auto& npc : npcs_) {
    if (!npc.alive) continue;
    const float d = glm::distance(npc.pos, blastPos);
    if (d < 13.5f) {
      npc.hp -= (1.0f - d / 13.5f) * 140.0f;
      npc.hitFlash = 1.0f;
      if (npc.hp <= 0.0f) {
        npc.alive = false;
        npc.deadTimer = 0.0f;
        npc.animClip = "knockdown";
        npc.animTime = 0.0f;
        vfx_.spawnBloodBurst(npc.pos + glm::vec3(0.0f, 0.9f, 0.0f), glm::normalize(npc.pos - v.pos + glm::vec3(0.0f, 0.5f, 0.01f)), npc.pos.y, true);
      }
    }
  }

  // Chain-reaction blast to adjacent vehicles within 10.5m
  for (size_t oj = 0; oj < vehicles_.size(); ++oj) {
    if (oj == vehIdx || vehicles_[oj].destroyed) continue;
    const float od = glm::distance(vehicles_[oj].pos, blastPos);
    if (od < 10.5f) {
      damageVehicle(oj, (1.0f - od / 10.5f) * 85.0f, world, player, audio, fromPlayer);
    }
  }

  if (fromPlayer) {
    reportCrime(v.kind == VehicleModelKind::PoliceCruiser ? CrimeKind::CopHit : CrimeKind::Gunfire, blastPos, world, audio);
  }
}

void GameSession::fireActiveWeapon(PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio) {
  auto& w = weapons_[static_cast<size_t>(activeWeapon_)];
  if (w.isMelee || !w.unlocked || reloadTimer_ > 0.0f) return;
  if (w.magAmmo <= 0) {
    if (w.reserveAmmo > 0) reloadTimer_ = w.reloadTime;
    return;
  }

  w.magAmmo--;
  shotsFired_++;
  lastHitHeadshot_ = false;
  fireCooldown_ = 60.0f / std::max(30.0f, w.rpm * upgradeFireRateMult());
  muzzleFlashTimer_ = 0.055f;

  float kickAdd = (w.id == "shotgun" || w.id == "dmr" || w.id == "sniper") ? 0.92f : (w.id == "carbine" || w.id == "smg") ? 0.42f : 0.52f;
  if (w.muzzle == WeaponMuzzleKind::Compensator) kickAdd *= 0.78f;
  if (w.muzzle == WeaponMuzzleKind::Wrapped) kickAdd *= 0.92f;
  if (w.underbarrel == WeaponUnderbarrelKind::VerticalGrip) kickAdd *= 0.82f;
  if (w.underbarrel == WeaponUnderbarrelKind::AngledGrip) kickAdd *= 0.90f;
  recoilImpulse_ = std::min(1.0f, recoilImpulse_ + kickAdd);
  if (audio) audio->playWeaponFire(w.id, w.suppressed);

  const glm::vec3 camPos = cameraPosition(player);
  const glm::vec3 camTgt = cameraTarget(player);
  const glm::vec3 aimDir = glm::normalize(camTgt - camPos);
  glm::vec3 muzzle = player.position() + glm::vec3(0.0f, 1.42f, 0.0f) + aimDir * 0.65f;
  if (const auto* dv = currentVehicle()) {
    const glm::vec3 leftDir(std::cos(dv->yawRad), 0.0f, -std::sin(dv->yawRad));
    muzzle = dv->pos + glm::vec3(0.0f, 1.18f, 0.0f) + leftDir * 0.92f + aimDir * 0.55f;
  }
  muzzleFlashPos_ = muzzle;
  const float calScale = w.suppressed ? 0.58f : ((w.id == "shotgun" || w.id == "sniper") ? 1.38f : 0.96f);
  vfx_.spawnMuzzleFlash(muzzle, aimDir, calScale);
  float spread = aiming_ ? w.adsSpread : w.spread;
  spread *= (1.0f - 0.24f * (bodyStatValue(BodyStatKind::Marksmanship) / 100.0f));
  if (w.underbarrel == WeaponUnderbarrelKind::VerticalGrip) spread *= 0.80f;
  if (w.underbarrel == WeaponUnderbarrelKind::AngledGrip) spread *= 0.86f;
  if (w.underbarrel == WeaponUnderbarrelKind::LaserSight && !aiming_) spread *= 0.68f;
  const float dmgAttachMul = ((w.muzzle == WeaponMuzzleKind::Compensator) ? 1.14f : 1.0f) * upgradeDamageMult();

  bool hitAnything = false;
  bool scoredHeadshot = false;
  for (int p = 0; p < w.pellets; ++p) {
    rng_ = rng_ * 1664525u + 1013904223u;
    const float rx = (static_cast<float>((rng_ >> 8) & 0xFFFF) / 32768.0f - 1.0f) * spread;
    rng_ = rng_ * 1664525u + 1013904223u;
    const float ry = (static_cast<float>((rng_ >> 8) & 0xFFFF) / 32768.0f - 1.0f) * spread;
    const glm::vec3 right = glm::normalize(glm::cross(aimDir, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 up = glm::normalize(glm::cross(right, aimDir));
    const glm::vec3 rayDir = glm::normalize(aimDir + right * rx + up * ry);

    constexpr float kMaxRange = 180.0f;
    const RaycastHit worldHit = physics.raycastWorldNoVehicles(camPos, rayDir, kMaxRange);
    float bestT = worldHit.hit ? worldHit.distance : kMaxRange;
    const float propMaxT = std::min(kMaxRange, bestT + 0.95f);

    int hitNpcIdx = -1;
    int hitZone = 1; // 0 = limb, 1 = torso, 2 = head
    int hitVehIdx = -1;
    glm::vec3 hitVehNormal = -rayDir;
    bool hitIronOpp = false;

    for (size_t ni = 0; ni < npcs_.size(); ++ni) {
      const auto& npc = npcs_[ni];
      if (!npc.alive || npc.role == EnemyRole::Ally) continue;
      int zone = 1;
      const float tBestNpc = rayCharacterAnatomicalHit(
        camPos, rayDir, npc.pos, npc.yawRad, npc.heightScale,
        npc.activity == CivilianActivity::Cowering, zone
      );
      if (tBestNpc > 0.35f && tBestNpc < bestT) {
        bestT = tBestNpc;
        hitNpcIdx = static_cast<int>(ni);
        hitZone = zone;
        hitVehIdx = -1;
        hitIronOpp = false;
      }
    }

    for (size_t vi = 0; vi < vehicles_.size(); ++vi) {
      const auto& veh = vehicles_[vi];
      if (veh.occupiedByPlayer) continue;
      const VehicleSpec& vsp = vehicleSpec(veh.kind);
      glm::vec3 vNorm(0.0f, 1.0f, 0.0f);
      const float tV = rayVehicleCompoundObb(camPos, rayDir, veh, vsp, &vNorm);
      if (tV > 0.65f && tV < bestT) {
        bestT = tV;
        hitVehIdx = static_cast<int>(vi);
        hitVehNormal = vNorm;
        hitNpcIdx = -1;
        hitIronOpp = false;
      }
    }

    if (!ironPit_.defeated) {
      int pitZone = 1;
      const float tPit = rayCharacterAnatomicalHit(camPos, rayDir, ironPit_.pos, ironPit_.yawRad, 1.03f, false, pitZone);
      if (tPit > 0.45f && tPit < bestT) {
        bestT = tPit;
        hitNpcIdx = -1;
        hitVehIdx = -1;
        hitIronOpp = true;
      }
    }

    const glm::vec3 endPt = camPos + rayDir * bestT;
    vfx_.spawnBulletTracer(muzzle, endPt, w.suppressed ? glm::vec3(1.1f, 1.9f, 2.5f) : glm::vec3(3.6f, 2.7f, 0.85f));
    const float targetPropRange = std::min(propMaxT, bestT + 0.85f);
    if (damageMissionDestroyablesOnRay(camPos, rayDir, targetPropRange, w.damage * dmgAttachMul, audio)) {
      hitAnything = true;
      continue;
    }
    if (damageExplosivePropsOnRay(camPos, rayDir, targetPropRange, w.damage * dmgAttachMul, world, &player, &physics, audio)) {
      hitAnything = true;
      continue;
    }
    if (damageHeavyBagsOnRay(camPos, rayDir, targetPropRange, w.damage * dmgAttachMul, audio)) {
      hitAnything = true;
      continue;
    }
    if (damageSandboxTargetsOnRay(camPos, rayDir, targetPropRange, w.damage * dmgAttachMul, world, &player, audio)) {
      hitAnything = true;
      continue;
    }
    if (worldHit.hit && hitNpcIdx < 0 && hitVehIdx < 0 && !hitIronOpp) {
      vfx_.spawnBulletImpact(worldHit.position, worldHit.normal, false, true);
      physics.applyImpulseNear(worldHit.position, rayDir * (w.damage * 0.65f), 1.6f);
    }

    if (hitVehIdx >= 0) {
      hitAnything = true;
      vfx_.spawnBulletImpact(endPt, hitVehNormal, true, false);
      if (!vehicles_[static_cast<size_t>(hitVehIdx)].destroyed) {
        damageVehicle(static_cast<size_t>(hitVehIdx), w.damage * dmgAttachMul * 0.82f, world, &player, audio, true);
      }
    } else if (hitNpcIdx >= 0) {
      hitAnything = true;
      auto& npc = npcs_[static_cast<size_t>(hitNpcIdx)];
      float zoneMul = (hitZone == 2) ? ((!npc.alerted && w.suppressed) ? 3.2f : 2.0f)
                    : (hitZone == 0) ? 0.72f : 1.0f;
      if (npc.role == EnemyRole::Heavy && hitZone != 2) {
        zoneMul *= 0.74f; // Heavy ballistic plate carrier absorbs torso/limb rounds
      }
      npc.hp -= w.damage * dmgAttachMul * zoneMul;
      npc.hitFlash = 1.0f;
      npc.suspicion = 1.0f;
      npc.alerted = true;
      const bool willDie = (npc.hp <= 0.0f && npc.alive);
      if (hitZone == 2) {
        scoredHeadshot = true;
      }
      vfx_.spawnBloodBurst(endPt, -rayDir, npc.pos.y, willDie);
      if (npc.isPolice) reportCrime(CrimeKind::CopHit, npc.pos, world, audio);
      else if (!npc.isContractTarget && !npc.isContractGuard) reportCrime(CrimeKind::Assault, npc.pos, world, audio);

      if (npc.hp <= 0.0f && npc.alive) {
        npc.alive = false;
        npc.deadTimer = 0.0f;
        npc.animClip = "knockdown";
        npc.animTime = 0.0f;
        npc.sniperTracking = false;
        if (hitZone == 2) {
          totalHeadshots_++;
          if (activeMission_.active) activeMission_.missionHeadshots++;
        }
        if (activeMission_.active && npc.contractIdx == -2) {
          activeMission_.missionKills++;
          playerCash_ += 40;
        }
        if ((npc.id % 4) == 0 && npc.role != EnemyRole::Civilian) {
          spawnMedkitDrop(npc.pos);
        }
        if (commsCooldown_ <= 0.0f) {
          for (const auto& ally : npcs_) {
            if (ally.alive && (ally.isPolice || ally.isContractGuard) && glm::distance(ally.pos, npc.pos) < 26.0f) {
              commsCooldown_ = 5.5f;
              triggerCommsLine("TACTICAL RADIO", "Man down! Hostile marksman in the sector!", "audio/comms/comms_man_down.mp3", audio, &ally.pos);
              break;
            }
          }
        }
        if (npc.isContractTarget && npc.contractIdx >= 0 && npc.contractIdx == activeContractIdx_) {
          auto& c = contracts_[static_cast<size_t>(npc.contractIdx)];
          c.completed = true;
          const int bonus = contractSeenByWitness_ ? 0 : c.unseenBonus;
          const int total = c.rewardBase + bonus;
          playerCash_ += total;
          recordBankEntry(total, "BlackNet Hit: " + c.targetName);
          pushPhoneMessage("Fixer Rico", "Wire Transferred", "Clean work on " + c.targetName + ". $" + std::to_string(total) + " wired to your account.", 0x10B981u);
          if (audio) audio->playCashChime();
          pushToast("CONTRACT COMPLETE: " + c.targetName + " +$" + std::to_string(total) + " (Hide body for Clean Disposal!)", 5.0f);
          activeContractIdx_ = -1;
        } else {
          playerCash_ += npc.isPolice ? 120 : (npc.role == EnemyRole::Heavy ? 180 : 55);
        }
      } else if (commsCooldown_ <= 0.0f && (npc.isPolice || npc.isContractGuard)) {
        commsCooldown_ = 5.5f;
        triggerCommsLine("HOSTILE SQUAD", "Taking fire! Suppressing shooter's position!", "audio/comms/comms_under_fire.mp3", audio, &npc.pos);
      } else if (npc.alive && npc.role == EnemyRole::Civilian) {
        npc.brawlingPlayer = false;
        npc.fleeing = true;
        triggerNpcBark(npc, NpcReactionEvent::PainReaction, audio, true);
      }
    } else if (hitIronOpp) {
      hitAnything = true;
      ironPit_.hp = std::max(0.0f, ironPit_.hp - w.damage * dmgAttachMul);
      ironPit_.hitFlash = 1.0f;
      if (ironPit_.hp <= 0.0f) {
        ironPit_.defeated = true;
        ironPit_.animClip = "knockdown";
        ironPit_.animTime = 0.0f;
        ironPit_.wins++;
        playerCash_ += ironPit_.purse;
        if (audio) audio->playCashChime();
        pushToast("IRON PIT KO! Won $" + std::to_string(ironPit_.purse) + "! Press [R] for next tier.", 4.5f);
      }
    }
  }

  if (hitAnything) {
    shotsHit_++;
    lastHitHeadshot_ = scoredHeadshot;
    hitmarkerTimer_ = scoredHeadshot ? 0.28f : 0.18f;
    addBodyStatXp(BodyStatKind::Marksmanship, scoredHeadshot ? 8.5f : 2.5f);
    if (audio) {
      if (scoredHeadshot) audio->playHeadshotPing();
      else audio->playImpact(0.55f);
    }
  }
  if (!w.suppressed) {
    reportCrime(CrimeKind::Gunfire, player.position(), world, audio);
    alertWildlifeNear(player.position(), 28.0f);
  } else {
    alertWildlifeNear(player.position(), 8.5f);
    // Suppressed rounds only alert guards within w.noiseRadius * upgradeNoiseMult()
    const glm::vec3 pPos = player.position();
    const float effNoise = w.noiseRadius * upgradeNoiseMult();
    for (auto& npc : npcs_) {
      if (npc.alive && (npc.isPolice || npc.isContractGuard) && glm::distance(npc.pos, pPos) < effNoise) {
        npc.suspicion = std::min(1.0f, npc.suspicion + 0.55f);
      }
    }
  }
}

int GameSession::findTakedownNpcIndex(const glm::vec3& playerPos) const {
  if (inVehicle()) return -1;
  int bestIdx = -1;
  float bestD = 2.4f;
  for (size_t i = 0; i < npcs_.size(); ++i) {
    const auto& n = npcs_[i];
    if (!n.alive || n.fleeing || n.role == EnemyRole::Ally || n.role == EnemyRole::Boss) continue;
    if (std::abs(n.pos.y - playerPos.y) > 1.35f) continue;
    const float d = glm::distance(glm::vec2(playerPos.x, playerPos.z), glm::vec2(n.pos.x, n.pos.z));
    if (d >= bestD) continue;
    const float toPX = (playerPos.x - n.pos.x) / std::max(0.01f, d);
    const float toPZ = (playerPos.z - n.pos.z) / std::max(0.01f, d);
    const float nFwdX = std::sin(n.yawRad);
    const float nFwdZ = std::cos(n.yawRad);
    if (nFwdX * toPX + nFwdZ * toPZ > (n.isPolice && wantedStars_ > 0 ? 0.15f : 0.38f)) continue;
    bestD = d;
    bestIdx = static_cast<int>(i);
  }
  return bestIdx;
}

bool GameSession::trySilentTakedown(PlayerController& player, const WorldData& world, AudioEngine* audio) {
  if (takedownCooldown_ > 0.0f || inVehicle()) return false;
  const int idx = findTakedownNpcIndex(player.position());
  if (idx < 0) return false;

  auto& target = npcs_[static_cast<size_t>(idx)];
  target.alive = false;
  target.hp = 0.0f;
  target.animClip = "knockdown";
  target.animTime = 0.0f;

  takedownCooldown_ = 0.55f;
  playerAttackClip_ = "hook";
  playerAttackTimer_ = 0.0f;
  playerAttackHitDone_ = true;
  hitmarkerTimer_ = 0.22f;
  stealthKills_++;
  playerCash_ += 65;
  addBodyStatXp(BodyStatKind::Stealth, 12.0f);
  addBodyStatXp(BodyStatKind::Strength, 6.0f);
  if (activeMission_.active && target.contractIdx == -2) {
    activeMission_.missionKills++;
    playerCash_ += 60;
  }

  bool witnessed = false;
  for (size_t i = 0; i < npcs_.size(); ++i) {
    if (static_cast<int>(i) == idx) continue;
    const auto& other = npcs_[i];
    if (!other.alive) continue;
    const float od = glm::distance(target.pos, other.pos);
    if (od > 16.0f) continue;
    const float toTX = (target.pos.x - other.pos.x) / std::max(0.01f, od);
    const float toTZ = (target.pos.z - other.pos.z) / std::max(0.01f, od);
    if (std::sin(other.yawRad) * toTX + std::cos(other.yawRad) * toTZ > 0.25f) {
      witnessed = true;
      break;
    }
  }

  if (audio) audio->playSpatialImpact(target.pos, 0.45f);
  if (witnessed) {
    reportCrime(target.isPolice ? CrimeKind::CopHit : CrimeKind::Assault, target.pos, world, audio);
    pushToast("TAKEDOWN WITNESSED! +$65", 2.4f);
  } else {
    pushToast("SILENT TAKEDOWN +$65 ([J] Carry & Hide Body)", 2.4f);
  }
  return true;
}

const NpcEntity* GameSession::carriedCorpse() const {
  if (carriedNpcId_ <= 0) return nullptr;
  for (const auto& n : npcs_) {
    if (n.id == carriedNpcId_ && !n.alive && !n.bodyHidden) return &n;
  }
  return nullptr;
}

int GameSession::findCarryableCorpseIndex(const glm::vec3& playerPos) const {
  if (inVehicle() || carriedNpcId_ > 0) return -1;
  int bestIdx = -1;
  float bestD = 2.45f;
  for (size_t i = 0; i < npcs_.size(); ++i) {
    const auto& n = npcs_[i];
    if (n.alive || n.bodyHidden) continue;
    if (std::abs(n.pos.y - playerPos.y) > 1.65f) continue;
    const float d = glm::distance(glm::vec2(playerPos.x, playerPos.z), glm::vec2(n.pos.x, n.pos.z));
    if (d < bestD) {
      bestD = d;
      bestIdx = static_cast<int>(i);
    }
  }
  return bestIdx;
}

bool GameSession::tryCarryOrDisposeBody(const PlayerController& player, const WorldData& world, AudioEngine* audio) {
  if (inVehicle()) return false;
  const glm::vec3 pPos = player.position();
  const glm::vec3 fwd(std::sin(player.yaw()), 0.0f, std::cos(player.yaw()));

  if (carriedNpcId_ > 0) {
    NpcEntity* body = nullptr;
    for (auto& n : npcs_) {
      if (n.id == carriedNpcId_) { body = &n; break; }
    }
    carriedNpcId_ = -1;
    if (!body) return false;

    // 1. Check Deep Ocean / Canal / Harbor Water disposal within 3.8m ahead
    const glm::vec3 aheadWater = pPos + fwd * 2.6f;
    if (world.heightfield.sampleHeight(aheadWater.x, aheadWater.z) < -0.35f || pPos.y < 0.45f) {
      body->bodyHidden = true;
      body->disposedInOcean = true;
      bodiesDisposedCount_++;
      oceanDisposalsCount_++;
      const int bonus = body->isContractTarget ? 1000 : 120;
      playerCash_ += bonus;
      if (audio) {
        audio->playFootstep(1.0f, true);
        audio->playCashChime();
      }
      pushToast(body->isContractTarget
        ? "PACIFIC OCEAN DISPOSAL COMPLETE! +$1000 Clean Contract Bonus!"
        : "BODY DUMPED IN WATER! Evidence eliminated (+$120)", 3.8f);
      return true;
    }

    // 2. Check nearby Dumpster Bin prop
    for (const auto& prop : world.props) {
      if (prop.proto == "dumpster" && glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(prop.pos.x, prop.pos.z)) < 3.4f) {
        body->bodyHidden = true;
        bodiesDisposedCount_++;
        playerCash_ += 100;
        if (audio) audio->playSpatialImpact(prop.pos, 0.55f);
        pushToast("BODY HIDDEN IN DUMPSTER! Zero trace (+$100)", 3.2f);
        return true;
      }
    }

    // 3. Check nearby parked vehicle trunk / boat deck
    for (const auto& v : vehicles_) {
      if (v.destroyed || v.isAircraft) continue;
      const glm::vec3 vFwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
      const glm::vec3 trunkPos = v.pos - vFwd * (vehicleSpec(v.kind).length * 0.48f);
      if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(trunkPos.x, trunkPos.z)) < 3.1f) {
        body->bodyHidden = true;
        bodiesDisposedCount_++;
        playerCash_ += 100;
        if (audio) audio->playSpatialImpact(trunkPos, 0.50f);
        pushToast(v.isBoat ? "BODY LOADED ONTO BOAT DECK! (+$100)" : "BODY CONCEALED IN VEHICLE TRUNK! (+$100)", 3.2f);
        return true;
      }
    }

    // 4. Otherwise drop body cleanly onto the ground ahead of Voss
    const glm::vec3 dropPos = pPos + fwd * 0.85f;
    body->pos = glm::vec3(dropPos.x, std::max(world.heightfield.sampleHeight(dropPos.x, dropPos.z), pPos.y - 0.9f) + 0.05f, dropPos.z);
    body->yawRad = player.yaw();
    if (audio) audio->playSpatialImpact(body->pos, 0.35f);
    pushToast("Body set down.", 1.8f);
    return true;
  }

  const int idx = findCarryableCorpseIndex(pPos);
  if (idx < 0) return false;
  auto& body = npcs_[static_cast<size_t>(idx)];
  carriedNpcId_ = body.id;
  if (audio) audio->playFootstep(0.65f, false);
  pushToast("CARRYING BODY: [J] Drop, or carry to Dumpster / Trunk / Ocean Water", 3.5f);
  return true;
}

void GameSession::updateTrafficAndVehicles(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio) {
  const float clampedDt = std::clamp(dt, 1e-4f, 0.05f);
  const bool darkOrWet = (skyLighting().nightFactor > 0.16f) || (rainIntensity_ > 0.18f);

  // Enter / Exit nearest intact vehicle on G
  if (input.interactPressed) {
    if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
      auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
      v.occupiedByPlayer = false;
      v.braking = false;
      v.handbrakeDown = false;
      v.speed *= 0.45f;
      v.vxLocal = v.speed;
      v.vyLocal *= 0.25f;
      const VehicleSpec& exitSp = vehicleSpec(v.kind);
      const float sideClear = vehicleFootprintHalfWL(v, exitSp).x + 0.88f;
      const glm::vec3 leftDir(std::cos(v.yawRad), 0.0f, -std::sin(v.yawRad));
      glm::vec3 doorSide = leftDir;
      if (physics.raycastStatic(v.pos + glm::vec3(0.0f, 0.90f, 0.0f), leftDir, sideClear + 0.45f).hit &&
          !physics.raycastStatic(v.pos + glm::vec3(0.0f, 0.90f, 0.0f), -leftDir, sideClear + 0.45f).hit) {
        doorSide = -leftDir;
      }
      glm::vec3 exitPos = v.pos + doorSide * sideClear;
      const float groundExitY = world.heightfield.sampleHeight(exitPos.x, exitPos.z);
      const float exitAgl = v.pos.y - std::max(0.0f, groundExitY);
      if (v.isAircraft && exitAgl > 13.0f) {
        exitPos.y = v.pos.y - 0.85f;
        player.teleport(exitPos, glm::degrees(v.yawRad));
        activeVehicleIdx_ = -1;
        parachute_.aglMeters = exitAgl;
        parachute_.freefalling = true;
        if (exitAgl < 28.0f) {
          deployParachute(audio);
        } else {
          pushToast("MID-AIR BAILOUT (" + std::to_string(static_cast<int>(exitAgl)) + "m AGL) - Press [SPACE] to Deploy Parachute!", 3.8f);
        }
      } else {
        exitPos.y = std::max(groundExitY, v.pos.y - 0.35f) + 0.5f;
        player.teleport(exitPos, glm::degrees(v.yawRad));
        activeVehicleIdx_ = -1;
      }
    } else {
      const glm::vec3 pPos0 = player.position();
      int bestIdx = -1;
      float bestDist = 2.45f;
      for (size_t i = 0; i < vehicles_.size(); ++i) {
        if (vehicles_[i].isRacer || vehicles_[i].destroyed) continue;
        if (std::abs(pPos0.y - vehicles_[i].pos.y) > 3.4f) continue;
        const VehicleSpec& candSp = vehicleSpec(vehicles_[i].kind);
        const glm::vec2 hwl = vehicleFootprintHalfWL(vehicles_[i], candSp);
        glm::vec2 dummyPush(0.0f);
        const float d = std::max(0.0f, signedDistPointToObb2D(
          {pPos0.x, pPos0.z}, {vehicles_[i].pos.x, vehicles_[i].pos.z}, vehicles_[i].yawRad, hwl.x, hwl.y, dummyPush
        ));
        if (d < bestDist) {
          bestDist = d;
          bestIdx = static_cast<int>(i);
        }
      }
      if (bestIdx >= 0) {
        auto& v = vehicles_[static_cast<size_t>(bestIdx)];
        if (v.isAmbientTraffic && !v.isBoat && !v.isAircraft) {
          // Yank the driver out onto the asphalt — Hothead/Tough drivers fight back for their ride, others flee screaming!
          const VehicleSpec& ejSp = vehicleSpec(v.kind);
          const glm::vec3 leftD(std::cos(v.yawRad), 0.0f, -std::sin(v.yawRad));
          NpcEntity drv{};
          drv.id = nextNpcId_++;
          drv.role = EnemyRole::Civilian;
          const uint32_t dSeed = static_cast<uint32_t>(drv.id * 2654435761u + v.id * 97u);
          const uint32_t kPick = dSeed % 5u;
          drv.kind = (kPick == 0u) ? NpcModelKind::Civilian
                   : (kPick == 1u) ? NpcModelKind::Delivery
                   : (kPick == 2u) ? NpcModelKind::Sports
                   : (kPick == 3u) ? NpcModelKind::Construction : NpcModelKind::Security;
          drv.variantIdx = static_cast<uint8_t>((dSeed >> 8) % 3u);
          assignNpcPersonalityAndVoice(dSeed, static_cast<uint8_t>(drv.kind), false, false, drv.personality, drv.voicePitch);
          const glm::vec3 outPos = v.pos + leftD * (ejSp.width * 0.62f + 0.95f);
          drv.pos = glm::vec3(outPos.x, world.heightfield.sampleHeight(outPos.x, outPos.z) + 0.05f, outPos.z);
          drv.homePos = drv.pos;
          drv.yawRad = std::atan2(v.pos.x - drv.pos.x, v.pos.z - drv.pos.z);
          drv.maxHp = drv.hp = 95.0f;
          drv.roadIdx = world.roads.size();
          if (drv.personality == NpcPersonality::Hothead || drv.personality == NpcPersonality::Tough) {
            drv.brawlingPlayer = true;
            drv.attackCooldown = 0.75f;
          } else {
            drv.fleeing = true;
          }
          triggerNpcBark(drv, NpcReactionEvent::CarjackVictim, audio, true);
          npcs_.push_back(std::move(drv));
        }
        if (v.isAmbientTraffic || v.isPolicePursuit) {
          reportCrime(CrimeKind::Carjack, v.pos, world, audio);
        }
        v.isAmbientTraffic = false;
        v.isPolicePursuit = false;
        v.occupiedByPlayer = true;
        if (!v.isAircraft && !v.isBoat) {
          v.realPhys.initialized = false;
          initRealVehicleState(v.realPhys, getRealVehicleSpec(v.kind));
          v.realPhys.vz = v.speed;
          v.realPhys.vx = 0.0f;
          v.realPhys.yawRate = v.yawRate;
        }
        if (v.isAircraft) v.rotorRpm01 = std::max(v.rotorRpm01, 0.58f);
        activeVehicleIdx_ = bestIdx;
        cockpitLookYawRad_ = 0.0f;
        cockpitLookPitchRad_ = 0.0f;
        if (firstPersonMode_) {
          driveCamMode_ = 2;
        }
        const VehicleSpec& sp = vehicleSpec(v.kind);
        radioBannerTimer_ = 3.0f;
        if (sp.isFixedWing) {
          pushToast(std::string(sp.displayName) + ": [W/S] Throttle | [Space/C] Pitch Climb/Dive | [A/D] Bank | [Z] Radio | [G] Bail Out", 4.4f);
        } else if (v.isAircraft) {
          pushToast(std::string(sp.displayName) + ": [WASD] Cyclic/Yaw | [Space] Climb | [C] Descend | [Z] Radio | [G] Bail Out", 4.0f);
        } else if (v.isBoat) {
          pushToast(std::string(sp.displayName) + ": [WASD] Throttle/Steer | [Space] Brake | [RMB+LMB] Drive-By | [Z] Radio | [G] Exit", 3.5f);
        } else {
          pushToast(std::string(sp.displayName) + ": [WASD] Drive | [Space] Handbrake | [RMB+LMB] Drive-By | [Z] Radio | [G] Exit", 3.4f);
        }
      }
    }
  }

  const glm::vec3 pPos = player.position();
  const float roadGripWeather = std::min(1.0f - wetness_ * 0.24f, 1.0f - snowCover_ * 0.36f);

  auto sampleDriveSurfaceY = [&](float x, float z, float refY) -> float {
    float groundY = world.heightfield.sampleHeight(x, z);
    // Query ONLY static NON_MOVING road/bridge/ramp surfaces from wheel-arch height, rejecting vertical walls, props & crates!
    const RaycastHit deckHit = physics.raycastStatic(glm::vec3(x, refY + 0.95f, z), glm::vec3(0.0f, -1.0f, 0.0f), 10.0f);
    if (deckHit.hit && deckHit.normal.y >= 0.82f &&
        deckHit.position.y > groundY + 0.12f && deckHit.position.y < refY + 0.68f) {
      groundY = deckHit.position.y;
    }
    return groundY;
  };

  auto stepFourCornerSuspension = [&](VehicleEntity& v, const VehicleSpec& sp, float lonAccel, float latAccel, bool detailedRay) {
    const float fx = std::sin(v.yawRad);
    const float fz = std::cos(v.yawRad);
    const float lx = std::cos(v.yawRad);
    const float lz = -std::sin(v.yawRad);
    const float hw = sp.width * 0.43f;
    const float hl = sp.length * 0.38f;
    const auto hAt = [&](float x, float z) -> float {
      return detailedRay ? sampleDriveSurfaceY(x, z, v.pos.y) : world.heightfield.sampleHeight(x, z);
    };
    const float hCenter = hAt(v.pos.x, v.pos.z);
    const float rawFL = hAt(v.pos.x + fx * hl + lx * hw, v.pos.z + fz * hl + lz * hw);
    const float rawFR = hAt(v.pos.x + fx * hl - lx * hw, v.pos.z + fz * hl - lz * hw);
    const float rawRL = hAt(v.pos.x - fx * hl + lx * hw, v.pos.z - fz * hl + lz * hw);
    const float rawRR = hAt(v.pos.x - fx * hl - lx * hw, v.pos.z - fz * hl - lz * hw);

    // Clamp single-wheel sidewalk curb / terrain seam spikes relative to chassis center so one wheel never tilts the whole body!
    const float hFL = std::clamp(rawFL, hCenter - 0.22f, hCenter + 0.22f);
    const float hFR = std::clamp(rawFR, hCenter - 0.22f, hCenter + 0.22f);
    const float hRL = std::clamp(rawRL, hCenter - 0.22f, hCenter + 0.22f);
    const float hRR = std::clamp(rawRR, hCenter - 0.22f, hCenter + 0.22f);

    const float avgFront = 0.5f * (hFL + hFR);
    const float avgRear = 0.5f * (hRL + hRR);
    const float avgLeft = 0.5f * (hFL + hRL);
    const float avgRight = 0.5f * (hFR + hRR);
    const float avgGround = 0.25f * (hFL + hFR + hRL + hRR);

    // +pitch tilts nose DOWN around +X_veh; +roll tilts LEFT side UP / RIGHT side DOWN around +Z_veh
    const float targetSlopePitch = std::clamp(-std::atan2(avgFront - avgRear, std::max(1.8f, 2.0f * hl)), -0.24f, 0.24f);
    const float targetSlopeRoll = std::clamp(std::atan2(avgLeft - avgRight, std::max(1.3f, 2.0f * hw)), -0.095f, 0.095f);
    const float slopeAlpha = std::min(1.0f, 10.5f * clampedDt);
    v.smoothSlopePitch += (targetSlopePitch - v.smoothSlopePitch) * slopeAlpha;
    v.smoothSlopeRoll += (targetSlopeRoll - v.smoothSlopeRoll) * slopeAlpha;

    // Planted, realistic automotive body squat/dive (~1.6 deg max) & cornering roll (~2.2 deg max)
    const float targetDynPitch = std::clamp(-lonAccel * (sp.pitchGain * 0.34f), -0.028f, 0.028f);
    const float targetDynRoll = std::clamp(latAccel * (sp.rollGain * 0.32f), -0.038f, 0.038f);

    const float omega = std::max(10.5f, sp.suspOmega);
    const float effZeta = std::max(0.86f, sp.suspZeta * 2.15f); // Critically damped — zero boat-like rocking!
    const float dampC = 2.0f * effZeta * omega;
    v.suspHeaveVel += (-omega * omega * v.suspHeave - dampC * v.suspHeaveVel) * clampedDt;
    v.suspHeave = std::clamp(v.suspHeave + v.suspHeaveVel * clampedDt, -0.06f, 0.08f);

    v.suspPitchVel += (omega * omega * (targetDynPitch - v.suspPitch) - dampC * v.suspPitchVel) * clampedDt;
    v.suspPitch = std::clamp(v.suspPitch + v.suspPitchVel * clampedDt, -0.036f, 0.036f);

    v.suspRollVel += (omega * omega * (targetDynRoll - v.suspRoll) - dampC * v.suspRollVel) * clampedDt;
    v.suspRoll = std::clamp(v.suspRoll + v.suspRollVel * clampedDt, -0.048f, 0.048f);

    v.pitchRad = v.smoothSlopePitch + v.suspPitch;
    v.rollRad = v.smoothSlopeRoll + v.suspRoll;

    // Residual per-wheel travel relative to the ALREADY-tilted chassis plane (prevents double-counted wheel lift!)
    const float pitchSin = std::sin(v.pitchRad);
    const float rollSin = std::sin(v.rollRad);
    v.wheelSuspOffsets[0] = std::clamp(rawFL - (avgGround - hl * pitchSin + hw * rollSin) - v.suspHeave, -0.10f, 0.10f);
    v.wheelSuspOffsets[1] = std::clamp(rawFR - (avgGround - hl * pitchSin - hw * rollSin) - v.suspHeave, -0.10f, 0.10f);
    v.wheelSuspOffsets[2] = std::clamp(rawRL - (avgGround + hl * pitchSin + hw * rollSin) - v.suspHeave, -0.10f, 0.10f);
    v.wheelSuspOffsets[3] = std::clamp(rawRR - (avgGround + hl * pitchSin - hw * rollSin) - v.suspHeave, -0.10f, 0.10f);
    return avgGround;
  };

  for (size_t vi = 0; vi < vehicles_.size(); ++vi) {
    auto& v = vehicles_[vi];
    const VehicleSpec& sp = vehicleSpec(v.kind);

    // Wrecked vehicle smoke & traffic recycle
    if (v.destroyed) {
      v.wreckTimer += clampedDt;
      v.speed *= (1.0f - std::min(1.0f, 3.5f * clampedDt));
      v.suspHeaveVel -= 14.0f * clampedDt;
      v.suspHeave = std::max(0.0f, v.suspHeave + v.suspHeaveVel * clampedDt);
      if (v.suspHeave <= 0.0f && v.suspHeaveVel < 0.0f) v.suspHeaveVel *= -0.25f;
      v.smokeEmitAccum += clampedDt;
      if (v.smokeEmitAccum > 0.09f && glm::distance(v.pos, pPos) < 135.0f) {
        v.smokeEmitAccum = 0.0f;
        const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        vfx_.spawnVehicleDamagePlume(
          v.pos + fwd * (sp.length * 0.24f) + glm::vec3(0.0f, sp.height * 0.56f, 0.0f),
          glm::vec3(0.0f),
          (v.wreckTimer < 9.5f) ? 0.08f : 0.34f,
          (v.wreckTimer < 9.5f)
        );
      }
      if (v.isAmbientTraffic && v.wreckTimer > 22.0f && glm::distance(v.pos, pPos) > 75.0f) {
        v.destroyed = false;
        v.hp = 100.0f;
        v.wreckTimer = 0.0f;
        v.damage.resetRepair();
        v.colorTint = customPaintColor(v.id);
      }
      continue;
    }

    // Progressive engine radiator steam (<72 HP), dark smoke (<46 HP), & hood flames (<22 HP)
    if (v.hp < 72.0f) {
      v.smokeEmitAccum += clampedDt;
      const float interval = (v.hp < 22.0f) ? 0.065f : (v.hp < 46.0f ? 0.11f : 0.18f);
      if (v.smokeEmitAccum >= interval && glm::distance(v.pos, pPos) < 135.0f) {
        v.smokeEmitAccum = 0.0f;
        const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        const glm::vec3 hood = v.pos + fwd * (sp.length * 0.34f) + glm::vec3(0.0f, sp.height * 0.58f, 0.0f);
        vfx_.spawnVehicleDamagePlume(hood, fwd * v.speed, v.hp / 100.0f, v.hp < 22.0f);
      }
      if (v.hp < 20.0f) {
        damageVehicle(vi, 5.2f * clampedDt, world, &player, audio, false);
        if (v.destroyed) continue;
      }
    }

    // Helicopter rotor spooling & articulation
    if (v.isAircraft) {
      const float targetRpm = v.occupiedByPlayer ? 1.0f : 0.08f;
      v.rotorRpm01 += (targetRpm - v.rotorRpm01) * std::min(1.0f, clampedDt * (v.occupiedByPlayer ? 2.6f : 0.65f));
      v.rotorAngleRad = std::fmod(v.rotorAngleRad + clampedDt * (3.2f + v.rotorRpm01 * 28.5f), 6283.185f);
      v.headlightsOn = v.occupiedByPlayer || darkOrWet;
      v.sirenActive = v.occupiedByPlayer && v.sirenActive;
    }

    if (v.occupiedByPlayer) {
      if (v.isAircraft && sp.isFixedWing) {
        // Fixed-Wing Aerodynamics (Runway Acceleration, Stall/Takeoff Lift, Elevator Pitch & Banked Coordinated Turns)
        const float throttle = input.moveInput.moveForward; // [W] thrust, [S] airbrake/reverse
        const float aileron = -input.moveInput.moveRight;   // [A] +1 left bank, [D] -1 right bank
        const float elevator = (input.moveInput.jump ? 1.0f : 0.0f) - (input.moveInput.crouch ? 1.0f : 0.0f); // [Space] pitch up, [C] dive
        const float floorY = std::max(0.2f, sampleDriveSurfaceY(v.pos.x, v.pos.z, v.pos.y)) + 0.06f;
        const bool onGround = (v.pos.y <= floorY + 0.28f);
        v.airborne = !onGround;

        if (throttle > 0.01f) {
          v.speed = std::min(v.maxSpeed, v.speed + throttle * v.accel * clampedDt);
        } else if (throttle < -0.01f) {
          v.speed = std::max(onGround ? -8.0f : 16.0f, v.speed + throttle * sp.brakeDecel * clampedDt);
        } else {
          v.speed *= (1.0f - std::min(1.0f, (onGround ? 0.45f : 0.14f) * clampedDt));
        }
        v.vxLocal = v.speed;
        v.rotorRpm01 = std::clamp(0.28f + std::max(0.0f, throttle) * 0.52f + (std::abs(v.speed) / v.maxSpeed) * 0.35f, 0.22f, 1.0f);
        v.rpm = sp.idleRpm + (sp.redlineRpm - sp.idleRpm) * v.rotorRpm01;

        // Aerodynamic wing lift engages smoothly between 15 m/s and 26 m/s
        const float lift01 = std::clamp((v.speed - 15.0f) / 11.0f, 0.0f, 1.0f);
        // Negative pitchRad rotates +Z nose UP around +X!
        const float climbCmd = onGround ? std::max(0.0f, elevator) * lift01 : elevator;
        const float targetPitch = -climbCmd * 0.38f;
        const float targetRoll = onGround ? 0.0f : (-aileron * 0.58f);
        v.pitchRad += (targetPitch - v.pitchRad) * std::min(1.0f, clampedDt * 4.2f);
        v.rollRad += (targetRoll - v.rollRad) * std::min(1.0f, clampedDt * 4.8f);
        v.suspPitch = v.pitchRad;
        v.suspRoll = v.rollRad;

        const float turnRate = onGround
          ? (aileron * 0.95f * std::clamp(v.speed / 10.0f, -0.6f, 1.0f))
          : (aileron * 1.12f * std::clamp(v.speed / 28.0f, 0.35f, 1.15f));
        v.yawRate += (turnRate - v.yawRate) * std::min(1.0f, clampedDt * 5.0f);
        v.yawRad = wrapAnglePi(v.yawRad + v.yawRate * clampedDt);

        const float climbAngle = -v.pitchRad;
        const float targetVert = (lift01 > 0.15f)
          ? (std::sin(climbAngle) * v.speed * lift01 - (1.0f - lift01) * 7.5f)
          : (onGround ? 0.0f : -9.8f);
        v.verticalVel += (targetVert - v.verticalVel) * std::min(1.0f, clampedDt * 3.8f);

        const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        v.pos += fwd * (v.speed * std::cos(climbAngle) * clampedDt);
        v.pos.x = std::clamp(v.pos.x, world.worldMin + 20.0f, world.worldMax - 20.0f);
        v.pos.z = std::clamp(v.pos.z, world.worldMin + 20.0f, world.worldMax - 20.0f);
        v.pos.y = std::clamp(v.pos.y + v.verticalVel * clampedDt, floorY, 420.0f);
        if (v.pos.y <= floorY + 0.03f && v.verticalVel < 0.0f) {
          if (v.verticalVel < -14.5f) {
            damageVehicle(vi, (-v.verticalVel - 12.0f) * 4.0f, world, &player, audio, false);
          }
          v.verticalVel = 0.0f;
          v.pitchRad *= 0.25f;
          v.rollRad *= 0.25f;
        }
        player.teleport(v.pos + glm::vec3(0.0f, 1.0f, 0.0f), glm::degrees(v.yawRad));
        continue;
      }

      if (v.isAircraft) {
        // 6-DOF Helicopter Flight Dynamics (Cyclic pitch/bank, Collective climb/sink, Pedals yaw)
        const float collective = (input.moveInput.jump ? 1.0f : 0.0f) - (input.moveInput.crouch ? 1.0f : 0.0f);
        const float cyclicFwd = input.moveInput.moveForward;
        const float yawPedal = -input.moveInput.moveRight;
        if (input.secondaryAction && sirenCooldown_ <= 0.0f) {
          sirenCooldown_ = 0.30f;
          v.sirenActive = !v.sirenActive;
        }
        v.yawRate += (yawPedal * 2.15f - v.yawRate) * std::min(1.0f, clampedDt * 6.5f);
        v.yawRad = wrapAnglePi(v.yawRad + v.yawRate * clampedDt);

        const float liftReady = std::clamp(v.rotorRpm01 * 1.25f, 0.35f, 1.0f);
        v.speed = std::clamp(v.speed + cyclicFwd * v.accel * liftReady * clampedDt, -16.0f, v.maxSpeed);
        v.speed *= (1.0f - std::min(1.0f, 0.78f * clampedDt));
        v.vxLocal = v.speed;
        v.vyLocal += (yawPedal * 3.8f - v.vyLocal) * std::min(1.0f, clampedDt * 2.5f);
        v.verticalVel = std::clamp(v.verticalVel + (collective * 17.5f * liftReady - v.verticalVel * 2.1f) * clampedDt, -18.0f, 24.0f);

        const float targetPitch = cyclicFwd * 0.22f + std::clamp(v.speed / v.maxSpeed, -0.3f, 1.0f) * 0.06f;
        const float targetRoll = -yawPedal * 0.26f;
        v.pitchRad += (targetPitch - v.pitchRad) * std::min(1.0f, clampedDt * 6.0f);
        v.rollRad += (targetRoll - v.rollRad) * std::min(1.0f, clampedDt * 6.0f);
        v.suspPitch = v.pitchRad;
        v.suspRoll = v.rollRad;
        v.rpm = sp.idleRpm + (sp.redlineRpm - sp.idleRpm) * v.rotorRpm01;

        const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        const glm::vec3 left(std::cos(v.yawRad), 0.0f, -std::sin(v.yawRad));
        v.pos += (fwd * v.speed + left * (v.vyLocal * 0.25f)) * clampedDt;
        v.pos.x = std::clamp(v.pos.x, world.worldMin + 20.0f, world.worldMax - 20.0f);
        v.pos.z = std::clamp(v.pos.z, world.worldMin + 20.0f, world.worldMax - 20.0f);
        const float floorY = std::max(0.2f, sampleDriveSurfaceY(v.pos.x, v.pos.z, v.pos.y)) + 0.05f;
        v.pos.y = std::clamp(v.pos.y + v.verticalVel * clampedDt, floorY, 340.0f);
        if (v.pos.y <= floorY + 0.03f && v.verticalVel < 0.0f) {
          if (v.verticalVel < -13.0f) {
            damageVehicle(vi, (-v.verticalVel - 11.0f) * 3.5f, world, &player, audio, false);
          }
          v.verticalVel = 0.0f;
          v.pitchRad *= 0.25f;
          v.rollRad *= 0.25f;
          v.suspPitch = v.pitchRad;
          v.suspRoll = v.rollRad;
        }
        player.teleport(v.pos + glm::vec3(0.0f, 1.0f, 0.0f), glm::degrees(v.yawRad));
        continue;
      }

      if (v.isBoat) {
        // Wave-buoyant Speedboat / Patrol RIB Physics with planing trim, turn banking & wake foam
        const float throttle = input.moveInput.moveForward;
        const float steer = -input.moveInput.moveRight;
        v.braking = input.moveInput.jump || (throttle < -0.1f && v.speed > 1.0f);
        v.headlightsOn = darkOrWet || v.occupiedByPlayer;
        if (input.moveInput.jump) {
          v.speed *= (1.0f - std::min(1.0f, 4.2f * clampedDt));
        } else if (std::abs(throttle) > 0.01f) {
          v.speed = std::clamp(v.speed + throttle * v.accel * clampedDt, -11.0f, v.maxSpeed);
        } else {
          v.speed *= (1.0f - std::min(1.0f, 1.25f * clampedDt));
        }
        v.vxLocal = v.speed;
        const float speedFrac = std::clamp(std::abs(v.speed) / std::max(1.0f, v.maxSpeed), 0.0f, 1.0f);
        v.rpm = sp.idleRpm + (sp.redlineRpm - sp.idleRpm) * std::clamp(speedFrac * 0.85f + std::max(0.0f, std::abs(throttle)) * 0.2f, 0.0f, 1.0f);

        const float turnAmt = std::clamp(std::abs(v.speed) / 3.8f, 0.22f, 1.0f) * (v.speed >= 0.0f ? 1.0f : -1.0f);
        v.steerAngle += (steer * 0.45f - v.steerAngle) * std::min(1.0f, clampedDt * 8.0f);
        v.yawRad = wrapAnglePi(v.yawRad + steer * 1.90f * turnAmt * clampedDt);

        const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        const glm::vec3 left(std::cos(v.yawRad), 0.0f, -std::sin(v.yawRad));
        const glm::vec3 nextXZ = v.pos + fwd * (v.speed * clampedDt);
        const float terrainNext = world.heightfield.sampleHeight(nextXZ.x, nextXZ.z);
        if (terrainNext < -0.22f) {
          v.pos.x = std::clamp(nextXZ.x, world.worldMin + 15.0f, world.worldMax - 15.0f);
          v.pos.z = std::clamp(nextXZ.z, world.worldMin + 15.0f, world.worldMax - 15.0f);
        } else {
          if (std::abs(v.speed) > 9.0f) {
            damageVehicle(vi, std::abs(v.speed) * 0.7f, world, &player, audio, false);
          }
          v.speed *= -0.28f;
        }
        const float wCenter = oceanWaveHeight(v.pos.x, v.pos.z, animClock_);
        const float wBow = oceanWaveHeight(v.pos.x + fwd.x * 2.4f, v.pos.z + fwd.z * 2.4f, animClock_);
        const float wPort = oceanWaveHeight(v.pos.x + left.x * 1.1f, v.pos.z + left.z * 1.1f, animClock_);
        const float wStbd = oceanWaveHeight(v.pos.x - left.x * 1.1f, v.pos.z - left.z * 1.1f, animClock_);
        const float planingLift = std::clamp((v.speed - 6.0f) / 26.0f, 0.0f, 1.0f);
        v.pos.y = wCenter + 0.06f + planingLift * 0.14f;
        // Planing lifts bow UP -> negative pitch around +X_veh; turning left (+steer) banks hull inward (-roll)
        const float targetPitch = -std::atan2(wBow - wCenter, 2.4f) - planingLift * 0.095f;
        const float targetRoll = std::atan2(wPort - wStbd, 2.2f) - steer * 0.22f * speedFrac;
        v.suspPitch += (targetPitch - v.suspPitch) * std::min(1.0f, clampedDt * 7.5f);
        v.suspRoll += (targetRoll - v.suspRoll) * std::min(1.0f, clampedDt * 7.5f);
        v.pitchRad = v.suspPitch;
        v.rollRad = v.suspRoll;

        if (std::abs(v.speed) > 6.5f && static_cast<int>(animClock_ * 24.0f) % 2 == 0) {
          const glm::vec3 stern = v.pos - fwd * (sp.length * 0.46f) + glm::vec3(0.0f, 0.18f, 0.0f);
          spawnSparks(stern + left * 0.55f, {0.0f, 0.65f, 0.0f}, {0.84f, 0.95f, 1.0f}, 1);
          spawnSparks(stern - left * 0.55f, {0.0f, 0.65f, 0.0f}, {0.84f, 0.95f, 1.0f}, 1);
        }
        player.teleport(v.pos + glm::vec3(0.0f, 0.65f, 0.0f), glm::degrees(v.yawRad));
        continue;
      }

      // -----------------------------------------------------------------------
      // Real 960 Hz 4-Wheel Pacejka + Suspension + Jolt OBB Collision & Damage!
      // -----------------------------------------------------------------------
      const RealVehicleSpec& rSpec = getRealVehicleSpec(v.kind);
      if (!v.realPhys.initialized) {
        initRealVehicleState(v.realPhys, rSpec);
        v.realPhys.vz = v.speed;
      } else if (std::abs(v.speed - v.realPhys.vz) > 8.0f) {
        // Sync 960 Hz tire/chassis state if external launch/scripted boost altered v.speed
        v.realPhys.vz = v.speed;
        const float wOm = v.speed / std::max(0.2f, rSpec.wheelRadius);
        for (auto& wh : v.realPhys.wheels) wh.omega = wOm;
      }

      const float cmdInput = input.moveInput.moveForward;
      const float steerInput = -input.moveInput.moveRight; // +1 = left, -1 = right
      v.handbrakeDown = input.moveInput.jump;
      v.headlightsOn = darkOrWet || v.occupiedByPlayer;

      if (input.secondaryAction && sirenCooldown_ <= 0.0f) {
        sirenCooldown_ = 0.32f;
        playerHornPulseTimer_ = 0.45f;
        if (sp.hasEmergencyStrobe) {
          v.sirenActive = !v.sirenActive;
          if (audio) audio->playSirenPulse();
        } else if (audio) {
          const bool sporty = (v.kind == VehicleModelKind::Ferrari || v.kind == VehicleModelKind::R8 || v.kind == VehicleModelKind::Audi);
          audio->playCarHorn(sporty);
        }
      }

      // Auto-reverse / service brake split matching src/game/vehicles/physics.ts
      // Note: stepRealVehiclePhysics handles Reverse gear (-1) when ctrl.brake > 0.15 at low speed!
      float throttleCmd = 0.0f;
      float brakeCmd = 0.0f;
      if (cmdInput > 0.02f) {
        if (v.realPhys.vz < -1.15f) brakeCmd = cmdInput;
        else throttleCmd = cmdInput * (1.0f + 0.10f * static_cast<float>(v.engineStage));
      } else if (cmdInput < -0.02f) {
        brakeCmd = -cmdInput;
      }
      v.braking = (brakeCmd > 0.05f && v.realPhys.vz > -0.2f) || v.handbrakeDown;

      // Sample 4-corner road deck heights via Jolt static surface raycasts
      const float fx0 = std::sin(v.yawRad);
      const float fz0 = std::cos(v.yawRad);
      const float lx0 = std::cos(v.yawRad);
      const float lz0 = -std::sin(v.yawRad);
      const float hwW = sp.width * 0.41f;
      const float hlF = rSpec.cgToFront;
      const float hlR = rSpec.cgToRear;
      const std::array<float, 4> wheelRoadH = {
        sampleDriveSurfaceY(v.pos.x + fx0 * hlF + lx0 * hwW, v.pos.z + fz0 * hlF + lz0 * hwW, v.pos.y),
        sampleDriveSurfaceY(v.pos.x + fx0 * hlF - lx0 * hwW, v.pos.z + fz0 * hlF - lz0 * hwW, v.pos.y),
        sampleDriveSurfaceY(v.pos.x - fx0 * hlR + lx0 * hwW, v.pos.z - fz0 * hlR + lz0 * hwW, v.pos.y),
        sampleDriveSurfaceY(v.pos.x - fx0 * hlR - lx0 * hwW, v.pos.z - fz0 * hlR - lz0 * hwW, v.pos.y),
      };

      const float avgFrontH = 0.5f * (wheelRoadH[0] + wheelRoadH[1]);
      const float avgRearH  = 0.5f * (wheelRoadH[2] + wheelRoadH[3]);
      const float avgLeftH  = 0.5f * (wheelRoadH[0] + wheelRoadH[2]);
      const float avgRightH = 0.5f * (wheelRoadH[1] + wheelRoadH[3]);

      RealVehicleControlInput ctrl{};
      ctrl.throttle = std::clamp(throttleCmd, 0.0f, 1.35f);
      ctrl.brake = std::clamp(brakeCmd, 0.0f, 1.0f);
      ctrl.steer = steerInput;
      ctrl.handbrake = v.handbrakeDown ? 1.0f : 0.0f;
      ctrl.surfaceGrip = roadGripWeather;
      ctrl.slopePitch = std::clamp(std::atan2(avgFrontH - avgRearH, std::max(1.2f, hlF + hlR)), -0.35f, 0.35f);
      ctrl.slopeRoll = std::clamp(std::atan2(avgLeftH - avgRightH, std::max(0.9f, 2.0f * hwW)), -0.35f, 0.35f);

      RealVehicleSpec tunedSpec = rSpec;
      if (v.engineStage > 0 || v.handlingStage > 0 || v.brakeStage > 0) {
        tunedSpec.peakPowerKw *= (1.0f + 0.16f * static_cast<float>(v.engineStage));
        tunedSpec.peakTorqueNm *= (1.0f + 0.14f * static_cast<float>(v.engineStage));
        tunedSpec.tireFrictionFront *= (1.0f + 0.085f * static_cast<float>(v.handlingStage));
        tunedSpec.tireFrictionRear *= (1.0f + 0.085f * static_cast<float>(v.handlingStage));
        tunedSpec.corneringStiffnessFront *= (1.0f + 0.09f * static_cast<float>(v.handlingStage));
        tunedSpec.corneringStiffnessRear *= (1.0f + 0.09f * static_cast<float>(v.handlingStage));
        tunedSpec.brakeTorqueFront *= (1.0f + 0.15f * static_cast<float>(v.brakeStage));
        tunedSpec.brakeTorqueRear *= (1.0f + 0.15f * static_cast<float>(v.brakeStage));
      }

      glm::vec3 simPos = v.pos;
      float simYaw = v.yawRad;
      stepRealVehiclePhysics(tunedSpec, v.realPhys, v.damage, ctrl, clampedDt, simPos, simYaw);

      if (!v.airborne) {
        v.yawRad = wrapAnglePi(simYaw);
      }
      v.steerAngle = v.realPhys.steerAngle;
      v.yawRate = v.realPhys.yawRate;
      v.vxLocal = v.realPhys.vz;
      v.vyLocal = v.realPhys.vx;
      v.speed = v.realPhys.vz;
      v.gear = v.realPhys.gear;
      v.rpm = v.realPhys.rpm;
      const float avgWheelOmega = 0.5f * (v.realPhys.wheels[2].omega + v.realPhys.wheels[3].omega);
      v.wheelSpinRad = std::fmod(v.wheelSpinRad + avgWheelOmega * clampedDt, 6283.185f);
      const float maxRearSlip = std::max(v.realPhys.wheels[2].combinedSlip, v.realPhys.wheels[3].combinedSlip);
      v.slipIntensity = std::clamp(maxRearSlip * 0.55f, 0.0f, 1.0f);

      v.pos.x = std::clamp(simPos.x, world.worldMin + 15.0f, world.worldMax - 15.0f);
      v.pos.z = std::clamp(simPos.z, world.worldMin + 15.0f, world.worldMax - 15.0f);

      const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
      const glm::vec3 left(std::cos(v.yawRad), 0.0f, -std::sin(v.yawRad));

      // Emit billowing tire smoke + persistent asphalt skidmark pairs on drift/burnout/lockup!
      if (!v.airborne && (v.realPhys.wheels[2].skidding || v.realPhys.wheels[3].skidding || v.slipIntensity > 0.34f)) {
        const glm::vec3 rearL = glm::vec3(v.pos.x, wheelRoadH[2], v.pos.z) - fwd * hlR + left * hwW;
        const glm::vec3 rearR = glm::vec3(v.pos.x, wheelRoadH[3], v.pos.z) - fwd * hlR - left * hwW;
        const float smokeAmt = std::max(0.35f, v.slipIntensity);
        vfx_.spawnTireSmokeAndSkid(rearL, fwd, -left, smokeAmt, true);
        vfx_.spawnTireSmokeAndSkid(rearR, fwd, -left, smokeAmt, true);
      }

      // Real Jolt 3D NarrowPhase Oriented-Box (OBB) Collision + 3D Lever-Arm Impulse + 5-Zone Crumple!
      const glm::vec3 obHalf(sp.width * 0.46f, std::max(0.42f, sp.height * 0.34f), sp.length * 0.47f);
      const glm::quat qVeh = glm::angleAxis(v.yawRad, glm::vec3(0.0f, 1.0f, 0.0f)) *
                             glm::angleAxis(v.pitchRad, glm::vec3(1.0f, 0.0f, 0.0f)) *
                             glm::angleAxis(v.rollRad, glm::vec3(0.0f, 0.0f, 1.0f));
      const glm::vec3 obCenter = v.pos + glm::vec3(0.0f, 0.42f + obHalf.y, 0.0f);
      const glm::vec3 vehLinVel = fwd * v.realPhys.vz - left * v.realPhys.vx;
      const VehicleCollisionContact obHit = physics.collideVehicleBox(obCenter, qVeh, obHalf, vehLinVel, rSpec.massKg);
      if (obHit.hit && obHit.contactNormal.y < 0.58f) {
        glm::vec2 pushXZ(obHit.contactNormal.x, obHit.contactNormal.z);
        const float nLen = glm::length(pushXZ);
        if (nLen > 1e-3f) {
          pushXZ /= nLen;
          v.pos.x = std::clamp(v.pos.x + pushXZ.x * (obHit.penetrationDepth + 0.02f), world.worldMin + 15.0f, world.worldMax - 15.0f);
          v.pos.z = std::clamp(v.pos.z + pushXZ.y * (obHit.penetrationDepth + 0.02f), world.worldMin + 15.0f, world.worldMax - 15.0f);

          const glm::vec3 bodyCenter = v.pos + glm::vec3(0.0f, sp.height * 0.45f, 0.0f);
          const CrashImpactOutcome crash = applyVehicleCrashImpact(
            rSpec, v.realPhys, v.damage, bodyCenter, v.yawRad,
            obHit.contactPoint, glm::vec3(pushXZ.x, 0.0f, pushXZ.y)
          );
          v.vxLocal = v.realPhys.vz;
          v.vyLocal = v.realPhys.vx;
          v.yawRate = v.realPhys.yawRate;
          v.speed = v.realPhys.vz;

          if (crash.normalImpactSpeed > 2.2f) {
            vfx_.spawnBulletImpact(obHit.contactPoint, glm::vec3(pushXZ.x, 0.25f, pushXZ.y), true, false);
            if (crash.normalImpactSpeed > 4.2f) {
              playerCrashPulseTimer_ = 0.70f;
              playerCrashPulsePos_ = v.pos;
              if (audio) audio->playVehicleCrash(std::min(1.15f, crash.normalImpactSpeed / 22.0f));
            }
          }
          if (crash.shatteredGlassNow) {
            vfx_.spawnGlassShardBurst(v.pos + glm::vec3(0.0f, sp.height * 0.72f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
          }
          if (crash.detachedDoorNow) {
            physics.spawnDebrisBurst(crash.detachedDoorWorldPos, 1, 3.5f, 7.5f, glm::vec3(0.06f, 0.28f, 0.46f), v.colorTint, 1.0f);
          }
          if (crash.hpLoss > 0.25f) {
            damageVehicle(vi, crash.hpLoss, world, &player, audio, false);
            if (v.destroyed) continue;
          }
        }
      }
      if (std::abs(v.speed) > 2.2f) {
        physics.applyImpulseNear(v.pos + fwd * (sp.length * 0.40f), fwd * (v.speed * 1.6f), 2.9f);
      }

      // Vehicle-to-vehicle Exact 2D OBB (Separating Axis Theorem) Crash Impulse & 5-Zone Deformation
      const glm::vec2 myHWL = vehicleFootprintHalfWL(v, sp);
      for (size_t oj = 0; oj < vehicles_.size(); ++oj) {
        if (oj == vi) continue;
        auto& other = vehicles_[oj];
        if (std::abs(v.pos.y - other.pos.y) >= 2.6f) continue;
        const VehicleSpec& osp = vehicleSpec(other.kind);
        const glm::vec2 otherHWL = vehicleFootprintHalfWL(other, osp);
        const float maxReach = (myHWL.x + myHWL.y) + (otherHWL.x + otherHWL.y);
        const glm::vec2 diff(v.pos.x - other.pos.x, v.pos.z - other.pos.z);
        if (glm::dot(diff, diff) > maxReach * maxReach) continue;

        glm::vec2 n(0.0f, 1.0f);
        float overlap = 0.0f;
        glm::vec2 contactXZ(0.5f * (v.pos.x + other.pos.x), 0.5f * (v.pos.z + other.pos.z));
        if (intersectObb2D(
              {v.pos.x, v.pos.z}, v.yawRad, myHWL.x, myHWL.y,
              {other.pos.x, other.pos.z}, other.yawRad, otherHWL.x, otherHWL.y,
              n, overlap, contactXZ)) {
          const bool otherImmovable = other.isBoat || (other.isAircraft && other.speed < 1.0f);
          const float myShare = otherImmovable ? 1.0f : 0.54f;
          const float otherShare = otherImmovable ? 0.0f : 0.46f;
          v.pos.x += n.x * overlap * myShare;
          v.pos.z += n.y * overlap * myShare;
          other.pos.x -= n.x * overlap * otherShare;
          other.pos.z -= n.y * overlap * otherShare;
          const glm::vec3 contactPt(contactXZ.x, 0.5f * (v.pos.y + other.pos.y) + 0.65f, contactXZ.y);
          const CrashImpactOutcome vCrash = applyVehicleCrashImpact(
            rSpec, v.realPhys, v.damage, v.pos + glm::vec3(0.0f, sp.height * 0.45f, 0.0f), v.yawRad,
            contactPt, glm::vec3(n.x, 0.0f, n.y), 0.22f, 0.30f
          );
          // Deform & shove the struck vehicle as well!
          other.damage.paintScrape = std::min(1.0f, other.damage.paintScrape + vCrash.normalImpactSpeed * 0.03f);
          other.damage.frontCrush = std::min(1.0f, other.damage.frontCrush + vCrash.normalImpactSpeed * 0.022f);
          other.damage.rearCrush = std::min(1.0f, other.damage.rearCrush + vCrash.normalImpactSpeed * 0.018f);
          other.speed *= 0.45f;
          v.vxLocal = v.realPhys.vz;
          v.vyLocal = v.realPhys.vx;
          v.yawRate = v.realPhys.yawRate;
          v.speed = v.realPhys.vz;
          if (vCrash.normalImpactSpeed > 3.2f) {
            playerCrashPulseTimer_ = 0.75f;
            playerCrashPulsePos_ = contactPt;
            vfx_.spawnBulletImpact(contactPt, glm::vec3(0.0f, 1.0f, 0.0f), true, false);
            if (audio) audio->playVehicleCrash(std::min(1.1f, vCrash.normalImpactSpeed / 22.0f));
            damageVehicle(oj, vCrash.hpLoss * 1.15f + vCrash.normalImpactSpeed * 0.55f, world, &player, audio, true);
            damageVehicle(vi, vCrash.hpLoss * 0.65f, world, &player, audio, false);
            if (v.destroyed) break;
          }
        }
      }
      if (v.destroyed) continue;

      const float groundY = stepFourCornerSuspension(v, sp, v.realPhys.axFiltered, v.realPhys.ayFiltered, true);

      // Stunt jump ramp check & ballistic flight
      if (!v.airborne) {
        for (auto& sj : stuntJumps_) {
          if (glm::distance(glm::vec2(v.pos.x, v.pos.z), glm::vec2(sj.pos.x, sj.pos.z)) < 5.8f && std::abs(v.speed) > 15.5f) {
            v.airborne = true;
            v.airStartPos = v.pos;
            v.airPeakY = v.pos.y;
            v.verticalVel = 7.8f + std::min(6.0f, std::abs(v.speed) * 0.14f);
            v.pos.y += 0.45f;
            break;
          }
        }
      }
      if (v.airborne) {
        v.verticalVel -= 13.8f * clampedDt;
        v.pos.y += v.verticalVel * clampedDt;
        v.airPeakY = std::max(v.airPeakY, v.pos.y);
        v.pitchRad = std::clamp(-v.verticalVel * 0.032f, -0.35f, 0.35f);
        if (v.pos.y <= groundY + 0.05f) {
          v.pos.y = groundY + 0.03f;
          v.airborne = false;
          v.suspHeaveVel = -std::clamp(std::abs(v.verticalVel) * 0.25f, 0.5f, 2.8f);
          if (v.verticalVel < -11.5f) {
            v.damage.roofCrush = std::min(1.0f, v.damage.roofCrush + (-v.verticalVel - 11.5f) * 0.025f);
          }
          v.verticalVel = 0.0f;
          const float dist = glm::distance(glm::vec2(v.airStartPos.x, v.airStartPos.z), glm::vec2(v.pos.x, v.pos.z));
          if (dist > 14.0f) {
            const int bonus = static_cast<int>(dist * 15.0f);
            playerCash_ += bonus;
            if (audio) audio->playCashChime();
            pushToast("STUNT JUMP " + std::to_string(static_cast<int>(dist)) + "m! +$" + std::to_string(bonus), 4.0f);
          }
        }
      } else {
        v.pos.y = groundY + 0.03f;
      }

      player.teleport(v.pos + glm::vec3(0.0f, 0.55f, 0.0f), glm::degrees(v.yawRad));
    } else if (v.isPolicePursuit) {
      // Pursuing WSPD / SWAT cruiser driving in from out-of-sight roads with obstacle-avoidance steering!
      v.sirenActive = true;
      v.headlightsOn = true;
      const glm::vec3 toP = pPos - v.pos;
      const float dist = glm::length(glm::vec2(toP.x, toP.z));
      const float stopDist = inVehicle() ? 8.5f : 16.5f;
      if (dist > stopDist) {
        float targetYaw = std::atan2(toP.x, toP.z);
        // Whisker Jolt static raycasts so pursuing cruisers steer around building corners cleanly
        const glm::vec3 rayOrig = v.pos + glm::vec3(0.0f, 0.85f, 0.0f);
        const glm::vec3 fwdC(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        const glm::vec3 fwdL(std::sin(v.yawRad + 0.46f), 0.0f, std::cos(v.yawRad + 0.46f));
        const glm::vec3 fwdR(std::sin(v.yawRad - 0.46f), 0.0f, std::cos(v.yawRad - 0.46f));
        const RaycastHit hC = physics.raycastStatic(rayOrig, fwdC, 14.0f);
        if (hC.hit && hC.normal.y < 0.5f) {
          const RaycastHit hL = physics.raycastStatic(rayOrig, fwdL, 16.0f);
          const RaycastHit hR = physics.raycastStatic(rayOrig, fwdR, 16.0f);
          const float clearL = hL.hit ? hL.distance : 16.0f;
          const float clearR = hR.hit ? hR.distance : 16.0f;
          targetYaw = v.yawRad + ((clearL >= clearR) ? 0.95f : -0.95f);
        }
        const float prevYaw = v.yawRad;
        v.yawRad = moveTowardAngle(v.yawRad, targetYaw, 2.65f * clampedDt);
        v.steerAngle = std::clamp(wrapAnglePi(v.yawRad - prevYaw) / clampedDt * 0.22f, -0.48f, 0.48f);
        const float desiredSpd = std::min(v.maxSpeed, 21.0f + static_cast<float>(wantedStars_) * 2.8f);
        v.speed += (desiredSpd - v.speed) * std::min(1.0f, clampedDt * 3.2f);
        v.braking = false;
        const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        const glm::vec3 nextP = v.pos + fwd * (v.speed * clampedDt);
        glm::vec3 pushXZ(0.0f);
        float impScale = 1.0f;
        if (physics.resolveVehicleCollision(nextP, sp.width * 0.85f, pushXZ, impScale)) {
          v.pos.x = nextP.x + pushXZ.x;
          v.pos.z = nextP.z + pushXZ.z;
          v.speed *= 0.65f;
          v.policePursuitStuckTimer += clampedDt;
        } else {
          v.pos.x = nextP.x;
          v.pos.z = nextP.z;
          v.policePursuitStuckTimer = std::max(0.0f, v.policePursuitStuckTimer - clampedDt * 0.5f);
        }
      } else {
        v.speed *= (1.0f - std::min(1.0f, 5.5f * clampedDt));
        v.braking = true;
        // Dismount 2 armed WSPD/SWAT officers out the cruiser doors when arriving on scene!
        if (!v.policeOfficersDismounted && !inVehicle() && v.speed < 3.2f) {
          v.policeOfficersDismounted = true;
          v.damage.doorAjarFL = true;
          v.damage.doorAjarFR = true;
          v.damage.doorSwingFL = 0.72f;
          v.damage.doorSwingFR = 0.68f;
          const glm::vec3 leftD(std::cos(v.yawRad), 0.0f, -std::sin(v.yawRad));
          for (int side = -1; side <= 1; side += 2) {
            NpcEntity cop;
            cop.id = nextNpcId_++;
            const bool isSwat = (v.kind == VehicleModelKind::RangeRover || wantedStars_ >= 3);
            cop.kind = isSwat ? NpcModelKind::Military : NpcModelKind::Police;
            cop.role = isSwat ? EnemyRole::Heavy : EnemyRole::Police;
            cop.isPolice = true;
            cop.alerted = true;
            cop.suspicion = 1.0f;
            const glm::vec3 outDoor = v.pos + leftD * (static_cast<float>(side) * (sp.width * 0.62f + 0.85f));
            cop.pos = glm::vec3(outDoor.x, world.heightfield.sampleHeight(outDoor.x, outDoor.z) + 0.05f, outDoor.z);
            cop.homePos = cop.pos;
            cop.yawRad = std::atan2(pPos.x - cop.pos.x, pPos.z - cop.pos.z);
            cop.hp = (isSwat ? 180.0f : 105.0f) + static_cast<float>(wantedStars_) * 15.0f;
            cop.maxHp = cop.hp;
            npcs_.push_back(cop);
          }
        }
      }
      v.vxLocal = v.speed;
      const float wRad = std::clamp(sp.height * 0.23f, 0.31f, 0.52f);
      v.wheelSpinRad = std::fmod(v.wheelSpinRad + (v.speed / wRad) * clampedDt, 6283.185f);
      const float gY = stepFourCornerSuspension(v, sp, 0.0f, 0.0f, false);
      v.pos.y = gY + 0.03f;
    } else if (v.isRacer && activeRaceIdx_ >= 0) {
      v.headlightsOn = darkOrWet;
      const auto& race = races_[static_cast<size_t>(activeRaceIdx_)];
      if (v.racerCheckpoint < static_cast<int>(race.checkpoints.size())) {
        const glm::vec3 cp = race.checkpoints[static_cast<size_t>(v.racerCheckpoint)];
        const glm::vec3 toCp = cp - v.pos;
        const float dist = glm::length(glm::vec2(toCp.x, toCp.z));
        const float targetYaw = std::atan2(toCp.x, toCp.z);
        const float prevYaw = v.yawRad;
        v.yawRad = moveTowardAngle(v.yawRad, targetYaw, 2.85f * clampedDt);
        v.steerAngle = std::clamp(wrapAnglePi(v.yawRad - prevYaw) / clampedDt * 0.22f, -0.45f, 0.45f);
        v.speed = std::min(v.maxSpeed, v.speed + 18.5f * clampedDt);
        v.vxLocal = v.speed;
        const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        v.pos += fwd * (v.speed * clampedDt);
        const float wRad = std::clamp(sp.height * 0.23f, 0.31f, 0.52f);
        v.wheelSpinRad = std::fmod(v.wheelSpinRad + (v.speed / wRad) * clampedDt, 6283.185f);
        v.pos.y = stepFourCornerSuspension(v, sp, 0.0f, 0.0f, false) + 0.03f;
        if (dist < 11.0f) {
          v.racerCheckpoint++;
        }
      }
    } else if (v.isAmbientTraffic && v.roadIdx < world.roads.size()) {
      // -----------------------------------------------------------------------
      // Smart Multi-Lane AI Traffic: Live Signals + IDM Car-Following + Turns!
      // -----------------------------------------------------------------------
      v.headlightsOn = darkOrWet;
      v.sirenActive = (v.kind == VehicleModelKind::PoliceCruiser && wantedStars_ >= 2);
      const auto* segPtr = &world.roads[v.roadIdx];
      if (segPtr->samples.size() >= 2) {
        const glm::vec3 fwdCur(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
        const glm::vec3 rightCur(fwdCur.z, 0.0f, -fwdCur.x);
        // Posted speed limit for the road tier (mph -> m/s), with weather/tyre grip scaling.
        int postedMph = 25;
        if (segPtr->tier == "freeway") postedMph = 65;
        else if (segPtr->tier == "ramp") postedMph = 45;
        else if (segPtr->tier == "arterial") postedMph = 35;
        else if (segPtr->tier == "secondary") postedMph = 30;
        const float postedMs = static_cast<float>(postedMph) * 0.44704f;
        // Heavy vehicles and buses observe the limit minus a margin; sports cars run
        // a couple of mph over exactly like real drivers.
        float lawAbidance = 1.0f;
        if (v.kind == VehicleModelKind::Semi || v.kind == VehicleModelKind::Firetruck ||
            v.kind == VehicleModelKind::Kraz || v.kind == VehicleModelKind::Delivery) {
          lawAbidance = 0.86f;
        } else if (v.kind == VehicleModelKind::R8 || v.kind == VehicleModelKind::Ferrari ||
                   v.kind == VehicleModelKind::Mustang || v.kind == VehicleModelKind::Challenger) {
          lawAbidance = 1.06f;
        }
        // Dense districts flow slower than open highway (congestion + pedestrian activity)
        const float density = districtTrafficDensity(v.pos.x, v.pos.z);
        const float congestionFactor = segPtr->tier == "freeway"
          ? (0.92f + 0.08f * (1.0f - density))
          : (0.74f + 0.26f * (1.0f - density));
        float desiredSpeed = postedMs * lawAbidance * congestionFactor * roadGripWeather;
        const float vergeSpeedFloor = 0.0f;
        bool nearIntersection = false;

        // 1. Live Intersection Traffic Signal Compliance (Red / Amber stop bar)
        if (!v.sirenActive) {
          for (const auto& sig : signalNodes_) {
            const glm::vec2 toSig(sig.pos.x - v.pos.x, sig.pos.z - v.pos.z);
            const float along = toSig.x * fwdCur.x + toSig.y * fwdCur.z;
            const float lat = std::abs(toSig.x * rightCur.x + toSig.y * rightCur.z);
            if (along > 5.0f && along < 26.0f && lat < 11.0f) nearIntersection = true;
            if (along > 5.0f && along < 22.0f && lat < 9.5f) {
              const TrafficSignalAspect aspect = signalAspectForHeading(sig, {fwdCur.x, fwdCur.z});
              if (aspect == TrafficSignalAspect::Red || (aspect == TrafficSignalAspect::Amber && along > 9.5f)) {
                const float stopGap = std::max(0.0f, along - 6.8f);
                desiredSpeed = std::min(desiredSpeed, stopGap * 0.72f);
                if (stopGap < 1.4f) desiredSpeed = 0.0f;
              }
              break;
            }
          }
        }

        // 1b. Unsignalised STOP-sign compliance: full stop, then right-of-way gap check
        if (!v.sirenActive && !world.stopSignStops.empty()) {
          const float searchR = 46.0f;
          if (v.aiStopRef < 0.0f) {
            // acquire the nearest stop sign ahead in this lane
            float bestAlong = 1e9f;
            int bestIdx = -1;
            for (size_t si = 0; si < world.stopSignStops.size(); ++si) {
              const glm::vec3& sp3 = world.stopSignStops[si];
              if (std::abs(sp3.x - v.pos.x) > searchR || std::abs(sp3.z - v.pos.z) > searchR) continue;
              const float ax = sp3.x - v.pos.x;
              const float az = sp3.z - v.pos.z;
              const float along = ax * fwdCur.x + az * fwdCur.z;
              const float lat = std::abs(ax * rightCur.x + az * rightCur.z);
              if (along > 0.5f && along < searchR && lat < 8.0f && along < bestAlong) {
                bestAlong = along;
                bestIdx = static_cast<int>(si);
              }
            }
            if (bestIdx >= 0 && bestAlong < 26.0f) v.aiStopRef = static_cast<float>(bestIdx);
            v.aiStopHold = 0.0f;
          }
          if (v.aiStopRef >= 0.0f && static_cast<size_t>(v.aiStopRef) < world.stopSignStops.size()) {
            const glm::vec3& sp3 = world.stopSignStops[static_cast<size_t>(v.aiStopRef)];
            const float ax = sp3.x - v.pos.x;
            const float az = sp3.z - v.pos.z;
            const float along = ax * fwdCur.x + az * fwdCur.z;
            const float lat = std::abs(ax * rightCur.x + az * rightCur.z);
            if (along < -3.5f || along > 30.0f || lat > 10.0f) {
              v.aiStopRef = -1.0f;
              v.aiStopHold = 0.0f;
            } else if (along > 1.0f) {
              // roll to a complete halt at the limit line
              desiredSpeed = std::min(desiredSpeed, std::max(vergeSpeedFloor, (along - 1.0f) * 0.85f));
              if (v.speed < 0.45f) v.aiStopHold += clampedDt;
            } else {
              // held: only release once 1.1s of standstill is served and the cross road is clear
              if (v.aiStopHold < 1.1f) {
                if (v.speed < 0.45f) v.aiStopHold += clampedDt;
                desiredSpeed = 0.0f;
              } else {
                bool crossClear = true;
                for (size_t oj = 0; oj < vehicles_.size(); ++oj) {
                  if (oj == vi) continue;
                  const auto& other = vehicles_[oj];
                  if (other.destroyed) continue;
                  if (glm::distance(glm::vec2(other.pos.x, other.pos.z), glm::vec2(sp3.x, sp3.z)) < 13.0f) {
                    crossClear = false;
                    break;
                  }
                }
                if (!crossClear) desiredSpeed = 0.0f;
              }
            }
          }
        }

        // 2. IDM Car-Following: maintain safe gap behind slower/stopped cars in same lane
        const float myHalfLen = sp.length * 0.5f;
        for (size_t oj = 0; oj < vehicles_.size(); ++oj) {
          if (oj == vi) continue;
          const auto& lead = vehicles_[oj];
          if (lead.isAircraft || lead.isBoat) continue;
          if (std::abs(lead.pos.y - v.pos.y) > 3.0f) continue;
          const glm::vec2 rel(lead.pos.x - v.pos.x, lead.pos.z - v.pos.z);
          const float along = rel.x * fwdCur.x + rel.y * fwdCur.z;
          if (along <= 0.5f || along > 24.0f) continue;
          const float lat = std::abs(rel.x * rightCur.x + rel.y * rightCur.z);
          if (lat > 2.35f) continue;
          const float leadHalfLen = vehicleSpec(lead.kind).length * 0.5f;
          const float bumperGap = along - myHalfLen - leadHalfLen;
          if (bumperGap < 3.4f) {
            desiredSpeed = 0.0f;
          } else if (bumperGap < 16.0f) {
            const float leadAlongVel = std::max(0.0f, lead.speed * ( std::sin(lead.yawRad) * fwdCur.x + std::cos(lead.yawRad) * fwdCur.z ));
            desiredSpeed = std::min(desiredSpeed, leadAlongVel + (bumperGap - 3.4f) * 0.65f);
          }
        }

        // 3. Crosswalk yielding to the on-foot player and to any pedestrian NPC
        if (!inVehicle()) {
          const glm::vec2 toPlayer(pPos.x - v.pos.x, pPos.z - v.pos.z);
          const float alongP = toPlayer.x * fwdCur.x + toPlayer.y * fwdCur.z;
          const float latP = std::abs(toPlayer.x * rightCur.x + toPlayer.y * rightCur.z);
          if (alongP > 1.0f && alongP < 13.5f && latP < 3.0f && std::abs(pPos.y - v.pos.y) < 2.4f) {
            desiredSpeed = 0.0f;
          }
        }
        // Only probe pedestrians when actually near a junction or crossing (cheap gate)
        if (nearIntersection || !world.stopSignStops.empty()) {
          for (const auto& ped : npcs_) {
            if (!ped.alive) continue;
            const glm::vec2 rel(ped.pos.x - v.pos.x, ped.pos.z - v.pos.z);
            if (std::abs(rel.x) > 14.0f || std::abs(rel.y) > 14.0f) continue;
            const float alongPed = rel.x * fwdCur.x + rel.y * fwdCur.z;
            const float latPed = std::abs(rel.x * rightCur.x + rel.y * rightCur.z);
            if (alongPed > 0.8f && alongPed < 14.0f && latPed < 3.4f &&
                std::abs(ped.pos.y - v.pos.y) < 2.4f) {
              desiredSpeed = 0.0f;
              v.braking = true;
              break;
            }
          }
        }

        const float prevSpd = v.speed;
        if (v.speed > desiredSpeed + 0.25f) {
          v.speed = std::max(desiredSpeed, v.speed - 16.5f * clampedDt);
          v.braking = true;
        } else {
          v.speed = std::min(desiredSpeed, v.speed + 7.5f * clampedDt);
          v.braking = (v.speed < 0.35f && desiredSpeed < 0.2f);
        }
        v.vxLocal = v.speed;

        // Advance along road spline & seamlessly turn onto connected roads at endpoints!
        const size_t curI = std::min<size_t>(static_cast<size_t>(v.samplePos), segPtr->samples.size() - 2);
        const float segStepLen = std::max(2.0f, glm::length(segPtr->samples[curI + 1].pos - segPtr->samples[curI].pos));
        const float maxS = static_cast<float>(segPtr->samples.size() - 1);
        v.samplePos += (v.forward ? 1.0f : -1.0f) * (v.speed / segStepLen) * clampedDt;

        if (v.samplePos >= maxS || v.samplePos <= 0.0f) {
          const glm::vec3 endPt = (v.samplePos >= maxS) ? segPtr->samples.back().pos : segPtr->samples.front().pos;
          bool switchedRoad = false;
          const size_t startSearch = static_cast<size_t>(v.id * 7) % std::max<size_t>(1, world.roads.size());
          for (size_t k = 0; k < world.roads.size(); ++k) {
            const size_t candIdx = (startSearch + k) % world.roads.size();
            if (candIdx == v.roadIdx || world.roads[candIdx].samples.size() < 4) continue;
            const auto& cand = world.roads[candIdx];
            if (glm::distance(glm::vec2(endPt.x, endPt.z), glm::vec2(cand.samples.front().pos.x, cand.samples.front().pos.z)) < 20.0f) {
              v.roadIdx = candIdx;
              v.samplePos = 0.25f;
              v.forward = true;
              {
                const int lc = std::clamp(static_cast<int>(cand.width / 3.5f), 2, 6);
                const float lw = std::max(2.8f, std::min(3.6f, cand.width / static_cast<float>(lc)));
                v.laneOffset = std::min(1.7f + static_cast<float>(v.aiLane % lc) * lw, cand.width * 0.5f - 1.1f);
              }
              segPtr = &cand;
              switchedRoad = true;
              break;
            }
            if (glm::distance(glm::vec2(endPt.x, endPt.z), glm::vec2(cand.samples.back().pos.x, cand.samples.back().pos.z)) < 20.0f) {
              v.roadIdx = candIdx;
              v.samplePos = static_cast<float>(cand.samples.size() - 1) - 0.25f;
              v.forward = false;
              {
                const int lc = std::clamp(static_cast<int>(cand.width / 3.5f), 2, 6);
                const float lw = std::max(2.8f, std::min(3.6f, cand.width / static_cast<float>(lc)));
                v.laneOffset = std::min(1.7f + static_cast<float>(v.aiLane % lc) * lw, cand.width * 0.5f - 1.1f);
              }
              segPtr = &cand;
              switchedRoad = true;
              break;
            }
          }
          if (!switchedRoad) {
            if (v.samplePos >= maxS) { v.samplePos = maxS - 0.02f; v.forward = false; }
            if (v.samplePos <= 0.0f) { v.samplePos = 0.02f; v.forward = true; }
          }
        }

        const size_t i0 = std::min<size_t>(static_cast<size_t>(std::max(0.0f, v.samplePos)), segPtr->samples.size() - 2);
        const float f = std::clamp(v.samplePos - static_cast<float>(i0), 0.0f, 1.0f);
        const auto& s0 = segPtr->samples[i0];
        const auto& s1 = segPtr->samples[i0 + 1];
        const glm::vec3 p = glm::mix(s0.pos, s1.pos, f);
        const glm::vec3 delta = s1.pos - s0.pos;
        const float dLen = glm::length(delta);
        const glm::vec3 dir = (dLen > 1e-4f) ? ((v.forward ? 1.0f : -1.0f) * (delta / dLen)) : glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 rightVec = glm::normalize(glm::vec3(s0.rx, 0.0f, s0.rz) + glm::vec3(1e-5f, 0.0f, 0.0f));
        const glm::vec3 wp = p + rightVec * (v.forward ? v.laneOffset : -v.laneOffset);
        const float roadY = segPtr->isBridge ? wp.y : world.heightfield.sampleHeight(wp.x, wp.z);
        v.pos = glm::vec3(wp.x, roadY + 0.03f, wp.z);

        const float targetYaw = std::atan2(dir.x, dir.z);
        const float prevYaw = v.yawRad;
        v.yawRad = moveTowardAngle(v.yawRad, targetYaw, 4.2f * clampedDt);
        v.steerAngle = std::clamp(wrapAnglePi(v.yawRad - prevYaw) / clampedDt * 0.25f, -0.42f, 0.42f);

        const float wRad = std::clamp(sp.height * 0.23f, 0.31f, 0.54f);
        v.wheelSpinRad = std::fmod(v.wheelSpinRad + (v.speed / wRad) * clampedDt, 6283.185f);
        if (glm::distance(glm::vec2(v.pos.x, v.pos.z), glm::vec2(pPos.x, pPos.z)) < 140.0f) {
          const float lonA = (v.speed - prevSpd) / clampedDt;
          stepFourCornerSuspension(v, sp, lonA, 0.0f, false);
          if (segPtr->isBridge) v.pitchRad = v.suspPitch;
        }
      }
    } else if (v.isBoat) {
      const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
      const float wH = oceanWaveHeight(v.pos.x, v.pos.z, animClock_);
      const float wBow = oceanWaveHeight(v.pos.x + fwd.x * 2.2f, v.pos.z + fwd.z * 2.2f, animClock_);
      v.pos.y = wH + 0.05f;
      v.pitchRad = -std::atan2(wBow - wH, 2.2f);
      v.rollRad = 0.035f * std::sin(animClock_ * 1.4f + static_cast<float>(v.id));
    } else {
      // Parked land vehicle: settle suspension & keep grounded
      v.speed *= (1.0f - std::min(1.0f, 4.0f * clampedDt));
      v.vxLocal = v.speed;
      v.braking = false;
      v.headlightsOn = false;
      if (std::abs(v.suspHeave) > 0.002f || std::abs(v.suspPitch) > 0.002f) {
        stepFourCornerSuspension(v, sp, 0.0f, 0.0f, false);
      }
    }
  }
}

void GameSession::updateNpcsAndPolice(float dt, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio) {
  const glm::vec3 pPos = player.position();

  // Wanted spawn & evade logic (Out-of-Sight Road Cruiser Dispatch + Occluded Tactical Backup!)
  if (wantedStars_ > 0) {
    policeSpawnCooldown_ -= dt;
    const glm::vec3 camEye = cameraPosition(player);
    glm::vec2 camFwdXZ(cameraTarget(player).x - camEye.x, cameraTarget(player).z - camEye.z);
    const float cfLen = glm::length(camFwdXZ);
    camFwdXZ = (cfLen > 1e-3f) ? (camFwdXZ / cfLen) : glm::vec2(std::sin(player.yaw()), std::cos(player.yaw()));

    auto isOutOfPlayerSight = [&](const glm::vec3& cand, float minDist) -> bool {
      const glm::vec2 dXZ(cand.x - camEye.x, cand.z - camEye.z);
      const float distXZ = glm::length(dXZ);
      if (distXZ < minDist) return false;
      const float cosCam = glm::dot(camFwdXZ, dXZ / distXZ);
      // Strictly behind 110-deg forward view cone AND >= minDist away
      if (cosCam < -0.18f) return true;
      // Otherwise require a solid building/terrain wall occluding camera -> spawn chest!
      const glm::vec3 targetChest = cand + glm::vec3(0.0f, 1.35f, 0.0f);
      const glm::vec3 delta = targetChest - camEye;
      const float rayLen = glm::length(delta);
      if (rayLen < minDist) return false;
      const RaycastHit occ = physics.raycastStatic(camEye, delta / rayLen, rayLen - 2.5f);
      return occ.hit && occ.distance < rayLen * 0.84f && occ.normal.y < 0.65f;
    };

    // Recycle pursuit cruisers that fell >185m behind or got wedged out of sight
    int activeCruisers = 0;
    bool copClose = false;
    for (size_t vi = 0; vi < vehicles_.size(); ++vi) {
      auto& pv = vehicles_[vi];
      if (!pv.isPolicePursuit) continue;
      const float d = glm::distance(pv.pos, pPos);
      if (pv.destroyed || d > 185.0f || (pv.policePursuitStuckTimer > 4.5f && isOutOfPlayerSight(pv.pos, 28.0f))) {
        if (!pv.occupiedByPlayer && pv.id >= 90000) {
          vehicles_.erase(vehicles_.begin() + static_cast<std::ptrdiff_t>(vi));
          if (activeVehicleIdx_ > static_cast<int>(vi)) --activeVehicleIdx_;
          --vi;
          continue;
        }
        pv.isPolicePursuit = false;
        pv.sirenActive = false;
        continue;
      }
      ++activeCruisers;
      if (d < 52.0f) copClose = true;
    }

    int activeCops = 0;
    for (const auto& n : npcs_) {
      if (n.alive && n.isPolice) {
        ++activeCops;
        if (glm::distance(n.pos, pPos) < 46.0f) copClose = true;
      }
    }

    const int desiredCruisers = std::min(3, 1 + wantedStars_ / 2);
    const int desiredCops = std::min(7, wantedStars_ * 2);
    if (policeSpawnCooldown_ <= 0.0f) {
      bool spawnedUnit = false;

      // 1. Primary Dispatch: Spawn WSPD Cruiser / SWAT SUV down an out-of-sight road lane (64m..145m) so it drives in!
      if (activeCruisers < desiredCruisers && !world.roads.empty()) {
        rng_ = rng_ * 1664525u + 1013904223u;
        const size_t startR = rng_ % world.roads.size();
        for (size_t ro = 0; ro < world.roads.size() && !spawnedUnit; ++ro) {
          const auto& road = world.roads[(startR + ro) % world.roads.size()];
          if (road.samples.size() < 2) continue;
          rng_ = rng_ * 1664525u + 1013904223u;
          const size_t startS = rng_ % (road.samples.size() - 1);
          for (size_t so = 0; so < road.samples.size() - 1; ++so) {
            const size_t sIdx = (startS + so) % (road.samples.size() - 1);
            const glm::vec3 sA = road.samples[sIdx].pos;
            const glm::vec3 sB = road.samples[sIdx + 1].pos;
            const float dXZ = glm::distance(glm::vec2(sA.x, sA.z), glm::vec2(pPos.x, pPos.z));
            if (dXZ < 64.0f || dXZ > 145.0f) continue;
            if (!isOutOfPlayerSight(sA, 64.0f)) continue;

            // Ensure clear of existing vehicles
            bool clearLane = true;
            for (const auto& ov : vehicles_) {
              if (glm::distance(glm::vec2(ov.pos.x, ov.pos.z), glm::vec2(sA.x, sA.z)) < 9.0f) {
                clearLane = false;
                break;
              }
            }
            if (!clearLane) continue;

            glm::vec2 tang(sB.x - sA.x, sB.z - sA.z);
            const float tLen = glm::length(tang);
            tang = (tLen > 1e-3f) ? (tang / tLen) : glm::vec2(0.0f, 1.0f);
            if (glm::dot(tang, glm::vec2(pPos.x - sA.x, pPos.z - sA.z)) < 0.0f) {
              tang = -tang;
            }

            const bool swatSuv = (wantedStars_ >= 4 && (activeCruisers % 2 == 1));
            const VehicleModelKind cKind = swatSuv ? VehicleModelKind::RangeRover : VehicleModelKind::PoliceCruiser;
            const VehicleSpec& csp = vehicleSpec(cKind);
            VehicleEntity cruiser;
            cruiser.id = 90000 + nextNpcId_++;
            cruiser.kind = cKind;
            cruiser.pos = glm::vec3(sA.x, std::max(sA.y, world.heightfield.sampleHeight(sA.x, sA.z)) + 0.06f, sA.z);
            cruiser.yawRad = std::atan2(tang.x, tang.y);
            cruiser.speed = 19.5f;
            cruiser.vxLocal = 19.5f;
            cruiser.maxSpeed = csp.maxSpeed;
            cruiser.accel = csp.accel;
            cruiser.colorTint = swatSuv ? glm::vec3(0.09f, 0.11f, 0.14f) : glm::vec3(1.0f);
            cruiser.isPolicePursuit = true;
            cruiser.sirenActive = true;
            cruiser.headlightsOn = true;
            vehicles_.push_back(cruiser);
            spawnedUnit = true;
            break;
          }
        }
      }

      // 2. Occluded Foot Patrol Backup (>= 72m away & strictly behind camera or behind building wall!)
      if (!spawnedUnit && activeCops < desiredCops) {
        for (int attempt = 0; attempt < 16; ++attempt) {
          rng_ = rng_ * 1664525u + 1013904223u;
          const float ang = static_cast<float>(rng_ & 0xFFFF) / 65535.0f * 6.28318f;
          rng_ = rng_ * 1664525u + 1013904223u;
          const float rad = 72.0f + static_cast<float>(rng_ & 0xFF) / 255.0f * 36.0f;
          const float sx = std::clamp(pPos.x + std::cos(ang) * rad, world.worldMin + 24.0f, world.worldMax - 24.0f);
          const float sz = std::clamp(pPos.z + std::sin(ang) * rad, world.worldMin + 24.0f, world.worldMax - 24.0f);
          const float terrH = world.heightfield.sampleHeight(sx, sz);
          if (terrH < 0.35f) continue; // never spawn cops in ocean water
          const float physG = physics.groundHeightAt(sx, sz, terrH, 12.0f);
          if (physG > terrH + 2.2f) continue; // skip building rooftops
          const glm::vec3 cand(sx, physG + 0.05f, sz);
          if (!isOutOfPlayerSight(cand, 70.0f)) continue;

          NpcEntity cop;
          cop.id = nextNpcId_++;
          cop.kind = (wantedStars_ >= 3 && (activeCops % 2 == 1)) ? NpcModelKind::Military : NpcModelKind::Police;
          cop.role = (cop.kind == NpcModelKind::Military) ? EnemyRole::Heavy : EnemyRole::Police;
          cop.isPolice = true;
          cop.alerted = true;
          cop.suspicion = 1.0f;
          cop.pos = cand;
          cop.homePos = cand;
          cop.yawRad = std::atan2(pPos.x - sx, pPos.z - sz);
          cop.hp = (cop.role == EnemyRole::Heavy ? 175.0f : 100.0f) + static_cast<float>(wantedStars_) * 15.0f;
          cop.maxHp = cop.hp;
          npcs_.push_back(cop);
          spawnedUnit = true;
          break;
        }
      }

      policeSpawnCooldown_ = spawnedUnit ? 4.4f : 0.75f;
    }

    if (!copClose) {
      wantedEvadeTimer_ += dt;
      if (wantedEvadeTimer_ >= 18.0f) {
        const int bonus = wantedStars_ * 120;
        wantedStars_ = 0;
        wantedHeat_ = 0.0f;
        wantedEvadeTimer_ = 0.0f;
        playerCash_ += bonus;
        if (audio) audio->playCashChime();
        pushToast("WANTED EVADED! +$" + std::to_string(bonus), 3.5f);
        triggerCommsLine("WGPD DISPATCH", "Suspect visual lost. All units return to sector patrol.", "audio/comms/comms_clear.mp3", audio, nullptr);
        npcs_.erase(std::remove_if(npcs_.begin(), npcs_.end(), [](const NpcEntity& n) { return n.isPolice; }), npcs_.end());
        for (auto& v : vehicles_) {
          if (v.isPolicePursuit) {
            v.isPolicePursuit = false;
            v.sirenActive = false;
          }
        }
      }
    } else {
      wantedEvadeTimer_ = std::max(0.0f, wantedEvadeTimer_ - dt * 0.5f);
    }
  }

  const SkyLightingState skyNow = skyLighting();
  const float stealthVisMul = (player.crouching() ? 0.50f : (player.sprinting() ? 1.38f : 1.0f)) *
                              (1.0f - skyNow.nightFactor * 0.30f) *
                              (isCarryingBody() ? 1.35f : 1.0f);

  // Keep carried corpse synced to Voss's shoulders
  if (carriedNpcId_ > 0) {
    bool foundCarried = false;
    for (auto& n : npcs_) {
      if (n.id == carriedNpcId_ && !n.alive && !n.bodyHidden) {
        n.pos = pPos;
        n.yawRad = player.yaw();
        n.deadTimer = 0.0f;
        foundCarried = true;
        break;
      }
    }
    if (!foundCarried) carriedNpcId_ = -1;
  }

  // Build O(1) social-partner lookup for conversing pairs across 1,350+ NPCs
  std::unordered_map<int, size_t> npcIdxById;
  npcIdxById.reserve(npcs_.size());
  for (size_t ni = 0; ni < npcs_.size(); ++ni) {
    npcIdxById[npcs_[ni].id] = ni;
  }

  const bool allowStreetReactions = !activeMission_.active && !activeSurveillance_.active;
  const bool playerArmedFirearm = !inVehicle() && !weapons_[static_cast<size_t>(activeWeapon_)].isMelee;
  const bool playerAimingFirearm = playerArmedFirearm && aiming_;
  const glm::vec3 camOrigin = cameraPosition(player);
  const glm::vec3 camAimDir = glm::normalize(cameraTarget(player) - camOrigin);
  const glm::vec3 pFwd3 = player.forwardXZ();
  const glm::vec2 pFwdXZ = glm::length(glm::vec2(pFwd3.x, pFwd3.z)) > 1e-4f
    ? glm::normalize(glm::vec2(pFwd3.x, pFwd3.z))
    : glm::vec2(0.0f, 1.0f);
  const float pMoveSpd = player.speed();
  const VehicleEntity* playerVeh = currentVehicle();
  const bool drivingLuxury = playerVeh && (
    playerVeh->kind == VehicleModelKind::Ferrari ||
    playerVeh->kind == VehicleModelKind::R8 ||
    playerVeh->kind == VehicleModelKind::Audi ||
    playerVeh->kind == VehicleModelKind::Challenger ||
    playerVeh->paintFinish == CarPaintFinish::Chrome ||
    playerVeh->isAircraft
  );

  for (auto& n : npcs_) {
    n.hitFlash = std::max(0.0f, n.hitFlash - dt * 4.0f);
    n.barkTimer = std::max(0.0f, n.barkTimer - dt);
    n.barkCooldown = std::max(0.0f, n.barkCooldown - dt);
    n.animTime += dt;
    n.sniperTracking = false;
    if (!n.alive) {
      if (n.id != carriedNpcId_) n.deadTimer += dt;
      continue;
    }
    if (n.role == EnemyRole::Ally) continue;

    const glm::vec2 toPlayerXZ(pPos.x - n.pos.x, pPos.z - n.pos.z);
    const float distPlayerSq = glm::dot(toPlayerXZ, toPlayerXZ);

    // Fast distance-tiered sidewalk advancement for far-away civilians (> 135m) to keep 1,350+ NPCs < 0.35ms CPU!
    if (distPlayerSq > 135.0f * 135.0f &&
        !n.isPolice && !n.isContractGuard && !n.isContractTarget && !n.brawlingPlayer &&
        n.role == EnemyRole::Civilian) {
      if (((static_cast<uint32_t>(n.id) + static_cast<uint32_t>(animClock_ * 60.0f)) & 3u) != 0u) {
        continue;
      }
      if (n.activity != CivilianActivity::Conversing && n.roadIdx < world.roads.size()) {
        const auto& seg = world.roads[n.roadIdx];
        if (seg.samples.size() >= 2) {
          const float coarseDt = dt * 4.0f;
          const float maxS = static_cast<float>(seg.samples.size() - 1);
          const size_t curI = std::min<size_t>(static_cast<size_t>(n.samplePos), seg.samples.size() - 2);
          const float segLen = std::max(1.5f, glm::length(seg.samples[curI + 1].pos - seg.samples[curI].pos));
          n.samplePos += (n.forward ? 1.0f : -1.0f) * ((n.walkSpeed * n.heightScale) / segLen) * coarseDt;
          if (n.samplePos >= maxS) { n.samplePos = maxS - 0.02f; n.forward = false; }
          else if (n.samplePos <= 0.0f) { n.samplePos = 0.02f; n.forward = true; }
          const size_t i0 = std::min<size_t>(static_cast<size_t>(n.samplePos), seg.samples.size() - 2);
          const float f = std::clamp(n.samplePos - static_cast<float>(i0), 0.0f, 1.0f);
          const glm::vec3 p = glm::mix(seg.samples[i0].pos, seg.samples[i0 + 1].pos, f);
          const float sw = (n.sidewalkOffset > 1.0f) ? n.sidewalkOffset : std::max(5.8f, seg.width * 0.5f + 1.45f);
          const glm::vec3 wp = p + glm::vec3(seg.samples[i0].rx, 0.0f, seg.samples[i0].rz) * (n.forward ? sw : -sw);
          n.pos = glm::vec3(wp.x, world.heightfield.sampleHeight(wp.x, wp.z), wp.z);
        }
      }
      continue;
    }

    const float distPlayer = std::sqrt(distPlayerSq);

    // Live Personality & Contextual Player-Action Reactions for Civilians within 28m
    if (allowStreetReactions && n.role == EnemyRole::Civilian && !n.isContractTarget &&
        !n.isContractGuard && !n.isPolice && distPlayer < 28.0f && !isInsideGymProtectedZone(n.pos)) {
      const glm::vec2 npcFwdXZ(std::sin(n.yawRad), std::cos(n.yawRad));
      const glm::vec2 dirToP = (distPlayer > 0.05f) ? (toPlayerXZ / distPlayer) : glm::vec2(0.0f, 1.0f);
      const bool npcFacesPlayer = (glm::dot(npcFwdXZ, dirToP) > 0.15f) || (distPlayer < 3.2f);

      // 1. Carrying a corpse in public -> immediate horror & fleeing
      if (isCarryingBody() && distPlayer < 15.0f && npcFacesPlayer && !n.fleeing) {
        n.brawlingPlayer = false;
        n.fleeing = true;
        triggerNpcBark(n, NpcReactionEvent::CorpseShock, audio, true);
      }
      // 2. Player aiming a firearm directly at this NPC!
      else if (playerAimingFirearm && distPlayer < 19.0f) {
        const glm::vec3 toHead = (n.pos + glm::vec3(0.0f, 1.45f, 0.0f)) - camOrigin;
        const float thLen = glm::length(toHead);
        if (thLen > 0.4f && glm::dot(toHead / thLen, camAimDir) > 0.965f) {
          if (n.personality == NpcPersonality::Hothead && distPlayer < 6.2f && !n.brawlingPlayer && ((n.id % 3) == 0)) {
            n.brawlingPlayer = true;
            n.fleeing = false;
            n.attackCooldown = 0.45f;
            triggerNpcBark(n, NpcReactionEvent::WeaponAimedAt, audio, true);
          } else if (!n.fleeing && n.activity != CivilianActivity::Cowering) {
            n.brawlingPlayer = false;
            triggerNpcBark(n, NpcReactionEvent::WeaponAimedAt, audio, true);
            if (n.personality == NpcPersonality::Timid || ((n.id % 2) == 0)) {
              n.fleeing = true;
            } else {
              n.activity = CivilianActivity::Cowering;
              n.activityTimer = 6.5f;
              n.yawRad = std::atan2(toPlayerXZ.x, toPlayerXZ.y);
            }
          }
        }
      }
      // 3. Vehicle Crash Shockwave nearby
      else if (playerCrashPulseTimer_ > 0.0f && glm::distance(n.pos, playerCrashPulsePos_) < 20.0f && n.barkCooldown <= 0.0f) {
        triggerNpcBark(n, NpcReactionEvent::VehicleCrashShock, audio, false);
        if (n.personality == NpcPersonality::Timid) {
          n.fleeing = true;
        } else if (n.personality == NpcPersonality::Nosy) {
          n.carriedProp = CivilianPropKind::Phone;
          n.activity = CivilianActivity::CheckingPhone;
          n.activityTimer = 5.0f;
          n.yawRad = std::atan2(toPlayerXZ.x, toPlayerXZ.y);
        }
      }
      // 4. Player Honking Car Horn near pedestrians
      else if (playerVeh && playerHornPulseTimer_ > 0.0f && distPlayer < 15.5f && n.barkCooldown <= 0.0f) {
        triggerNpcBark(n, NpcReactionEvent::CarHornHonked, audio, false);
        if (n.personality == NpcPersonality::Timid) {
          n.fleeing = true;
        } else if ((n.personality == NpcPersonality::Hothead || n.personality == NpcPersonality::Tough) &&
                   distPlayer < 10.5f && std::abs(playerVeh->speed) < 9.0f) {
          n.brawlingPlayer = true;
          n.fleeing = false;
          n.attackCooldown = 0.55f;
        }
      }
      // 5. Reckless High-Speed Near-Miss / Sidewalk Driving
      else if (playerVeh && std::abs(playerVeh->speed) > 9.5f && distPlayer < 6.4f && !n.brawlingPlayer) {
        triggerNpcBark(n, NpcReactionEvent::RecklessNearMiss, audio, false);
        // Dive away from the speeding vehicle's path!
        const glm::vec2 dive = (distPlayer > 0.1f) ? (-dirToP) : glm::vec2(1.0f, 0.0f);
        n.pos.x += dive.x * 5.2f * dt;
        n.pos.z += dive.y * 5.2f * dt;
        if (n.personality == NpcPersonality::Timid) n.fleeing = true;
      }
      // 6. On-Foot Shoulder-Bump / Sprinting Into Pedestrian!
      else if (!inVehicle() && distPlayer < 1.24f && pMoveSpd > 2.25f && !n.brawlingPlayer && !n.fleeing) {
        const glm::vec2 pushAway = (distPlayer > 0.05f) ? (-dirToP) : pFwdXZ;
        n.pos.x += pushAway.x * 0.42f;
        n.pos.z += pushAway.y * 0.42f;
        triggerNpcBark(n, NpcReactionEvent::ShoulderBump, audio, true);
        if (n.personality == NpcPersonality::Hothead ||
            (n.personality == NpcPersonality::Tough && player.sprinting())) {
          // Aggressive NPC starts a street fight!
          n.brawlingPlayer = true;
          n.attackCooldown = 0.45f;
        } else if (n.personality == NpcPersonality::Timid) {
          n.fleeing = true;
        } else {
          n.yawRad = std::atan2(toPlayerXZ.x, toPlayerXZ.y);
        }
      }
      // 7. Standing Right in NPC's Personal Space Staring at Them!
      else if (!inVehicle() && distPlayer < 2.35f && pMoveSpd < 0.65f &&
               glm::dot(pFwdXZ, -dirToP) > 0.68f && !n.brawlingPlayer && !n.fleeing) {
        n.stareAngerTimer += dt;
        if (n.stareAngerTimer > 1.55f && n.barkCooldown <= 0.0f) {
          n.yawRad = std::atan2(toPlayerXZ.x, toPlayerXZ.y);
          triggerNpcBark(n, NpcReactionEvent::PersonalSpaceStare, audio, false);
          if (n.personality == NpcPersonality::Timid && n.stareAngerTimer > 2.4f) {
            n.fleeing = true;
          }
        }
        if ((n.personality == NpcPersonality::Hothead && n.stareAngerTimer > 3.25f) ||
            (n.personality == NpcPersonality::Tough && n.stareAngerTimer > 4.40f)) {
          n.brawlingPlayer = true;
          n.attackCooldown = 0.40f;
          n.stareAngerTimer = 0.0f;
          triggerNpcBark(n, NpcReactionEvent::BrawlerStartFight, audio, true);
        }
      } else {
        n.stareAngerTimer = std::max(0.0f, n.stareAngerTimer - dt * 0.8f);

        // 8. Brandished Firearm vs Wanted Sirens vs Luxury Ride / Suit / Weather / Greeting / Ambient Chatter
        if (!n.brawlingPlayer && !n.fleeing && n.barkCooldown <= 0.0f && globalAmbientBarkCooldown_ <= 0.0f) {
          if (playerArmedFirearm && distPlayer < 10.5f && npcFacesPlayer) {
            triggerNpcBark(n, NpcReactionEvent::WeaponBrandished, audio, false);
            globalAmbientBarkCooldown_ = 1.65f;
            if (n.personality == NpcPersonality::Timid) n.fleeing = true;
          } else if (wantedStars_ >= 2 && distPlayer < 17.0f && ((n.id % 5) == 0)) {
            triggerNpcBark(n, NpcReactionEvent::WantedSirens, audio, false);
            globalAmbientBarkCooldown_ = 2.4f;
          } else if (drivingLuxury && std::abs(playerVeh->speed) < 15.0f && distPlayer < 13.5f && npcFacesPlayer) {
            triggerNpcBark(n, NpcReactionEvent::NiceRideCompliment, audio, false);
            globalAmbientBarkCooldown_ = 2.8f;
          } else if (!inVehicle() && distPlayer < 4.6f && npcFacesPlayer && glm::dot(pFwdXZ, -dirToP) > 0.25f) {
            const bool commentOnSuit = ((static_cast<uint32_t>(n.id + static_cast<int>(playerSuit_)) % 4u) == 0u);
            triggerNpcBark(
              n,
              commentOnSuit ? NpcReactionEvent::SharpSuitComment : NpcReactionEvent::ProximityGreet,
              audio,
              false
            );
            globalAmbientBarkCooldown_ = 2.1f;
          } else if (distPlayer < 16.5f) {
            if ((skyNow.rainIntensity > 0.25f || skyNow.snowCover > 0.25f || skyNow.nightFactor > 0.65f) && ((n.id % 7) == 0)) {
              triggerNpcBark(n, NpcReactionEvent::WeatherComment, audio, false);
              globalAmbientBarkCooldown_ = 3.2f;
            } else if (n.activity == CivilianActivity::Conversing && n.socialPartnerId > 0) {
              triggerNpcBark(n, ((n.id & 1) == 0) ? NpcReactionEvent::AmbientChatter : NpcReactionEvent::SocialReply, audio, false);
              globalAmbientBarkCooldown_ = 2.9f;
            } else if ((n.id % 9) == 0) {
              triggerNpcBark(n, NpcReactionEvent::AmbientChatter, audio, false);
              globalAmbientBarkCooldown_ = 3.4f;
            }
          }
        }
      }
    }

    // Tactical Vision Cone + Jolt LOS Occlusion + Corpse Discovery for Guards, Snipers, Heavies & Police
    if ((n.isContractGuard || n.isPolice) && !n.alerted) {
      const glm::vec3 toP = pPos - n.pos;
      const float distXZ = glm::length(glm::vec2(toP.x, toP.z));
      const float maxSight = (n.role == EnemyRole::Sniper ? 62.0f : 30.0f) * stealthVisMul;
      bool sawPlayer = false;
      if (distXZ < maxSight && distXZ > 0.25f) {
        const glm::vec2 dirXZ = glm::vec2(toP.x, toP.z) / distXZ;
        const glm::vec2 fwdXZ(std::sin(n.yawRad), std::cos(n.yawRad));
        const float cosAng = glm::dot(fwdXZ, dirXZ);
        if (cosAng > 0.32f || distXZ < 4.2f) { // ~142 deg peripheral, 55 deg foveal
          const glm::vec3 eye = n.pos + glm::vec3(0.0f, 1.56f, 0.0f);
          const glm::vec3 pChest = pPos + glm::vec3(0.0f, player.crouching() ? 0.85f : 1.30f, 0.0f);
          const glm::vec3 delta = pChest - eye;
          const float dLen = glm::length(delta);
          const RaycastHit los = (dLen > 0.2f) ? physics.raycast(eye, delta / dLen, dLen) : RaycastHit{};
          if (!los.hit || los.distance > dLen * 0.92f) {
            sawPlayer = true;
            const float fovBoost = (cosAng > 0.78f) ? 1.45f : 0.72f;
            const float proxRate = std::clamp(1.35f - distXZ / maxSight, 0.22f, 1.35f);
            const float armedBoost = (!weapons_[static_cast<size_t>(activeWeapon_)].isMelee || isCarryingBody()) ? 1.35f : 0.45f;
            n.suspicion = std::min(1.0f, n.suspicion + dt * 0.85f * fovBoost * proxRate * armedBoost * upgradeSuspicionMult());
            if (n.suspicion >= 1.0f) {
              n.alerted = true;
              contractSeenByWitness_ = true;
              if (commsCooldown_ <= 0.0f) {
                commsCooldown_ = 5.0f;
                triggerCommsLine("SECURITY DETAIL", "Contact! Armed operative spotted on perimeter!", "audio/comms/comms_contact.mp3", audio, &n.pos);
              }
            }
          }
        }
      }
      if (!sawPlayer) {
        n.suspicion = std::max(0.0f, n.suspicion - dt * 0.22f);
      }

      // Corpse Discovery: unhidden dead body inside guard's vision cone!
      if (!n.alerted) {
        for (auto& corpse : npcs_) {
          if (corpse.alive || corpse.bodyHidden || corpse.corpseReported || corpse.id == carriedNpcId_) continue;
          const glm::vec3 toC = corpse.pos - n.pos;
          const float cDist = glm::length(glm::vec2(toC.x, toC.z));
          if (cDist < 22.0f && cDist > 0.2f) {
            const glm::vec2 dirC = glm::vec2(toC.x, toC.z) / cDist;
            if (glm::dot(glm::vec2(std::sin(n.yawRad), std::cos(n.yawRad)), dirC) > 0.42f) {
              corpse.corpseReported = true;
              n.suspicion = 1.0f;
              n.alerted = true;
              contractSeenByWitness_ = true;
              if (commsCooldown_ <= 0.0f) {
                commsCooldown_ = 5.5f;
                triggerCommsLine("SECURITY DETAIL", "Command, we have a body here! Sound the alarm!", "audio/comms/comms_body.mp3", audio, &n.pos);
              }
              pushToast("BODY DISCOVERED! Hide corpses in Dumpsters, Trunks, or Water [J]!", 3.5f);
              break;
            }
          }
        }
      }
    }

    const bool hostileActive = n.isPolice || (n.isContractGuard && (n.alerted || wantedStars_ > 0));
    if (hostileActive) {
      const glm::vec3 toP = pPos - n.pos;
      const float dist = glm::length(glm::vec2(toP.x, toP.z));
      if (dist > 0.1f) n.yawRad = std::atan2(toP.x, toP.z);

      const bool isSniper = (n.role == EnemyRole::Sniper);
      const bool isHeavy = (n.role == EnemyRole::Heavy);
      const float stopDist = isSniper ? 38.0f : (isHeavy ? 8.5f : 14.0f);
      const float moveSpd = isHeavy ? 3.5f : 4.5f;

      if (!isSniper && dist > stopDist && dist < 85.0f) {
        const glm::vec2 dir = glm::normalize(glm::vec2(toP.x, toP.z));
        n.pos.x += dir.x * moveSpd * dt;
        n.pos.z += dir.y * moveSpd * dt;
        n.pos.y = world.heightfield.sampleHeight(n.pos.x, n.pos.z);
        n.animClip = "Run";
      } else {
        n.animClip = "Idle";
      }

      const float fireRange = isSniper ? 68.0f : 34.0f;
      if (dist < fireRange) {
        const glm::vec3 eye = n.pos + glm::vec3(0.0f, 1.52f, 0.0f);
        const glm::vec3 pTarget = pPos + glm::vec3(0.0f, 1.25f, 0.0f);
        const glm::vec3 delta = pTarget - eye;
        const float dLen = glm::length(delta);
        const RaycastHit los = (dLen > 0.1f) ? physics.raycast(eye, delta / dLen, dLen) : RaycastHit{};
        const bool hasLos = (!los.hit || los.distance > dLen * 0.92f);

        if (isSniper && hasLos) {
          n.sniperTracking = true;
          n.sniperLaserEnd = pTarget;
        }

        n.attackCooldown -= dt;
        if (n.attackCooldown <= 0.0f && hasLos) {
          n.attackCooldown = isSniper ? 2.45f : (isHeavy ? 0.62f : std::max(0.75f, 1.80f - 0.18f * static_cast<float>(wantedStars_)));
          if (audio) audio->playSpatialGunshot(eye, false, isSniper ? 1.45f : 1.1f);
          tracers_.push_back({eye, pTarget, isSniper ? glm::vec3(1.0f, 0.16f, 0.16f) : glm::vec3(1.0f, 0.45f, 0.2f), 0.10f});
          const bool isBoss = (n.role == EnemyRole::Boss);
          const float baseDmg = isSniper ? 22.0f : (isBoss ? 14.5f : (isHeavy ? 8.5f : (6.0f + static_cast<float>(wantedStars_))));
          damagePlayer(baseDmg * difficultyDamageMult(), world, player, audio);
        }
      }
    } else if (n.role == EnemyRole::Sniper && n.suspicion > 0.15f) {
      // Unalerted sniper sweeps red laser sightline near player while suspicion builds
      const glm::vec3 toP = pPos - n.pos;
      if (glm::length(glm::vec2(toP.x, toP.z)) < 65.0f) {
        n.sniperTracking = true;
        n.sniperLaserEnd = pPos + glm::vec3(std::sin(animClock_ * 2.2f) * 1.4f, 1.15f, std::cos(animClock_ * 2.2f) * 1.4f);
      }
    } else if (n.brawlingPlayer) {
      // Aggressive Street Brawler AI: squares up, chases player & throws real boxing/kick combos!
      if (activeMission_.active || activeSurveillance_.active || distPlayer > 44.0f ||
          (playerVeh && std::abs(playerVeh->speed) > 8.5f)) {
        n.brawlingPlayer = false;
        n.animClip = "Walk";
      } else {
        if (distPlayer > 0.05f) {
          n.yawRad = std::atan2(toPlayerXZ.x, toPlayerXZ.y);
        }
        const bool isSwinging = (n.animClip == "jab" || n.animClip == "cross" ||
                                 n.animClip == "hook" || n.animClip == "uppercut" ||
                                 n.animClip == "kick");
        if (n.animClip == "hit" || isSwinging) {
          const float dur = (n.animClip == "hit") ? 0.50f
                          : (n.animClip == "uppercut" || n.animClip == "kick") ? 0.80f : 0.62f;
          if (isSwinging && !n.meleeHitApplied && n.animTime >= dur * 0.42f) {
            n.meleeHitApplied = true;
            if (!inVehicle() && distPlayer < 2.22f && std::abs(pPos.y - n.pos.y) < 1.55f) {
              const float rawDmg = (n.animClip == "uppercut" || n.animClip == "kick") ? 9.5f : 6.5f;
              const float finalDmg = aiming_ ? rawDmg * 0.28f : rawDmg;
              if (audio) audio->playSpatialImpact(pPos + glm::vec3(0.0f, 1.2f, 0.0f), 0.78f);
              damagePlayer(finalDmg, world, player, audio);
            }
          }
          if (n.animTime >= dur) {
            n.animClip = "fight_idle";
            n.animTime = 0.0f;
          }
        } else if (!inVehicle() && distPlayer <= 1.92f) {
          n.animClip = "fight_idle";
          n.attackCooldown -= dt;
          if (n.attackCooldown <= 0.0f) {
            static const char* kStreetCombos[5] = {"jab", "cross", "hook", "uppercut", "kick"};
            const uint32_t mPick = (rng_ = rng_ * 1664525u + 1013904223u) % 5u;
            n.animClip = kStreetCombos[mPick];
            n.animTime = 0.0f;
            n.meleeHitApplied = false;
            n.attackCooldown = (n.personality == NpcPersonality::Tough) ? 0.88f : 1.12f;
            if (n.barkCooldown <= 0.0f && ((mPick & 1u) == 0u)) {
              triggerNpcBark(n, NpcReactionEvent::BrawlerCombatTaunt, audio, false);
            }
          }
        } else {
          const glm::vec2 dir = (distPlayer > 0.05f) ? (toPlayerXZ / distPlayer) : glm::vec2(0.0f, 1.0f);
          const float chaseSpd = (distPlayer > 4.2f ? 4.35f : 2.55f) * n.heightScale;
          n.pos.x = std::clamp(n.pos.x + dir.x * chaseSpd * dt, world.worldMin + 15.0f, world.worldMax - 15.0f);
          n.pos.z = std::clamp(n.pos.z + dir.y * chaseSpd * dt, world.worldMin + 15.0f, world.worldMax - 15.0f);
          const float terrY = world.heightfield.sampleHeight(n.pos.x, n.pos.z);
          n.pos.y = physics.groundHeightAt(n.pos.x, n.pos.z, terrY, 6.0f);
          n.animClip = (distPlayer > 4.2f) ? "Run" : "Walk";
        }
      }
    } else if (n.activity == CivilianActivity::Cowering) {
      n.animClip = "Idle";
      n.activityTimer -= dt;
      if (n.activityTimer <= 0.0f) {
        n.activity = (n.kind == NpcModelKind::Sports && n.variantIdx >= 1u)
          ? CivilianActivity::Jogging
          : CivilianActivity::Strolling;
        n.activityTimer = 10.0f;
      }
    } else if (n.fleeing) {
      const glm::vec3 away = n.pos - pPos;
      const float d = glm::length(glm::vec2(away.x, away.z));
      if (d > 0.1f && d < 62.0f) {
        const glm::vec2 dir = glm::normalize(glm::vec2(away.x, away.z));
        const float panicBoost = (n.personality == NpcPersonality::Timid) ? 1.16f : 1.0f;
        const float sprintSpd = (4.85f + (n.id % 5) * 0.25f) * n.heightScale * panicBoost;
        n.pos.x = std::clamp(n.pos.x + dir.x * sprintSpd * dt, world.worldMin + 15.0f, world.worldMax - 15.0f);
        n.pos.z = std::clamp(n.pos.z + dir.y * sprintSpd * dt, world.worldMin + 15.0f, world.worldMax - 15.0f);
        const float terrY = world.heightfield.sampleHeight(n.pos.x, n.pos.z);
        n.pos.y = (d < 45.0f) ? physics.groundHeightAt(n.pos.x, n.pos.z, terrY, 6.0f) : terrY;
        n.yawRad = std::atan2(dir.x, dir.y);
        n.animClip = "Run";
      } else {
        n.fleeing = false;
        n.animClip = "Idle";
      }
    } else if (!n.isContractTarget && !n.isContractGuard && n.activity == CivilianActivity::Conversing) {
      n.animClip = "Idle";
      bool partnerOk = false;
      if (n.socialPartnerId > 0) {
        const auto pit = npcIdxById.find(n.socialPartnerId);
        if (pit != npcIdxById.end()) {
          const auto& other = npcs_[pit->second];
          if (other.alive && !other.fleeing && !other.brawlingPlayer &&
              other.activity == CivilianActivity::Conversing) {
            n.yawRad = std::atan2(other.pos.x - n.pos.x, other.pos.z - n.pos.z);
            partnerOk = true;
          }
        }
      }
      if (!partnerOk) {
        n.activity = CivilianActivity::Strolling;
      }
    } else if (!n.isContractTarget && !n.isContractGuard && n.roadIdx < world.roads.size()) {
      // Periodic micro-pauses for pedestrians checking PearPhones or window-shopping
      if (n.activity == CivilianActivity::CheckingPhone || n.activity == CivilianActivity::WindowShopping) {
        n.animClip = "Idle";
        n.activityTimer -= dt;
        if (n.activityTimer <= 0.0f) {
          n.activity = CivilianActivity::Strolling;
          n.activityTimer = 14.0f + static_cast<float>((n.id * 7) % 15);
        }
      } else {
        if (n.activity != CivilianActivity::Jogging &&
            (n.carriedProp == CivilianPropKind::Phone || n.carriedProp == CivilianPropKind::ShoppingBag)) {
          n.activityTimer -= dt;
          if (n.activityTimer <= 0.0f) {
            n.activity = (n.carriedProp == CivilianPropKind::Phone)
              ? CivilianActivity::CheckingPhone
              : CivilianActivity::WindowShopping;
            n.activityTimer = 3.6f + static_cast<float>(n.id % 4) * 0.65f;
          }
        }

        const auto* segPtr = &world.roads[n.roadIdx];
        if (segPtr->samples.size() >= 2) {
          const float maxS = static_cast<float>(segPtr->samples.size() - 1);
          const size_t curI = std::min<size_t>(static_cast<size_t>(n.samplePos), segPtr->samples.size() - 2);
          const float segLen = std::max(1.5f, glm::length(segPtr->samples[curI + 1].pos - segPtr->samples[curI].pos));
          const float spd = n.walkSpeed * n.heightScale;
          n.samplePos += (n.forward ? 1.0f : -1.0f) * (spd / segLen) * dt;

          // Connected intersection crosswalk routing: turn onto an intersecting street instead of ping-ponging!
          auto tryTransferAtJunction = [&](const glm::vec3& endPt) -> bool {
            struct Cand { size_t rIdx; bool startForward; };
            Cand cands[8];
            int candCnt = 0;
            for (size_t ri = 0; ri < world.roads.size() && candCnt < 8; ++ri) {
              if (ri == n.roadIdx || world.roads[ri].isBridge || world.roads[ri].samples.size() < 2) continue;
              const auto& rs = world.roads[ri].samples;
              if (glm::distance(glm::vec2(endPt.x, endPt.z), glm::vec2(rs.front().pos.x, rs.front().pos.z)) < 28.0f) {
                cands[candCnt++] = {ri, true};
              } else if (glm::distance(glm::vec2(endPt.x, endPt.z), glm::vec2(rs.back().pos.x, rs.back().pos.z)) < 28.0f) {
                cands[candCnt++] = {ri, false};
              }
            }
            if (candCnt == 0) return false;
            const int pick = static_cast<int>((static_cast<uint32_t>(n.id * 17 + static_cast<int>(animClock_))) % static_cast<uint32_t>(candCnt));
            n.roadIdx = cands[pick].rIdx;
            n.forward = cands[pick].startForward;
            const float newMaxS = static_cast<float>(world.roads[n.roadIdx].samples.size() - 1);
            n.samplePos = n.forward ? 0.05f : std::max(0.05f, newMaxS - 0.05f);
            segPtr = &world.roads[n.roadIdx];
            n.sidewalkOffset = segPtr->width * 0.5f + 0.55f + static_cast<float>((n.id * 5) % 8) * 0.11f;
            return true;
          };

          if (n.samplePos >= maxS) {
            if (!tryTransferAtJunction(segPtr->samples.back().pos)) {
              n.samplePos = maxS - 0.01f;
              n.forward = false;
            }
          } else if (n.samplePos <= 0.0f) {
            if (!tryTransferAtJunction(segPtr->samples.front().pos)) {
              n.samplePos = 0.01f;
              n.forward = true;
            }
          }

          const size_t i0 = std::min<size_t>(static_cast<size_t>(n.samplePos), segPtr->samples.size() - 2);
          const float f = std::clamp(n.samplePos - static_cast<float>(i0), 0.0f, 1.0f);
          const auto& s0 = segPtr->samples[i0];
          const auto& s1 = segPtr->samples[i0 + 1];
          const glm::vec3 p = glm::mix(s0.pos, s1.pos, f);
          const glm::vec3 delta = s1.pos - s0.pos;
          const float dLen = glm::length(delta);
          const glm::vec3 dir = (dLen > 1e-4f) ? ((n.forward ? 1.0f : -1.0f) * (delta / dLen)) : glm::vec3(0.0f, 0.0f, 1.0f);
          const float sw = (n.sidewalkOffset > 1.0f) ? n.sidewalkOffset : (segPtr->width * 0.5f + 1.15f);
          const glm::vec3 wp = p + glm::vec3(s0.rx, 0.0f, s0.rz) * (n.forward ? sw : -sw);
          const float baseTerrY = world.heightfield.sampleHeight(wp.x, wp.z);
          const float surfY = (glm::distance(glm::vec2(wp.x, wp.z), glm::vec2(pPos.x, pPos.z)) < 90.0f)
            ? physics.groundHeightAt(wp.x, wp.z, baseTerrY, 6.0f)
            : baseTerrY;
          n.pos = glm::vec3(wp.x, surfY, wp.z);
          n.yawRad = std::atan2(dir.x, dir.z);
          n.animClip = (n.activity == CivilianActivity::Jogging) ? "Run" : "Walk";
        }
      }
    } else {
      n.animClip = "Idle";
    }
  }

  // Cleanup long-dead or disposed non-contract NPCs
  npcs_.erase(std::remove_if(npcs_.begin(), npcs_.end(), [this](const NpcEntity& n) {
    if (n.id == carriedNpcId_ || n.contractIdx == -2) return false;
    if (n.bodyHidden && !n.isContractTarget) return true;
    return !n.alive && !n.isContractTarget && n.deadTimer > 42.0f;
  }), npcs_.end());
}

bool GameSession::placeIronPitBet(int wager) {
  if (wager <= 0 || ironPit_.defeated || ironPit_.betActive || playerCash_ < wager) return false;
  playerCash_ -= wager;
  ironPit_.betWager = wager;
  ironPit_.betOdds = 1.45f + static_cast<float>(ironPit_.tier - 1) * 0.35f;
  ironPit_.betActive = true;
  pushToast("BOOKIE TICKET LOCKED: $" + std::to_string(wager) + " @ " + std::to_string(ironPit_.betOdds).substr(0, 4) + "x", 3.0f);
  return true;
}

bool GameSession::buyCutmanHeal() {
  if (playerHp_ >= playerMaxHp_ || playerCash_ < 50) return false;
  playerCash_ -= 50;
  playerHp_ = std::min(playerMaxHp_, playerHp_ + 75.0f);
  pushToast("CUTMAN PATCH-UP: +75 HP (-$50)", 2.5f);
  return true;
}

void GameSession::updateIronPit(float dt, const GameInputFrame& input, PlayerController& player, const WorldData& world, AudioEngine* audio) {
  const glm::vec3 pPos = player.position();
  const bool nearPit = glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(world.fightPitPos.x, world.fightPitPos.z)) < 16.0f;
  const bool unarmed = weapons_[static_cast<size_t>(activeWeapon_)].isMelee;

  if (unarmed && nearPit && input.rematchPressed && !spectatorBout_.active) {
    const int nextTier = ironPit_.defeated ? (ironPit_.tier >= 5 ? 1 : ironPit_.tier + 1) : ironPit_.tier;
    spawnIronPitTier(nextTier, world);
    playerHp_ = playerMaxHp_;
    playerStamina_ = 100.0f;
    if (audio) audio->playPitBell(false);
    pushToast("IRON PIT TIER " + std::to_string(nextTier) + "/5: " + ironPit_.opponentName + "!", 3.0f);
  }

  auto tryStartMelee = [&](const std::string& clip, float stamCost) {
    if (!playerAttackClip_.empty() || playerStamina_ < stamCost) return;
    playerStamina_ = std::max(0.0f, playerStamina_ - stamCost);
    playerAttackClip_ = clip;
    playerAttackTimer_ = 0.0f;
    playerAttackHitDone_ = false;
    meleeCombatStanceTimer_ = 5.0f;
  };

  // Maintain active bare-knuckle boxing guard ONLY during active combat, blocking, or inside the Iron Pit ring
  bool nearbyHostile = false;
  if (unarmed && !inVehicle()) {
    for (const auto& n : npcs_) {
      if (!n.alive) continue;
      if ((n.isPolice && wantedStars_ > 0) || (n.isContractGuard && n.alerted)) {
        if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(n.pos.x, n.pos.z)) < 8.5f) {
          nearbyHostile = true;
          break;
        }
      }
    }
  }
  if (unarmed && ((nearPit && !ironPit_.defeated) || aiming_ || !playerAttackClip_.empty() || playerHitAnimTimer_ > 0.0f || nearbyHostile)) {
    meleeCombatStanceTimer_ = 4.5f;
  } else {
    meleeCombatStanceTimer_ = std::max(0.0f, meleeCombatStanceTimer_ - dt);
  }

  if (!inVehicle() && unarmed) {
    if (inClinch_) {
      clinchTimer_ = std::max(0.0f, clinchTimer_ - dt);
      if (clinchTimer_ <= 0.0f || ironPit_.defeated || glm::distance(pPos, ironPit_.pos) > 3.0f) {
        inClinch_ = false;
      }
    }
    if (input.dodgePressed && playerAttackClip_.empty() && playerDodgeTimer_ <= 0.0f && playerStamina_ >= 14.0f) {
      inClinch_ = false;
      playerStamina_ -= 14.0f;
      playerDodgeTimer_ = 0.52f;
      playerAttackClip_ = "dodge";
      playerAttackTimer_ = 0.0f;
      playerAttackHitDone_ = true;
    } else if (input.grapplePressed) {
      if (!inClinch_ && !ironPit_.defeated && glm::distance(pPos, ironPit_.pos) < 2.45f && playerStamina_ >= 10.0f) {
        inClinch_ = true;
        clinchTimer_ = 4.2f;
        playerStamina_ -= 10.0f;
        ironPit_.attackCooldown = std::max(ironPit_.attackCooldown, 0.9f);
        if (audio) audio->playSpatialImpact(ironPit_.pos, 0.55f);
        pushToast("CLINCH LOCKED! [Z] Body Slam | [U] Choke | [LMB] Knee", 2.5f);
      } else if (inClinch_ && playerStamina_ >= 18.0f) {
        inClinch_ = false;
        tryStartMelee("uppercut", 18.0f);
        if (!ironPit_.defeated && glm::distance(pPos, ironPit_.pos) < 2.65f) {
          ironPit_.hp = std::max(0.0f, ironPit_.hp - 48.0f);
          ironPit_.hitFlash = 1.0f;
          ironPit_.attackCooldown = std::max(ironPit_.attackCooldown, 1.35f);
          hitmarkerTimer_ = 0.24f;
          spawnSparks(ironPit_.pos + glm::vec3(0.0f, 0.45f, 0.0f), {0.0f, 1.0f, 0.0f}, {0.95f, 0.82f, 0.52f}, 10);
          if (audio) audio->playSpatialImpact(ironPit_.pos, 1.6f);
          pushToast("BODY SLAM!", 1.8f);
          if (ironPit_.hp <= 0.0f) {
            ironPit_.defeated = true;
            ironPit_.animClip = "knockdown";
            ironPit_.animTime = 0.0f;
            ironPit_.wins++;
            const int streakPct = std::min(60, ironPit_.winStreak * 15);
            ironPit_.winStreak++;
            const int purseWon = static_cast<int>(std::round(static_cast<float>(ironPit_.purse) * (1.0f + static_cast<float>(streakPct) / 100.0f)));
            playerCash_ += purseWon;
            if (audio) {
              audio->playPitBell(true);
              audio->playCrowdCheer(0.95f);
              audio->playCashChime();
            }
            pushToast("SLAM KNOCKOUT! +$" + std::to_string(purseWon), 4.2f);
          } else {
            ironPit_.animClip = "hit";
            ironPit_.animTime = 0.0f;
          }
        }
      }
    } else if (input.takedownShootPressed && playerStamina_ >= 16.0f) {
      const bool wasClinch = inClinch_;
      inClinch_ = false;
      tryStartMelee("kick", 16.0f);
      if (!ironPit_.defeated && glm::distance(pPos, ironPit_.pos) < 2.65f) {
        const float wrestleDmg = wasClinch ? 44.0f : 36.0f;
        ironPit_.hp = std::max(0.0f, ironPit_.hp - wrestleDmg);
        ironPit_.hitFlash = 1.0f;
        ironPit_.attackCooldown = std::max(ironPit_.attackCooldown, 1.25f);
        hitmarkerTimer_ = 0.22f;
        spawnSparks(ironPit_.pos + glm::vec3(0.0f, 0.55f, 0.0f), {0.0f, 1.0f, 0.0f}, {0.88f, 0.85f, 0.78f}, 8);
        if (audio) audio->playSpatialImpact(ironPit_.pos, 1.35f);
        pushToast(wasClinch ? "GUILLOTINE CHOKE!" : "DOUBLE-LEG TAKEDOWN!", 1.8f);
        if (ironPit_.hp <= 0.0f) {
          ironPit_.defeated = true;
          ironPit_.animClip = "knockdown";
          ironPit_.animTime = 0.0f;
          ironPit_.wins++;
          const int streakPct = std::min(60, ironPit_.winStreak * 15);
          ironPit_.winStreak++;
          const int purseWon = static_cast<int>(std::round(static_cast<float>(ironPit_.purse) * (1.0f + static_cast<float>(streakPct) / 100.0f)));
          playerCash_ += purseWon;
          if (audio) {
            audio->playPitBell(true);
            audio->playCrowdCheer(0.95f);
            audio->playCashChime();
          }
          pushToast((wasClinch ? "SUBMISSION! +$" : "TAKEDOWN KO! +$") + std::to_string(purseWon), 4.2f);
        } else {
          ironPit_.animClip = "hit";
          ironPit_.animTime = 0.0f;
        }
      }
    } else if (input.firePressed) {
      const char* seq[3] = {"jab", "cross", "hook"};
      tryStartMelee(inClinch_ ? "kick" : seq[comboStep_ % 3], 11.0f);
      ++comboStep_;
    } else if (input.uppercutPressed) {
      tryStartMelee("uppercut", 17.0f);
    } else if (input.kickPressed) {
      tryStartMelee("kick", 19.0f);
    }
  } else {
    inClinch_ = false;
  }

  if (!playerAttackClip_.empty()) {
    const float clipDur = (playerAttackClip_ == "uppercut" || playerAttackClip_ == "kick") ? 0.85f
                        : (playerAttackClip_ == "dodge") ? 0.52f : 0.58f;
    playerAttackTimer_ += dt;
    if (!playerAttackHitDone_ && playerAttackTimer_ >= clipDur * 0.36f) {
      playerAttackHitDone_ = true;
      const float dmg = (playerAttackClip_ == "uppercut" || playerAttackClip_ == "kick") ? 28.0f : 17.0f;
      const glm::vec3 fwd3 = player.forwardXZ();
      const glm::vec2 fwdXZ = glm::length(glm::vec2(fwd3.x, fwd3.z)) > 1e-4f
        ? glm::normalize(glm::vec2(fwd3.x, fwd3.z))
        : glm::vec2(0.0f, 1.0f);
      const auto inMeleeCone = [&](const glm::vec3& tgtPos, float maxReach) -> bool {
        if (std::abs(tgtPos.y - pPos.y) > 1.45f) return false;
        const glm::vec2 dXZ(tgtPos.x - pPos.x, tgtPos.z - pPos.z);
        const float d = glm::length(dXZ);
        if (d > maxReach) return false;
        if (d < 0.45f) return true;
        return glm::dot(dXZ / d, fwdXZ) >= 0.18f;
      };

      if (!ironPit_.defeated && inMeleeCone(ironPit_.pos, 2.35f)) {
        ironPit_.hp = std::max(0.0f, ironPit_.hp - dmg);
        ironPit_.hitFlash = 1.0f;
        hitmarkerTimer_ = 0.16f;
        spawnSparks(ironPit_.pos + glm::vec3(0.0f, 1.35f, 0.0f), {0.0f, 1.0f, 0.0f}, {1.0f, 0.85f, 0.4f}, 4);
        if (audio) audio->playSpatialImpact(ironPit_.pos, dmg / 20.0f);
        if (ironPit_.hp <= 0.0f) {
          ironPit_.defeated = true;
          ironPit_.animClip = "knockdown";
          ironPit_.animTime = 0.0f;
          ironPit_.wins++;
          const int streakPct = std::min(60, ironPit_.winStreak * 15);
          ironPit_.winStreak++;
          const int purseWon = static_cast<int>(std::round(static_cast<float>(ironPit_.purse) * (1.0f + static_cast<float>(streakPct) / 100.0f)));
          int betPayout = 0;
          if (ironPit_.betActive) {
            betPayout = static_cast<int>(std::round(static_cast<float>(ironPit_.betWager) * ironPit_.betOdds));
            ironPit_.betWins++;
            ironPit_.betProfit += (betPayout - ironPit_.betWager);
            ironPit_.betActive = false;
            ironPit_.betWager = 0;
          }
          playerCash_ += (purseWon + betPayout);
          if (audio) {
            audio->playPitBell(true);
            audio->playCrowdCheer(0.95f);
            audio->playCashChime();
          }
          pushToast("KNOCKOUT! +$" + std::to_string(purseWon + betPayout) + " - Press [R] for next tier!", 4.5f);
        } else {
          ironPit_.animClip = "hit";
          ironPit_.animTime = 0.0f;
        }
      } else {
        // Directional melee hits on Ironworks heavy punching bags + closest world NPC in forward punch cone
        impulseHeavyBagsNear(pPos + glm::vec3(0.0f, 1.25f, 0.0f), fwd3, 2.35f, dmg * 0.25f, audio);
        int bestNpc = -1;
        float bestDist = 2.25f;
        for (size_t ni = 0; ni < npcs_.size(); ++ni) {
          const auto& cand = npcs_[ni];
          if (!cand.alive || !inMeleeCone(cand.pos, bestDist)) continue;
          const float d = glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(cand.pos.x, cand.pos.z));
          if (d < bestDist) {
            bestDist = d;
            bestNpc = static_cast<int>(ni);
          }
        }
        if (bestNpc >= 0) {
          auto& npc = npcs_[static_cast<size_t>(bestNpc)];
          npc.hp -= dmg;
          npc.hitFlash = 1.0f;
          hitmarkerTimer_ = 0.16f;
          if (audio) audio->playImpact(0.9f);
          if (gymSparring_.active && npc.id == gymSparring_.opponentNpcId) {
            npc.hp = std::max(0.0f, npc.hp);
            npc.animClip = "hit";
            npc.animTime = 0.0f;
          } else {
            reportCrime(npc.isPolice ? CrimeKind::CopHit : CrimeKind::Assault, npc.pos, world, audio);
            if (npc.hp <= 0.0f) {
              npc.alive = false;
              npc.brawlingPlayer = false;
              npc.animClip = "knockdown";
              npc.animTime = 0.0f;
              playerCash_ += 55;
            } else {
              npc.animClip = "hit";
              npc.animTime = 0.0f;
              if (npc.role == EnemyRole::Civilian && !npc.isContractTarget) {
                // Hotheads & Tough locals fight back fiercely unless badly hurt; others panic and run!
                if (npc.personality == NpcPersonality::Hothead && npc.hp < npc.maxHp * 0.25f && ((npc.id & 1) == 0)) {
                  npc.brawlingPlayer = false;
                  npc.fleeing = true;
                  triggerNpcBark(npc, NpcReactionEvent::BrawlerRetreat, audio, true);
                } else if (npc.personality == NpcPersonality::Hothead || npc.personality == NpcPersonality::Tough) {
                  npc.brawlingPlayer = true;
                  npc.fleeing = false;
                  npc.attackCooldown = 0.55f;
                  triggerNpcBark(npc, NpcReactionEvent::PainReaction, audio, true);
                } else {
                  npc.brawlingPlayer = false;
                  npc.fleeing = true;
                  triggerNpcBark(npc, NpcReactionEvent::PainReaction, audio, true);
                }
              }
            }
          }
        }
      }
    }
    if (playerAttackTimer_ >= clipDur) playerAttackClip_.clear();
  }

  ironPit_.hitFlash = std::max(0.0f, ironPit_.hitFlash - dt * 4.0f);
  ironPit_.animTime += dt;
  if (!ironPit_.defeated) {
    const glm::vec3 toP = pPos - ironPit_.pos;
    const float dist = glm::length(glm::vec2(toP.x, toP.z));
    if (dist > 0.05f && nearPit) ironPit_.yawRad = std::atan2(toP.x, toP.z);

    const bool oppAttacking = (ironPit_.animClip == "jab" || ironPit_.animClip == "cross" ||
                               ironPit_.animClip == "hook" || ironPit_.animClip == "uppercut" ||
                               ironPit_.animClip == "kick");
    if (ironPit_.animClip == "hit" || ironPit_.animClip == "block" || oppAttacking) {
      const float dur = (ironPit_.animClip == "hit") ? 0.55f
                      : (ironPit_.animClip == "block") ? 0.65f
                      : (ironPit_.animClip == "uppercut" || ironPit_.animClip == "kick") ? 0.82f : 0.64f;
      if (oppAttacking && !ironPit_.hitApplied && ironPit_.animTime >= dur * 0.40f) {
        ironPit_.hitApplied = true;
        if (dist < 2.38f) {
          const float baseDmg = (ironPit_.animClip == "uppercut" || ironPit_.animClip == "kick") ? 17.0f : 12.0f;
          const float dmg = input.aimDown ? baseDmg * 0.28f : baseDmg;
          damagePlayer(dmg, world, player, audio);
        }
      }
      if (ironPit_.animTime >= dur) {
        ironPit_.animClip = "fight_idle";
        ironPit_.animTime = 0.0f;
      }
    } else if (nearPit && dist > 1.75f && dist < 9.5f) {
      const glm::vec2 dir = glm::normalize(glm::vec2(toP.x, toP.z));
      ironPit_.pos.x = std::clamp(ironPit_.pos.x + dir.x * 2.25f * dt, world.fightPitPos.x - 4.4f, world.fightPitPos.x + 4.4f);
      ironPit_.pos.z = std::clamp(ironPit_.pos.z + dir.y * 2.25f * dt, world.fightPitPos.z - 4.4f, world.fightPitPos.z + 4.4f);
      ironPit_.animClip = "Walk";
    } else {
      ironPit_.animClip = "fight_idle";
    }

    if (nearPit && dist <= 2.2f && ironPit_.animClip != "hit" && !oppAttacking && ironPit_.animClip != "block") {
      ironPit_.attackCooldown -= dt;
      if (ironPit_.attackCooldown <= 0.0f) {
        rng_ = rng_ * 1664525u + 1013904223u;
        if ((rng_ % 6) == 0 && ironPit_.tier >= 2) {
          ironPit_.animClip = "block";
        } else {
          static const char* kBossMoves[5] = {"jab", "cross", "hook", "uppercut", "kick"};
          const int maxMoves = std::min(5, 2 + ironPit_.tier);
          ironPit_.animClip = kBossMoves[(rng_ >> 4) % maxMoves];
        }
        ironPit_.animTime = 0.0f;
        ironPit_.hitApplied = false;
        ironPit_.attackCooldown = std::max(0.65f, 1.9f - 0.24f * static_cast<float>(ironPit_.tier));
      }
    }
  }
}

void GameSession::updateSpectatorBout(float dt, const WorldData& world, AudioEngine* audio) {
  if (!spectatorBout_.active) return;
  spectatorBout_.elapsed += dt;

  auto stepFighter = [&](SpectatorFighterState& self, SpectatorFighterState& opp, int corner) {
    self.hitFlash = std::max(0.0f, self.hitFlash - dt * 4.0f);
    self.animTime += dt;
    if (self.downed || spectatorBout_.winnerCorner >= 0) return;

    const glm::vec3 toOpp = opp.pos - self.pos;
    const float dist = glm::length(glm::vec2(toOpp.x, toOpp.z));
    if (dist > 0.05f) self.yawRad = std::atan2(toOpp.x, toOpp.z);

    const auto& def = pitRoster_[static_cast<size_t>(self.fighterIdx)];
    if (self.animClip == "jab" || self.animClip == "cross" || self.animClip == "hook" || self.animClip == "uppercut" || self.animClip == "kick") {
      const float dur = (self.animClip == "uppercut" || self.animClip == "kick") ? 0.80f : 0.56f;
      if (!self.hitApplied && self.animTime >= dur * 0.38f) {
        self.hitApplied = true;
        if (dist < 2.25f) {
          const float baseDmg = (self.animClip == "uppercut" || self.animClip == "kick") ? 22.0f : 14.0f;
          const float dmg = baseDmg * def.power;
          opp.hp = std::max(0.0f, opp.hp - dmg);
          opp.hitFlash = 1.0f;
          spawnSparks(opp.pos + glm::vec3(0.0f, 1.35f, 0.0f), {0.0f, 1.0f, 0.0f}, {1.0f, 0.82f, 0.35f}, 4);
          if (audio) audio->playSpatialImpact(opp.pos, 0.9f);
          if (opp.hp <= 0.0f) {
            opp.downed = true;
            opp.animClip = "knockdown";
            opp.animTime = 0.0f;
            spectatorBout_.winnerCorner = corner;
            spectatorBout_.endBannerTimer = 3.2f;
            if (audio) {
              audio->playPitBell(true);
              audio->playCrowdCheer(1.0f);
            }
          } else {
            opp.animClip = "hit";
            opp.animTime = 0.0f;
          }
        }
      }
      if (self.animTime >= dur) {
        self.animClip = "fight_idle";
        self.animTime = 0.0f;
      }
    } else if (self.animClip == "hit") {
      if (self.animTime >= 0.45f) {
        self.animClip = "fight_idle";
        self.animTime = 0.0f;
      }
    } else if (dist > 1.72f) {
      const glm::vec2 dir = glm::normalize(glm::vec2(toOpp.x, toOpp.z));
      self.pos.x = std::clamp(self.pos.x + dir.x * (2.5f * def.speed) * dt, world.fightPitPos.x - 4.4f, world.fightPitPos.x + 4.4f);
      self.pos.z = std::clamp(self.pos.z + dir.y * (2.5f * def.speed) * dt, world.fightPitPos.z - 4.4f, world.fightPitPos.z + 4.4f);
      self.animClip = "Walk";
    } else {
      self.animClip = "fight_idle";
      self.attackCooldown -= dt * def.speed;
      if (self.attackCooldown <= 0.0f) {
        rng_ = rng_ * 1664525u + 1013904223u;
        static const char* kMoves[5] = {"jab", "cross", "hook", "uppercut", "kick"};
        self.animClip = kMoves[rng_ % 5];
        self.animTime = 0.0f;
        self.hitApplied = false;
        self.attackCooldown = 0.72f + static_cast<float>((rng_ >> 8) % 40) * 0.015f;
      }
    }
  };

  stepFighter(spectatorBout_.red, spectatorBout_.blue, 0);
  stepFighter(spectatorBout_.blue, spectatorBout_.red, 1);

  if (spectatorBout_.winnerCorner >= 0) {
    spectatorBout_.endBannerTimer -= dt;
    if (spectatorBout_.endBannerTimer <= 0.0f) {
      auto& match = pitCard_[static_cast<size_t>(spectatorBout_.matchIdx)];
      match.settled = true;
      const bool wonBet = (spectatorBout_.betWager > 0 && spectatorBout_.betCorner == spectatorBout_.winnerCorner);
      int payout = 0;
      if (wonBet) {
        const float odds = (spectatorBout_.winnerCorner == 0) ? match.redOdds : match.blueOdds;
        payout = static_cast<int>(std::round(static_cast<float>(spectatorBout_.betWager) * odds));
        if (spectatorBout_.quickKoProp && spectatorBout_.elapsed <= 22.0f) {
          payout = static_cast<int>(std::round(static_cast<float>(payout) * 1.45f));
        }
        playerCash_ += payout;
        ironPit_.betWins++;
        ironPit_.betProfit += (payout - spectatorBout_.betWager);
        if (audio) audio->playCashChime();
        pushToast("BOOKIE PAYOUT! Won $" + std::to_string(payout) + " on cage bout!", 4.5f);
      } else if (spectatorBout_.betWager > 0) {
        ironPit_.betProfit -= spectatorBout_.betWager;
        pushToast("Cage bout settled - ticket lost (-$" + std::to_string(spectatorBout_.betWager) + ").", 3.5f);
      }
      spectatorBout_.active = false;
      bool allSettled = true;
      for (const auto& m : pitCard_) if (!m.settled) allSettled = false;
      if (allSettled) refreshFightCard();
    }
  }
}

void GameSession::updateActivitiesAndShops(float dt, const GameInputFrame& input, PlayerController& player, const WorldData& world, AudioEngine* audio) {
  const glm::vec3 pPos = player.position();
  contextPrompt_.clear();

  // Street Race checkpoint progression
  if (activeRaceIdx_ >= 0 && activeRaceIdx_ < static_cast<int>(races_.size())) {
    raceElapsed_ += dt;
    auto& race = races_[static_cast<size_t>(activeRaceIdx_)];
    if (raceCheckpointIdx_ < static_cast<int>(race.checkpoints.size())) {
      const glm::vec3 cp = race.checkpoints[static_cast<size_t>(raceCheckpointIdx_)];
      setGpsWaypoint(cp, race.name + " CP " + std::to_string(raceCheckpointIdx_ + 1));
      if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(cp.x, cp.z)) < 12.0f) {
        raceCheckpointIdx_++;
        if (audio) audio->playCashChime();
        if (raceCheckpointIdx_ >= static_cast<int>(race.checkpoints.size())) {
          // Compute place based on rivals
          int place = 1;
          for (const auto& v : vehicles_) {
            if (v.isRacer && v.racerCheckpoint >= static_cast<int>(race.checkpoints.size())) ++place;
          }
          const int reward = (place == 1) ? race.rewardFirst : (place == 2 ? race.rewardFirst / 2 : race.rewardFirst / 4);
          race.won = race.won || (place == 1);
          playerCash_ += reward;
          pushToast("RACE FINISHED #" + std::to_string(place) + "! +$" + std::to_string(reward), 5.0f);
          cancelRace();
        }
      }
    }
  }

  // Clear custom GPS waypoint on arrival (when not tracking an active contract or street race)
  if (hasWaypoint_ && activeRaceIdx_ < 0 && activeContractIdx_ < 0) {
    if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(waypointPos_.x, waypointPos_.z)) < 13.0f) {
      hasWaypoint_ = false;
    }
  }

  // Vehicle entry prompt when on foot
  if (!inVehicle()) {
    for (const auto& v : vehicles_) {
      if (!v.isRacer && !v.destroyed && glm::distance(pPos, v.pos) < 4.5f) {
        contextPrompt_ = std::string("[F / G] Enter ") + vehicleSpec(v.kind).displayName;
        break;
      }
    }
  }

  // Luxury Auto Dealership Showroom (56, -118)
  if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(56.0f, -118.0f)) < 8.5f) {
    contextPrompt_ = "[B] Valet Deliver Golf R (Free)  |  [P] Browse Luxury Dealership Catalog";
    if (input.actionPressed) {
      spawnPersonalVehicle(VehicleModelKind::Golf, selectedPaintIdx_, player, world, audio, false);
    }
  }

  // Shops, Westgate Customs Garages, Open-World Armories & Clothing Boutiques
  for (auto& s : shops_) {
    s.robCooldown = std::max(0.0f, s.robCooldown - dt);
    const float interactDist = (s.kind == ShopKind::Armory || s.kind == ShopKind::Boutique) ? 4.4f : 8.5f;
    if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(s.pos.x, s.pos.z)) < interactDist) {
      if (s.kind == ShopKind::Armory) {
        if (!inVehicle()) {
          contextPrompt_ = "[B] Use " + s.name + " (Buy Weapons & Customize 3D Attachments)";
          if (input.actionPressed) {
            setGunsmithOpen(true);
            setGunsmithSlot(activeWeapon_ > 0 ? activeWeapon_ : 2);
            if (audio) audio->playCashChime();
          }
          break;
        }
      } else if (s.kind == ShopKind::Boutique) {
        if (!inVehicle()) {
          contextPrompt_ = "[B] Enter " + s.name + " (Try Outfits & Tailored Gear)";
          if (input.actionPressed) {
            setWardrobeOpen(true);
            if (audio) audio->playFootstep(0.45f, false);
          }
          break;
        }
      } else if (s.isGarage) {
        contextPrompt_ = "[B] Enter Westgate Customs 3D Studio (Repair, Paint, Chrome & Stage Tuning)  |  [H] Quick Tune";
        if (input.actionPressed) {
          setGarageOpen(true, &player, &world, audio);
          if (audio) audio->playCashChime();
        } else if (input.secondaryAction && inVehicle()) {
          upgradeCurrentVehicleStage(audio);
        }
        break;
      } else if (s.kind == ShopKind::Mart) {
        contextPrompt_ = "[B] Buy Medkit+Armor ($150)  |  [H] Rob Register";
        if (input.actionPressed) {
          buyArmorAndMedkit(audio);
        } else if (input.secondaryAction && s.robCooldown <= 0.0f) {
          s.robCooldown = 45.0f;
          playerCash_ += 350;
          recordBankEntry(350, "24/7 Register Hold-Up");
          if (audio) audio->playCashChime();
          reportCrime(CrimeKind::Robbery, s.pos, world, audio);
          pushToast("ROBBERY +$350! Police alerted!", 3.5f);
        }
        break;
      }
    }
  }

  const float pitCenterDist = glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(world.fightPitPos.x, world.fightPitPos.z));
  if (pitCenterDist < 16.0f && !inVehicle()) {
    if (input.actionPressed && contextPrompt_.empty()) {
      setBookieOpen(true);
    }
    if (contextPrompt_.empty()) {
      contextPrompt_ = inClinch_
        ? "[Z] Body Slam | [U] Guillotine Choke | [LMB] Clinch Knee | [X] Break"
        : "[B] Viktor's Bookie & Fight Card | [LMB] Punch | [Z] Clinch | [U] Takedown | [Q/E] Uppercut/Kick | [X] Dodge";
    }
  }
}

void GameSession::syncPhysicsColliders(PhysicsWorld& physics) const {
  std::vector<KinematicVehicleColliderDesc> vehDescs;
  vehDescs.reserve(vehicles_.size());
  for (const auto& v : vehicles_) {
    const VehicleSpec& sp = vehicleSpec(v.kind);
    vehDescs.push_back(buildVehicleColliderDesc(v, sp));
  }
  physics.syncVehicles(vehDescs);

  std::vector<DestructibleObstacleDesc> obsDescs;
  obsDescs.reserve(explosiveProps_.size() + fireHydrants_.size() + sabotageNodes_.size());
  for (size_t i = 0; i < explosiveProps_.size(); ++i) {
    const auto& ep = explosiveProps_[i];
    DestructibleObstacleDesc d{};
    d.id = 10000u + static_cast<uint32_t>(i);
    d.active = !ep.exploded;
    d.isCylinder = false;
    d.position = ep.pos;
    d.yawRad = ep.yawRad;
    // Exact measured GLB bounds: fuel_tank.glb = (1.65, 2.21, 1.57), gas_can.glb = (0.55, 0.72, 0.18)
    d.halfExtents = (ep.kind == DynamicGlbPropKind::FuelTank)
      ? glm::vec3(0.80f, 1.08f, 0.76f)
      : glm::vec3(0.27f, 0.36f, 0.14f);
    obsDescs.push_back(d);
  }
  for (size_t i = 0; i < fireHydrants_.size(); ++i) {
    const auto& fh = fireHydrants_[i];
    DestructibleObstacleDesc d{};
    d.id = 20000u + static_cast<uint32_t>(i);
    d.active = fh.intact;
    d.isCylinder = true;
    d.position = fh.pos;
    d.halfExtents = glm::vec3(0.25f, 0.39f, 0.25f);
    obsDescs.push_back(d);
  }
  for (size_t i = 0; i < sabotageNodes_.size(); ++i) {
    const auto& sb = sabotageNodes_[i];
    DestructibleObstacleDesc d{};
    d.id = 30000u + static_cast<uint32_t>(i);
    d.active = !sb.triggered;
    d.isCylinder = false;
    d.position = sb.pos;
    d.halfExtents = glm::vec3(0.42f, 0.85f, 0.42f);
    obsDescs.push_back(d);
  }
  physics.syncDestructibleObstacles(obsDescs);
}

void GameSession::resolveCharacterAndVehicleSeparation(
  float dt,
  PlayerController& player,
  PhysicsWorld& physics,
  const WorldData& world,
  AudioEngine* audio
) {
  (void)dt;
  // 1. Keep walking/fleeing NPCs smoothly outside parked & moving vehicle OBBs (no ghosting through cars!)
  const glm::vec3 pBase = player.position();
  for (auto& npc : npcs_) {
    if (!npc.alive || npc.id == carriedNpcId_) continue;
    if (glm::distance(glm::vec2(npc.pos.x, npc.pos.z), glm::vec2(pBase.x, pBase.z)) > 85.0f) continue;
    for (const auto& v : vehicles_) {
      if (std::abs(npc.pos.y - v.pos.y) > 1.85f) continue;
      const VehicleSpec& sp = vehicleSpec(v.kind);
      const glm::vec2 hwl = vehicleFootprintHalfWL(v, sp);
      glm::vec2 pushDir(0.0f, 1.0f);
      const float sd = signedDistPointToObb2D({npc.pos.x, npc.pos.z}, {v.pos.x, v.pos.z}, v.yawRad, hwl.x, hwl.y, pushDir);
      constexpr float kNpcRadius = 0.32f;
      if (sd < kNpcRadius) {
        const float pushAmt = kNpcRadius - sd;
        npc.pos.x += pushDir.x * pushAmt;
        npc.pos.z += pushDir.y * pushAmt;
      }
    }
  }

  // 2. On-foot Player capsule separation from living NPCs, Iron Pit fighter, and moving AI vehicle bumpers
  if (inVehicle() || anyStudioModalOpen() || gymWorkout_.active || parachute_.freefalling || parachute_.deployed) {
    return;
  }
  if (!physics.isCharacterGrounded()) return;

  glm::vec3 pPos = player.position();
  glm::vec2 totalPushXZ(0.0f);

  // Moving AI vehicle -> pedestrian player bumper pushback (never triggers when standing ON a hood/roof!)
  for (const auto& v : vehicles_) {
    if (v.occupiedByPlayer) continue;
    if (pPos.y > v.pos.y + 0.48f || pPos.y < v.pos.y - 1.4f) continue;
    const VehicleSpec& sp = vehicleSpec(v.kind);
    const glm::vec2 hwl = vehicleFootprintHalfWL(v, sp);
    glm::vec2 pushDir(0.0f, 1.0f);
    const float sd = signedDistPointToObb2D({pPos.x, pPos.z}, {v.pos.x, v.pos.z}, v.yawRad, hwl.x, hwl.y, pushDir);
    constexpr float kPlayerRadius = 0.36f;
    if (sd < kPlayerRadius) {
      totalPushXZ += pushDir * (kPlayerRadius - sd + 0.04f);
      if (std::abs(v.speed) > 4.5f && playerHitAnimTimer_ <= 0.0f) {
        playerHitAnimTimer_ = 0.45f;
        damagePlayer(std::min(24.0f, (std::abs(v.speed) - 3.5f) * 2.2f), world, player, audio);
      }
    }
  }

  // Player <-> Living NPC capsule separation
  for (auto& npc : npcs_) {
    if (!npc.alive || npc.id == carriedNpcId_) continue;
    if (std::abs(npc.pos.y - pPos.y) > 1.45f) continue;
    const glm::vec2 diff(pPos.x - npc.pos.x, pPos.z - npc.pos.z);
    const float dSq = glm::dot(diff, diff);
    constexpr float kMinCharSep = 0.66f;
    if (dSq < kMinCharSep * kMinCharSep) {
      const float d = std::sqrt(std::max(1e-6f, dSq));
      const glm::vec2 dir = (d > 1e-3f) ? (diff / d) : glm::vec2(std::sin(player.yaw()), std::cos(player.yaw()));
      const float overlap = kMinCharSep - d;
      const bool movableNpc = (npc.walkSpeed > 0.05f || npc.isPolice || npc.isContractGuard);
      const float playerShare = movableNpc ? 0.55f : 0.90f;
      totalPushXZ += dir * (overlap * playerShare);
      if (movableNpc) {
        npc.pos.x -= dir.x * (overlap * (1.0f - playerShare));
        npc.pos.z -= dir.y * (overlap * (1.0f - playerShare));
      }
    }
  }

  // Player <-> Active Iron Pit Fighter capsule separation
  if (!ironPit_.defeated && std::abs(ironPit_.pos.y - pPos.y) < 1.45f) {
    const glm::vec2 diff(pPos.x - ironPit_.pos.x, pPos.z - ironPit_.pos.z);
    const float dSq = glm::dot(diff, diff);
    constexpr float kMinPitSep = 0.70f;
    if (dSq < kMinPitSep * kMinPitSep) {
      const float d = std::sqrt(std::max(1e-6f, dSq));
      const glm::vec2 dir = (d > 1e-3f) ? (diff / d) : glm::vec2(0.0f, -1.0f);
      const float overlap = kMinPitSep - d;
      totalPushXZ += dir * (overlap * 0.65f);
      ironPit_.pos.x -= dir.x * (overlap * 0.35f);
      ironPit_.pos.z -= dir.y * (overlap * 0.35f);
    }
  }

  const float pushLen = glm::length(totalPushXZ);
  if (pushLen > 0.002f) {
    if (pushLen > 0.85f) totalPushXZ *= (0.85f / pushLen);
    // Avoid pushing player into a static wall
    const glm::vec3 pushDir3(totalPushXZ.x / std::max(1e-4f, glm::length(totalPushXZ)), 0.0f, totalPushXZ.y / std::max(1e-4f, glm::length(totalPushXZ)));
    if (!physics.raycastStatic(pPos + glm::vec3(0.0f, 0.85f, 0.0f), pushDir3, glm::length(totalPushXZ) + 0.38f).hit) {
      pPos.x += totalPushXZ.x;
      pPos.z += totalPushXZ.y;
      physics.setCharacterPosition(pPos);
    }
  }
}

void GameSession::update(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio) {
  physics_ = &physics;
  hudPlayerPos_ = player.position();
  respawnFadeTimer_ = std::max(0.0f, respawnFadeTimer_ - dt);
  syncPhysicsColliders(physics);

  // Dramatic Death Sequence (`K.I.A.` / `WASTED`): slow-motion world + low orbit camera until respawn/retry!
  if (playerDead_) {
    playerDeathTimer_ += dt;
    const float slowDt = dt * 0.25f;
    animClock_ += slowDt;
    toastTimer_ = std::max(0.0f, toastTimer_ - dt);
    commsTimer_ = std::max(0.0f, commsTimer_ - dt);
    muzzleFlashTimer_ = std::max(0.0f, muzzleFlashTimer_ - dt);
    lastCamFocus_ = cameraPosition(player);
    vfx_.update(slowDt);
    GameInputFrame zeroIn{};
    updateTrafficAndVehicles(slowDt, zeroIn, player, physics, world, nullptr);
    if (audio) audio->setEngineState(false, 0.0f);
    if (playerDeathTimer_ >= 0.85f) {
      if (diedDuringMission_ && input.reloadPressed) {
        retryMissionFromDeath(player, physics, world, audio);
      } else if (input.moveInput.jump || input.actionPressed || input.interactPressed) {
        respawnAtHospital(player, physics, world, audio);
      }
    }
    return;
  }

  animClock_ += dt;
  sirenCooldown_ = std::max(0.0f, sirenCooldown_ - dt);
  playerHitFlash_ = std::max(0.0f, playerHitFlash_ - dt * 4.0f);
  playerDodgeTimer_ = std::max(0.0f, playerDodgeTimer_ - dt);
  playerHitAnimTimer_ = std::max(0.0f, playerHitAnimTimer_ - dt);
  takedownCooldown_ = std::max(0.0f, takedownCooldown_ - dt);
  recoilImpulse_ = std::max(0.0f, recoilImpulse_ - dt * 6.5f);
  hitmarkerTimer_ = std::max(0.0f, hitmarkerTimer_ - dt);
  toastTimer_ = std::max(0.0f, toastTimer_ - dt);
  commsTimer_ = std::max(0.0f, commsTimer_ - dt);
  commsCooldown_ = std::max(0.0f, commsCooldown_ - dt);
  streetBarkTimer_ = std::max(0.0f, streetBarkTimer_ - dt);
  globalAmbientBarkCooldown_ = std::max(0.0f, globalAmbientBarkCooldown_ - dt);
  playerHornPulseTimer_ = std::max(0.0f, playerHornPulseTimer_ - dt);
  playerCrashPulseTimer_ = std::max(0.0f, playerCrashPulseTimer_ - dt);
  fireCooldown_ = std::max(0.0f, fireCooldown_ - dt);
  muzzleFlashTimer_ = std::max(0.0f, muzzleFlashTimer_ - dt);
  lastCamFocus_ = cameraPosition(player);
  gunsmithCachedAnchor_ = gunsmithAnchorPos(player);

  // Sync foot stride clock with real ground velocity & clip cycle duration to prevent foot skate
  const float spd = player.speed();
  if (spd > 0.35f) {
    const float rate = player.sprinting() ? (spd / 5.30f) * 0.733f : (spd / 2.90f) * 1.20f;
    playerLocomotionClock_ += dt * std::clamp(rate, 0.65f, 1.95f);
  } else {
    playerLocomotionClock_ += dt;
  }

  if (autoAdvanceTime_) {
    timeOfDayHours_ = std::fmod(timeOfDayHours_ + dt * 0.015f, 24.0f);
  }

  // Dynamic weather transitions (rain streaks, wet asphalt sheen, snow accumulation, lightning & thunder)
  const float targetRain = (weatherPreset_ == WeatherPreset::Rain) ? 0.68f
                         : (weatherPreset_ == WeatherPreset::Thunderstorm) ? 1.0f : 0.0f;
  rainIntensity_ += (targetRain - rainIntensity_) * std::min(1.0f, dt * 1.4f);
  const float targetSnow = (weatherPreset_ == WeatherPreset::Snow) ? 0.92f : 0.0f;
  snowIntensity_ += (targetSnow - snowIntensity_) * std::min(1.0f, dt * 1.15f);
  const float targetSnowCover = (weatherPreset_ == WeatherPreset::Snow) ? 0.94f : 0.0f;
  snowCover_ += (targetSnowCover - snowCover_) * std::min(1.0f, dt * (targetSnowCover > snowCover_ ? 0.45f : 0.28f));
  const float targetWet = (weatherPreset_ == WeatherPreset::Rain || weatherPreset_ == WeatherPreset::Thunderstorm) ? 1.0f
                        : (weatherPreset_ == WeatherPreset::Overcast) ? 0.35f : 0.0f;
  wetness_ += (targetWet - wetness_) * std::min(1.0f, dt * 0.35f);
  lightningFlash_ = std::max(0.0f, lightningFlash_ - dt * 3.8f);
  if (weatherPreset_ == WeatherPreset::Thunderstorm) {
    thunderCooldown_ -= dt;
    if (thunderCooldown_ <= 0.0f) {
      rng_ = rng_ * 1664525u + 1013904223u;
      thunderCooldown_ = 5.5f + static_cast<float>(rng_ % 700) * 0.01f;
      lightningFlash_ = 1.0f;
      if (audio) audio->playThunderclap(0.95f);
    }
  }

  // Feed world-space precipitation (Rain Streaks, Puddle Ripples, Swirling Snowflakes) with overhead roof shelter test
  {
    const glm::vec3 camRef = inVehicle() && currentVehicle() ? currentVehicle()->pos : player.position();
    const RaycastHit roofCheck = physics.raycastStatic(camRef + glm::vec3(0.0f, 1.85f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), 14.0f);
    const bool sheltered = roofCheck.hit && roofCheck.distance < 12.5f;
    const float windX = (weatherPreset_ == WeatherPreset::Thunderstorm) ? 1.35f
                      : (weatherPreset_ == WeatherPreset::Snow) ? (0.65f + 0.35f * std::sin(animClock_ * 0.35f)) : 0.48f;
    const float nearGroundY = world.heightfield.sampleHeight(camRef.x, camRef.z);
    vfx_.setPrecipitationState(rainIntensity_, snowIntensity_, windX, animClock_, nearGroundY, sheltered);
  }

  // First-person cockpit mouse head-look when driving/flying in Cockpit View (driveCamMode_ == 2)
  if (inVehicle() && driveCamMode_ == 2 && !anyStudioModalOpen()) {
    const float dx = input.moveInput.lookDeltaX;
    const float dy = input.moveInput.lookDeltaY;
    if (std::abs(dx) > 0.001f || std::abs(dy) > 0.001f) {
      cockpitLookYawRad_ = std::clamp(cockpitLookYawRad_ - dx * 0.0028f, -1.36f, 1.36f);
      cockpitLookPitchRad_ = std::clamp(cockpitLookPitchRad_ - dy * 0.0024f, -0.62f, 0.58f);
      cockpitLookIdleTimer_ = 0.0f;
    } else {
      cockpitLookIdleTimer_ += dt;
      if (const auto* cv = currentVehicle(); cv && std::abs(cv->speed) > 3.5f && cockpitLookIdleTimer_ > 1.15f) {
        cockpitLookYawRad_ *= (1.0f - std::min(1.0f, dt * 2.2f));
        cockpitLookPitchRad_ *= (1.0f - std::min(1.0f, dt * 2.2f));
      }
    }
  } else {
    cockpitLookYawRad_ = 0.0f;
    cockpitLookPitchRad_ = 0.0f;
  }

  // Update 3D spatial audio listener + multi-harmonic vehicle RPM, tire squeal, blinker relay & weather beds
  if (audio) {
    audio->setListener(player.position() + glm::vec3(0.0f, 1.5f, 0.0f), player.yaw());
    const float windBed = (weatherPreset_ == WeatherPreset::Thunderstorm) ? 0.92f
                        : (weatherPreset_ == WeatherPreset::Snow) ? 0.58f
                        : (weatherPreset_ == WeatherPreset::Rain) ? 0.36f
                        : (weatherPreset_ == WeatherPreset::Overcast) ? 0.16f : 0.0f;
    audio->setWeatherAudioState(rainIntensity_, windBed);

    if (const auto* veh = currentVehicle()) {
      const auto& vsp = vehicleSpec(veh->kind);
      const float spdRatio = std::clamp(std::abs(veh->speed) / std::max(1.0f, veh->maxSpeed), 0.0f, 1.2f);
      const float rpmRatio = (veh->isAircraft || veh->isBoat)
        ? (veh->isAircraft ? std::max(0.25f, veh->rotorRpm01) : spdRatio)
        : std::clamp((veh->rpm - vsp.idleRpm) / std::max(500.0f, vsp.redlineRpm - vsp.idleRpm), 0.0f, 1.05f);
      int cylArchetype = 0; // I4
      if (vsp.isFixedWing) cylArchetype = 5;
      else if (veh->isAircraft) cylArchetype = 4;
      else if (veh->isBoat) cylArchetype = 3;
      else if (veh->kind == VehicleModelKind::Ferrari || veh->kind == VehicleModelKind::R8 || veh->kind == VehicleModelKind::Audi) cylArchetype = 2; // Exotic V10
      else if (veh->kind == VehicleModelKind::Mustang || veh->kind == VehicleModelKind::Challenger || veh->kind == VehicleModelKind::Offroad ||
               veh->kind == VehicleModelKind::Mercedes || veh->kind == VehicleModelKind::Semi || veh->kind == VehicleModelKind::Kraz ||
               veh->kind == VehicleModelKind::PoliceCruiser || veh->kind == VehicleModelKind::Firetruck) cylArchetype = 1; // V8
      const float throt01 = std::clamp(std::abs(input.moveInput.moveForward), 0.0f, 1.0f);
      const float squeal01 = (!veh->isAircraft && !veh->isBoat && !veh->airborne)
        ? std::clamp((veh->slipIntensity - 0.18f) * 1.35f, 0.0f, 1.0f) * (1.0f - snowCover_ * 0.65f)
        : 0.0f;
      audio->setVehicleAudioState(!veh->destroyed, rpmRatio, throt01, spdRatio, squeal01, cylArchetype);

      if (!veh->isAircraft && !veh->isBoat && veh->gear > prevAudioGear_ && veh->gear >= 2 && throt01 > 0.45f) {
        audio->playGearShiftPop();
      }
      prevAudioGear_ = veh->gear;

      if (leftTurnSignal_ || rightTurnSignal_) {
        const bool tickPhase = std::fmod(animClock_ * 1.9f, 1.0f) < 0.52f;
        if (tickPhase != prevBlinkerTickPhase_) {
          prevBlinkerTickPhase_ = tickPhase;
          audio->playTurnSignalTick(tickPhase);
        }
      }
    } else {
      audio->setVehicleAudioState(false, 0.0f, 0.0f, 0.0f, 0.0f, 0);
      prevAudioGear_ = 1;
    }
  }

  // Expire bullet tracers & integrate spark particles
  for (auto& tr : tracers_) tr.ttl -= dt;
  tracers_.erase(std::remove_if(tracers_.begin(), tracers_.end(), [](const BulletTracer& t) { return t.ttl <= 0.0f; }), tracers_.end());

  for (auto& sp : sparks_) {
    sp.pos += sp.vel * dt;
    sp.vel.y -= 16.0f * dt;
    sp.ttl -= dt;
  }
  sparks_.erase(std::remove_if(sparks_.begin(), sparks_.end(), [](const SparkParticle& s) { return s.ttl <= 0.0f; }), sparks_.end());

  // Weapon selection 0..5
  if (input.selectWeaponSlot >= 0 && input.selectWeaponSlot < static_cast<int>(weapons_.size())) {
    if (weapons_[static_cast<size_t>(input.selectWeaponSlot)].unlocked) {
      activeWeapon_ = input.selectWeaponSlot;
      reloadTimer_ = 0.0f;
    } else {
      pushToast(weapons_[static_cast<size_t>(input.selectWeaponSlot)].name + " locked - buy in Phone [P] -> Gun Runner!", 2.5f);
    }
  }

  aiming_ = input.aimDown && !inVehicle() && !anyStudioModalOpen() && !binocularsOpen_;
  const float targetAds = (aiming_ && reloadTimer_ <= 0.0f && !weapons_[static_cast<size_t>(activeWeapon_)].isMelee) ? 1.0f : 0.0f;
  adsBlend_ += (targetAds - adsBlend_) * std::min(1.0f, dt * 13.5f);
  if (gunsmithOpen_ && gunsmithAutoRotate_) {
    gunsmithYaw_ += dt * 0.55f;
  }
  if (garageOpen_ && garageAutoRotate_) {
    garageYaw_ += dt * 0.38f;
  }
  if (inVehicle() || player.sprinting() || anyStudioModalOpen()) {
    leanSide_ = 0;
  }
  leanAmount_ += (static_cast<float>(leanSide_) - leanAmount_) * std::min(1.0f, dt * 11.0f);
  if (!inVehicle()) {
    leftTurnSignal_ = false;
    rightTurnSignal_ = false;
  }

  // Reloading + 3-stage mechanical reload foley (mag release -> mag seat -> slide/bolt rack)
  auto& activeW = weapons_[static_cast<size_t>(activeWeapon_)];
  if (!activeW.isMelee && input.reloadPressed && reloadTimer_ <= 0.0f && activeW.magAmmo < activeW.magSize && activeW.reserveAmmo > 0) {
    reloadTimer_ = activeW.reloadTime;
    reloadFoleyStage_ = 0;
  }
  if (reloadTimer_ > 0.0f) {
    reloadTimer_ -= dt;
    const float prog = 1.0f - std::clamp(reloadTimer_ / std::max(0.1f, activeW.reloadTime), 0.0f, 1.0f);
    if (audio) {
      if (reloadFoleyStage_ == 0 && prog >= 0.14f) {
        reloadFoleyStage_ = 1;
        audio->playReloadStage(0);
      } else if (reloadFoleyStage_ == 1 && prog >= 0.52f) {
        reloadFoleyStage_ = 2;
        audio->playReloadStage(1);
      } else if (reloadFoleyStage_ == 2 && prog >= 0.82f) {
        reloadFoleyStage_ = 3;
        audio->playReloadStage(2);
      }
    }
    if (reloadTimer_ <= 0.0f) {
      reloadTimer_ = 0.0f;
      reloadFoleyStage_ = 0;
      const int need = activeW.magSize - activeW.magAmmo;
      const int take = std::min(need, activeW.reserveAmmo);
      activeW.magAmmo += take;
      activeW.reserveAmmo -= take;
    }
  }

  // Movement: on foot vs inside vehicle (freeze movement while at Open-World Gunsmith, Wardrobe, Garage, Bookie or Gym Station)
  if (!inVehicle()) {
    PlayerInputState footMove = (anyStudioModalOpen() || gymWorkout_.active) ? PlayerInputState{} : input.moveInput;
    if (gymWorkout_.active) {
      footMove.lookDeltaX = input.moveInput.lookDeltaX;
      footMove.lookDeltaY = input.moveInput.lookDeltaY;
    }
    if (isCarryingBody()) {
      footMove.moveForward *= 0.78f;
      footMove.moveRight *= 0.78f;
      footMove.sprint = false;
    }
    player.update(dt, footMove);
    if (player.steppedThisFrame() && audio) {
      const bool inWater = player.position().y < 0.25f;
      audio->playFootstep(player.stepIntensity(), inWater, snowCover_ > 0.35f);
    }
    const bool blocking = aiming_ && activeW.isMelee;
    if (playerAttackClip_.empty()) {
      playerStamina_ = std::min(100.0f, playerStamina_ + (blocking ? 10.0f : 22.0f) * dt);
    }
    if (!activeW.isMelee && !isCarryingBody() && fireCooldown_ <= 0.0f && ((activeW.automatic && input.fireDown) || (!activeW.automatic && input.firePressed))) {
      fireActiveWeapon(player, physics, world, audio);
    }

    // Update live 3D Tactical Laser Sight ray from exact weapon underbarrel emitter socket
    hasAimLaserDot_ = false;
    if (aiming_ && !activeW.isMelee && !isCarryingBody() && activeW.underbarrel == WeaponUnderbarrelKind::LaserSight) {
      const glm::vec3 cPos = cameraPosition(player);
      const glm::vec3 aDir = glm::normalize(cameraTarget(player) - cPos);
      const glm::vec3 fallbackStart = player.position() +
        glm::vec3(0.16f * std::cos(player.yaw()), player.crouching() ? 0.98f : 1.38f, -0.16f * std::sin(player.yaw())) +
        aDir * 0.42f;
      aimLaserStart_ = hasWeaponLaserSocket_ ? weaponLaserSocketWorld_ : fallbackStart;
      // Start camera convergence ray strictly PAST the weapon muzzle plane so behind-the-shoulder walls NEVER pull the beam backwards!
      const float camPastMuzzle = std::max(0.35f, glm::dot(aimLaserStart_ - cPos, aDir) + 0.14f);
      const glm::vec3 camRayOrig = cPos + aDir * camPastMuzzle;
      const RaycastHit camHit = physics.raycast(camRayOrig, aDir, 95.0f);
      const glm::vec3 aimTarget = camHit.hit ? camHit.position : (camRayOrig + aDir * 72.0f);
      const glm::vec3 beamVec = aimTarget - aimLaserStart_;
      const float beamMaxLen = glm::length(beamVec);
      if (beamMaxLen > 0.16f) {
        const glm::vec3 beamDir = beamVec / beamMaxLen;
        const RaycastHit muzzleHit = physics.raycast(aimLaserStart_ + beamDir * 0.06f, beamDir, beamMaxLen);
        aimLaserEnd_ = muzzleHit.hit ? muzzleHit.position : aimTarget;
        hasAimLaserDot_ = (glm::dot(aimLaserEnd_ - aimLaserStart_, aDir) > 0.12f);
      }
    }
  } else {
    hasAimLaserDot_ = false;
    // Still allow camera look while driving
    PlayerInputState lookOnly{};
    lookOnly.lookDeltaX = input.moveInput.lookDeltaX;
    lookOnly.lookDeltaY = input.moveInput.lookDeltaY;
    player.update(0.0f, lookOnly);
  }

  streamActiveNeighborhoodPopulation(dt, player, physics, world);
  updateTrafficAndVehicles(dt, input, player, physics, world, audio);
  updateNpcsAndPolice(dt, player, physics, world, audio);
  if (input.carryBodyPressed || (input.kickPressed && (isCarryingBody() || !activeW.isMelee))) {
    tryCarryOrDisposeBody(player, world, audio);
  }
  if (input.takedownPressed && !isCarryingBody()) {
    trySilentTakedown(player, world, audio);
  }
  if (!spectatorBout_.active && !isCarryingBody()) {
    updateIronPit(dt, input, player, world, audio);
  }
  updateSpectatorBout(dt, world, audio);
  updateActivitiesAndShops(dt, input, player, world, audio);
  updateCampaignAndSurveillance(dt, input, player, physics, world, audio);
  updateLivingWorld(dt, input, player, physics, world, audio);
  updateIronworksGym(dt, input, player, world, audio);
  updateOpenWorldSandbox(dt, input, player, physics, world, audio);
  updateEmpireAndHeists(dt, input, player, physics, world, audio);
  resolveCharacterAndVehicleSeparation(dt, player, physics, world, audio);
  syncPhysicsColliders(physics);
  vfx_.update(dt);
  takedownReady_ = !isCarryingBody() && (takedownCooldown_ <= 0.0f) && (findTakedownNpcIndex(player.position()) >= 0);
  if (isCarryingBody()) {
    contextPrompt_ = "[J/E] Drop Body  (Carry to Dumpster, Car Trunk, or Ocean Water to Dispose!)";
  } else if (takedownReady_ && contextPrompt_.empty()) {
    contextPrompt_ = "[V] Silent Takedown";
  } else if (contextPrompt_.empty() && findCarryableCorpseIndex(player.position()) >= 0) {
    contextPrompt_ = "[J] Pick Up Body (Conceal Evidence)";
  }
}

glm::vec3 GameSession::cameraPosition(const PlayerController& player) const {
  if (cinematicCam_.active) {
    const float t = std::clamp(cinematicCam_.timer / std::max(0.1f, cinematicCam_.duration), 0.0f, 1.0f);
    const float s = t * t * (3.0f - 2.0f * t);
    return glm::mix(cinematicCam_.startPos, cinematicCam_.endPos, s);
  }
  if (playerDead_) {
    const float orbitAng = player.yaw() + 0.35f + playerDeathTimer_ * 0.28f;
    const float pullDist = 2.9f + std::min(1.6f, playerDeathTimer_ * 0.45f);
    const float liftY = 1.45f + std::min(1.1f, playerDeathTimer_ * 0.32f);
    return player.position() + glm::vec3(std::sin(orbitAng) * pullDist, liftY, std::cos(orbitAng) * pullDist);
  }
  if (gunsmithOpen_) {
    const glm::vec3 anchor = gunsmithAnchorPos(player) + gunsmithTargetOffset_;
    const glm::vec3 orbitDir(
      std::sin(gunsmithYaw_) * std::cos(gunsmithPitch_),
      std::sin(gunsmithPitch_),
      std::cos(gunsmithYaw_) * std::cos(gunsmithPitch_)
    );
    const glm::vec3 right = glm::normalize(glm::cross(-orbitDir, glm::vec3(0.0f, 1.0f, 0.0f)));
    // Frame weapon slightly left of center so the right-side Gunsmith Studio UI panel never overlaps the barrel
    return anchor + orbitDir * gunsmithZoom_ + right * (gunsmithZoom_ * 0.22f);
  }
  if (wardrobeOpen_) {
    const float ang = player.yaw() + wardrobeYaw_;
    const glm::vec3 orbitDir(
      std::sin(ang) * std::cos(wardrobePitch_),
      std::sin(wardrobePitch_),
      std::cos(ang) * std::cos(wardrobePitch_)
    );
    const glm::vec3 right = glm::normalize(glm::cross(-orbitDir, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 focus = player.position() + glm::vec3(0.0f, 0.94f, 0.0f);
    return focus + orbitDir * wardrobeZoom_ + right * (wardrobeZoom_ * 0.24f);
  }
  if (garageOpen_) {
    glm::vec3 anchor = player.position() + glm::vec3(0.0f, 0.78f, 0.0f);
    float baseYaw = player.yaw();
    if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
      const auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
      anchor = v.pos + glm::vec3(0.0f, vehicleSpec(v.kind).height * 0.52f, 0.0f);
      baseYaw = v.yawRad;
    }
    const float ang = baseYaw + garageYaw_;
    const glm::vec3 orbitDir(
      std::sin(ang) * std::cos(garagePitch_),
      std::sin(garagePitch_),
      std::cos(ang) * std::cos(garagePitch_)
    );
    const glm::vec3 right = glm::normalize(glm::cross(-orbitDir, glm::vec3(0.0f, 1.0f, 0.0f)));
    return anchor + orbitDir * garageZoom_ + right * (garageZoom_ * 0.20f);
  }
  if (showcaseOrbitOpen_) {
    glm::vec3 anchor = player.position() + glm::vec3(0.0f, 0.95f, 0.0f);
    float baseYaw = player.yaw();
    if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
      const auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
      anchor = v.pos + glm::vec3(0.0f, vehicleSpec(v.kind).height * 0.55f, 0.0f);
      baseYaw = v.yawRad;
    }
    const float ang = baseYaw + showcaseYaw_;
    const glm::vec3 orbitDir(
      std::sin(ang) * std::cos(showcasePitch_),
      std::sin(showcasePitch_),
      std::cos(ang) * std::cos(showcasePitch_)
    );
    return anchor + orbitDir * showcaseZoom_;
  }
  if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
    const auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
    const VehicleSpec& sp = vehicleSpec(v.kind);
    if (driveCamMode_ == 2) {
      // First-Person Driver / Helicopter Glass Cockpit Camera (positioned cleanly at windshield/canopy with chassis pitch/roll)
      const glm::vec3 vFwd(std::sin(v.yawRad) * std::cos(v.pitchRad), -std::sin(v.pitchRad), std::cos(v.yawRad) * std::cos(v.pitchRad));
      const glm::vec3 vLeft(std::cos(v.yawRad), 0.0f, -std::sin(v.yawRad));
      if (v.isAircraft) {
        return v.pos + glm::vec3(0.0f, sp.height * 0.56f, 0.0f) + vFwd * (sp.length * 0.26f) + vLeft * 0.28f;
      }
      if (v.isBoat) {
        return v.pos + glm::vec3(0.0f, sp.height * 0.88f + v.suspHeave, 0.0f) + vFwd * (sp.length * 0.06f);
      }
      return v.pos + glm::vec3(0.0f, sp.height * 0.84f + v.suspHeave, 0.0f) + vFwd * (sp.length * 0.16f) + vLeft * (sp.width * 0.16f);
    }
    const float yaw = player.yaw();
    const float pitch = player.pitch();
    const glm::vec3 fwd(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    const float dist = v.isAircraft ? 12.0f : (driveCamMode_ == 1 ? (8.8f + sp.length * 0.38f) : (5.8f + sp.length * 0.28f));
    const float upH = v.isAircraft ? 3.2f : (driveCamMode_ == 1 ? (2.35f + sp.height * 0.35f) : (1.65f + sp.height * 0.28f));
    return v.pos + glm::vec3(0.0f, upH + v.suspHeave * 0.45f, 0.0f) - fwd * dist;
  }
  const glm::vec3 leanRight(-std::cos(player.yaw()), 0.0f, std::sin(player.yaw()));
  const glm::vec3 leanOffset = leanRight * (leanAmount_ * 0.44f);
  if (binocularsOpen_) {
    const float yaw = player.yaw();
    const glm::vec3 fwdXZ(std::sin(yaw), 0.0f, std::cos(yaw));
    const float eyeH = player.crouching() ? 1.08f : 1.64f;
    return player.position() + glm::vec3(0.0f, eyeH, 0.0f) + fwdXZ * 0.16f + leanOffset;
  }
  if (firstPersonMode_) {
    const float yaw = player.yaw();
    const float pitch = player.pitch();
    const glm::vec3 fwdXZ(std::sin(yaw), 0.0f, std::cos(yaw));
    const float spd01 = std::clamp(player.speed() / 8.6f, 0.0f, 1.0f) * (1.0f - adsBlend_ * 0.78f);
    const float bobY = std::sin(playerLocomotionClock_ * (player.sprinting() ? 14.5f : 10.5f)) * 0.016f * spd01;
    const float eyeH = (player.crouching() ? 1.06f : 1.62f) + bobY;
    const float pitchLean = std::sin(pitch) * 0.04f;
    return player.position() + glm::vec3(0.0f, eyeH + pitchLean, 0.0f) + fwdXZ * 0.09f + leanOffset;
  }
  if (aiming_ && !weapons_[static_cast<size_t>(activeWeapon_)].isMelee) {
    const auto& w = weapons_[static_cast<size_t>(activeWeapon_)];
    const glm::vec3 tgt = player.cameraTarget();
    const glm::vec3 dir = glm::normalize(tgt - player.cameraPosition());
    const glm::vec3 shoulderPivot = tgt - dir * 10.0f;
    if (w.optic == WeaponOpticKind::SniperScope) {
      // First-person 8x scope lens position (ahead of helmet visor so own shoulder never occludes narrow 18-deg FOV)
      return shoulderPivot + dir * 0.42f + leanOffset;
    }
    const glm::vec3 right(-std::cos(player.yaw()), 0.0f, std::sin(player.yaw()));
    return shoulderPivot + right * 0.16f - dir * 1.45f + leanOffset;
  }
  return player.cameraPosition() + leanOffset;
}

glm::vec3 GameSession::cameraTarget(const PlayerController& player) const {
  if (cinematicCam_.active) {
    return cinematicCam_.lookTarget;
  }
  if (playerDead_) {
    return player.position() + glm::vec3(0.0f, 0.48f, 0.0f);
  }
  if (gunsmithOpen_) {
    const glm::vec3 anchor = gunsmithAnchorPos(player) + gunsmithTargetOffset_;
    const glm::vec3 orbitDir(
      std::sin(gunsmithYaw_) * std::cos(gunsmithPitch_),
      std::sin(gunsmithPitch_),
      std::cos(gunsmithYaw_) * std::cos(gunsmithPitch_)
    );
    const glm::vec3 right = glm::normalize(glm::cross(-orbitDir, glm::vec3(0.0f, 1.0f, 0.0f)));
    return anchor + right * (gunsmithZoom_ * 0.22f);
  }
  if (wardrobeOpen_) {
    const float ang = player.yaw() + wardrobeYaw_;
    const glm::vec3 orbitDir(
      std::sin(ang) * std::cos(wardrobePitch_),
      std::sin(wardrobePitch_),
      std::cos(ang) * std::cos(wardrobePitch_)
    );
    const glm::vec3 right = glm::normalize(glm::cross(-orbitDir, glm::vec3(0.0f, 1.0f, 0.0f)));
    return player.position() + glm::vec3(0.0f, 0.94f, 0.0f) + right * (wardrobeZoom_ * 0.24f);
  }
  if (garageOpen_) {
    glm::vec3 anchor = player.position() + glm::vec3(0.0f, 0.78f, 0.0f);
    float baseYaw = player.yaw();
    if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
      const auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
      anchor = v.pos + glm::vec3(0.0f, vehicleSpec(v.kind).height * 0.52f, 0.0f);
      baseYaw = v.yawRad;
    }
    const float ang = baseYaw + garageYaw_;
    const glm::vec3 orbitDir(
      std::sin(ang) * std::cos(garagePitch_),
      std::sin(garagePitch_),
      std::cos(ang) * std::cos(garagePitch_)
    );
    const glm::vec3 right = glm::normalize(glm::cross(-orbitDir, glm::vec3(0.0f, 1.0f, 0.0f)));
    return anchor + right * (garageZoom_ * 0.20f);
  }
  if (showcaseOrbitOpen_) {
    if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
      const auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
      return v.pos + glm::vec3(0.0f, vehicleSpec(v.kind).height * 0.55f, 0.0f);
    }
    return player.position() + glm::vec3(0.0f, 0.95f, 0.0f);
  }
  if (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size())) {
    const auto& v = vehicles_[static_cast<size_t>(activeVehicleIdx_)];
    const VehicleSpec& sp = vehicleSpec(v.kind);
    if (driveCamMode_ == 2) {
      const float lookYaw = v.yawRad + cockpitLookYawRad_;
      const float lookPitch = std::clamp(-v.pitchRad + cockpitLookPitchRad_, -1.15f, 1.15f);
      const glm::vec3 lookDir(
        std::sin(lookYaw) * std::cos(lookPitch),
        std::sin(lookPitch),
        std::cos(lookYaw) * std::cos(lookPitch)
      );
      return cameraPosition(player) + lookDir * 24.0f;
    }
    return v.pos + glm::vec3(0.0f, sp.height * 0.72f + 0.35f + v.suspHeave * 0.35f, 0.0f);
  }
  const glm::vec3 leanRight(-std::cos(player.yaw()), 0.0f, std::sin(player.yaw()));
  const glm::vec3 leanOffset = leanRight * (leanAmount_ * 0.44f);
  if (binocularsOpen_ || firstPersonMode_) {
    const float yaw = player.yaw();
    const float pitch = player.pitch();
    const glm::vec3 fwd(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    return cameraPosition(player) + fwd * 14.0f;
  }
  return player.cameraTarget() + leanOffset;
}

float GameSession::cameraFovDeg(bool aiming) const {
  if (gunsmithOpen_) {
    return 40.0f;
  }
  if (wardrobeOpen_ || garageOpen_) {
    return 46.0f;
  }
  if (binocularsOpen_) {
    return std::clamp(64.0f / std::max(1.5f, binocularsZoom_), 7.5f, 40.0f);
  }
  const float fovScale = baseFovDeg_ / 75.0f;
  if (inVehicle()) {
    if (const auto* cv = currentVehicle()) {
      const float spdFrac = std::clamp(std::abs(cv->speed) / 52.0f, 0.0f, 1.0f);
      return std::clamp((66.0f + spdFrac * 9.0f) * fovScale, 52.0f, 108.0f);
    }
    return std::clamp(68.0f * fovScale, 52.0f, 105.0f);
  }
  const float baseFov = std::clamp((firstPersonMode_ ? 68.0f : 60.0f) * fovScale, 50.0f, 105.0f);
  if (aiming && !weapons_[static_cast<size_t>(activeWeapon_)].isMelee) {
    float adsFov = 48.0f * fovScale;
    switch (weapons_[static_cast<size_t>(activeWeapon_)].optic) {
      case WeaponOpticKind::IronSights:  adsFov = 54.0f * fovScale; break;
      case WeaponOpticKind::RedDot:      adsFov = 48.0f * fovScale; break;
      case WeaponOpticKind::Holo:        adsFov = 43.0f * fovScale; break;
      case WeaponOpticKind::Acog:        adsFov = 30.0f; break;
      case WeaponOpticKind::SniperScope: adsFov = 18.0f; break;
    }
    return firstPersonMode_ ? glm::mix(baseFov, adsFov, adsBlend_) : adsFov;
  }
  return firstPersonMode_ ? glm::mix(baseFov, 48.0f * fovScale, adsBlend_) : baseFov;
}

std::string GameSession::playerAnimClip(const PlayerController& player, bool blocking) const {
  if (playerDead_) return "knockdown";
  if (playerHitAnimTimer_ > 0.0f && playerAttackClip_.empty()) return "hit";
  if (blocking && weapons_[static_cast<size_t>(activeWeapon_)].isMelee) return "block";
  if (player.speed() > 0.35f) return player.sprinting() ? "Run" : "Walk";
  return (weapons_[static_cast<size_t>(activeWeapon_)].isMelee && meleeCombatStanceTimer_ > 0.0f) ? "fight_idle" : "Idle";
}

void GameSession::streamActiveNeighborhoodPopulation(
  float dt,
  const PlayerController& player,
  const PhysicsWorld& physics,
  const WorldData& world
) {
  if (activeApartmentIdx_ >= 0 || world.roads.empty()) return;
  ambientStreamTimer_ -= dt;
  if (ambientStreamTimer_ > 0.0f) return;
  ambientStreamTimer_ = 0.15f;

  const glm::vec3 pPos = player.position();
  const glm::vec2 pXZ(pPos.x, pPos.z);
  const glm::vec3 fwd3 = player.forwardXZ();
  const glm::vec2 lookFwdXZ = glm::length(glm::vec2(fwd3.x, fwd3.z)) > 1e-4f
    ? glm::normalize(glm::vec2(fwd3.x, fwd3.z))
    : glm::vec2(0.0f, 1.0f);
  const float minPedDist = (findTakedownNpcIndex(pPos) >= 0) ? 34.0f : 12.5f;

  constexpr int kTargetNearPeds = 260; // >10x the legacy 20-pedestrian cap (comfortably within kMaxSkinSlots=384)!
  constexpr int kTargetInnerPeds = 148; // Keep 12.5m..76m streets & sidewalks packed with life!
  constexpr int kTargetClosePeds = 76;  // Guarantee bustling close-up sidewalk crowds within 12.5m..46m!
  // District-based traffic volume: heavy Downtown/Midtown/freeway flow, moderate
  // commercial & coastal, and genuinely quiet hillside/industrial streets.
  const float districtDensity = districtTrafficDensity(pPos.x, pPos.z);
  const int kTargetNearCars = 64 + static_cast<int>(std::lround(districtDensity * 168.0f));

  int nearPeds = 0;
  int nearInnerPeds = 0;
  int nearClosePeds = 0;
  for (const auto& n : npcs_) {
    if (!n.alive || n.isPolice || n.isContractGuard || n.isContractTarget || n.role != EnemyRole::Civilian) continue;
    const float d = glm::distance(glm::vec2(n.pos.x, n.pos.z), pXZ);
    if (d < 145.0f) {
      ++nearPeds;
      if (d < 76.0f) ++nearInnerPeds;
      if (d < 46.0f) ++nearClosePeds;
    }
  }

  int nearCars = 0;
  for (size_t vi = 0; vi < vehicles_.size(); ++vi) {
    if (static_cast<int>(vi) == activeVehicleIdx_) continue;
    const auto& v = vehicles_[vi];
    if (!v.isAmbientTraffic || v.destroyed) continue;
    if (glm::distance(glm::vec2(v.pos.x, v.pos.z), pXZ) < 185.0f) {
      ++nearCars;
    }
  }

  if (nearPeds >= kTargetNearPeds && nearInnerPeds >= kTargetInnerPeds &&
      nearClosePeds >= kTargetClosePeds && nearCars >= kTargetNearCars) return;

  // Gather dense sidewalk & lane candidates around the player's active neighborhood (subdividing 2-point boulevards every ~9m!)
  struct RoadCand {
    size_t roadIdx = 0;
    float exactSamplePos = 0.0f;
    float dist = 0.0f;
    bool offCamera = false;
  };
  std::vector<RoadCand> closePedCands;
  std::vector<RoadCand> innerPedCands;
  std::vector<RoadCand> outerPedCands;
  std::vector<RoadCand> carCands;
  closePedCands.reserve(128);
  innerPedCands.reserve(256);
  outerPedCands.reserve(256);
  carCands.reserve(128);

  for (size_t ri = 0; ri < world.roads.size(); ++ri) {
    const auto& seg = world.roads[ri];
    if (seg.samples.size() < 2) continue;
    for (size_t si = 0; si + 1 < seg.samples.size(); ++si) {
      const glm::vec3 p0 = seg.samples[si].pos;
      const glm::vec3 p1 = seg.samples[si + 1].pos;
      const float segLen = glm::length(glm::vec2(p1.x - p0.x, p1.z - p0.z));
      const glm::vec2 midXZ(0.5f * (p0.x + p1.x), 0.5f * (p0.z + p1.z));
      if (glm::distance(midXZ, pXZ) > 185.0f + 0.5f * segLen) continue;

      const int subSteps = std::clamp(static_cast<int>(segLen / 7.5f), 1, 112);
      for (int k = 0; k < subSteps; ++k) {
        const float frac = (static_cast<float>(k) + 0.5f) / static_cast<float>(subSteps);
        const glm::vec3 pm = glm::mix(p0, p1, frac);
        const glm::vec2 rel(pm.x - pXZ.x, pm.z - pXZ.y);
        const float d = glm::length(rel);
        if (d < minPedDist || d > 175.0f) continue;
        const float cosView = glm::dot(rel / d, lookFwdXZ);
        if (d < 16.5f && cosView > 0.50f) continue; // avoid popping right in front of the camera lens
        const bool offCam = (cosView < 0.45f) || (d > 82.0f);
        const float exactS = static_cast<float>(si) + frac;
        if (!seg.isBridge && d >= minPedDist && d <= 142.0f) {
          if (d <= 46.0f) {
            closePedCands.push_back({ri, exactS, d, offCam});
            if (cosView > 0.15f) {
              closePedCands.push_back({ri, exactS, d, offCam});
              closePedCands.push_back({ri, exactS, d, offCam});
              closePedCands.push_back({ri, exactS, d, offCam});
            }
          } else if (d <= 76.0f) {
            innerPedCands.push_back({ri, exactS, d, offCam});
            if (cosView > 0.15f) {
              innerPedCands.push_back({ri, exactS, d, offCam});
              innerPedCands.push_back({ri, exactS, d, offCam});
            }
          } else {
            outerPedCands.push_back({ri, exactS, d, offCam});
          }
        }
        if (d >= 54.0f && d <= 175.0f && offCam) {
          carCands.push_back({ri, exactS, d, offCam});
        }
      }
    }
  }

  // Stream up to 96 distant ambient pedestrians per tick onto open-sky concrete sidewalks in the active district
  if ((nearPeds < kTargetNearPeds || nearInnerPeds < kTargetInnerPeds || nearClosePeds < kTargetClosePeds) &&
      (!closePedCands.empty() || !innerPedCands.empty() || !outerPedCands.empty())) {
    int moved = 0;
    uint32_t pickSalt = static_cast<uint32_t>(animClock_ * 17.0f) + 23u;
    for (auto& n : npcs_) {
      if (moved >= 96 || nearPeds + moved >= kTargetNearPeds + 36) break;
      if (nearPeds + moved >= kTargetNearPeds && nearInnerPeds >= kTargetInnerPeds && nearClosePeds >= kTargetClosePeds) break;
      if (!n.alive || n.isPolice || n.isContractGuard || n.isContractTarget || n.role != EnemyRole::Civilian) continue;
      if (n.activity == CivilianActivity::Conversing || n.roadIdx >= world.roads.size() || n.fleeing || n.brawlingPlayer) continue;
      if (glm::distance(glm::vec2(n.pos.x, n.pos.z), pXZ) < 185.0f) continue;

      const auto& pool = (!closePedCands.empty() && nearClosePeds < kTargetClosePeds)
        ? closePedCands
        : ((!innerPedCands.empty() && (nearInnerPeds < kTargetInnerPeds || outerPedCands.empty())) ? innerPedCands : outerPedCands);
      if (pool.empty()) break;
      const RoadCand& rc = pool[(pickSalt + static_cast<uint32_t>(n.id * 13 + moved * 7)) % pool.size()];
      const auto& seg = world.roads[rc.roadIdx];
      const float maxS = static_cast<float>(seg.samples.size() - 1);
      const float roadSpan = std::max(14.0f, glm::length(seg.samples.back().pos - seg.samples.front().pos));
      const float jitter = static_cast<float>((n.id * 3 + moved) % 9 - 4) * (1.2f / roadSpan);
      n.roadIdx = rc.roadIdx;
      n.samplePos = std::clamp(rc.exactSamplePos + jitter, 0.01f, std::max(0.02f, maxS - 0.01f));
      const size_t si = std::min<size_t>(static_cast<size_t>(n.samplePos), seg.samples.size() - 2);
      const float frac = std::clamp(n.samplePos - static_cast<float>(si), 0.0f, 1.0f);
      n.forward = ((n.id + moved) % 2) == 0;
      n.sidewalkOffset = seg.width * 0.5f + 0.55f + static_cast<float>((n.id * 5 + moved) % 8) * 0.11f;
      const glm::vec3 baseP = glm::mix(seg.samples[si].pos, seg.samples[si + 1].pos, frac);
      const auto& sp = seg.samples[si];
      float sideSgn = n.forward ? 1.0f : -1.0f;
      float px = baseP.x + sp.rx * n.sidewalkOffset * sideSgn;
      float pz = baseP.z + sp.rz * n.sidewalkOffset * sideSgn;
      float finalDist = glm::distance(glm::vec2(px, pz), pXZ);
      float terrY = world.heightfield.sampleHeight(px, pz);
      if (finalDist < minPedDist || terrY < 1.5f) continue;

      // Ensure streamed pedestrian stands on an open-sky sidewalk (trees ~4.5m allowed; buildings >= 6.5m rejected!)
      RaycastHit skyHit = physics.raycastStatic({px, terrY + 75.0f, pz}, {0.0f, -1.0f, 0.0f}, 78.0f);
      if (skyHit.hit && skyHit.position.y > terrY + 6.5f) {
        sideSgn = -sideSgn;
        n.forward = !n.forward;
        px = baseP.x + sp.rx * n.sidewalkOffset * sideSgn;
        pz = baseP.z + sp.rz * n.sidewalkOffset * sideSgn;
        finalDist = glm::distance(glm::vec2(px, pz), pXZ);
        terrY = world.heightfield.sampleHeight(px, pz);
        if (finalDist < minPedDist || terrY < 1.5f) continue;
        skyHit = physics.raycastStatic({px, terrY + 75.0f, pz}, {0.0f, -1.0f, 0.0f}, 78.0f);
        if (skyHit.hit && skyHit.position.y > terrY + 6.5f) continue;
      }
      const float surfY = physics.groundHeightAt(px, pz, terrY, 2.2f);
      n.pos = glm::vec3(px, surfY, pz);
      n.homePos = n.pos;
      n.animClip = (n.activity == CivilianActivity::Jogging) ? "Run" : "Walk";
      ++moved;
      if (finalDist < 76.0f) ++nearInnerPeds;
      if (finalDist < 46.0f) ++nearClosePeds;
      ++pickSalt;
    }
  }

  // Stream up to 3 distant ambient traffic cars per tick onto nearby off-camera lanes
  if (nearCars < kTargetNearCars && !carCands.empty()) {
    int movedCars = 0;
    uint32_t pickSalt = static_cast<uint32_t>(animClock_ * 19.0f) + 31u;
    for (size_t vi = 0; vi < vehicles_.size(); ++vi) {
      if (movedCars >= 14 || nearCars + movedCars >= kTargetNearCars) break;
      if (static_cast<int>(vi) == activeVehicleIdx_) continue;
      auto& v = vehicles_[vi];
      if (!v.isAmbientTraffic || v.destroyed || v.isPolicePursuit) continue;
      if (glm::distance(glm::vec2(v.pos.x, v.pos.z), pXZ) < 250.0f) continue;

      const RoadCand& rc = carCands[(pickSalt + static_cast<uint32_t>(v.id * 11)) % carCands.size()];
      const auto& seg = world.roads[rc.roadIdx];
      const float maxS = static_cast<float>(seg.samples.size() - 1);
      const float cSamp = std::clamp(rc.exactSamplePos, 0.01f, std::max(0.02f, maxS - 0.01f));
      const size_t i0 = std::min<size_t>(static_cast<size_t>(cSamp), seg.samples.size() - 2);
      const float cFrac = std::clamp(cSamp - static_cast<float>(i0), 0.0f, 1.0f);
      const auto& s0 = seg.samples[i0];
      const auto& s1 = seg.samples[i0 + 1];
      const bool fwd = ((v.id + movedCars) % 2) == 0;
      const int laneCount = std::clamp(static_cast<int>(seg.width / 3.5f), 2, 6);
      const int laneIdx = static_cast<int>((v.id * 5 + movedCars * 3) % laneCount);
      const float laneW = std::max(2.8f, std::min(3.6f, seg.width / static_cast<float>(laneCount)));
      const float laneOff = std::min(1.7f + static_cast<float>(laneIdx) * laneW, seg.width * 0.5f - 1.1f);
      const glm::vec3 baseCarP = glm::mix(s0.pos, s1.pos, cFrac);
      const glm::vec3 wp = baseCarP + glm::vec3(s0.rx, 0.0f, s0.rz) * (fwd ? laneOff : -laneOff);

      // Ensure clear spacing from all other vehicles
      bool clear = true;
      for (size_t oj = 0; oj < vehicles_.size(); ++oj) {
        if (oj == vi) continue;
        if (glm::distance(glm::vec2(wp.x, wp.z), glm::vec2(vehicles_[oj].pos.x, vehicles_[oj].pos.z)) < 16.5f) {
          clear = false;
          break;
        }
      }
      if (!clear) continue;

      v.roadIdx = rc.roadIdx;
      v.samplePos = cSamp;
      v.forward = fwd;
      v.laneOffset = laneOff;
      v.aiLane = laneIdx;
      v.aiLaneOffsetTarget = laneOff;
      v.aiStopRef = -1.0f;
      v.aiStopHold = 0.0f;
      const glm::vec3 delta = s1.pos - s0.pos;
      const float dLen = glm::length(delta);
      const glm::vec3 dir = (dLen > 1e-4f) ? ((fwd ? 1.0f : -1.0f) * (delta / dLen)) : glm::vec3(0.0f, 0.0f, 1.0f);
      const float roadY = seg.isBridge ? wp.y : physics.groundHeightAt(wp.x, wp.z, world.heightfield.sampleHeight(wp.x, wp.z), 6.0f);
      v.pos = glm::vec3(wp.x, roadY + 0.03f, wp.z);
      v.yawRad = std::atan2(dir.x, dir.z);
      v.speed = std::min(14.0f, 0.44704f * (seg.tier == "freeway" ? 65.0f
                              : seg.tier == "arterial" ? 35.0f : 25.0f));
      v.vxLocal = v.speed;
      ++movedCars;
      ++pickSalt;
    }
  }
}

std::vector<WorldMarkerBox> GameSession::gatherWorldMarkers(float elapsedSec) const {
  std::vector<WorldMarkerBox> out;
  const float pulse = 0.5f + 0.5f * std::sin(elapsedSec * 4.5f);

  // GPS Waypoint vertical sky beacon
  if (hasWaypoint_) {
    out.push_back({{waypointPos_.x, waypointPos_.y + 18.0f, waypointPos_.z}, {0.7f, 36.0f, 0.7f}, elapsedSec * 1.5f, {0.22f, 0.85f, 1.0f}});
    out.push_back({{waypointPos_.x, waypointPos_.y + 0.3f, waypointPos_.z}, {2.4f + pulse * 0.6f, 0.25f, 2.4f + pulse * 0.6f}, 0.0f, {0.22f, 0.90f, 1.0f}});
  }

  // Live NEMA phases rendered onto the 3D mast-arm signal heads (all six stages)
  if (!signalGeo_.empty() && !signalNodes_.empty()) {
    const size_t nodeCount = std::min(signalGeo_.size(), signalNodes_.size());
    for (size_t ni = 0; ni < nodeCount; ++ni) {
      const StreetSignalNode& g = signalGeo_[ni];
      const glm::vec2 toP(g.pos.x - hudPlayerPos_.x, g.pos.z - hudPlayerPos_.z);
      if (glm::dot(toP, toP) > 330.0f * 330.0f) continue;
      TrafficSignalAspect a0 = TrafficSignalAspect::Red;
      TrafficSignalAspect a1 = TrafficSignalAspect::Red;
      signalAspects(signalNodes_[ni], a0, a1);
      for (int axis = 0; axis < 2; ++axis) {
        const TrafficSignalAspect asp = (axis == 0) ? a0 : a1;
        const int litLamp = (asp == TrafficSignalAspect::Green) ? 2
                          : (asp == TrafficSignalAspect::Amber) ? 1 : 0;
        const glm::vec3 col = (asp == TrafficSignalAspect::Green) ? glm::vec3(0.10f, 1.00f, 0.38f)
                            : (asp == TrafficSignalAspect::Amber) ? glm::vec3(1.00f, 0.62f, 0.04f)
                            : glm::vec3(1.00f, 0.09f, 0.05f);
        for (int dir = 0; dir < 2; ++dir) {
          std::vector<SignalLampMarker> lamps;
          lamps.reserve(9);
          collectSignalLamps(g, axis, dir == 0, lamps);
          for (const auto& l : lamps) {
            if (l.lamp != litLamp) continue;
            out.push_back({
              glm::vec3(l.pos.x, g.pos.y + l.pos.y, l.pos.z),
              glm::vec3(0.30f, 0.30f, 0.30f),
              0.0f,
              col,
              0.0f,
              2.6f
            });
          }
        }
      }
    }
  }

  // Stunt Jump glowing ramps
  for (const auto& sj : stuntJumps_) {
    out.push_back({{sj.pos.x, sj.pos.y + 0.7f, sj.pos.z}, {4.4f, 1.4f, 8.2f}, sj.yawRad, {0.98f, 0.68f, 0.14f}});
  }

  // Open-World Shops: 24/7 Marts (green), Westgate Customs (purple), Gunsmith Armories (amber), Clothing Boutiques (cyan-pink)
  for (const auto& s : shops_) {
    glm::vec3 scol(0.18f, 0.86f, 0.45f);
    glm::vec3 sscale(3.4f, 0.35f, 3.4f);
    if (s.kind == ShopKind::Garage) {
      scol = {0.68f, 0.28f, 0.96f};
    } else if (s.kind == ShopKind::Armory) {
      scol = {0.98f, 0.68f, 0.16f};
      sscale = {2.2f, 0.30f, 2.2f};
      // Physical workbench crate silhouette + glowing gunsmith sign pillar
      out.push_back({{s.pos.x, s.pos.y + 0.55f, s.pos.z}, {1.65f, 0.95f, 0.82f}, 0.0f, {0.14f, 0.16f, 0.20f}});
      out.push_back({{s.pos.x, s.pos.y + 1.06f, s.pos.z}, {1.70f, 0.05f, 0.86f}, 0.0f, scol, 0.0f, 2.2f});
    } else if (s.kind == ShopKind::Boutique) {
      scol = {0.92f, 0.38f, 0.78f};
      sscale = {2.2f, 0.30f, 2.2f};
      // Physical boutique mirror/rack stand + neon trim
      out.push_back({{s.pos.x, s.pos.y + 0.95f, s.pos.z}, {1.35f, 1.85f, 0.24f}, 0.0f, {0.15f, 0.17f, 0.22f}});
      out.push_back({{s.pos.x, s.pos.y + 1.90f, s.pos.z}, {1.42f, 0.06f, 0.28f}, 0.0f, scol, 0.0f, 2.2f});
    }
    out.push_back({{s.pos.x, s.pos.y + 0.20f, s.pos.z}, sscale, 0.0f, scol});
  }

  // Note: Jolt 3D Rigid-Body Explosion & Torn-Panel Shrapnel Debris are gathered directly via PhysicsWorld::gatherDynamicProps()!

  // Player Tactical Green Laser Sight Beam + Pinpoint Dot from 3D underbarrel emitter
  if (hasAimLaserDot_) {
    const glm::vec3 dL = aimLaserEnd_ - aimLaserStart_;
    const float lenL = glm::length(dL);
    if (lenL > 0.16f) {
      const glm::vec3 mid = 0.5f * (aimLaserStart_ + aimLaserEnd_);
      const float yaw = std::atan2(dL.x, dL.z);
      const float pitch = -std::atan2(dL.y, std::max(1e-4f, std::hypot(dL.x, dL.z)));
      out.push_back({mid, {0.007f, 0.007f, lenL}, yaw, {0.15f, 1.0f, 0.42f}, pitch, 2.8f});
      out.push_back({aimLaserEnd_, {0.028f, 0.028f, 0.028f}, 0.0f, {0.25f, 1.0f, 0.48f}, 0.0f, 3.8f});
    }
  }

  // Perched Sniper Red Laser Sightlines + Guard Stealth Alert Indicators (? / !)
  for (const auto& n : npcs_) {
    if (!n.alive) continue;
    if (n.sniperTracking) {
      const glm::vec3 eye = n.pos + glm::vec3(0.0f, 1.52f, 0.0f);
      const glm::vec3 dS = n.sniperLaserEnd - eye;
      const float lenS = glm::length(dS);
      if (lenS > 0.5f) {
        const glm::vec3 mid = 0.5f * (eye + n.sniperLaserEnd);
        const float yaw = std::atan2(dS.x, dS.z);
        const float pitch = -std::atan2(dS.y, std::max(1e-4f, std::hypot(dS.x, dS.z)));
        out.push_back({mid, {0.016f, 0.016f, lenS}, yaw, {1.0f, 0.12f, 0.14f}, pitch, 3.0f});
      }
    }
    if ((n.isContractGuard || n.isPolice) && n.suspicion > 0.18f) {
      const glm::vec3 alertCol = n.alerted ? glm::vec3(1.0f, 0.16f, 0.14f) : glm::vec3(1.0f, 0.84f, 0.16f);
      const float barH = n.alerted ? 0.34f : (0.16f + 0.18f * n.suspicion);
      out.push_back({n.pos + glm::vec3(0.0f, 2.18f, 0.0f), {0.07f, barH, 0.07f}, elapsedSec * 2.0f, alertCol, 0.0f, 2.8f});
      out.push_back({n.pos + glm::vec3(0.0f, 1.94f, 0.0f), {0.07f, 0.07f, 0.07f}, elapsedSec * 2.0f, alertCol, 0.0f, 2.8f});
    }
  }

  // Note: Rain Streaks, Ground Splash Ripples & Wind-Swirling Snowflakes are now rendered
  // via world-space toroidal GPU HDR ribbons/billboards in VfxSystem (zero camera-locked box lines!).

  if (inVehicle() && (leftTurnSignal_ || rightTurnSignal_)) {
    if (const auto* cv = currentVehicle()) {
      const bool blinkOn = std::fmod(elapsedSec * 1.9f, 1.0f) < 0.52f;
      if (blinkOn && !cv->isAircraft) {
        const auto& sp = vehicleSpec(cv->kind);
        const glm::vec3 fwd(std::sin(cv->yawRad), 0.0f, std::cos(cv->yawRad));
        const glm::vec3 right(fwd.z, 0.0f, -fwd.x);
        const float sideSign = leftTurnSignal_ ? -1.0f : 1.0f;
        const glm::vec3 sideVec = right * (sideSign * sp.width * 0.44f);
        const glm::vec3 upVec(0.0f, sp.height * 0.42f + cv->suspHeave, 0.0f);
        WorldMarkerBox sig{};
        sig.scale = {0.14f, 0.07f, 0.10f};
        sig.yawRad = cv->yawRad;
        sig.color = {1.0f, 0.64f, 0.08f};
        sig.emissive = 4.2f;
        sig.pos = cv->pos + upVec + sideVec + fwd * (sp.length * 0.46f);
        out.push_back(sig);
        sig.pos = cv->pos + upVec + sideVec - fwd * (sp.length * 0.46f);
        out.push_back(sig);
      }
    }
  }

  if (gunsmithOpen_) {
    // Sleek dark Gunsmith Studio booth, brushed carbon pedestal & neon accent bars around the 3D firearm
    const glm::vec3 anchor = gunsmithCachedAnchor_;
    const glm::vec3 orbitDir(
      std::sin(gunsmithYaw_) * std::cos(gunsmithPitch_),
      std::sin(gunsmithPitch_),
      std::cos(gunsmithYaw_) * std::cos(gunsmithPitch_)
    );
    const glm::vec3 backPos = anchor + gunsmithTargetOffset_ - orbitDir * 2.35f;
    // Wide matte obsidian studio cyclorama wall facing the camera so the weapon silhouette is 100% isolated
    WorldMarkerBox wall{};
    wall.pos = backPos;
    wall.scale = {9.0f, 6.2f, 0.08f};
    wall.yawRad = gunsmithYaw_;
    wall.pitchRad = -gunsmithPitch_;
    wall.color = {0.038f, 0.044f, 0.058f};
    wall.roughness = 0.78f;
    wall.metallic = 0.22f;
    out.push_back(wall);

    // Dark brushed carbon-slate workbench plinth + subtle 6mm cyan perimeter edge trim
    WorldMarkerBox plinth{};
    plinth.pos = anchor + glm::vec3(0.0f, -0.205f, 0.18f);
    plinth.scale = {1.55f, 0.06f, 1.55f};
    plinth.color = {0.052f, 0.058f, 0.072f};
    plinth.roughness = 0.42f;
    plinth.metallic = 0.58f;
    out.push_back(plinth);

    const glm::vec3 pTop = anchor + glm::vec3(0.0f, -0.172f, 0.18f);
    const float halfEdge = 0.74f;
    WorldMarkerBox trimZ{};
    trimZ.scale = {1.49f, 0.006f, 0.008f};
    trimZ.color = {0.14f, 0.78f, 0.96f};
    trimZ.emissive = 1.6f;
    trimZ.pos = pTop + glm::vec3(0.0f, 0.0f,  halfEdge);
    out.push_back(trimZ);
    trimZ.pos = pTop + glm::vec3(0.0f, 0.0f, -halfEdge);
    out.push_back(trimZ);

    WorldMarkerBox trimX = trimZ;
    trimX.scale = {0.008f, 0.006f, 1.49f};
    trimX.pos = pTop + glm::vec3( halfEdge, 0.0f, 0.0f);
    out.push_back(trimX);
    trimX.pos = pTop + glm::vec3(-halfEdge, 0.0f, 0.0f);
    out.push_back(trimX);

    // Display stand risers under receiver & handguard
    WorldMarkerBox standRear{};
    standRear.pos = anchor + glm::vec3(0.0f, -0.110f, 0.02f);
    standRear.scale = {0.020f, 0.135f, 0.020f};
    standRear.color = {0.20f, 0.23f, 0.28f};
    standRear.roughness = 0.28f;
    standRear.metallic = 0.88f;
    out.push_back(standRear);

    WorldMarkerBox standFront = standRear;
    standFront.pos = anchor + glm::vec3(0.0f, -0.110f, 0.30f);
    out.push_back(standFront);
  }

  appendCampaignMarkers(elapsedSec, out);
  appendLivingWorldMarkers(elapsedSec, out);
  appendGymMarkers(elapsedSec, out);
  appendSandboxMarkers(elapsedSec, out);
  appendEmpireMarkers(elapsedSec, out);
  return out;
}

std::vector<DynamicPointLight> GameSession::gatherDynamicLights(const WorldData& world, const PlayerController& player, float elapsedSec) const {
  std::vector<DynamicPointLight> lights;
  lights.reserve(256);

  if (gunsmithOpen_) {
    const glm::vec3 anchor = gunsmithAnchorPos(player) + gunsmithTargetOffset_;
    // 3-Point Gunsmith Studio Rig: Overhead Warm-White Key + Cyan Rim + Soft Amber Under-Fill
    lights.push_back({anchor + glm::vec3( 0.55f,  0.75f,  0.55f), 5.5f, {1.00f, 0.97f, 0.92f}, 2.85f});
    lights.push_back({anchor + glm::vec3(-0.65f,  0.42f, -0.55f), 5.0f, {0.32f, 0.82f, 1.00f}, 2.15f});
    lights.push_back({anchor + glm::vec3( 0.00f, -0.35f,  0.45f), 4.2f, {1.00f, 0.78f, 0.48f}, 1.35f});
    if (muzzleFlashTimer_ > 0.0f) {
      lights.push_back({anchor + glm::vec3(0.0f, 0.05f, 0.55f), 4.5f, {1.0f, 0.76f, 0.32f}, 4.8f});
    }
  }

  const SkyLightingState sky = skyLighting();
  const glm::vec3 focusPos = cameraPosition(player);
  const float pitY = world.heightfield.sampleHeight(world.fightPitPos.x, world.fightPitPos.z);

  // 1. Iron Pit overhead floodlights (4 corners)
  if (glm::distance(glm::vec2(focusPos.x, focusPos.z), glm::vec2(world.fightPitPos.x, world.fightPitPos.z)) < 220.0f) {
    const float floodIntensity = 1.15f + sky.nightFactor * 0.95f;
    const glm::vec2 floodCorners[4] = {{-4.8f, -4.8f}, {4.8f, -4.8f}, {-4.8f, 4.8f}, {4.8f, 4.8f}};
    for (const auto& c : floodCorners) {
      lights.push_back({
        {world.fightPitPos.x + c.x, pitY + 5.8f, world.fightPitPos.z + c.y},
        22.0f,
        {0.98f, 0.93f, 0.84f},
        floodIntensity,
        glm::normalize(glm::vec3(-c.x * 0.12f, -1.0f, -c.y * 0.12f)),
        0.35f
      });
    }

    // 2. Iron Pit flickering fire-drum braziers + Viktor's green bookmaker desk lamp
    const float flickerA = 0.85f + 0.25f * std::sin(elapsedSec * 14.3f) + 0.15f * std::cos(elapsedSec * 23.1f);
    const float flickerB = 0.85f + 0.25f * std::cos(elapsedSec * 12.7f) + 0.15f * std::sin(elapsedSec * 19.8f);
    lights.push_back({{world.fightPitPos.x - 6.8f, pitY + 1.45f, world.fightPitPos.z - 6.8f}, 14.0f, {1.0f, 0.45f, 0.12f}, 2.1f * flickerA});
    lights.push_back({{world.fightPitPos.x + 6.8f, pitY + 1.45f, world.fightPitPos.z + 6.8f}, 14.0f, {1.0f, 0.48f, 0.14f}, 2.1f * flickerB});
    lights.push_back({{world.fightPitPos.x + 9.2f, pitY + 1.85f, world.fightPitPos.z - 2.6f}, 9.5f, {0.22f, 0.96f, 0.50f}, 1.55f});
  }

  // 3. Muzzle flash + HDR Explosion/Blast dynamic point lights
  if (muzzleFlashTimer_ > 0.0f) {
    lights.push_back({muzzleFlashPos_, 16.0f, {1.0f, 0.78f, 0.35f}, 4.5f});
  }
  for (const auto& vl : vfx_.activeLights()) {
    if (lights.size() >= 250) break;
    lights.push_back({vl.position, vl.radius, vl.color, vl.intensity});
  }

  // 4. Clustered Vehicle Lighting: Player & AI Spot Headlights + Brake Pools + Emergency Strobes
  const float strobe = std::sin(elapsedSec * 18.0f);
  const bool headlightsWeatherActive = (sky.nightFactor > 0.12f || sky.rainIntensity > 0.25f);
  for (const auto& v : vehicles_) {
    if (v.destroyed || lights.size() >= 245) continue;
    const float distXZ = glm::distance(glm::vec2(v.pos.x, v.pos.z), glm::vec2(focusPos.x, focusPos.z));
    if (distXZ > 195.0f) continue;

    const VehicleSpec& sp = vehicleSpec(v.kind);
    const glm::vec3 fwd(std::sin(v.yawRad), 0.0f, std::cos(v.yawRad));
    const glm::vec3 beamDir = glm::normalize(fwd + glm::vec3(0.0f, -0.14f, 0.0f));
    const bool vehLightsOn = v.occupiedByPlayer
      ? (v.headlightsOn || headlightsWeatherActive)
      : (v.headlightsOn || (headlightsWeatherActive && (v.isAmbientTraffic || v.isPolicePursuit)));

    if (vehLightsOn && !sp.isBoat && v.damage.frontCrush < 0.38f) {
      const float range = v.occupiedByPlayer ? 36.0f : 24.0f;
      const float inten = v.occupiedByPlayer ? 3.2f : 1.75f;
      lights.push_back({
        v.pos + fwd * (sp.length * 0.50f + 0.35f) + glm::vec3(0.0f, 0.78f, 0.0f),
        range,
        {0.97f, 0.95f, 0.86f},
        inten,
        beamDir,
        0.72f
      });
    }
    if ((v.braking || vehLightsOn) && !sp.isBoat && !sp.isAircraft && distXZ < 95.0f && v.damage.rearCrush < 0.38f) {
      lights.push_back({
        v.pos - fwd * (sp.length * 0.50f + 0.25f) + glm::vec3(0.0f, 0.72f, 0.0f),
        v.braking ? 9.5f : 5.5f,
        {1.0f, 0.10f, 0.08f},
        v.braking ? 1.55f : (0.55f * sky.nightFactor)
      });
    }
    if (v.isPolicePursuit || ((v.kind == VehicleModelKind::PoliceCruiser || v.kind == VehicleModelKind::Ambulance || v.kind == VehicleModelKind::Firetruck) && wantedStars_ > 0)) {
      const bool redPhase = strobe >= 0.0f;
      lights.push_back({
        v.pos + glm::vec3(0.0f, sp.height + 0.35f, 0.0f),
        22.0f,
        redPhase ? glm::vec3(1.0f, 0.12f, 0.12f) : glm::vec3(0.14f, 0.38f, 1.0f),
        2.85f
      });
    }
  }

  // 5. Clustered City Streetlights & Traffic Signal Colored Roadway Pools (up to 215m radius!)
  if (sky.nightFactor > 0.10f || sky.rainIntensity > 0.35f) {
    const float lampScale = std::max(sky.nightFactor, sky.rainIntensity * 0.45f);
    for (const auto& prop : world.props) {
      if (lights.size() >= 238) break;
      const float dXZ = glm::distance(glm::vec2(prop.pos.x, prop.pos.z), glm::vec2(focusPos.x, focusPos.z));
      if (dXZ > 215.0f) continue;

      if (prop.proto == "streetlight" || prop.proto == "streetlamp") {
        const float s = std::max(0.5f, prop.scale);
        const glm::vec3 armFwd(std::sin(prop.ry), 0.0f, std::cos(prop.ry));
        lights.push_back({
          prop.pos + glm::vec3(0.0f, 5.4f * s, 0.0f) + armFwd * (1.1f * s),
          23.0f,
          {1.0f, 0.83f, 0.54f},
          1.65f * lampScale,
          glm::normalize(glm::vec3(armFwd.x * 0.15f, -1.0f, armFwd.z * 0.15f)),
          0.22f
        });
      } else if (prop.proto == "traffic_light" && dXZ < 125.0f) {
        const float phase = std::fmod(elapsedSec + std::abs(prop.pos.x * 0.03f + prop.pos.z * 0.05f), 16.0f);
        const glm::vec3 sigCol = (phase < 7.0f)
          ? glm::vec3(0.14f, 0.96f, 0.38f)
          : (phase < 9.0f ? glm::vec3(1.0f, 0.72f, 0.12f) : glm::vec3(1.0f, 0.14f, 0.12f));
        lights.push_back({
          prop.pos + glm::vec3(0.0f, 4.6f * std::max(0.5f, prop.scale), 0.0f),
          12.0f,
          sigCol,
          0.95f * lampScale
        });
      }
    }
  }

  // 5b. Night Guard & Police Tactical Flashlights (Directional Cone Spotlights)
  if (sky.nightFactor > 0.20f) {
    for (const auto& n : npcs_) {
      if (lights.size() >= 246) break;
      if (!n.alive || (!n.isContractGuard && !n.isPolice)) continue;
      if (glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(focusPos.x, focusPos.z)) < 75.0f) {
        const glm::vec3 fwd = glm::normalize(glm::vec3(std::sin(n.yawRad), -0.12f, std::cos(n.yawRad)));
        lights.push_back({
          n.pos + glm::vec3(0.0f, 1.38f, 0.0f) + fwd * 0.55f,
          18.0f,
          {0.92f, 0.96f, 1.0f},
          2.10f * sky.nightFactor,
          fwd,
          0.76f
        });
      }
    }
  }

  // 6. Walk-in Interior & Neon Commercial Storefront Lights (Safehouse, 24/7 Mart, Customs, Armory,Boutiques)
  const glm::vec2 interiors[4] = {
    {world.spawnPos.x - 13.0f, world.spawnPos.z - 11.0f},
    {-38.0f, -125.0f},
    {112.0f, -135.0f},
    {704.0f, 108.0f},
  };
  for (const auto& ir : interiors) {
    if (lights.size() >= 250) break;
    if (glm::distance(glm::vec2(ir.x, ir.y), glm::vec2(focusPos.x, focusPos.z)) > 160.0f) continue;
    const float gy = world.heightfield.sampleHeight(ir.x, ir.y);
    lights.push_back({{ir.x, gy + 3.0f, ir.y}, 13.0f, {1.0f, 0.86f, 0.64f}, 1.45f});
  }

  appendCampaignLights(elapsedSec, lights);
  appendLivingWorldLights(elapsedSec, lights);
  appendGymLights(elapsedSec, lights);
  appendSandboxLights(elapsedSec, lights);
  appendEmpireLights(elapsedSec, lights);
  return lights;
}

bool GameSession::saveToFile(const std::string& path) const {
  try {
    nlohmann::json j;
    j["version"] = 3;
    j["cash"] = playerCash_;
    j["hp"] = playerHp_;
    j["armor"] = playerArmor_;
    j["ironPitTier"] = ironPit_.tier;
    j["ironPitWins"] = ironPit_.wins;
    j["timeOfDayHours"] = timeOfDayHours_;
    j["playerSuit"] = static_cast<int>(playerSuit_);
    j["firstPersonMode"] = firstPersonMode_;
    j["storyStep"] = storyStep_;
    j["difficulty"] = static_cast<int>(difficulty_);
    j["epilogueChoice"] = static_cast<int>(epilogueChoice_);

    nlohmann::json suitArr = nlohmann::json::array();
    for (bool owned : ownedSuits_) suitArr.push_back(owned);
    j["ownedSuits"] = suitArr;

    nlohmann::json wArr = nlohmann::json::array();
    for (const auto& w : weapons_) {
      wArr.push_back({
        {"id", w.id},
        {"unlocked", w.unlocked},
        {"mag", w.magAmmo},
        {"reserve", w.reserveAmmo},
        {"optic", static_cast<int>(w.optic)},
        {"muzzle", static_cast<int>(w.muzzle)},
        {"underbarrel", static_cast<int>(w.underbarrel)},
        {"magKind", static_cast<int>(w.mag)},
        {"finish", static_cast<int>(w.finish)},
        {"bodyFinish", static_cast<int>(w.bodyFinish)},
        {"accentFinish", static_cast<int>(w.accentFinish)},
        {"hardwareFinish", static_cast<int>(w.hardwareFinish)},
        {"surfaceSheen", w.surfaceSheen},
        {"reticleColorIdx", static_cast<int>(w.reticleColorIdx)},
      });
    }
    j["weapons"] = wArr;

    nlohmann::json uArr = nlohmann::json::array();
    for (int lvl : upgradeLevels_) uArr.push_back(lvl);
    j["upgrades"] = uArr;

    nlohmann::json bArr = nlohmann::json::array();
    for (float v : bodyStats_) bArr.push_back(v);
    j["bodyStats"] = bArr;

    nlohmann::json chArr = nlohmann::json::array();
    for (const auto& ch : storyChapters_) {
      chArr.push_back({
        {"chapter", ch.chapter},
        {"completed", ch.completed},
        {"bestRank", std::string(1, ch.bestRank)},
        {"ghostCleared", ch.ghostCleared},
      });
    }
    j["storyChapters"] = chArr;

    nlohmann::json cArr = nlohmann::json::array();
    for (const auto& c : contracts_) {
      cArr.push_back({{"id", c.id}, {"completed", c.completed}});
    }
    j["contracts"] = cArr;

    nlohmann::json rArr = nlohmann::json::array();
    for (const auto& r : races_) {
      rArr.push_back({{"id", r.id}, {"won", r.won}});
    }
    j["races"] = rArr;

    nlohmann::json aptArr = nlohmann::json::array();
    for (const auto& apt : apartments_) {
      aptArr.push_back({{"id", apt.id}, {"owned", apt.owned}});
    }
    j["apartments"] = aptArr;

    nlohmann::json stashArr = nlohmann::json::array();
    for (const auto& cp : collectibles_) {
      if (cp.kind == CollectibleKind::Stash && cp.collected) {
        stashArr.push_back(cp.id);
      }
    }
    j["collectedStashes"] = stashArr;

    nlohmann::json trapArr = nlohmann::json::array();
    for (const auto& tr : speedTraps_) {
      trapArr.push_back({{"id", tr.id}, {"bestKmh", tr.bestKmh}});
    }
    j["speedTraps"] = trapArr;
    j["randomEventsResolved"] = randomEventsResolved_;

    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << j.dump(2);
    return out.good();
  } catch (...) {
    return false;
  }
}

bool GameSession::loadFromFile(const std::string& path) {
  try {
    std::ifstream in(path);
    if (!in.is_open()) return false;
    nlohmann::json j;
    in >> j;

    playerCash_ = j.value("cash", playerCash_);
    if (j.contains("ownedSuits") && j["ownedSuits"].is_array()) {
      for (size_t si = 0; si < ownedSuits_.size() && si < j["ownedSuits"].size(); ++si) {
        if (j["ownedSuits"][si].is_boolean()) ownedSuits_[si] = j["ownedSuits"][si].get<bool>();
      }
      ownedSuits_[0] = true;
    }
    ironPit_.tier = std::clamp(j.value("ironPitTier", ironPit_.tier), 1, 5);
    ironPit_.wins = j.value("ironPitWins", ironPit_.wins);
    timeOfDayHours_ = j.value("timeOfDayHours", timeOfDayHours_);
    playerSuit_ = static_cast<PlayerSuitPreset>(std::clamp(j.value("playerSuit", static_cast<int>(playerSuit_)), 0, kPlayerSuitCount - 1));
    firstPersonMode_ = j.value("firstPersonMode", firstPersonMode_);
    storyStep_ = std::clamp(j.value("storyStep", storyStep_), 0, 9);
    difficulty_ = static_cast<DifficultyMode>(std::clamp(j.value("difficulty", static_cast<int>(difficulty_)), 0, 2));
    epilogueChoice_ = static_cast<EpilogueChoice>(std::clamp(j.value("epilogueChoice", static_cast<int>(epilogueChoice_)), 0, 2));

    if (j.contains("upgrades") && j["upgrades"].is_array()) {
      for (size_t i = 0; i < upgradeLevels_.size() && i < j["upgrades"].size(); ++i) {
        upgradeLevels_[i] = std::clamp(j["upgrades"][i].get<int>(), 0, 4);
      }
    }
    if (j.contains("bodyStats") && j["bodyStats"].is_array()) {
      for (size_t i = 0; i < bodyStats_.size() && i < j["bodyStats"].size(); ++i) {
        bodyStats_[i] = std::clamp(j["bodyStats"][i].get<float>(), 1.0f, 100.0f);
      }
    }

    if (j.contains("weapons") && j["weapons"].is_array()) {
      for (size_t wi = 0; wi < weapons_.size(); ++wi) {
        auto& w = weapons_[wi];
        for (const auto& jw : j["weapons"]) {
          if (jw.value("id", "") == w.id) {
            w.unlocked = jw.value("unlocked", w.unlocked);
            if (!w.isMelee && jw.contains("optic")) {
              const auto fin = static_cast<WeaponFinishKind>(std::clamp(jw.value("finish", static_cast<int>(w.finish)), 0, kWeaponFinishCount - 1));
              configureWeaponSlot(
                static_cast<int>(wi),
                static_cast<WeaponOpticKind>(std::clamp(jw.value("optic", static_cast<int>(w.optic)), 0, kWeaponOpticCount - 1)),
                static_cast<WeaponMuzzleKind>(std::clamp(jw.value("muzzle", static_cast<int>(w.muzzle)), 0, kWeaponMuzzleCount - 1)),
                static_cast<WeaponUnderbarrelKind>(std::clamp(jw.value("underbarrel", static_cast<int>(w.underbarrel)), 0, kWeaponUnderbarrelCount - 1)),
                static_cast<WeaponMagKind>(std::clamp(jw.value("magKind", static_cast<int>(w.mag)), 0, kWeaponMagCount - 1)),
                fin);
              const auto bFin = static_cast<WeaponFinishKind>(std::clamp(jw.value("bodyFinish", static_cast<int>(fin)), 0, kWeaponFinishCount - 1));
              const auto aFin = static_cast<WeaponFinishKind>(std::clamp(jw.value("accentFinish", static_cast<int>(w.accentFinish)), 0, kWeaponFinishCount - 1));
              const auto hFin = static_cast<WeaponFinishKind>(std::clamp(jw.value("hardwareFinish", static_cast<int>(w.hardwareFinish)), 0, kWeaponFinishCount - 1));
              const float sheen = std::clamp(jw.value("surfaceSheen", w.surfaceSheen), 0.0f, 1.0f);
              const uint8_t retIdx = static_cast<uint8_t>(std::clamp(jw.value("reticleColorIdx", static_cast<int>(w.reticleColorIdx)), 0, kWeaponReticleColorCount - 1));
              configureWeaponZones(static_cast<int>(wi), bFin, aFin, hFin, sheen, retIdx);
            }
            w.magAmmo = std::clamp(jw.value("mag", w.magAmmo), 0, w.magSize);
            w.reserveAmmo = std::clamp(jw.value("reserve", w.reserveAmmo), 0, w.reserveMax);
          }
        }
      }
    }
    recomputePlayerDerivedStats();
    playerHp_ = std::clamp(j.value("hp", playerHp_), 10.0f, playerMaxHp_);
    playerArmor_ = std::clamp(j.value("armor", playerArmor_), 0.0f, 100.0f);

    if (j.contains("storyChapters") && j["storyChapters"].is_array()) {
      for (const auto& jc : j["storyChapters"]) {
        const int idx = jc.value("chapter", -1);
        if (idx >= 0 && idx < static_cast<int>(storyChapters_.size())) {
          auto& ch = storyChapters_[static_cast<size_t>(idx)];
          ch.completed = jc.value("completed", ch.completed);
          const std::string rk = jc.value("bestRank", "-");
          ch.bestRank = rk.empty() ? '-' : rk[0];
          ch.ghostCleared = jc.value("ghostCleared", ch.ghostCleared);
        }
      }
    }
    if (j.contains("contracts") && j["contracts"].is_array()) {
      for (const auto& jc : j["contracts"]) {
        const std::string id = jc.value("id", "");
        for (auto& c : contracts_) {
          if (c.id == id) c.completed = jc.value("completed", c.completed);
        }
      }
    }
    if (j.contains("races") && j["races"].is_array()) {
      for (const auto& jr : j["races"]) {
        const std::string id = jr.value("id", "");
        for (auto& r : races_) {
          if (r.id == id) r.won = jr.value("won", r.won);
        }
      }
    }
    if (j.contains("apartments") && j["apartments"].is_array()) {
      for (const auto& ja : j["apartments"]) {
        const std::string id = ja.value("id", "");
        for (auto& apt : apartments_) {
          if (apt.id == id) apt.owned = ja.value("owned", apt.owned);
        }
      }
    }
    if (j.contains("collectedStashes") && j["collectedStashes"].is_array()) {
      stashesFound_ = 0;
      for (auto& cp : collectibles_) {
        if (cp.kind == CollectibleKind::Stash) cp.collected = false;
      }
      for (const auto& sid : j["collectedStashes"]) {
        const std::string id = sid.get<std::string>();
        for (auto& cp : collectibles_) {
          if (cp.kind == CollectibleKind::Stash && cp.id == id && !cp.collected) {
            cp.collected = true;
            ++stashesFound_;
          }
        }
      }
    }
    if (j.contains("speedTraps") && j["speedTraps"].is_array()) {
      for (const auto& jt : j["speedTraps"]) {
        const std::string id = jt.value("id", "");
        for (auto& tr : speedTraps_) {
          if (tr.id == id) tr.bestKmh = jt.value("bestKmh", tr.bestKmh);
        }
      }
    }
    randomEventsResolved_ = j.value("randomEventsResolved", randomEventsResolved_);
    return true;
  } catch (...) {
    return false;
  }
}

} // namespace westgate
