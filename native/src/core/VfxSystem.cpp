#include "westgate/VfxSystem.hpp"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include <Effekseer.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <glm/gtc/constants.hpp>

namespace westgate {

namespace {

constexpr size_t kMaxLiveParticles = 3072;
constexpr size_t kMaxGroundDecals  = 384;
constexpr size_t kMaxSkidSegments  = 512;

struct LiveParticle {
  glm::vec3 pos{0.0f};
  glm::vec3 vel{0.0f};
  glm::vec4 colorStart{1.0f};
  glm::vec4 colorEnd{0.0f};
  float sizeStart = 0.5f;
  float sizeEnd = 1.5f;
  float age = 0.0f;
  float life = 1.0f;
  float roll = 0.0f;
  float rollSpeed = 0.0f;
  float gravity = 0.0f;
  float drag = 0.0f;
  float bounceFloorY = -1e5f;
  float stretchByVel = 0.0f;
  VfxTexLayer layer = VfxTexLayer::SmokeVolumetric;
  VfxQuadMode mode = VfxQuadMode::CameraBillboard;
  glm::vec3 worldRight{1.0f, 0.0f, 0.0f};
  glm::vec3 worldUp{0.0f, 0.0f, 1.0f};
  bool additive = false;
  bool flipbook4x4 = false;
  float blackbodyMix = 0.0f;
};

struct GroundDecal {
  glm::vec3 pos{0.0f};
  glm::vec3 rightVec{1.0f, 0.0f, 0.0f};
  glm::vec3 fwdVec{0.0f, 0.0f, 1.0f};
  glm::vec4 color{1.0f};
  glm::vec4 uvSubRect{0.0f, 0.0f, 1.0f, 1.0f};
  VfxTexLayer layer = VfxTexLayer::ScorchCrack;
  float startRadius = 0.4f;
  float targetRadius = 1.2f;
  float growDuration = 0.35f;
  float age = 0.0f;
  float life = 18.0f;
};

struct TransientFlashLight {
  glm::vec3 pos{0.0f};
  glm::vec3 color{1.0f, 0.55f, 0.18f};
  float radius = 16.0f;
  float peakIntensity = 12.0f;
  float age = 0.0f;
  float life = 0.45f;
};

class NullEfkTexture : public Effekseer::Backend::Texture {};

class HeadlessEfkTextureLoader final : public Effekseer::TextureLoader {
 public:
  Effekseer::TextureRef Load(const char16_t* /*path*/, Effekseer::TextureType /*textureType*/) override {
    auto tex = Effekseer::MakeRefPtr<Effekseer::Texture>();
    tex->SetBackend(Effekseer::MakeRefPtr<NullEfkTexture>());
    return tex;
  }
  Effekseer::TextureRef Load(const void* /*data*/, int32_t /*size*/, Effekseer::TextureType /*textureType*/, bool /*isMipMapEnabled*/) override {
    auto tex = Effekseer::MakeRefPtr<Effekseer::Texture>();
    tex->SetBackend(Effekseer::MakeRefPtr<NullEfkTexture>());
    return tex;
  }
};

class WgpuEfkSpriteRenderer final : public Effekseer::SpriteRenderer {
 public:
  WgpuEfkSpriteRenderer(std::vector<VfxQuadInstance>* addOut, std::vector<VfxQuadInstance>* alphaOut)
      : addOut_(addOut), alphaOut_(alphaOut) {}

  void Rendering(const NodeParameter& parameter, const InstanceParameter& inst, void* /*userData*/) override {
    if (!addOut_ || !alphaOut_) return;
    Effekseer::SIMD::Vec3f s, t;
    Effekseer::SIMD::Mat43f r;
    inst.SRTMatrix43.GetSRT(s, r, t);
    const glm::vec3 pos(t.GetX(), t.GetY(), t.GetZ());
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return;

    const float sx = std::clamp(std::abs(s.GetX()) * parameter.Maginification * 0.5f, 0.03f, 18.0f);
    const float sy = std::clamp(std::abs(s.GetY()) * parameter.Maginification * 0.5f, 0.03f, 18.0f);
    const bool isAdd = !parameter.BasicParameterPtr ||
                       parameter.BasicParameterPtr->AlphaBlend == Effekseer::AlphaBlendType::Add;

    VfxQuadInstance q{};
    q.posAndMode = glm::vec4(pos, static_cast<float>(VfxQuadMode::CameraBillboard));
    q.axisU = glm::vec4(sx, sy, 1.0f, 0.0f);
    q.axisV = glm::vec4(0.0f);
    const float hdrGain = isAdd ? 2.2f : 1.0f;
    q.color = glm::vec4(
      (static_cast<float>(inst.AllColor.R) / 255.0f) * hdrGain,
      (static_cast<float>(inst.AllColor.G) / 255.0f) * hdrGain,
      (static_cast<float>(inst.AllColor.B) / 255.0f) * hdrGain,
      static_cast<float>(inst.AllColor.A) / 255.0f
    );
    if (q.color.a < 0.01f) return;
    q.params = glm::vec4(
      static_cast<float>(isAdd ? VfxTexLayer::SoftGlowStreak : VfxTexLayer::SmokeVolumetric),
      0.0f,
      0.0f,
      1.0f
    );
    auto& dst = isAdd ? *addOut_ : *alphaOut_;
    if (dst.size() < 2048) dst.push_back(q);
  }

 private:
  std::vector<VfxQuadInstance>* addOut_ = nullptr;
  std::vector<VfxQuadInstance>* alphaOut_ = nullptr;
};

class WgpuEfkRingRenderer final : public Effekseer::RingRenderer {
 public:
  WgpuEfkRingRenderer(std::vector<VfxQuadInstance>* addOut, std::vector<VfxQuadInstance>* alphaOut)
      : addOut_(addOut), alphaOut_(alphaOut) {}

  void Rendering(const NodeParameter& parameter, const InstanceParameter& inst, void* /*userData*/) override {
    if (!addOut_ || !alphaOut_) return;
    Effekseer::SIMD::Vec3f s, t;
    Effekseer::SIMD::Mat43f r;
    inst.SRTMatrix43.GetSRT(s, r, t);
    const glm::vec3 pos(t.GetX(), t.GetY(), t.GetZ());
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return;

    const float outerR = std::clamp(std::hypot(inst.OuterLocation.GetX(), inst.OuterLocation.GetY()) *
                                      std::max(std::abs(s.GetX()), std::abs(s.GetZ())) * parameter.Maginification,
                                    0.15f, 26.0f);
    VfxQuadInstance q{};
    q.posAndMode = glm::vec4(pos, static_cast<float>(VfxQuadMode::WorldQuad));
    q.axisU = glm::vec4(outerR, 0.0f, 0.0f, 0.0f);
    q.axisV = glm::vec4(0.0f, 0.0f, outerR, 0.0f);
    q.color = glm::vec4(
      (static_cast<float>(inst.CenterColor.R) / 255.0f) * 2.4f,
      (static_cast<float>(inst.CenterColor.G) / 255.0f) * 2.4f,
      (static_cast<float>(inst.CenterColor.B) / 255.0f) * 2.4f,
      static_cast<float>(inst.CenterColor.A) / 255.0f
    );
    if (q.color.a < 0.01f) return;
    q.params = glm::vec4(static_cast<float>(VfxTexLayer::ShockwaveRing), 0.0f, 0.0f, 1.0f);
    if (addOut_->size() < 2048) addOut_->push_back(q);
  }

 private:
  std::vector<VfxQuadInstance>* addOut_ = nullptr;
  std::vector<VfxQuadInstance>* alphaOut_ = nullptr;
};

std::u16string utf8ToU16Ascii(const std::string& s) {
  std::u16string out;
  out.reserve(s.size());
  for (unsigned char c : s) out.push_back(static_cast<char16_t>(c));
  return out;
}

Effekseer::EffectRef loadEfkFromDisk(Effekseer::ManagerRef& mgr, const std::filesystem::path& filePath, float magnification) {
  std::ifstream ifs(filePath, std::ios::binary | std::ios::ate);
  if (!ifs) return nullptr;
  const std::streamsize sz = ifs.tellg();
  if (sz <= 16 || sz > 8 * 1024 * 1024) return nullptr;
  ifs.seekg(0, std::ios::beg);
  std::vector<uint8_t> buf(static_cast<size_t>(sz));
  if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) return nullptr;
  const std::u16string dirU16 = utf8ToU16Ascii(filePath.parent_path().generic_string());
  return Effekseer::Effect::Create(mgr, buf.data(), static_cast<int32_t>(buf.size()), magnification, dirU16.c_str());
}

} // namespace

struct VfxSystem::Impl {
  Effekseer::ManagerRef efkManager;
  Effekseer::EffectRef efkFireworksBurst;
  Effekseer::EffectRef efkShockRing;
  Effekseer::EffectRef efkBillboardSpark;
  Effekseer::EffectRef efkLaserFlash;
  uint32_t loadedEfkCount = 0;

  std::vector<VfxQuadInstance> efkAdditiveQuads;
  std::vector<VfxQuadInstance> efkAlphaQuads;

  std::vector<LiveParticle> particles;
  std::vector<GroundDecal> decals;
  std::vector<GroundDecal> skidmarks;
  std::vector<TransientFlashLight> flashLights;

  float precipRain01 = 0.0f;
  float precipSnow01 = 0.0f;
  float precipWindX = 0.0f;
  float precipTimeSec = 0.0f;
  float precipGroundY = 0.0f;
  bool precipSheltered = false;
  size_t nextDecalRingIdx = 0;
  size_t nextSkidRingIdx = 0;
  uint32_t rng = 0xA511E9B3u;

  float rand01() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return static_cast<float>(rng & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
  }
  float randSigned() { return rand01() * 2.0f - 1.0f; }

  void pushParticle(const LiveParticle& p) {
    if (particles.size() >= kMaxLiveParticles) {
      // Overwrite oldest short-lived particle to guarantee constant upper bound at 120 FPS
      particles[static_cast<size_t>(rand01() * static_cast<float>(kMaxLiveParticles - 1))] = p;
    } else {
      particles.push_back(p);
    }
  }

  void pushDecal(const GroundDecal& d, bool isSkid) {
    auto& vec = isSkid ? skidmarks : decals;
    size_t& ring = isSkid ? nextSkidRingIdx : nextDecalRingIdx;
    const size_t cap = isSkid ? kMaxSkidSegments : kMaxGroundDecals;
    if (vec.size() < cap) {
      vec.push_back(d);
    } else {
      vec[ring % cap] = d;
      ++ring;
    }
  }
};

VfxSystem::VfxSystem() : impl_(std::make_unique<Impl>()) {}
VfxSystem::~VfxSystem() { shutdown(); }

bool VfxSystem::init(const std::string& assetsRoot) {
  shutdown();

  impl_->particles.reserve(kMaxLiveParticles);
  impl_->decals.reserve(kMaxGroundDecals);
  impl_->skidmarks.reserve(kMaxSkidSegments);
  impl_->efkAdditiveQuads.reserve(1024);
  impl_->efkAlphaQuads.reserve(512);

  // Initialize official Effekseer C++ runtime (`Effekseer::Manager`) + custom WebGPU Sprite & Ring renderers!
  impl_->efkManager = Effekseer::Manager::Create(2048);
  if (impl_->efkManager != nullptr) {
    impl_->efkManager->SetSpriteRenderer(Effekseer::MakeRefPtr<WgpuEfkSpriteRenderer>(&impl_->efkAdditiveQuads, &impl_->efkAlphaQuads));
    impl_->efkManager->SetRingRenderer(Effekseer::MakeRefPtr<WgpuEfkRingRenderer>(&impl_->efkAdditiveQuads, &impl_->efkAlphaQuads));
    impl_->efkManager->SetTextureLoader(Effekseer::MakeRefPtr<HeadlessEfkTextureLoader>());

    const std::filesystem::path root(assetsRoot.empty() ? "public" : assetsRoot);
    const std::filesystem::path efkDir = std::filesystem::exists(root / "vfx" / "effects")
      ? (root / "vfx" / "effects")
      : std::filesystem::path("public/vfx/effects");

    impl_->efkFireworksBurst = loadEfkFromDisk(impl_->efkManager, efkDir / "Simple_Turbulence_Fireworks.efkefc", 0.55f);
    impl_->efkShockRing = loadEfkFromDisk(impl_->efkManager, efkDir / "Simple_Ring_Shape1.efkefc", 0.85f);
    impl_->efkBillboardSpark = loadEfkFromDisk(impl_->efkManager, efkDir / "Simple_Sprite_BillBoard.efkefc", 0.35f);
    impl_->efkLaserFlash = loadEfkFromDisk(impl_->efkManager, efkDir / "Laser01.efkefc", 0.28f);

    impl_->loadedEfkCount =
      (impl_->efkFireworksBurst != nullptr ? 1u : 0u) +
      (impl_->efkShockRing != nullptr ? 1u : 0u) +
      (impl_->efkBillboardSpark != nullptr ? 1u : 0u) +
      (impl_->efkLaserFlash != nullptr ? 1u : 0u);
  }
  return impl_->efkManager != nullptr;
}

void VfxSystem::shutdown() {
  if (impl_->efkManager != nullptr) {
    impl_->efkManager->StopAllEffects();
  }
  impl_->efkFireworksBurst = nullptr;
  impl_->efkShockRing = nullptr;
  impl_->efkBillboardSpark = nullptr;
  impl_->efkLaserFlash = nullptr;
  impl_->efkManager = nullptr;
  impl_->loadedEfkCount = 0;
  clearAll();
}

void VfxSystem::clearAll() {
  if (impl_->efkManager != nullptr) {
    impl_->efkManager->StopAllEffects();
  }
  impl_->efkAdditiveQuads.clear();
  impl_->efkAlphaQuads.clear();
  impl_->particles.clear();
  impl_->decals.clear();
  impl_->skidmarks.clear();
  impl_->flashLights.clear();
}

void VfxSystem::update(float dt) {
  const float safeDt = std::clamp(std::isfinite(dt) ? dt : (1.0f / 60.0f), 0.0001f, 0.05f);

  // 1. Step official Effekseer C++ node simulation & harvest GPU quads
  impl_->efkAdditiveQuads.clear();
  impl_->efkAlphaQuads.clear();
  if (impl_->efkManager != nullptr) {
    impl_->efkManager->Update(safeDt * 60.0f);
    impl_->efkManager->Draw();
  }

  // 2. Step high-density flipbook fireballs, smoke plumes, shockwaves & bouncing sparks
  size_t writeP = 0;
  for (size_t i = 0; i < impl_->particles.size(); ++i) {
    LiveParticle p = impl_->particles[i];
    p.age += safeDt;
    if (p.age >= p.life) continue;

    p.vel.y -= p.gravity * safeDt;
    if (p.drag > 0.0f) {
      p.vel *= std::max(0.0f, 1.0f - p.drag * safeDt);
    }
    p.pos += p.vel * safeDt;
    p.roll += p.rollSpeed * safeDt;

    if (p.pos.y < p.bounceFloorY && p.vel.y < 0.0f) {
      p.pos.y = p.bounceFloorY;
      p.vel.y = -p.vel.y * 0.42f;
      p.vel.x *= 0.68f;
      p.vel.z *= 0.68f;
    }

    impl_->particles[writeP++] = p;
  }
  impl_->particles.resize(writeP);

  // 3. Age persistent ground decals & dynamic explosion/muzzle lights
  auto ageDecalPool = [&](std::vector<GroundDecal>& pool) {
    size_t w = 0;
    for (size_t i = 0; i < pool.size(); ++i) {
      pool[i].age += safeDt;
      if (pool[i].age < pool[i].life) {
        if (w != i) pool[w] = pool[i];
        ++w;
      }
    }
    pool.resize(w);
  };
  ageDecalPool(impl_->decals);
  ageDecalPool(impl_->skidmarks);

  size_t wL = 0;
  for (size_t i = 0; i < impl_->flashLights.size(); ++i) {
    impl_->flashLights[i].age += safeDt;
    if (impl_->flashLights[i].age < impl_->flashLights[i].life) {
      if (wL != i) impl_->flashLights[wL] = impl_->flashLights[i];
      ++wL;
    }
  }
  impl_->flashLights.resize(wL);
}

void VfxSystem::spawnExplosion(const glm::vec3& pos, float groundY, float scale) {
  const float s = std::clamp(scale, 0.35f, 3.0f);

  // 1. Trigger live Effekseer `.efkefc` turbulence burst + shockwave ring!
  if (impl_->efkManager != nullptr) {
    if (impl_->efkFireworksBurst != nullptr) {
      const Effekseer::Handle h = impl_->efkManager->Play(impl_->efkFireworksBurst, pos.x, pos.y + 0.6f * s, pos.z);
      impl_->efkManager->SetScale(h, 0.75f * s, 0.75f * s, 0.75f * s);
    }
    if (impl_->efkShockRing != nullptr) {
      const Effekseer::Handle h2 = impl_->efkManager->Play(impl_->efkShockRing, pos.x, groundY + 0.14f, pos.z);
      impl_->efkManager->SetScale(h2, 1.35f * s, 1.35f * s, 1.35f * s);
    }
  }

  // 2. Intense HDR dynamic explosion point light
  impl_->flashLights.push_back({
    pos + glm::vec3(0.0f, 1.4f * s, 0.0f),
    glm::vec3(1.0f, 0.56f, 0.16f),
    28.0f * s,
    22.0f * s,
    0.0f,
    0.62f
  });

  // 3. Blinding initial detonation starburst flash (`tx_hit01_256.png`)
  {
    LiveParticle flash{};
    flash.pos = pos + glm::vec3(0.0f, 0.7f * s, 0.0f);
    flash.colorStart = glm::vec4(4.5f, 3.6f, 1.9f, 1.0f);
    flash.colorEnd = glm::vec4(2.2f, 0.7f, 0.1f, 0.0f);
    flash.sizeStart = 1.6f * s;
    flash.sizeEnd = 7.8f * s;
    flash.life = 0.16f;
    flash.roll = impl_->rand01() * 6.28f;
    flash.layer = VfxTexLayer::StarburstHit;
    flash.additive = true;
    impl_->pushParticle(flash);
  }

  // 4. Supersonic expanding ground & air shockwave rings (`tx_shockring01_256.png`)
  for (int ri = 0; ri < 2; ++ri) {
    LiveParticle ring{};
    ring.pos = glm::vec3(pos.x, (ri == 0 ? groundY + 0.12f : pos.y + 0.9f * s), pos.z);
    ring.colorStart = (ri == 0) ? glm::vec4(2.8f, 1.65f, 0.72f, 0.95f) : glm::vec4(1.9f, 1.4f, 1.0f, 0.75f);
    ring.colorEnd = glm::vec4(0.6f, 0.3f, 0.1f, 0.0f);
    ring.sizeStart = 0.8f * s;
    ring.sizeEnd = (ri == 0 ? 13.5f : 9.8f) * s;
    ring.life = (ri == 0 ? 0.38f : 0.28f);
    ring.layer = VfxTexLayer::ShockwaveRing;
    ring.mode = VfxQuadMode::WorldQuad;
    ring.worldRight = glm::vec3(1.0f, 0.0f, 0.0f);
    ring.worldUp = glm::vec3(0.0f, 0.0f, 1.0f);
    ring.additive = true;
    impl_->pushParticle(ring);
  }

  // 5. Multi-lobe rolling 16-frame animated fireballs (`tx_fire_flipbook01_1024.png` + blackbody thermal gradient!)
  for (int fi = 0; fi < 16; ++fi) {
    const float ang = impl_->rand01() * 6.2831853f;
    const float rad = impl_->rand01() * 1.9f * s;
    LiveParticle fb{};
    fb.pos = pos + glm::vec3(std::cos(ang) * rad, (0.35f + impl_->rand01() * 1.3f) * s, std::sin(ang) * rad);
    fb.vel = glm::vec3(std::cos(ang) * (2.2f + impl_->rand01() * 4.8f) * s,
                       (3.8f + impl_->rand01() * 6.4f) * s,
                       std::sin(ang) * (2.2f + impl_->rand01() * 4.8f) * s);
    fb.drag = 2.6f;
    fb.gravity = -1.6f; // Buoyant rising fireball!
    fb.colorStart = glm::vec4(3.2f, 2.2f, 1.15f, 1.0f);
    fb.colorEnd = glm::vec4(0.85f, 0.18f, 0.03f, 0.0f);
    fb.sizeStart = (1.15f + impl_->rand01() * 0.9f) * s;
    fb.sizeEnd = (3.4f + impl_->rand01() * 1.9f) * s;
    fb.life = 0.52f + impl_->rand01() * 0.55f;
    fb.roll = impl_->rand01() * 6.28f;
    fb.rollSpeed = impl_->randSigned() * 2.2f;
    fb.layer = VfxTexLayer::FireFlipbook4x4;
    fb.additive = true;
    fb.flipbook4x4 = true;
    fb.blackbodyMix = 1.0f;
    impl_->pushParticle(fb);
  }

  // 6. Towering billowing dark-charcoal mushroom smoke column (`tx_smoke01_256.png`)
  for (int si = 0; si < 22; ++si) {
    const float ang = impl_->rand01() * 6.2831853f;
    const float spread = impl_->rand01() * 2.4f * s;
    LiveParticle sm{};
    sm.pos = pos + glm::vec3(std::cos(ang) * spread, (0.5f + impl_->rand01() * 1.6f) * s, std::sin(ang) * spread);
    sm.vel = glm::vec3(std::cos(ang) * (1.2f + impl_->rand01() * 3.2f) * s,
                       (2.4f + impl_->rand01() * 4.8f) * s,
                       std::sin(ang) * (1.2f + impl_->rand01() * 3.2f) * s);
    sm.drag = 1.15f;
    sm.gravity = -0.85f;
    const float warmGlow = (si < 6) ? 0.32f : 0.0f;
    sm.colorStart = glm::vec4(0.16f + warmGlow, 0.13f + warmGlow * 0.45f, 0.11f, 0.86f);
    sm.colorEnd = glm::vec4(0.08f, 0.08f, 0.09f, 0.0f);
    sm.sizeStart = (1.3f + impl_->rand01() * 1.0f) * s;
    sm.sizeEnd = (4.6f + impl_->rand01() * 2.8f) * s;
    sm.life = 2.4f + impl_->rand01() * 2.4f;
    sm.roll = impl_->rand01() * 6.28f;
    sm.rollSpeed = impl_->randSigned() * 0.85f;
    sm.layer = VfxTexLayer::SmokeVolumetric;
    sm.additive = false;
    impl_->pushParticle(sm);
  }

  // 7. 44 High-velocity incandescent bouncing spark ribbons (`tx_glow01_128.png`)
  for (int ki = 0; ki < 44; ++ki) {
    const float ang = impl_->rand01() * 6.2831853f;
    const float elev = 0.20f + impl_->rand01() * 0.78f;
    const float spd = (9.0f + impl_->rand01() * 19.0f) * s;
    LiveParticle sp{};
    sp.pos = pos + glm::vec3(0.0f, 0.55f * s, 0.0f);
    sp.vel = glm::normalize(glm::vec3(std::cos(ang) * (1.0f - elev * 0.45f), elev, std::sin(ang) * (1.0f - elev * 0.45f))) * spd;
    sp.gravity = 18.5f;
    sp.drag = 0.45f;
    sp.bounceFloorY = groundY + 0.04f;
    sp.colorStart = glm::vec4(4.2f, 2.5f, 0.85f, 1.0f);
    sp.colorEnd = glm::vec4(1.8f, 0.35f, 0.04f, 0.0f);
    sp.sizeStart = 0.075f * s;
    sp.sizeEnd = 0.035f * s;
    sp.stretchByVel = 0.055f;
    sp.life = 0.65f + impl_->rand01() * 0.85f;
    sp.layer = VfxTexLayer::SoftGlowStreak;
    sp.mode = VfxQuadMode::AxisRibbon;
    sp.additive = true;
    impl_->pushParticle(sp);
  }

  // 8. Persistent charred asphalt blast crater decal (`tx_crack01_256.png`)
  {
    const float rot = impl_->rand01() * 6.2831853f;
    GroundDecal crater{};
    crater.pos = glm::vec3(pos.x, groundY + 0.035f, pos.z);
    crater.rightVec = glm::vec3(std::cos(rot), 0.0f, std::sin(rot));
    crater.fwdVec = glm::vec3(-std::sin(rot), 0.0f, std::cos(rot));
    crater.color = glm::vec4(0.05f, 0.045f, 0.04f, 0.92f);
    crater.layer = VfxTexLayer::ScorchCrack;
    crater.startRadius = 1.6f * s;
    crater.targetRadius = 3.8f * s;
    crater.growDuration = 0.12f;
    crater.life = 45.0f;
    impl_->pushDecal(crater, false);
  }
}

void VfxSystem::spawnMuzzleFlash(const glm::vec3& muzzlePos, const glm::vec3& fireDir, float caliberScale) {
  const float s = std::clamp(caliberScale, 0.5f, 2.2f);
  const glm::vec3 fwd = glm::length(fireDir) > 1e-4f ? glm::normalize(fireDir) : glm::vec3(0.0f, 0.0f, 1.0f);
  const glm::vec3 upRef = (std::abs(fwd.y) > 0.92f) ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
  const glm::vec3 right = glm::normalize(glm::cross(upRef, fwd));
  const glm::vec3 up = glm::normalize(glm::cross(fwd, right));

  // Front star-petal flash (`tx_hit01_256.png`)
  LiveParticle star{};
  star.pos = muzzlePos + fwd * (0.10f * s);
  star.colorStart = glm::vec4(4.2f, 3.1f, 1.35f, 1.0f);
  star.colorEnd = glm::vec4(2.0f, 0.8f, 0.15f, 0.0f);
  star.sizeStart = 0.24f * s;
  star.sizeEnd = 0.42f * s;
  star.life = 0.048f;
  star.roll = impl_->rand01() * 6.28f;
  star.layer = VfxTexLayer::StarburstHit;
  star.additive = true;
  impl_->pushParticle(star);

  // Sideways axial muzzle jet spear (`AxisRibbon`)
  LiveParticle spear{};
  spear.pos = muzzlePos + fwd * (0.28f * s);
  spear.vel = fwd * 4.5f;
  spear.colorStart = glm::vec4(3.8f, 2.5f, 0.95f, 0.95f);
  spear.colorEnd = glm::vec4(1.4f, 0.4f, 0.05f, 0.0f);
  spear.sizeStart = 0.09f * s;
  spear.sizeEnd = 0.04f * s;
  spear.stretchByVel = 0.075f * s;
  spear.life = 0.045f;
  spear.layer = VfxTexLayer::SoftGlowStreak;
  spear.mode = VfxQuadMode::AxisRibbon;
  spear.additive = true;
  impl_->pushParticle(spear);

  // Crisp propellant gunsmoke wisp (`tx_smoke01_256.png`)
  LiveParticle smoke{};
  smoke.pos = muzzlePos + fwd * 0.18f;
  smoke.vel = fwd * 1.4f + up * 0.55f + right * (impl_->randSigned() * 0.35f);
  smoke.drag = 2.5f;
  smoke.gravity = -0.45f;
  smoke.colorStart = glm::vec4(0.72f, 0.72f, 0.75f, 0.34f);
  smoke.colorEnd = glm::vec4(0.55f, 0.56f, 0.58f, 0.0f);
  smoke.sizeStart = 0.12f * s;
  smoke.sizeEnd = 0.52f * s;
  smoke.life = 0.38f;
  smoke.roll = impl_->rand01() * 6.28f;
  smoke.layer = VfxTexLayer::SmokeVolumetric;
  impl_->pushParticle(smoke);

  impl_->flashLights.push_back({
    muzzlePos + fwd * 0.2f,
    glm::vec3(1.0f, 0.68f, 0.25f),
    5.8f * s,
    4.6f * s,
    0.0f,
    0.055f
  });
}

void VfxSystem::spawnBulletTracer(const glm::vec3& startPos, const glm::vec3& endPos, const glm::vec3& color) {
  const glm::vec3 delta = endPos - startPos;
  const float dist = glm::length(delta);
  if (dist < 0.8f) return;
  const glm::vec3 dir = delta / dist;
  const float speed = 185.0f;

  LiveParticle tr{};
  tr.pos = startPos + dir * 0.65f;
  tr.vel = dir * speed;
  tr.colorStart = glm::vec4(color * 3.4f, 0.95f);
  tr.colorEnd = glm::vec4(color * 1.6f, 0.0f);
  tr.sizeStart = 0.032f;
  tr.sizeEnd = 0.018f;
  tr.stretchByVel = 0.022f;
  tr.life = std::clamp(dist / speed, 0.025f, 0.42f);
  tr.layer = VfxTexLayer::SoftGlowStreak;
  tr.mode = VfxQuadMode::AxisRibbon;
  tr.additive = true;
  impl_->pushParticle(tr);
}

void VfxSystem::spawnBulletImpact(const glm::vec3& pos, const glm::vec3& normal, bool hitMetal, bool hitFlesh) {
  if (hitFlesh) return;
  const glm::vec3 n = glm::length(normal) > 1e-4f ? glm::normalize(normal) : glm::vec3(0.0f, 1.0f, 0.0f);

  if (hitMetal) {
    // Bright ricochet starburst + 10 hot metal sparks!
    LiveParticle hitStar{};
    hitStar.pos = pos + n * 0.05f;
    hitStar.colorStart = glm::vec4(3.8f, 2.6f, 1.1f, 0.95f);
    hitStar.colorEnd = glm::vec4(1.4f, 0.4f, 0.05f, 0.0f);
    hitStar.sizeStart = 0.16f;
    hitStar.sizeEnd = 0.34f;
    hitStar.life = 0.06f;
    hitStar.roll = impl_->rand01() * 6.28f;
    hitStar.layer = VfxTexLayer::StarburstHit;
    hitStar.additive = true;
    impl_->pushParticle(hitStar);

    for (int i = 0; i < 10; ++i) {
      const glm::vec3 jitter(impl_->randSigned(), impl_->rand01() * 0.8f, impl_->randSigned());
      const glm::vec3 dir = glm::normalize(n * 1.15f + jitter * 0.95f);
      LiveParticle sp{};
      sp.pos = pos + n * 0.04f;
      sp.vel = dir * (5.5f + impl_->rand01() * 9.5f);
      sp.gravity = 17.0f;
      sp.colorStart = glm::vec4(4.0f, 2.6f, 0.95f, 1.0f);
      sp.colorEnd = glm::vec4(1.6f, 0.35f, 0.05f, 0.0f);
      sp.sizeStart = 0.032f;
      sp.sizeEnd = 0.015f;
      sp.stretchByVel = 0.042f;
      sp.life = 0.22f + impl_->rand01() * 0.25f;
      sp.layer = VfxTexLayer::SoftGlowStreak;
      sp.mode = VfxQuadMode::AxisRibbon;
      sp.additive = true;
      impl_->pushParticle(sp);
    }
  } else {
    // Concrete/plaster dust cloud + few stone chip sparks + surface crack decal
    for (int i = 0; i < 4; ++i) {
      LiveParticle dust{};
      dust.pos = pos + n * 0.06f;
      dust.vel = n * (1.2f + impl_->rand01() * 2.0f) + glm::vec3(impl_->randSigned() * 0.8f, 0.5f, impl_->randSigned() * 0.8f);
      dust.drag = 2.8f;
      dust.gravity = 1.2f;
      dust.colorStart = glm::vec4(0.68f, 0.65f, 0.60f, 0.52f);
      dust.colorEnd = glm::vec4(0.55f, 0.53f, 0.50f, 0.0f);
      dust.sizeStart = 0.14f;
      dust.sizeEnd = 0.58f;
      dust.life = 0.42f + impl_->rand01() * 0.25f;
      dust.roll = impl_->rand01() * 6.28f;
      dust.layer = VfxTexLayer::SmokeVolumetric;
      impl_->pushParticle(dust);
    }
    for (int i = 0; i < 4; ++i) {
      LiveParticle sp{};
      sp.pos = pos + n * 0.04f;
      sp.vel = glm::normalize(n + glm::vec3(impl_->randSigned(), impl_->rand01(), impl_->randSigned()) * 0.8f) * (4.0f + impl_->rand01() * 5.0f);
      sp.gravity = 18.0f;
      sp.colorStart = glm::vec4(3.2f, 2.1f, 0.85f, 0.85f);
      sp.colorEnd = glm::vec4(1.0f, 0.3f, 0.05f, 0.0f);
      sp.sizeStart = 0.025f;
      sp.sizeEnd = 0.012f;
      sp.stretchByVel = 0.035f;
      sp.life = 0.14f + impl_->rand01() * 0.12f;
      sp.layer = VfxTexLayer::SoftGlowStreak;
      sp.mode = VfxQuadMode::AxisRibbon;
      sp.additive = true;
      impl_->pushParticle(sp);
    }
    if (std::abs(n.y) > 0.75f) {
      GroundDecal chip{};
      chip.pos = pos + n * 0.02f;
      chip.color = glm::vec4(0.08f, 0.08f, 0.08f, 0.78f);
      chip.layer = VfxTexLayer::ScorchCrack;
      chip.startRadius = 0.14f;
      chip.targetRadius = 0.16f;
      chip.growDuration = 0.02f;
      chip.life = 20.0f;
      impl_->pushDecal(chip, false);
    }
  }
}

void VfxSystem::spawnBloodBurst(const glm::vec3& hitPos, const glm::vec3& sprayDir, float groundY, bool fatalPool) {
  const glm::vec3 baseDir = glm::length(sprayDir) > 1e-4f ? glm::normalize(sprayDir) : glm::vec3(0.0f, 0.3f, 1.0f);

  // Fine crimson mist puff
  for (int i = 0; i < 3; ++i) {
    LiveParticle mist{};
    mist.pos = hitPos;
    mist.vel = baseDir * (1.2f + impl_->rand01() * 2.2f) + glm::vec3(impl_->randSigned() * 0.6f, 0.4f, impl_->randSigned() * 0.6f);
    mist.drag = 3.2f;
    mist.gravity = 3.8f;
    mist.colorStart = glm::vec4(0.46f, 0.025f, 0.03f, 0.78f);
    mist.colorEnd = glm::vec4(0.24f, 0.01f, 0.015f, 0.0f);
    mist.sizeStart = 0.14f;
    mist.sizeEnd = 0.46f;
    mist.life = 0.34f + impl_->rand01() * 0.18f;
    mist.roll = impl_->rand01() * 6.28f;
    mist.layer = VfxTexLayer::SmokeVolumetric;
    impl_->pushParticle(mist);
  }

  // Arterial droplets
  for (int i = 0; i < 8; ++i) {
    LiveParticle drop{};
    drop.pos = hitPos;
    drop.vel = glm::normalize(baseDir + glm::vec3(impl_->randSigned() * 0.55f, 0.35f * impl_->rand01(), impl_->randSigned() * 0.55f)) * (3.0f + impl_->rand01() * 5.2f);
    drop.gravity = 16.5f;
    drop.bounceFloorY = groundY + 0.02f;
    drop.colorStart = glm::vec4(0.55f, 0.03f, 0.035f, 0.92f);
    drop.colorEnd = glm::vec4(0.28f, 0.015f, 0.02f, 0.0f);
    drop.sizeStart = 0.038f;
    drop.sizeEnd = 0.022f;
    drop.stretchByVel = 0.035f;
    drop.life = 0.35f + impl_->rand01() * 0.25f;
    drop.layer = VfxTexLayer::SmokeVolumetric;
    drop.mode = VfxQuadMode::AxisRibbon;
    impl_->pushParticle(drop);
  }

  // Spreading organic crimson pool beneath fallen target (`BloodAndSkid` left half uv `[0..0.5]`)
  if (fatalPool) {
    const float rot = impl_->rand01() * 6.2831853f;
    GroundDecal pool{};
    pool.pos = glm::vec3(hitPos.x + impl_->randSigned() * 0.22f, groundY + 0.028f, hitPos.z + impl_->randSigned() * 0.22f);
    pool.rightVec = glm::vec3(std::cos(rot), 0.0f, std::sin(rot));
    pool.fwdVec = glm::vec3(-std::sin(rot), 0.0f, std::cos(rot));
    pool.color = glm::vec4(0.34f, 0.015f, 0.02f, 0.92f);
    pool.uvSubRect = glm::vec4(0.0f, 0.0f, 0.5f, 1.0f);
    pool.layer = VfxTexLayer::BloodAndSkid;
    pool.startRadius = 0.18f;
    pool.targetRadius = 0.88f + impl_->rand01() * 0.34f;
    pool.growDuration = 1.65f;
    pool.life = 35.0f;
    impl_->pushDecal(pool, false);
  }
}

void VfxSystem::spawnVehicleDamagePlume(const glm::vec3& hoodPos, const glm::vec3& carVel, float hpRatio01, bool onFire) {
  const float r = std::clamp(hpRatio01, 0.0f, 1.0f);
  if (r > 0.68f && !onFire) return;

  // Stage 1 (<68% HP): thin white radiator steam; Stage 2 (<38% HP): thick oily black smoke; Stage 3 (<18% HP / onFire): licking hood flames!
  LiveParticle sm{};
  sm.pos = hoodPos + glm::vec3(impl_->randSigned() * 0.28f, 0.08f, impl_->randSigned() * 0.28f);
  sm.vel = carVel * 0.28f + glm::vec3(impl_->randSigned() * 0.55f, 1.65f + impl_->rand01() * 1.1f, impl_->randSigned() * 0.55f);
  sm.drag = 1.4f;
  sm.gravity = -0.55f;
  if (r > 0.38f && !onFire) {
    sm.colorStart = glm::vec4(0.82f, 0.84f, 0.88f, 0.34f * (1.0f - (r - 0.38f) / 0.30f));
    sm.colorEnd = glm::vec4(0.75f, 0.78f, 0.82f, 0.0f);
    sm.sizeStart = 0.22f;
    sm.sizeEnd = 0.95f;
    sm.life = 0.85f;
  } else {
    sm.colorStart = glm::vec4(0.11f, 0.11f, 0.12f, 0.72f);
    sm.colorEnd = glm::vec4(0.07f, 0.07f, 0.08f, 0.0f);
    sm.sizeStart = 0.32f;
    sm.sizeEnd = 1.65f;
    sm.life = 1.35f;
  }
  sm.roll = impl_->rand01() * 6.28f;
  sm.rollSpeed = impl_->randSigned() * 1.1f;
  sm.layer = VfxTexLayer::SmokeVolumetric;
  impl_->pushParticle(sm);

  if (onFire || r < 0.18f) {
    LiveParticle fl{};
    fl.pos = hoodPos + glm::vec3(impl_->randSigned() * 0.24f, 0.05f, impl_->randSigned() * 0.24f);
    fl.vel = carVel * 0.45f + glm::vec3(impl_->randSigned() * 0.45f, 1.9f + impl_->rand01() * 1.2f, impl_->randSigned() * 0.45f);
    fl.drag = 2.2f;
    fl.gravity = -1.2f;
    fl.colorStart = glm::vec4(2.8f, 1.85f, 0.85f, 0.95f);
    fl.colorEnd = glm::vec4(0.95f, 0.20f, 0.03f, 0.0f);
    fl.sizeStart = 0.34f;
    fl.sizeEnd = 0.78f;
    fl.life = 0.34f + impl_->rand01() * 0.18f;
    fl.roll = impl_->rand01() * 6.28f;
    fl.layer = VfxTexLayer::FireFlipbook4x4;
    fl.additive = true;
    fl.flipbook4x4 = true;
    fl.blackbodyMix = 1.0f;
    impl_->pushParticle(fl);
  }
}

void VfxSystem::spawnTireSmokeAndSkid(
  const glm::vec3& contactPos,
  const glm::vec3& wheelFwdXZ,
  const glm::vec3& wheelRightXZ,
  float slipIntensity,
  bool emitSmoke
) {
  const float intensity = std::clamp(slipIntensity, 0.0f, 1.0f);
  if (intensity < 0.08f) return;

  // Persistent dark rubber tread mark on asphalt (`BloodAndSkid` right half uv `[0.5..1.0]`)
  GroundDecal skid{};
  skid.pos = contactPos + glm::vec3(0.0f, 0.025f, 0.0f);
  skid.rightVec = wheelRightXZ * 0.16f;
  skid.fwdVec = wheelFwdXZ * 0.48f;
  skid.color = glm::vec4(0.04f, 0.04f, 0.045f, std::clamp(0.28f + 0.56f * intensity, 0.0f, 0.84f));
  skid.uvSubRect = glm::vec4(0.5f, 0.0f, 0.5f, 1.0f);
  skid.layer = VfxTexLayer::BloodAndSkid;
  skid.startRadius = 1.0f;
  skid.targetRadius = 1.0f;
  skid.growDuration = 0.01f;
  skid.life = 22.0f;
  impl_->pushDecal(skid, true);

  if (emitSmoke) {
    LiveParticle sm{};
    sm.pos = contactPos + glm::vec3(0.0f, 0.12f, 0.0f);
    sm.vel = -wheelFwdXZ * (0.8f + impl_->rand01() * 1.4f) + glm::vec3(impl_->randSigned() * 0.45f, 0.65f + impl_->rand01() * 0.65f, impl_->randSigned() * 0.45f);
    sm.drag = 2.0f;
    sm.gravity = -0.35f;
    sm.colorStart = glm::vec4(0.84f, 0.85f, 0.88f, 0.38f * intensity);
    sm.colorEnd = glm::vec4(0.75f, 0.76f, 0.80f, 0.0f);
    sm.sizeStart = 0.26f;
    sm.sizeEnd = 1.15f + 0.55f * intensity;
    sm.life = 0.68f + impl_->rand01() * 0.35f;
    sm.roll = impl_->rand01() * 6.28f;
    sm.rollSpeed = impl_->randSigned() * 1.2f;
    sm.layer = VfxTexLayer::SmokeVolumetric;
    impl_->pushParticle(sm);
  }
}

void VfxSystem::spawnWaterSpray(const glm::vec3& pos, const glm::vec3& vel, float size) {
  LiveParticle w{};
  w.pos = pos;
  w.vel = vel + glm::vec3(impl_->randSigned() * 0.55f, impl_->rand01() * 0.65f, impl_->randSigned() * 0.55f);
  w.gravity = 14.5f;
  w.drag = 0.9f;
  w.colorStart = glm::vec4(0.82f, 0.93f, 1.0f, 0.68f);
  w.colorEnd = glm::vec4(0.75f, 0.88f, 0.98f, 0.0f);
  w.sizeStart = size * 0.42f;
  w.sizeEnd = size * 1.35f;
  w.life = 0.62f + impl_->rand01() * 0.25f;
  w.roll = impl_->rand01() * 6.28f;
  w.rollSpeed = impl_->randSigned() * 1.5f;
  w.layer = VfxTexLayer::FoamSpray;
  impl_->pushParticle(w);
}

void VfxSystem::spawnGlassShardBurst(const glm::vec3& pos, const glm::vec3& normal) {
  const glm::vec3 n = glm::length(normal) > 1e-4f ? glm::normalize(normal) : glm::vec3(0.0f, 1.0f, 0.0f);
  for (int i = 0; i < 16; ++i) {
    LiveParticle gl{};
    gl.pos = pos + glm::vec3(impl_->randSigned() * 0.35f, impl_->randSigned() * 0.18f, impl_->randSigned() * 0.35f);
    gl.vel = glm::normalize(n + glm::vec3(impl_->randSigned(), 0.5f + impl_->rand01(), impl_->randSigned())) * (3.5f + impl_->rand01() * 6.5f);
    gl.gravity = 16.5f;
    gl.colorStart = glm::vec4(1.4f, 1.85f, 2.2f, 0.85f);
    gl.colorEnd = glm::vec4(0.8f, 0.95f, 1.1f, 0.0f);
    gl.sizeStart = 0.055f;
    gl.sizeEnd = 0.045f;
    gl.life = 0.45f + impl_->rand01() * 0.35f;
    gl.roll = impl_->rand01() * 6.28f;
    gl.rollSpeed = impl_->randSigned() * 14.0f;
    gl.layer = VfxTexLayer::StarburstHit;
    gl.additive = true;
    impl_->pushParticle(gl);
  }
}

void VfxSystem::buildRenderBatches(
  const glm::vec3& camPos,
  std::vector<VfxQuadInstance>& outAlphaQuads,
  std::vector<VfxQuadInstance>& outAdditiveQuads,
  std::vector<VfxPointLightFlash>& outDynamicLights
) const {
  outAlphaQuads.clear();
  outAdditiveQuads.clear();
  outDynamicLights.clear();

  // 1.Persistent Ground Decals (blast craters, bullet cracks, blood pools & tire skidmarks — drawn first in alpha pass)
  auto emitDecalPool = [&](const std::vector<GroundDecal>& pool, bool customBasisScale) {
    for (const auto& d : pool) {
      if (glm::distance(d.pos, camPos) > 185.0f) continue;
      const float fadeOut = std::clamp((d.life - d.age) / std::min(3.5f, d.life * 0.35f), 0.0f, 1.0f);
      const float growT = std::clamp(d.age / std::max(0.01f, d.growDuration), 0.0f, 1.0f);
      const float rad = d.startRadius + (d.targetRadius - d.startRadius) * (1.0f - (1.0f - growT) * (1.0f - growT));

      VfxQuadInstance q{};
      q.posAndMode = glm::vec4(d.pos, static_cast<float>(VfxQuadMode::WorldQuad));
      if (customBasisScale) {
        q.axisU = glm::vec4(d.rightVec, 0.0f);
        q.axisV = glm::vec4(d.fwdVec, 0.0f);
      } else {
        q.axisU = glm::vec4(d.rightVec * rad, 0.0f);
        q.axisV = glm::vec4(d.fwdVec * rad, 0.0f);
      }
      q.color = glm::vec4(d.color.r, d.color.g, d.color.b, d.color.a * fadeOut);
      // Pack horizontal UV sub-rect flag in params.y for BloodAndSkid (-1 = left half [0..0.5], +1 = right half [0.5..1.0])
      float subMode = 0.0f;
      if (d.layer == VfxTexLayer::BloodAndSkid) {
        subMode = (d.uvSubRect.x >= 0.45f) ? 2.0f : 1.0f;
      }
      q.params = glm::vec4(static_cast<float>(d.layer), subMode, 0.0f, 1.0f);
      outAlphaQuads.push_back(q);
    }
  };
  emitDecalPool(impl_->skidmarks, true);
  emitDecalPool(impl_->decals, false);

  // 2. Effekseer native `.efkefc` quads
  for (const auto& q : impl_->efkAlphaQuads) outAlphaQuads.push_back(q);
  for (const auto& q : impl_->efkAdditiveQuads) outAdditiveQuads.push_back(q);

  // 3. Live HDR Particles (sort alpha particles roughly back-to-front for clean smoke layering!)
  struct AlphaSortItem {
    float distSq = 0.0f;
    VfxQuadInstance quad;
  };
  std::vector<AlphaSortItem> sortedAlpha;
  sortedAlpha.reserve(impl_->particles.size());

  for (const auto& p : impl_->particles) {
    const glm::vec3 toCam = p.pos - camPos;
    const float distSq = glm::dot(toCam, toCam);
    if (distSq > 360.0f * 360.0f) continue;

    const float t = std::clamp(p.age / std::max(0.001f, p.life), 0.0f, 1.0f);
    const float size = glm::mix(p.sizeStart, p.sizeEnd, t);
    const float fadeIn = std::clamp(t * 9.0f, 0.0f, 1.0f);
    glm::vec4 col = glm::mix(p.colorStart, p.colorEnd, t);
    col.a *= fadeIn * (1.0f - t * t);
    if (col.a <= 0.005f) continue;

    VfxQuadInstance q{};
    q.posAndMode = glm::vec4(p.pos, static_cast<float>(p.mode));
    if (p.mode == VfxQuadMode::CameraBillboard) {
      q.axisU = glm::vec4(size, size, std::cos(p.roll), std::sin(p.roll));
    } else if (p.mode == VfxQuadMode::AxisRibbon) {
      const float vLen = glm::length(p.vel);
      const glm::vec3 dir = (vLen > 1e-3f) ? (p.vel / vLen) : glm::vec3(0.0f, 1.0f, 0.0f);
      const float halfLen = std::max(size * 1.4f, vLen * p.stretchByVel * 0.5f);
      q.axisU = glm::vec4(dir * halfLen, size);
    } else {
      q.axisU = glm::vec4(p.worldRight * size, 0.0f);
      q.axisV = glm::vec4(p.worldUp * size, 0.0f);
    }
    q.color = col;
    const float flipFrame = p.flipbook4x4 ? std::clamp(t * 15.99f, 0.0f, 15.99f) : 0.0f;
    q.params = glm::vec4(static_cast<float>(p.layer), flipFrame, p.blackbodyMix, 1.0f);

    if (p.additive) {
      outAdditiveQuads.push_back(q);
    } else {
      sortedAlpha.push_back({distSq, q});
    }
  }

  std::sort(sortedAlpha.begin(), sortedAlpha.end(), [](const AlphaSortItem& a, const AlphaSortItem& b) {
    return a.distSq > b.distSq;
  });
  for (const auto& item : sortedAlpha) {
    outAlphaQuads.push_back(item.quad);
  }

  // 4. Transient dynamic point lights (explosions & muzzle flashes)
  for (const auto& fl : impl_->flashLights) {
    const float t = std::clamp(fl.age / std::max(0.001f, fl.life), 0.0f, 1.0f);
    const float fade = (1.0f - t) * (1.0f - t);
    outDynamicLights.push_back({
      fl.pos,
      fl.radius,
      fl.color,
      fl.peakIntensity * fade
    });
  }

  // 5. World-Space Toroidal Rain Streaks, Puddle Splash Rings & Wind-Swirling Snowflakes
  if (!impl_->precipSheltered && (impl_->precipRain01 > 0.03f || impl_->precipSnow01 > 0.03f)) {
    auto hashU32 = [](uint32_t x) -> float {
      x ^= x >> 16;
      x *= 0x7feb352du;
      x ^= x >> 15;
      x *= 0x846ca68bu;
      x ^= x >> 16;
      return static_cast<float>(x & 0xFFFFFFu) / static_cast<float>(0x1000000u);
    };
    auto wrapToroid = [](float worldCoord, float centerCoord, float span) -> float {
      float rel = std::fmod(worldCoord - centerCoord, span);
      if (rel < -span * 0.5f) rel += span;
      if (rel >  span * 0.5f) rel -= span;
      return centerCoord + rel;
    };

    const float tSec = impl_->precipTimeSec;
    const float wind = impl_->precipWindX;

    if (impl_->precipRain01 > 0.03f) {
      const int rainDrops = static_cast<int>(std::clamp(impl_->precipRain01, 0.0f, 1.0f) * 380.0f);
      const glm::vec3 streakDir = glm::normalize(glm::vec3(wind * 0.14f, -1.0f, 0.045f));
      constexpr float kSpanXZ = 42.0f;
      constexpr float kSpanY = 22.0f;

      for (int i = 0; i < rainDrops; ++i) {
        const uint32_t seed = static_cast<uint32_t>(i) * 747796405u + 2891336453u;
        const float wx0 = hashU32(seed) * kSpanXZ;
        const float wz0 = hashU32(seed + 1u) * kSpanXZ;
        const float wy0 = hashU32(seed + 2u) * kSpanY;
        const float fallSpd = 18.5f + hashU32(seed + 3u) * 7.5f;

        const float wx = wrapToroid(wx0 + wind * tSec * 2.4f, camPos.x, kSpanXZ);
        const float wz = wrapToroid(wz0 + tSec * 0.8f, camPos.z, kSpanXZ);
        const float wy = wrapToroid(wy0 - tSec * fallSpd, camPos.y + 3.0f, kSpanY);
        if (wy < impl_->precipGroundY + 0.15f) continue;

        const float dCam = glm::distance(glm::vec3(wx, wy, wz), camPos);
        if (dCam < 1.15f) continue; // never stick near camera lens!
        const float edgeFade = (1.0f - std::clamp((dCam - 13.0f) / 8.0f, 0.0f, 1.0f)) *
                               std::clamp((dCam - 1.15f) / 1.4f, 0.0f, 1.0f);
        if (edgeFade <= 0.02f) continue;

        VfxQuadInstance q{};
        q.posAndMode = glm::vec4(wx, wy, wz, static_cast<float>(VfxQuadMode::AxisRibbon));
        q.axisU = glm::vec4(streakDir * (0.36f + 0.16f * impl_->precipRain01), 0.011f);
        q.color = glm::vec4(0.68f, 0.78f, 0.94f, (0.14f + 0.12f * impl_->precipRain01) * edgeFade);
        q.params = glm::vec4(static_cast<float>(VfxTexLayer::SoftGlowStreak), 0.0f, 0.0f, 1.0f);
        outAdditiveQuads.push_back(q);
      }

      // Ground raindrop splash ripples around player/camera
      const int splashes = static_cast<int>(impl_->precipRain01 * 42.0f);
      for (int i = 0; i < splashes; ++i) {
        const uint32_t seed = static_cast<uint32_t>(i) * 1597334677u + 97u;
        const float rate = 2.4f + hashU32(seed + 4u) * 1.4f;
        const float cycle = tSec * rate + hashU32(seed + 5u) * 10.0f;
        const uint32_t epoch = static_cast<uint32_t>(std::floor(cycle));
        const float u = cycle - std::floor(cycle);
        const float sx0 = hashU32(seed ^ (epoch * 2654435761u)) * 22.0f;
        const float sz0 = hashU32((seed + 13u) ^ (epoch * 2246822519u)) * 22.0f;
        const float sx = wrapToroid(sx0, camPos.x, 22.0f);
        const float sz = wrapToroid(sz0, camPos.z, 22.0f);
        const float rad = 0.05f + u * 0.22f;
        const float alpha = (1.0f - u) * (1.0f - u) * 0.28f * impl_->precipRain01;
        VfxQuadInstance sq{};
        sq.posAndMode = glm::vec4(sx, impl_->precipGroundY + 0.04f, sz, static_cast<float>(VfxQuadMode::WorldQuad));
        sq.axisU = glm::vec4(rad, 0.0f, 0.0f, 0.0f);
        sq.axisV = glm::vec4(0.0f, 0.0f, rad, 0.0f);
        sq.color = glm::vec4(0.75f, 0.85f, 0.98f, alpha);
        sq.params = glm::vec4(static_cast<float>(VfxTexLayer::ShockwaveRing), 0.0f, 0.0f, 1.0f);
        outAdditiveQuads.push_back(sq);
      }
    }

    if (impl_->precipSnow01 > 0.03f) {
      const int flakes = static_cast<int>(std::clamp(impl_->precipSnow01, 0.0f, 1.0f) * 620.0f);
      constexpr float kSpanXZ = 44.0f;
      constexpr float kSpanY = 20.0f;

      for (int i = 0; i < flakes; ++i) {
        const uint32_t seed = static_cast<uint32_t>(i) * 3266489917u + 668265263u;
        const float wx0 = hashU32(seed) * kSpanXZ;
        const float wz0 = hashU32(seed + 1u) * kSpanXZ;
        const float wy0 = hashU32(seed + 2u) * kSpanY;
        const float fallSpd = 1.65f + hashU32(seed + 3u) * 1.35f;
        const float phase = hashU32(seed + 4u) * 6.2831853f;
        const float flakeSz = 0.024f + hashU32(seed + 5u) * 0.032f;

        const float swirlX = std::sin(tSec * 1.35f + phase) * 0.85f + wind * tSec * 1.55f;
        const float swirlZ = std::cos(tSec * 1.12f + phase * 1.3f) * 0.85f + tSec * 0.45f;
        const float wx = wrapToroid(wx0 + swirlX, camPos.x, kSpanXZ);
        const float wz = wrapToroid(wz0 + swirlZ, camPos.z, kSpanXZ);
        const float wy = wrapToroid(wy0 - tSec * fallSpd, camPos.y + 2.5f, kSpanY);
        if (wy < impl_->precipGroundY + 0.06f) continue;

        const float dCam = glm::distance(glm::vec3(wx, wy, wz), camPos);
        if (dCam < 0.95f) continue;
        const float edgeFade = (1.0f - std::clamp((dCam - 14.0f) / 8.0f, 0.0f, 1.0f)) *
                               std::clamp((dCam - 0.95f) / 1.2f, 0.0f, 1.0f);
        if (edgeFade <= 0.02f) continue;

        const float roll = tSec * (0.8f + hashU32(seed + 6u)) + phase;
        VfxQuadInstance fq{};
        fq.posAndMode = glm::vec4(wx, wy, wz, static_cast<float>(VfxQuadMode::CameraBillboard));
        fq.axisU = glm::vec4(flakeSz, flakeSz, std::cos(roll), std::sin(roll));
        fq.color = glm::vec4(0.92f, 0.96f, 1.0f, (0.48f + 0.34f * impl_->precipSnow01) * edgeFade);
        fq.params = glm::vec4(static_cast<float>(VfxTexLayer::SoftGlowStreak), 0.0f, 0.0f, 1.0f);
        outAdditiveQuads.push_back(fq);
      }
    }
  }
}

void VfxSystem::setPrecipitationState(float rain01, float snow01, float windX, float timeSec, float groundNearY, bool sheltered) {
  impl_->precipRain01 = std::clamp(rain01, 0.0f, 1.0f);
  impl_->precipSnow01 = std::clamp(snow01, 0.0f, 1.0f);
  impl_->precipWindX = windX;
  impl_->precipTimeSec = timeSec;
  impl_->precipGroundY = groundNearY;
  impl_->precipSheltered = sheltered;
}

bool VfxSystem::effekseerInitialized() const {
  return impl_->efkManager != nullptr;
}

uint32_t VfxSystem::loadedEfkCount() const {
  return impl_->loadedEfkCount;
}

uint32_t VfxSystem::activeParticleCount() const {
  return static_cast<uint32_t>(impl_->particles.size() + impl_->efkAdditiveQuads.size() + impl_->efkAlphaQuads.size());
}

uint32_t VfxSystem::activeDecalCount() const {
  return static_cast<uint32_t>(impl_->decals.size() + impl_->skidmarks.size());
}

std::vector<VfxPointLightFlash> VfxSystem::activeLights() const {
  std::vector<VfxPointLightFlash> out;
  out.reserve(impl_->flashLights.size());
  for (const auto& fl : impl_->flashLights) {
    const float t = std::clamp(fl.age / std::max(0.001f, fl.life), 0.0f, 1.0f);
    const float fade = (1.0f - t) * (1.0f - t);
    out.push_back({fl.pos, fl.radius, fl.color, fl.peakIntensity * fade});
  }
  return out;
}

} // namespace westgate
