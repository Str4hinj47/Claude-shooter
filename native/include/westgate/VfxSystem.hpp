#pragma once

#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>

namespace westgate {

enum class VfxTexLayer : uint8_t {
  FireFlipbook4x4 = 0, // tx_fire_flipbook01_1024.png (4x4 animated fireball)
  SmokeVolumetric = 1, // tx_smoke01_256.png (billowing smoke / steam / dust / burnout)
  ShockwaveRing   = 2, // tx_shockring01_256.png (supersonic radial shockwave)
  StarburstHit    = 3, // tx_hit01_256.png (star-petal muzzle flash & detonation flash)
  SoftGlowStreak  = 4, // tx_glow01_128.png (sparks, embers, bullet tracers)
  FoamSpray       = 5, // tx_foam01.png (hydrant geyser & boat water spray)
  ScorchCrack     = 6, // tx_crack01_256.png (blast crater & bullet impact crack)
  BloodAndSkid    = 7, // procedural organic blood pool (uv.x<0.5) & tire skidmark (uv.x>=0.5)
};

enum class VfxQuadMode : uint8_t {
  CameraBillboard = 0,
  AxisRibbon      = 1,
  WorldQuad       = 2,
};

/**
 * 64-byte GPU-instanced HDR particle / decal quad uploaded directly to WebGPU.
 */
struct VfxQuadInstance {
  glm::vec4 posAndMode{0.0f};   // xyz = world center, w = packed mode (0=billboard, 1=ribbon, 2=worldQuad)
  glm::vec4 axisU{1.0f, 0.0f, 0.0f, 0.0f}; // mode 0: (halfW, halfH, cosRoll, sinRoll); mode 1: (dir*halfLen, halfWidth); mode 2: (worldRight*halfW, 0)
  glm::vec4 axisV{0.0f, 1.0f, 0.0f, 0.0f}; // mode 2: (worldForward*halfH, 0); uv sub-rect override if w > 0: (u0, v0, uSpan, vSpan)
  glm::vec4 color{1.0f};        // rgba linear HDR color & opacity
  glm::vec4 params{0.0f};       // x = texLayer (0..7), y = flipbookFrame (0..15.99), z = blackbodyFireMix (0..1), w = softEdgeBoost
};
static_assert(sizeof(VfxQuadInstance) == 80, "VfxQuadInstance must be 80 bytes");

struct VfxPointLightFlash {
  glm::vec3 position{0.0f};
  float radius = 12.0f;
  glm::vec3 color{1.0f, 0.55f, 0.18f};
  float intensity = 6.0f;
};

/**
 * Native Effekseer (`Effekseer::Manager` + `.efkefc` runtime) + High-Density HDR Combat & Vehicle VFX System.
 * Replaces all legacy placeholder cubes with genuine Effekseer effect instances, 16-frame animated fireball
 * flipbooks, supersonic shockwaves, mushroom smoke columns, star-petal muzzle flashes, tracers, blood pools & tire skidmarks.
 */
class VfxSystem {
 public:
  VfxSystem();
  ~VfxSystem();

  VfxSystem(const VfxSystem&) = delete;
  VfxSystem& operator=(const VfxSystem&) = delete;

  bool init(const std::string& assetsRoot);
  void shutdown();

  void clearAll();
  void update(float dt);

  // High-impact gameplay VFX emitters
  void spawnExplosion(const glm::vec3& pos, float groundY, float scale = 1.0f);
  void spawnMuzzleFlash(const glm::vec3& muzzlePos, const glm::vec3& fireDir, float caliberScale = 1.0f);
  void spawnBulletTracer(const glm::vec3& startPos, const glm::vec3& endPos, const glm::vec3& color = {1.0f, 0.82f, 0.38f});
  void spawnBulletImpact(const glm::vec3& pos, const glm::vec3& normal, bool hitMetal, bool hitFlesh);
  void spawnBloodBurst(const glm::vec3& hitPos, const glm::vec3& sprayDir, float groundY, bool fatalPool);
  void spawnVehicleDamagePlume(const glm::vec3& hoodPos, const glm::vec3& carVel, float hpRatio01, bool onFire);
  void spawnTireSmokeAndSkid(const glm::vec3& contactPos, const glm::vec3& wheelFwdXZ, const glm::vec3& wheelRightXZ, float slipIntensity, bool emitSmoke);
  void spawnWaterSpray(const glm::vec3& pos, const glm::vec3& vel, float size = 0.85f);
  void spawnGlassShardBurst(const glm::vec3& pos, const glm::vec3& normal);
  void setPrecipitationState(float rain01, float snow01, float windX, float timeSec, float groundNearY, bool sheltered);

  /** Gather sorted/batched GPU quad instances for WebGPU Alpha & Additive HDR passes. */
  void buildRenderBatches(
    const glm::vec3& camPos,
    std::vector<VfxQuadInstance>& outAlphaQuads,
    std::vector<VfxQuadInstance>& outAdditiveQuads,
    std::vector<VfxPointLightFlash>& outDynamicLights
  ) const;

  bool effekseerInitialized() const;
  uint32_t loadedEfkCount() const;
  uint32_t activeParticleCount() const;
  uint32_t activeDecalCount() const;
  std::vector<VfxPointLightFlash> activeLights() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace westgate
