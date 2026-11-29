#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

#include "westgate/GltfAssetLoader.hpp"
#include "westgate/PhysicsWorld.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace westgate {

namespace {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr JPH::ObjectLayer VEHICLE = 2;
static constexpr JPH::ObjectLayer NUM_LAYERS = 3;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr uint32_t NUM_LAYERS = 2;
} // namespace BroadPhaseLayers

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
 public:
  BPLayerInterfaceImpl() {
    mObjectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
    mObjectToBroadPhase[Layers::MOVING] = BroadPhaseLayers::MOVING;
    mObjectToBroadPhase[Layers::VEHICLE] = BroadPhaseLayers::MOVING;
  }

  uint32_t GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }

  JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
    return mObjectToBroadPhase[inLayer];
  }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
    switch ((JPH::BroadPhaseLayer::Type)inLayer) {
      case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::NON_MOVING: return "NON_MOVING";
      case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::MOVING: return "MOVING";
      default: return "INVALID";
    }
  }
#endif

 private:
  JPH::BroadPhaseLayer mObjectToBroadPhase[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
 public:
  bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
    if (inLayer1 == Layers::MOVING) return true;
    return inLayer2 == BroadPhaseLayers::MOVING;
  }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
 public:
  bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
    return (inObject1 == Layers::MOVING || inObject2 == Layers::MOVING);
  }
};

class NonVehicleObjectLayerFilter final : public JPH::ObjectLayerFilter {
 public:
  bool ShouldCollide(JPH::ObjectLayer inLayer) const override {
    return inLayer != Layers::VEHICLE;
  }
};

struct DynamicBodyEntry {
  JPH::BodyID id;
  DynamicPropKind kind = DynamicPropKind::Crate;
  glm::vec3 halfExtents{0.35f};
  glm::vec3 color{0.7f, 0.5f, 0.3f};
  float emissive = 0.0f;
  float roughness = 0.78f;
  float ttl = -1.0f; // < 0 means permanent world prop; >= 0 means transient debris chunk
};

constexpr size_t kMaxTransientDebrisBodies = 64;

inline bool isFiniteVec3(const glm::vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool isWellConditionedTriangle(const JPH::Float3& p0, const JPH::Float3& p1, const JPH::Float3& p2) {
  const JPH::Vec3 a(p0.x, p0.y, p0.z);
  const JPH::Vec3 b(p1.x, p1.y, p1.z);
  const JPH::Vec3 c(p2.x, p2.y, p2.z);
  const JPH::Vec3 e1 = b - a;
  const JPH::Vec3 e2 = c - a;
  const JPH::Vec3 e3 = c - b;
  const float crossSq = e1.Cross(e2).LengthSq();
  if (!(crossSq > 1e-6f) || !std::isfinite(crossSq)) return false;
  const float maxEdgeSq = std::max({e1.LengthSq(), e2.LengthSq(), e3.LengthSq()});
  if (!(maxEdgeSq > 1e-5f) || !std::isfinite(maxEdgeSq)) return false;
  // Minimum triangle altitude = |e1 x e2| / maxEdge >= 0.012m (filters degenerate needle/sliver triangles that spike GJK/EPA!)
  const float altSq = crossSq / maxEdgeSq;
  return altSq >= (0.012f * 0.012f);
}

std::atomic<int> gJoltRefCount{0};

void ensureJoltInitialized() {
  if (gJoltRefCount.fetch_add(1) == 0) {
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
  }
}

void releaseJoltIfLast() {
  if (gJoltRefCount.fetch_sub(1) == 1) {
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
  }
}

struct VehicleBodyEntry {
  JPH::BodyID id;
  uint8_t shapeClass = 255;
  bool inWorld = false;
};

struct DestructibleBodyEntry {
  JPH::BodyID id;
  bool inWorld = false;
};

} // namespace

struct PhysicsWorld::Impl {
  std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
  std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
  BPLayerInterfaceImpl broadPhaseLayerInterface;
  ObjectVsBroadPhaseLayerFilterImpl objectVsBroadPhaseLayerFilter;
  ObjectLayerPairFilterImpl objectVsObjectLayerFilter;
  std::unique_ptr<JPH::PhysicsSystem> physicsSystem;
  JPH::Ref<JPH::CharacterVirtual> character;
  std::vector<DynamicBodyEntry> dynamicBodies;
  std::vector<DynamicBodyEntry> transientDebris;
  std::unordered_map<uint8_t, JPH::ShapeRefC> vehicleShapeCache;
  std::unordered_map<uint32_t, VehicleBodyEntry> vehicleBodies;
  std::unordered_map<uint32_t, DestructibleBodyEntry> destructibleBodies;
  Heightfield terrainCopy;
  float worldMin = -900.0f;
  float worldMax = 900.0f;
  glm::vec3 lastSafeCharPos{0.0f, 3.0f, 0.0f};
  uint32_t debrisRng = 0x9E3779B9u;
  bool initialized = false;

  float nextRand01() {
    debrisRng ^= debrisRng << 13;
    debrisRng ^= debrisRng >> 17;
    debrisRng ^= debrisRng << 5;
    return static_cast<float>(debrisRng & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
  }
};

PhysicsWorld::PhysicsWorld() : impl_(std::make_unique<Impl>()) {
  ensureJoltInitialized();
}

PhysicsWorld::~PhysicsWorld() {
  shutdown();
  releaseJoltIfLast();
}

bool PhysicsWorld::initFromWorld(const WorldData& world, std::string* err) {
  shutdown();

  impl_->terrainCopy = world.heightfield;
  impl_->worldMin = world.worldMin;
  impl_->worldMax = world.worldMax;
  impl_->lastSafeCharPos = world.spawnPos + glm::vec3(0.0f, 1.0f, 0.0f);

  impl_->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(16 * 1024 * 1024);
  const uint32_t threads = std::max(1u, std::thread::hardware_concurrency() > 1 ? std::thread::hardware_concurrency() - 1 : 1u);
  impl_->jobSystem = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(threads));

  const uint32_t maxBodies = 24576;
  const uint32_t numBodyMutexes = 0;
  const uint32_t maxBodyPairs = 24576;
  const uint32_t maxContactConstraints = 12288;

  impl_->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
  impl_->physicsSystem->Init(
    maxBodies,
    numBodyMutexes,
    maxBodyPairs,
    maxContactConstraints,
    impl_->broadPhaseLayerInterface,
    impl_->objectVsBroadPhaseLayerFilter,
    impl_->objectVsObjectLayerFilter
  );
  impl_->physicsSystem->SetGravity(JPH::Vec3(0.0f, -20.0f, 0.0f));

  JPH::BodyInterface& bodyInterface = impl_->physicsSystem->GetBodyInterface();
  staticBodyCount_ = 0;
  dynamicBodyCount_ = 0;

  // 1. 512x512 HeightFieldShape terrain
  const uint32_t gridN = world.heightfield.gridSize();
  if (gridN >= 2 && !world.heightfield.rawSamples().empty()) {
    const float cellSize = (world.worldMax - world.worldMin) / static_cast<float>(gridN - 1);
    JPH::HeightFieldShapeSettings hfSettings(
      world.heightfield.rawSamples().data(),
      JPH::Vec3(world.worldMin, 0.0f, world.worldMin),
      JPH::Vec3(cellSize, 1.0f, cellSize),
      gridN
    );
    JPH::ShapeSettings::ShapeResult hfRes = hfSettings.Create();
    if (!hfRes.IsValid()) {
      if (err) *err = std::string("Jolt HeightFieldShape failed: ") + hfRes.GetError().c_str();
      return false;
    }
    JPH::BodyCreationSettings terrainBody(
      hfRes.Get(),
      JPH::RVec3::sZero(),
      JPH::Quat::sIdentity(),
      JPH::EMotionType::Static,
      Layers::NON_MOVING
    );
    bodyInterface.CreateAndAddBody(terrainBody, JPH::EActivation::DontActivate);
    ++staticBodyCount_;
  }

  // 2a. Exact 1:1 Triangle-Mesh Colliders for GLB Architectural Placements (houses with exterior stairs/porches, villas, storefronts, ships & aircraft!)
  struct HouseGlbFootprint {
    float x = 0.0f;
    float z = 0.0f;
    float clearRadiusSq = 0.0f;
  };
  std::vector<HouseGlbFootprint> houseGlbFootprints;
  if (!world.glbPlacements.empty() && !world.assetsRoot.empty()) {
    struct CachedGlbCollider {
      JPH::ShapeRefC meshShape;
      glm::vec3 rawSpan{1.0f};
      bool valid = false;
    };
    std::unordered_map<std::string, CachedGlbCollider> glbColliderCache;

    for (const auto& gp : world.glbPlacements) {
      if (gp.file.empty()) continue;
      if (gp.file.find("tree_") != std::string::npos ||
          gp.file.find("bush") != std::string::npos ||
          gp.file.find("rooftop_ac") != std::string::npos) {
        continue;
      }

      const std::string cacheKey = gp.file + "#" + std::to_string(static_cast<int32_t>(std::round(gp.yawOffset * 1000.0f)));
      auto it = glbColliderCache.find(cacheKey);
      if (it == glbColliderCache.end()) {
        CachedGlbCollider entry{};
        const std::filesystem::path glbPath = std::filesystem::path(world.assetsRoot) / "models" / gp.file;
        GltfModel model;
        if (std::filesystem::exists(glbPath) && GltfAssetLoader::loadGlb(glbPath.string(), model, false, nullptr) && !model.primitives.empty()) {
          const float cosY = std::cos(gp.yawOffset);
          const float sinY = std::sin(gp.yawOffset);
          glm::vec3 rotMin(1e30f), rotMax(-1e30f);
          for (const auto& prim : model.primitives) {
            for (const auto& v : prim.vertices) {
              const float rx = v.position.x * cosY + v.position.z * sinY;
              const float rz = -v.position.x * sinY + v.position.z * cosY;
              rotMin = glm::min(rotMin, glm::vec3(rx, v.position.y, rz));
              rotMax = glm::max(rotMax, glm::vec3(rx, v.position.y, rz));
            }
          }
          const float cx = 0.5f * (rotMin.x + rotMax.x);
          const float cz = 0.5f * (rotMin.z + rotMax.z);
          const float minY = rotMin.y;
          entry.rawSpan = glm::max(rotMax - rotMin, glm::vec3(0.01f));

          JPH::TriangleList tris;
          tris.reserve(model.totalIndices() / 3);
          for (const auto& prim : model.primitives) {
            for (size_t ii = 0; ii + 2 < prim.indices.size(); ii += 3) {
              const uint32_t i0 = prim.indices[ii];
              const uint32_t i1 = prim.indices[ii + 1];
              const uint32_t i2 = prim.indices[ii + 2];
              if (i0 >= prim.vertices.size() || i1 >= prim.vertices.size() || i2 >= prim.vertices.size()) continue;
              auto xform = [&](const glm::vec3& p) -> JPH::Float3 {
                const float rx = p.x * cosY + p.z * sinY;
                const float rz = -p.x * sinY + p.z * cosY;
                return JPH::Float3(rx - cx, p.y - minY, rz - cz);
              };
              const JPH::Float3 p0 = xform(prim.vertices[i0].position);
              const JPH::Float3 p1 = xform(prim.vertices[i1].position);
              const JPH::Float3 p2 = xform(prim.vertices[i2].position);
              if (isWellConditionedTriangle(p0, p1, p2)) {
                tris.emplace_back(p0, p1, p2);
              }
            }
          }
          if (!tris.empty()) {
            JPH::MeshShapeSettings ms(std::move(tris));
            ms.mMaxTrianglesPerLeaf = 4;
            JPH::ShapeSettings::ShapeResult msRes = ms.Create();
            if (msRes.IsValid()) {
              entry.meshShape = msRes.Get();
              entry.valid = true;
            }
          }
        }
        it = glbColliderCache.emplace(cacheKey, std::move(entry)).first;
      }

      if (!it->second.valid || !it->second.meshShape) continue;
      const glm::vec3& rawSpan = it->second.rawSpan;
      float k = 1.0f;
      if (gp.hasFitFootprint) {
        const float sx = gp.fitMaxWdh.x / rawSpan.x;
        const float sz = gp.fitMaxWdh.y / rawSpan.z;
        const float sy = gp.fitMaxWdh.z / rawSpan.y;
        k = std::min({sx, sz, sy});
      } else {
        float denom = rawSpan.y;
        if (gp.axis == 'x') denom = rawSpan.x;
        else if (gp.axis == 'z') denom = rawSpan.z;
        else if (gp.axis == 'm') denom = std::max({rawSpan.x, rawSpan.y, rawSpan.z});
        k = gp.targetMeters / std::max(0.01f, denom);
      }
      if (k <= 0.01f) continue;

      JPH::ScaledShapeSettings scaledSettings(it->second.meshShape, JPH::Vec3(k, k, k));
      JPH::ShapeSettings::ShapeResult scaledRes = scaledSettings.Create();
      if (!scaledRes.IsValid()) continue;

      const glm::vec3 basePos(gp.pos.x, gp.pos.y + gp.baseY, gp.pos.z);
      JPH::BodyCreationSettings bcs(
        scaledRes.Get(),
        JPH::RVec3(basePos.x, basePos.y, basePos.z),
        JPH::Quat::sRotation(JPH::Vec3::sAxisY(), gp.yaw),
        JPH::EMotionType::Static,
        Layers::NON_MOVING
      );
      bodyInterface.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
      ++staticBodyCount_;

      if (gp.file.rfind("houses/", 0) == 0) {
        houseGlbFootprints.push_back({gp.pos.x, gp.pos.z, 9.0f});
      }
    }
  }

  // 2b & 2c. Per-chunk architecture colliders:
  // CRITICAL FIX: When `world.hasCustomMeshes == true`, `chunk.buildings` holds coarse world-space axis-aligned
  // `THREE.Box3` broadphase bounds of rotated buildings & wide plaza aprons — registering them created giant
  // invisible walls across walkable plazas (`image-9.png`)! Real oriented walls/stairs/plazas are already 100%
  // covered by `chunk.nearBoxes` (2c), `glbPlacements` (2a), and `customMesh` (2d).
  for (const auto& chunk : world.chunks) {
    if (!world.hasCustomMeshes) {
      for (const auto& b : chunk.buildings) {
        if (b.size.x < 0.12f || b.size.y < 0.06f || b.size.z < 0.12f) continue;
        if (b.size.y > 2.2f && b.size.x < 24.0f && b.size.z < 24.0f) {
          bool replacedByGlb = false;
          for (const auto& hf : houseGlbFootprints) {
            const float dx = b.center.x - hf.x;
            const float dz = b.center.z - hf.z;
            if (dx * dx + dz * dz < hf.clearRadiusSq) {
              replacedByGlb = true;
              break;
            }
          }
          if (replacedByGlb) continue;
        }
        const float hx = b.size.x * 0.5f;
        const float hy = b.size.y * 0.5f;
        const float hz = b.size.z * 0.5f;
        const float convexR = std::min({0.02f, hx * 0.35f, hy * 0.35f, hz * 0.35f});
        JPH::BoxShapeSettings boxSettings(JPH::Vec3(hx, hy, hz), convexR);
        JPH::ShapeSettings::ShapeResult boxRes = boxSettings.Create();
        if (!boxRes.IsValid()) continue;
        JPH::BodyCreationSettings bcs(
          boxRes.Get(),
          JPH::RVec3(b.center.x, b.center.y, b.center.z),
          JPH::Quat::sIdentity(),
          JPH::EMotionType::Static,
          Layers::NON_MOVING
        );
        bodyInterface.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
        ++staticBodyCount_;
      }
    }

    // 2c. Per-chunk StaticCompoundShape for exact rotated architectural boxes (`nearBoxes`: FacadeGrammar, CityBuildingKit, Safehouse & MissionCompound stairs/walls/decks!)
    if (!chunk.nearBoxes.empty()) {
      JPH::StaticCompoundShapeSettings compound;
      uint32_t addedSubShapes = 0;
      for (const auto& nb : chunk.nearBoxes) {
        // Skip thin glass window panes (family 8) & soft low grass/hedge strips (family 7 < 0.65m) so aprons & planters never snag movement
        if (nb.family == 8) continue;
        if (nb.family == 7 && nb.hy < 0.65f) continue;
        if (nb.hx < 0.08f || nb.hy < 0.022f || nb.hz < 0.08f) continue;
        if (std::min({nb.hx, nb.hy, nb.hz}) < 0.20f) {
          const float groundY = world.heightfield.sampleHeight(nb.cx, nb.cz);
          if (nb.cy > groundY + 18.0f) continue;
        }
        const float convexR = std::min({0.015f, nb.hx * 0.35f, nb.hy * 0.35f, nb.hz * 0.35f});
        JPH::ShapeSettings::ShapeResult subRes = JPH::BoxShapeSettings(JPH::Vec3(nb.hx, nb.hy, nb.hz), convexR).Create();
        if (!subRes.IsValid()) continue;

        JPH::Quat q(
          static_cast<float>(nb.qx) / 32767.0f,
          static_cast<float>(nb.qy) / 32767.0f,
          static_cast<float>(nb.qz) / 32767.0f,
          static_cast<float>(nb.qw) / 32767.0f
        );
        if (q.LengthSq() > 1e-6f) {
          q = q.Normalized();
        } else {
          q = JPH::Quat::sIdentity();
        }
        compound.AddShape(JPH::Vec3(nb.cx, nb.cy, nb.cz), q, subRes.Get());
        ++addedSubShapes;
      }
      if (addedSubShapes > 0) {
        JPH::ShapeSettings::ShapeResult compRes = compound.Create();
        if (compRes.IsValid()) {
          bodyInterface.CreateAndAddBody(
            JPH::BodyCreationSettings(compRes.Get(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
            JPH::EActivation::DontActivate
          );
          ++staticBodyCount_;
        }
      }
    }
  }

  // 2d. Custom Mesh Colliders (`westgate_meshes.bin`: plazas, ramps, bridges, stadium/lighthouse curved landmark walls!)
  if (world.hasCustomMeshes && world.customMeshIndices.size() >= 3 && !world.customMeshVertices.empty()) {
    JPH::TriangleList customTris;
    customTris.reserve(world.customMeshIndices.size() / 9);
    const size_t vCount = world.customMeshVertices.size();
    for (size_t ii = 0; ii + 2 < world.customMeshIndices.size(); ii += 3) {
      const uint32_t i0 = world.customMeshIndices[ii];
      const uint32_t i1 = world.customMeshIndices[ii + 1];
      const uint32_t i2 = world.customMeshIndices[ii + 2];
      if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
      const auto& v0 = world.customMeshVertices[i0];
      if (v0.nw == 8 || v0.nw == 7 || (v0.flags & 2u) != 0u) continue;
      const auto& v1 = world.customMeshVertices[i1];
      const auto& v2 = world.customMeshVertices[i2];

      const JPH::Float3 f0(v0.px, v0.py, v0.pz);
      const JPH::Float3 f1(v1.px, v1.py, v1.pz);
      const JPH::Float3 f2(v2.px, v2.py, v2.pz);
      if (!isWellConditionedTriangle(f0, f1, f2)) continue;

      const float dh0 = std::abs(v0.py - world.heightfield.sampleHeight(v0.px, v0.pz));
      const float dh1 = std::abs(v1.py - world.heightfield.sampleHeight(v1.px, v1.pz));
      const float dh2 = std::abs(v2.py - world.heightfield.sampleHeight(v2.px, v2.pz));
      if (std::max({dh0, dh1, dh2}) < 0.045f) continue;

      customTris.emplace_back(f0, f1, f2);
    }
    if (!customTris.empty()) {
      JPH::MeshShapeSettings customMeshSettings(std::move(customTris));
      customMeshSettings.mMaxTrianglesPerLeaf = 4;
      JPH::ShapeSettings::ShapeResult cmRes = customMeshSettings.Create();
      if (cmRes.IsValid()) {
        bodyInterface.CreateAndAddBody(
          JPH::BodyCreationSettings(cmRes.Get(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
          JPH::EActivation::DontActivate
        );
        ++staticBodyCount_;
      }
    }
  }

  // 3. Static prop colliders matching WorldRenderer (trees, dumpsters, benches, trashcans, rocks, signs, poles, hydrants)
  std::vector<std::tuple<DynamicPropKind, glm::vec3, glm::vec3, glm::vec3, float>> streetDynamics;
  {
    JPH::ShapeRefC trunkShape = JPH::CylinderShapeSettings(2.15f, 0.30f).Create().Get();
    // Exact measured GLB bounds from WorldRenderer protoGlbMap:
    // dumpster_bin.glb = (1.23, 1.85, 1.23), park_bench.glb = (1.65, 0.78, 0.60),
    // trash_bin.glb = (0.58, 1.05, 0.76), rock.glb = (0.86, 1.55, 0.82), sign_stop.glb = pole (2.35m)
    JPH::ShapeRefC dumpsterShape = JPH::BoxShapeSettings(JPH::Vec3(0.61f, 0.92f, 0.61f)).Create().Get();
    JPH::ShapeRefC benchShape = JPH::BoxShapeSettings(JPH::Vec3(0.82f, 0.39f, 0.30f)).Create().Get();
    JPH::ShapeRefC trashcanShape = JPH::BoxShapeSettings(JPH::Vec3(0.29f, 0.52f, 0.38f)).Create().Get();
    JPH::ShapeRefC rockShape = JPH::BoxShapeSettings(JPH::Vec3(0.41f, 0.68f, 0.40f)).Create().Get();
    JPH::ShapeRefC stopSignShape = JPH::CylinderShapeSettings(1.15f, 0.09f).Create().Get();
    JPH::ShapeRefC streetlightShape = JPH::CylinderShapeSettings(2.85f, 0.16f).Create().Get();
    JPH::ShapeRefC trafficLightShape = JPH::CylinderShapeSettings(2.85f, 0.18f).Create().Get();
    JPH::ShapeRefC hydrantShape = JPH::CylinderShapeSettings(0.42f, 0.24f).Create().Get();

    for (const auto& p : world.props) {
      JPH::ShapeRefC baseShape;
      float yOff = 0.0f;
      if (p.proto == "palm_tree" || p.proto == "oak_tree" || p.proto == "pine_tree") {
        baseShape = trunkShape;
        yOff = 2.15f;
      } else if (p.proto == "dumpster") {
        baseShape = dumpsterShape;
        yOff = 0.92f;
      } else if (p.proto == "park_bench") {
        baseShape = benchShape;
        yOff = 0.39f;
      } else if (p.proto == "trashcan") {
        baseShape = trashcanShape;
        yOff = 0.52f;
      } else if (p.proto == "rock") {
        baseShape = rockShape;
        yOff = 0.68f;
      } else if (p.proto == "stop_sign") {
        baseShape = stopSignShape;
        yOff = 1.15f;
      } else if (p.proto == "streetlight") {
        baseShape = streetlightShape;
        yOff = 2.85f;
      } else if (p.proto == "traffic_light") {
        baseShape = trafficLightShape;
        yOff = 2.85f;
      } else if (p.proto == "hydrant") {
        baseShape = hydrantShape;
        yOff = 0.42f;
      }
      if (!baseShape) continue;

      const float s = std::clamp(std::isfinite(p.scale) && p.scale > 0.05f ? p.scale : 1.0f, 0.35f, 3.5f);
      JPH::ShapeRefC finalShape = baseShape;
      if (std::abs(s - 1.0f) > 0.03f) {
        JPH::ShapeSettings::ShapeResult sr = JPH::ScaledShapeSettings(baseShape, JPH::Vec3(s, s, s)).Create();
        if (sr.IsValid()) finalShape = sr.Get();
      }
      const JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), p.ry);
      JPH::BodyCreationSettings bcs(
        finalShape,
        JPH::RVec3(p.pos.x, p.pos.y + yOff * s, p.pos.z),
        rot,
        JPH::EMotionType::Static,
        Layers::NON_MOVING
      );
      bodyInterface.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
      ++staticBodyCount_;
    }
  }

  // 3b. Bridge road deck colliders (elevated causeway bridges over ocean)
  for (const auto& road : world.roads) {
    if (!road.isBridge || road.samples.size() < 2) continue;
    for (size_t i = 0; i + 1 < road.samples.size(); ++i) {
      const glm::vec3 a = road.samples[i].pos;
      const glm::vec3 b = road.samples[i + 1].pos;
      const glm::vec3 mid = (a + b) * 0.5f;
      const glm::vec3 d = b - a;
      const float segLen = std::max(0.5f, std::hypot(d.x, d.z));
      const float yaw = std::atan2(d.x, d.z);
      const float pitch = -std::atan2(d.y, segLen);
      JPH::ShapeRefC deckShape = JPH::BoxShapeSettings(JPH::Vec3(road.width * 0.52f, 0.35f, segLen * 0.56f)).Create().Get();
      const JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw) * JPH::Quat::sRotation(JPH::Vec3::sAxisX(), pitch);
      bodyInterface.CreateAndAddBody(
        JPH::BodyCreationSettings(deckShape, JPH::RVec3(mid.x, mid.y - 0.30f, mid.z), rot, JPH::EMotionType::Static, Layers::NON_MOVING),
        JPH::EActivation::DontActivate
      );
      ++staticBodyCount_;
    }
  }

  // 3c. Del Sol Ocean Pier deck + approach ramp
  if (world.hasCustomMeshes) {
    const float pierZ = 40.0f;
    const float xStart = -760.0f + pierZ * 0.06f + std::sin(pierZ * 0.0042f) * 34.0f + std::cos(pierZ * 0.0095f) * 14.0f + 4.0f;
    const float xEnd = xStart - 138.0f;
    const float deckW = xStart - xEnd;
    const float xMid = (xStart + xEnd) * 0.5f;
    const float deckY = 4.2f;
    JPH::ShapeRefC pierDeck = JPH::BoxShapeSettings(JPH::Vec3(deckW * 0.5f, 0.25f, 8.0f)).Create().Get();
    bodyInterface.CreateAndAddBody(
      JPH::BodyCreationSettings(pierDeck, JPH::RVec3(xMid, deckY - 0.15f, pierZ), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
      JPH::EActivation::DontActivate
    );
    ++staticBodyCount_;

    const float beachY = world.heightfield.sampleHeight(xStart + 11.0f, pierZ);
    const float rampLen = 12.0f;
    const float rampPitch = std::atan2(deckY - beachY, rampLen);
    JPH::ShapeRefC rampShape = JPH::BoxShapeSettings(JPH::Vec3(rampLen * 0.5f, 0.22f, 7.0f)).Create().Get();
    bodyInterface.CreateAndAddBody(
      JPH::BodyCreationSettings(
        rampShape,
        JPH::RVec3(xStart + rampLen * 0.5f - 0.5f, (beachY + deckY) * 0.5f - 0.15f, pierZ),
        JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), -rampPitch),
        JPH::EMotionType::Static,
        Layers::NON_MOVING
      ),
      JPH::EActivation::DontActivate
    );
    ++staticBodyCount_;
  } else {
    auto addWall = [&](const glm::vec3& c, const glm::vec3& halfExt) {
      JPH::ShapeRefC s = JPH::BoxShapeSettings(JPH::Vec3(halfExt.x, halfExt.y, halfExt.z)).Create().Get();
      bodyInterface.CreateAndAddBody(
        JPH::BodyCreationSettings(s, JPH::RVec3(c.x, c.y, c.z), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
        JPH::EActivation::DontActivate
      );
      ++staticBodyCount_;
    };
    auto addWalkInRoom = [&](float rx, float rz, float halfW, float halfD, float wallH) {
      const float gy = world.heightfield.sampleHeight(rx, rz);
      addWall({rx, gy + 0.08f, rz}, {halfW, 0.08f, halfD});
      addWall({rx, gy + wallH + 0.12f, rz}, {halfW + 0.2f, 0.12f, halfD + 0.2f});
      addWall({rx - halfW, gy + wallH * 0.5f, rz}, {0.18f, wallH * 0.5f, halfD});
      addWall({rx + halfW, gy + wallH * 0.5f, rz}, {0.18f, wallH * 0.5f, halfD});
      addWall({rx, gy + wallH * 0.5f, rz - halfD}, {halfW, wallH * 0.5f, 0.18f});
      const float wingW = std::max(0.5f, (halfW * 2.0f - 3.4f) * 0.25f);
      addWall({rx - halfW + wingW, gy + wallH * 0.5f, rz + halfD}, {wingW, wallH * 0.5f, 0.18f});
      addWall({rx + halfW - wingW, gy + wallH * 0.5f, rz + halfD}, {wingW, wallH * 0.5f, 0.18f});
    };
    addWalkInRoom(world.spawnPos.x - 13.0f, world.spawnPos.z - 11.0f, 4.8f, 4.2f, 3.4f);
  }

  // 3d. Luxury Apartment Sky-Suites (y = 260m): solid floor slab + 4 perimeter walls
  {
    auto addSkyBox = [&](const glm::vec3& c, const glm::vec3& halfExt) {
      JPH::ShapeRefC s = JPH::BoxShapeSettings(JPH::Vec3(halfExt.x, halfExt.y, halfExt.z)).Create().Get();
      bodyInterface.CreateAndAddBody(
        JPH::BodyCreationSettings(s, JPH::RVec3(c.x, c.y, c.z), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
        JPH::EActivation::DontActivate
      );
      ++staticBodyCount_;
    };
    const glm::vec3 aptOrigins[4] = {
      {-360.0f, 260.0f,  180.0f},
      {-342.0f, 260.0f,  -78.0f},
      {-620.0f, 260.0f,  -25.0f},
      { -18.0f, 260.0f, -238.0f},
    };
    constexpr float kHalfW = 9.0f;
    constexpr float kHalfD = 7.5f;
    constexpr float kWallH = 3.6f;
    for (const auto& ao : aptOrigins) {
      addSkyBox({ao.x, ao.y - 0.20f, ao.z}, {kHalfW + 0.4f, 0.20f, kHalfD + 0.4f});
      addSkyBox({ao.x, ao.y + kWallH + 0.20f, ao.z}, {kHalfW + 0.4f, 0.20f, kHalfD + 0.4f});
      addSkyBox({ao.x - kHalfW, ao.y + kWallH * 0.5f, ao.z}, {0.20f, kWallH * 0.5f, kHalfD});
      addSkyBox({ao.x + kHalfW, ao.y + kWallH * 0.5f, ao.z}, {0.20f, kWallH * 0.5f, kHalfD});
      addSkyBox({ao.x, ao.y + kWallH * 0.5f, ao.z - kHalfD}, {kHalfW, kWallH * 0.5f, 0.20f});
      addSkyBox({ao.x, ao.y + kWallH * 0.5f, ao.z + kHalfD}, {kHalfW, kWallH * 0.5f, 0.20f});
    }
  }

  // 4. Iron Pit Arena Platform + Bleachers
  {
    const float pitY = world.heightfield.sampleHeight(world.fightPitPos.x, world.fightPitPos.z);
    JPH::ShapeRefC platShape = JPH::BoxShapeSettings(JPH::Vec3(6.5f, 0.34f, 6.5f)).Create().Get();
    bodyInterface.CreateAndAddBody(
      JPH::BodyCreationSettings(platShape, JPH::RVec3(world.fightPitPos.x, pitY + 0.34f, world.fightPitPos.z), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
      JPH::EActivation::DontActivate
    );
    ++staticBodyCount_;

    JPH::ShapeRefC bleacherShape = JPH::BoxShapeSettings(JPH::Vec3(4.4f, 0.52f, 0.8f)).Create().Get();
    for (float side : {-1.0f, 1.0f}) {
      bodyInterface.CreateAndAddBody(
        JPH::BodyCreationSettings(bleacherShape, JPH::RVec3(world.fightPitPos.x, pitY + 0.52f, world.fightPitPos.z + side * 8.9f), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
        JPH::EActivation::DontActivate
      );
      ++staticBodyCount_;
    }
  }

  // 4b. Midtown Ironworks Athletic Club Pavilion, Competition Boxing Ring & 13 Gym Stations ((-250, gy, 20))
  if (world.worldMin <= -265.0f && world.worldMax >= 40.0f) {
    const float gx = -250.0f;
    const float gz = 20.0f;
    const float gy = std::max(0.25f, world.heightfield.sampleHeight(gx, gz));
    const glm::vec3 o(gx, gy, gz);

    auto addGymBox = [&](const glm::vec3& center, const glm::vec3& halfExt, float yawRad = 0.0f) {
      const float convexR = std::min({0.02f, halfExt.x * 0.3f, halfExt.y * 0.3f, halfExt.z * 0.3f});
      JPH::ShapeSettings::ShapeResult res = JPH::BoxShapeSettings(JPH::Vec3(halfExt.x, halfExt.y, halfExt.z), convexR).Create();
      if (!res.IsValid()) return;
      bodyInterface.CreateAndAddBody(
        JPH::BodyCreationSettings(
          res.Get(),
          JPH::RVec3(center.x, center.y, center.z),
          JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yawRad),
          JPH::EMotionType::Static,
          Layers::NON_MOVING
        ),
        JPH::EActivation::DontActivate
      );
      ++staticBodyCount_;
    };

    // 6 Structural Steel Columns + Overhead Skylight Canopy + Heavy-Bag Steel Rig Uprights/Beam
    constexpr float kColX[3] = {-12.8f, 0.0f, 12.8f};
    constexpr float kColZ[2] = {-11.8f, 11.8f};
    for (float cx : kColX) {
      for (float cz : kColZ) {
        addGymBox(o + glm::vec3(cx, 2.25f, cz), {0.20f, 2.25f, 0.20f});
      }
    }
    addGymBox(o + glm::vec3(0.0f, 4.58f, 0.0f), {13.4f, 0.14f, 12.4f});
    addGymBox(o + glm::vec3(-4.58f, 3.28f, -8.2f), {4.70f, 0.09f, 0.12f});
    addGymBox(o + glm::vec3(-9.2f,  1.64f, -8.2f), {0.11f, 1.64f, 0.11f});
    addGymBox(o + glm::vec3( 0.05f, 1.64f, -8.2f), {0.11f, 1.64f, 0.11f});

    // 4 Hanging Heavy Punching Bags (punching_bag.glb: r=0.28m, hanging from y+3.22 down to y+1.30)
    JPH::ShapeRefC bagCyl = JPH::CylinderShapeSettings(0.88f, 0.28f).Create().Get();
    for (int bi = 0; bi < 4; ++bi) {
      const float bx = o.x - 8.4f + static_cast<float>(bi) * 2.55f;
      bodyInterface.CreateAndAddBody(
        JPH::BodyCreationSettings(bagCyl, JPH::RVec3(bx, gy + 2.18f, o.z - 8.2f), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING),
        JPH::EActivation::DontActivate
      );
      ++staticBodyCount_;
    }

    // Competition Boxing Ring (gym_boxing_ring.glb at o + (7.4, 0, 7.6), canvas deck 5.68x0.68x5.68 + walk-up steps + 4 corner posts)
    const glm::vec3 ringPos = o + glm::vec3(7.4f, 0.0f, 7.6f);
    addGymBox(ringPos + glm::vec3(0.0f, 0.34f, 0.0f), {2.84f, 0.34f, 2.84f});
    for (float sideZ : {-1.0f, 1.0f}) {
      addGymBox(ringPos + glm::vec3(0.0f, 0.12f, sideZ * 3.45f), {0.82f, 0.12f, 0.34f});
      addGymBox(ringPos + glm::vec3(0.0f, 0.24f, sideZ * 3.08f), {0.82f, 0.24f, 0.28f});
    }
    for (float px : {-2.70f, 2.70f}) {
      for (float pz : {-2.70f, 2.70f}) {
        addGymBox(ringPos + glm::vec3(px, 1.44f, pz), {0.13f, 0.76f, 0.13f});
      }
    }

    // 13 Gym Equipment Stations matching exact GLB bounds & yaws in GameSessionGym.cpp
    struct GymEquipBox { glm::vec3 offset; glm::vec3 halfExt; float yaw; };
    constexpr GymEquipBox kEquip[] = {
      {{-5.2f, 1.19f,  8.8f}, {1.16f, 1.19f, 0.92f},  3.1416f}, // GymPowerRack #1
      {{-1.4f, 1.19f,  8.8f}, {1.16f, 1.19f, 0.92f},  3.1416f}, // GymPowerRack #2
      {{-9.2f, 0.58f,  8.6f}, {1.05f, 0.58f, 0.66f},  3.1416f}, // GymBenchPress #1
      {{-9.2f, 0.58f,  5.4f}, {1.05f, 0.58f, 0.66f},  1.5708f}, // GymBenchPress #2
      {{-11.2f,0.46f,  2.4f}, {1.15f, 0.46f, 0.28f},  1.5708f}, // GymDumbbellRack #1
      {{-11.2f,0.46f, -1.4f}, {1.15f, 0.46f, 0.28f},  1.5708f}, // GymDumbbellRack #2
      {{-11.0f,0.20f, -4.8f}, {0.82f, 0.20f, 0.26f},  1.5708f}, // GymKettlebellSet
      {{-4.2f, 1.14f, -2.5f}, {1.46f, 1.14f, 0.40f},  0.0f},    // GymCableTower
      {{ 3.2f, 0.75f, -8.4f}, {0.45f, 0.75f, 1.00f},  0.0f},    // GymTreadmill #1
      {{ 5.6f, 0.75f, -8.4f}, {0.45f, 0.75f, 1.00f},  0.0f},    // GymTreadmill #2
      {{ 8.6f, 0.55f, -8.2f}, {0.31f, 0.55f, 1.20f},  0.0f},    // GymRower #1
      {{10.6f, 0.55f, -8.2f}, {0.31f, 0.55f, 1.20f},  0.0f},    // GymRower #2
      {{11.6f, 1.00f,  1.8f}, {0.82f, 1.00f, 0.36f}, -1.5708f}, // GymReflexStation
    };
    for (const auto& eq : kEquip) {
      addGymBox(o + eq.offset, eq.halfExt, eq.yaw);
    }
  }

  // 5. Dynamic Jolt Rigid Bodies (smashable wooden crates, steel barrels & cones)
  {
    auto addDynamic = [&](DynamicPropKind kind, const glm::vec3& pos, const glm::vec3& halfExt, const glm::vec3& color, float mass) {
      JPH::ShapeSettings::ShapeResult res = (kind == DynamicPropKind::Barrel || kind == DynamicPropKind::Cone || kind == DynamicPropKind::TrashBin)
        ? JPH::CylinderShapeSettings(halfExt.y, halfExt.x).Create()
        : JPH::BoxShapeSettings(JPH::Vec3(halfExt.x, halfExt.y, halfExt.z)).Create();
      if (!res.IsValid()) return;
      JPH::BodyCreationSettings bcs(
        res.Get(),
        JPH::RVec3(pos.x, pos.y + halfExt.y + 0.04f, pos.z),
        JPH::Quat::sIdentity(),
        JPH::EMotionType::Dynamic,
        Layers::MOVING
      );
      bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
      bcs.mMassPropertiesOverride.mMass = mass;
      bcs.mRestitution = 0.22f;
      bcs.mFriction = 0.62f;
      bcs.mLinearDamping = 0.12f;
      bcs.mAngularDamping = 0.18f;
      const JPH::BodyID id = bodyInterface.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
      if (!id.IsInvalid()) {
        impl_->dynamicBodies.push_back({id, kind, halfExt, color, 0.0f, 0.72f, -1.0f});
        ++dynamicBodyCount_;
      }
    };

    const float pitY = world.heightfield.sampleHeight(world.fightPitPos.x, world.fightPitPos.z);
    for (int i = 0; i < 6; ++i) {
      const float bx = world.fightPitPos.x + 8.6f + (i % 2) * 0.95f;
      const float bz = world.fightPitPos.z - 5.0f + static_cast<float>(i / 2) * 1.1f;
      addDynamic(DynamicPropKind::Crate, {bx, world.heightfield.sampleHeight(bx, bz), bz}, {0.42f, 0.42f, 0.42f}, {0.62f, 0.45f, 0.28f}, 24.0f);
    }
    for (int i = 0; i < 4; ++i) {
      const float bx = world.fightPitPos.x - 8.8f - (i % 2) * 0.95f;
      const float bz = world.fightPitPos.z + 5.8f + static_cast<float>(i / 2) * 1.0f;
      addDynamic(DynamicPropKind::Barrel, {bx, pitY, bz}, {0.34f, 0.48f, 0.34f}, {0.72f, 0.24f, 0.16f}, 32.0f);
    }

    const glm::vec2 clusters[] = {
      {world.spawnPos.x - 11.5f, world.spawnPos.z + 10.0f},
      {world.spawnPos.x + 11.0f, world.spawnPos.z - 8.0f},
      {620.0f, 415.0f},
      {380.0f, 255.0f},
      {-685.0f, 22.0f},
      {22.0f, -75.0f},
    };
    for (size_t ci = 0; ci < std::size(clusters); ++ci) {
      const auto& c = clusters[ci];
      for (int k = 0; k < 5; ++k) {
        const float px = c.x + static_cast<float>(k % 3) * 0.95f;
        const float pz = c.y + static_cast<float>(k / 3) * 0.95f;
        const float py = world.heightfield.sampleHeight(px, pz);
        if ((k + static_cast<int>(ci)) % 2 == 0) {
          addDynamic(DynamicPropKind::Crate, {px, py, pz}, {0.40f, 0.40f, 0.40f}, {0.64f, 0.47f, 0.29f}, 22.0f);
        } else {
          addDynamic(DynamicPropKind::Barrel, {px, py, pz}, {0.33f, 0.46f, 0.33f}, {0.22f, 0.46f, 0.72f}, 28.0f);
        }
      }
    }

    for (const auto& sd : streetDynamics) {
      addDynamic(std::get<0>(sd), std::get<1>(sd), std::get<2>(sd), std::get<3>(sd), std::get<4>(sd));
    }
    const glm::vec2 coneLines[] = {
      {12.0f, -68.0f}, {12.0f, -72.0f}, {12.0f, -76.0f},
      {-704.0f, 60.0f}, {-708.0f, 64.0f},
      {world.fightPitPos.x - 12.0f, world.fightPitPos.z + 2.0f},
      {world.fightPitPos.x - 12.0f, world.fightPitPos.z - 2.0f},
    };
    for (const auto& cl : coneLines) {
      const float cy = world.heightfield.sampleHeight(cl.x, cl.y);
      addDynamic(DynamicPropKind::Cone, {cl.x, cy, cl.y}, {0.22f, 0.38f, 0.22f}, {0.98f, 0.44f, 0.08f}, 7.0f);
    }
  }

  impl_->physicsSystem->OptimizeBroadPhase();
  impl_->initialized = true;
  spawnCharacter(world.spawnPos + glm::vec3(0.0f, 1.0f, 0.0f));
  return true;
}

void PhysicsWorld::shutdown() {
  impl_->transientDebris.clear();
  impl_->dynamicBodies.clear();
  impl_->vehicleBodies.clear();
  impl_->vehicleShapeCache.clear();
  impl_->destructibleBodies.clear();
  impl_->character = nullptr;
  impl_->physicsSystem.reset();
  impl_->jobSystem.reset();
  impl_->tempAllocator.reset();
  impl_->initialized = false;
  staticBodyCount_ = 0;
  dynamicBodyCount_ = 0;
}

void PhysicsWorld::syncVehicles(const std::vector<KinematicVehicleColliderDesc>& vehicles) {
  if (!impl_->initialized || !impl_->physicsSystem) return;
  JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();

  auto getOrBuildVehShape = [&](const KinematicVehicleColliderDesc& d) -> JPH::ShapeRefC {
    auto it = impl_->vehicleShapeCache.find(d.shapeClass);
    if (it != impl_->vehicleShapeCache.end()) return it->second;

    JPH::StaticCompoundShapeSettings comp;
    const glm::vec3 h0 = glm::max(d.hullHalfExtents, glm::vec3(0.25f, 0.18f, 0.40f));
    const float cr0 = std::min({0.025f, h0.x * 0.25f, h0.y * 0.25f, h0.z * 0.25f});
    JPH::ShapeSettings::ShapeResult r0 = JPH::BoxShapeSettings(JPH::Vec3(h0.x, h0.y, h0.z), cr0).Create();
    if (!r0.IsValid()) return nullptr;
    comp.AddShape(JPH::Vec3(d.hullOffset.x, d.hullOffset.y, d.hullOffset.z), JPH::Quat::sIdentity(), r0.Get());

    if (d.hasUpperBox) {
      const glm::vec3 h1 = glm::max(d.upperHalfExtents, glm::vec3(0.20f, 0.12f, 0.25f));
      const float cr1 = std::min({0.02f, h1.x * 0.25f, h1.y * 0.25f, h1.z * 0.25f});
      JPH::ShapeSettings::ShapeResult r1 = JPH::BoxShapeSettings(JPH::Vec3(h1.x, h1.y, h1.z), cr1).Create();
      if (r1.IsValid()) {
        comp.AddShape(JPH::Vec3(d.upperOffset.x, d.upperOffset.y, d.upperOffset.z), JPH::Quat::sIdentity(), r1.Get());
      }
    }

    JPH::ShapeSettings::ShapeResult compRes = comp.Create();
    if (!compRes.IsValid()) return nullptr;
    impl_->vehicleShapeCache[d.shapeClass] = compRes.Get();
    return compRes.Get();
  };

  // Mark seen vehicle IDs so despawned traffic/pursuit vehicles are cleanly destroyed
  std::vector<uint32_t> toErase;
  for (auto& [vid, entry] : impl_->vehicleBodies) {
    bool found = false;
    for (const auto& d : vehicles) {
      if (d.id == vid) {
        found = true;
        break;
      }
    }
    if (!found) {
      if (!entry.id.IsInvalid()) {
        if (entry.inWorld) bi.RemoveBody(entry.id);
        bi.DestroyBody(entry.id);
      }
      toErase.push_back(vid);
    }
  }
  for (uint32_t vid : toErase) impl_->vehicleBodies.erase(vid);

  for (const auto& d : vehicles) {
    if (!isFiniteVec3(d.position)) continue;
    const glm::quat qn = glm::length(d.rotation) > 1e-4f ? glm::normalize(d.rotation) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const JPH::Quat jRot(qn.x, qn.y, qn.z, qn.w);
    const JPH::RVec3 jPos(d.position.x, d.position.y, d.position.z);

    auto it = impl_->vehicleBodies.find(d.id);
    if (it == impl_->vehicleBodies.end()) {
      JPH::ShapeRefC shape = getOrBuildVehShape(d);
      if (!shape) continue;
      JPH::BodyCreationSettings bcs(shape, jPos, jRot, JPH::EMotionType::Kinematic, Layers::VEHICLE);
      bcs.mFriction = 0.55f;
      bcs.mRestitution = 0.08f;
      const JPH::BodyID bid = bi.CreateBody(bcs)->GetID();
      if (bid.IsInvalid()) continue;
      bool added = false;
      if (d.active) {
        bi.AddBody(bid, JPH::EActivation::DontActivate);
        added = true;
      }
      impl_->vehicleBodies[d.id] = VehicleBodyEntry{bid, d.shapeClass, added};
    } else {
      VehicleBodyEntry& entry = it->second;
      if (entry.shapeClass != d.shapeClass) {
        JPH::ShapeRefC shape = getOrBuildVehShape(d);
        if (shape) {
          bi.SetShape(entry.id, shape, false, JPH::EActivation::DontActivate);
          entry.shapeClass = d.shapeClass;
        }
      }
      if (d.active && !entry.inWorld) {
        bi.SetPositionAndRotation(entry.id, jPos, jRot, JPH::EActivation::DontActivate);
        bi.AddBody(entry.id, JPH::EActivation::DontActivate);
        entry.inWorld = true;
      } else if (!d.active && entry.inWorld) {
        bi.RemoveBody(entry.id);
        entry.inWorld = false;
      } else if (d.active && entry.inWorld) {
        bi.SetPositionAndRotationWhenChanged(entry.id, jPos, jRot, JPH::EActivation::DontActivate);
      }
    }
  }
}

void PhysicsWorld::syncDestructibleObstacles(const std::vector<DestructibleObstacleDesc>& obstacles) {
  if (!impl_->initialized || !impl_->physicsSystem) return;
  JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();

  for (const auto& d : obstacles) {
    if (!isFiniteVec3(d.position)) continue;
    auto it = impl_->destructibleBodies.find(d.id);
    if (it == impl_->destructibleBodies.end()) {
      if (!d.active) continue;
      const glm::vec3 he = glm::max(d.halfExtents, glm::vec3(0.10f, 0.12f, 0.10f));
      JPH::ShapeSettings::ShapeResult sr = d.isCylinder
        ? JPH::CylinderShapeSettings(he.y, he.x).Create()
        : JPH::BoxShapeSettings(JPH::Vec3(he.x, he.y, he.z), std::min({0.02f, he.x * 0.3f, he.y * 0.3f, he.z * 0.3f})).Create();
      if (!sr.IsValid()) continue;
      const JPH::RVec3 jPos(d.position.x, d.position.y + he.y, d.position.z);
      const JPH::Quat jRot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), d.yawRad);
      const JPH::BodyID bid = bi.CreateAndAddBody(
        JPH::BodyCreationSettings(sr.Get(), jPos, jRot, JPH::EMotionType::Static, Layers::NON_MOVING),
        JPH::EActivation::DontActivate
      );
      if (!bid.IsInvalid()) {
        impl_->destructibleBodies[d.id] = DestructibleBodyEntry{bid, true};
        ++staticBodyCount_;
      }
    } else {
      DestructibleBodyEntry& entry = it->second;
      if (d.active && !entry.inWorld) {
        bi.AddBody(entry.id, JPH::EActivation::DontActivate);
        entry.inWorld = true;
      } else if (!d.active && entry.inWorld) {
        bi.RemoveBody(entry.id);
        entry.inWorld = false;
      }
    }
  }
}

void PhysicsWorld::spawnCharacter(const glm::vec3& pos) {
  if (!impl_->initialized) return;
  const glm::vec3 safePos = isFiniteVec3(pos) ? pos : glm::vec3(0.0f, 3.0f, 0.0f);
  impl_->lastSafeCharPos = safePos;
  JPH::CharacterVirtualSettings settings;
  settings.mShape = new JPH::CapsuleShape(0.6f, 0.35f);
  settings.mMaxSlopeAngle = JPH::DegreesToRadians(50.0f);
  settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -0.35f);
  settings.mPenetrationRecoverySpeed = 1.0f;
  impl_->character = new JPH::CharacterVirtual(
    &settings,
    JPH::RVec3(safePos.x, safePos.y + 0.95f, safePos.z),
    JPH::Quat::sIdentity(),
    impl_->physicsSystem.get()
  );
}

void PhysicsWorld::setCharacterPosition(const glm::vec3& pos) {
  if (!impl_->character || !impl_->initialized) return;
  if (!isFiniteVec3(pos)) return;
  glm::vec3 safePos = pos;
  safePos.x = std::clamp(safePos.x, impl_->worldMin + 4.0f, impl_->worldMax - 4.0f);
  safePos.z = std::clamp(safePos.z, impl_->worldMin + 4.0f, impl_->worldMax - 4.0f);
  impl_->lastSafeCharPos = safePos;
  impl_->character->SetPosition(JPH::RVec3(safePos.x, safePos.y + 0.95f, safePos.z));
  impl_->character->SetLinearVelocity(JPH::Vec3::sZero());
  impl_->character->RefreshContacts(
    impl_->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
    impl_->physicsSystem->GetDefaultLayerFilter(Layers::MOVING),
    {},
    {},
    *impl_->tempAllocator
  );
}

void PhysicsWorld::updateCharacter(float dt, const glm::vec3& desiredVelocity, bool jumpRequested) {
  if (!impl_->character || !impl_->initialized) return;
  const float safeDt = std::clamp(std::isfinite(dt) ? dt : (1.0f / 60.0f), 0.0001f, 0.05f);
  const glm::vec3 safeWish = isFiniteVec3(desiredVelocity) ? desiredVelocity : glm::vec3(0.0f);
  const glm::vec3 prevPos = characterPosition();

  JPH::Vec3 currentVel = impl_->character->GetLinearVelocity();
  float vy = std::isfinite(currentVel.GetY()) ? currentVel.GetY() : 0.0f;
  const bool grounded = impl_->character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
  if (grounded) {
    vy = jumpRequested ? 7.4f : -0.5f;
  } else {
    vy = std::max(-42.0f, vy - 20.0f * safeDt);
  }
  impl_->character->SetLinearVelocity(JPH::Vec3(safeWish.x, vy, safeWish.z));

  JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
  updateSettings.mStickToFloorStepDown = JPH::Vec3(0.0f, -0.48f, 0.0f);
  updateSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, 0.42f, 0.0f);

  impl_->character->ExtendedUpdate(
    safeDt,
    JPH::Vec3(0.0f, -20.0f, 0.0f),
    updateSettings,
    impl_->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
    impl_->physicsSystem->GetDefaultLayerFilter(Layers::MOVING),
    {},
    {},
    *impl_->tempAllocator
  );

  // CRITICAL ANTI-VANISH GUARD:
  // 1. Reject NaN/Inf or impossible single-step GJK/stair depenetration spikes (> 18m in a single tick)
  glm::vec3 newPos = characterPosition();
  const glm::vec3 newVel = characterVelocity();
  const float stepDist = isFiniteVec3(newPos) ? glm::distance(newPos, prevPos) : 1e9f;
  if (!isFiniteVec3(newPos) || !isFiniteVec3(newVel) || stepDist > 18.0f) {
    setCharacterPosition(impl_->lastSafeCharPos);
    return;
  }

  // 2. Clamp inside world bounds & prevent ever falling underneath the single-sided terrain heightfield
  bool clamped = false;
  if (newPos.x < impl_->worldMin + 4.0f || newPos.x > impl_->worldMax - 4.0f ||
      newPos.z < impl_->worldMin + 4.0f || newPos.z > impl_->worldMax - 4.0f) {
    newPos.x = std::clamp(newPos.x, impl_->worldMin + 4.0f, impl_->worldMax - 4.0f);
    newPos.z = std::clamp(newPos.z, impl_->worldMin + 4.0f, impl_->worldMax - 4.0f);
    clamped = true;
  }
  if (impl_->terrainCopy.gridSize() >= 2) {
    const float terrainY = impl_->terrainCopy.sampleHeight(newPos.x, newPos.z);
    const float minFloorY = (terrainY >= 0.20f) ? (terrainY - 0.25f) : -0.55f;
    if (newPos.y < minFloorY) {
      newPos.y = std::max(terrainY + 0.05f, -0.45f);
      clamped = true;
    }
  }
  if (clamped) {
    impl_->character->SetPosition(JPH::RVec3(newPos.x, newPos.y + 0.95f, newPos.z));
    if (newVel.y < 0.0f) {
      impl_->character->SetLinearVelocity(JPH::Vec3(newVel.x, 0.0f, newVel.z));
    }
  }
  impl_->lastSafeCharPos = newPos;
}

void PhysicsWorld::step(float dt) {
  if (!impl_->initialized) return;
  const float safeDt = std::clamp(std::isfinite(dt) ? dt : (1.0f / 60.0f), 0.0001f, 0.05f);

  // Expire transient explosion/crash shrapnel chunks cleanly so Jolt body pool never leaks
  if (!impl_->transientDebris.empty()) {
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    size_t writeIdx = 0;
    for (size_t i = 0; i < impl_->transientDebris.size(); ++i) {
      auto& d = impl_->transientDebris[i];
      d.ttl -= safeDt;
      d.emissive = std::max(0.0f, d.emissive - safeDt * 1.4f);
      if (d.ttl <= 0.0f) {
        if (!d.id.IsInvalid()) {
          bi.RemoveBody(d.id);
          bi.DestroyBody(d.id);
        }
      } else {
        if (writeIdx != i) impl_->transientDebris[writeIdx] = d;
        ++writeIdx;
      }
    }
    impl_->transientDebris.resize(writeIdx);
    dynamicBodyCount_ = static_cast<uint32_t>(impl_->dynamicBodies.size() + impl_->transientDebris.size());
  }

  impl_->physicsSystem->Update(safeDt, 1, impl_->tempAllocator.get(), impl_->jobSystem.get());
}

glm::vec3 PhysicsWorld::characterPosition() const {
  if (!impl_->character) return glm::vec3(0.0f);
  const JPH::RVec3 p = impl_->character->GetPosition();
  return glm::vec3(static_cast<float>(p.GetX()), static_cast<float>(p.GetY()) - 0.95f, static_cast<float>(p.GetZ()));
}

glm::vec3 PhysicsWorld::characterVelocity() const {
  if (!impl_->character) return glm::vec3(0.0f);
  const JPH::Vec3 v = impl_->character->GetLinearVelocity();
  return glm::vec3(v.GetX(), v.GetY(), v.GetZ());
}

bool PhysicsWorld::isCharacterGrounded() const {
  if (!impl_->character) return false;
  return impl_->character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
}

RaycastHit PhysicsWorld::raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDist) const {
  RaycastHit out;
  if (!impl_->initialized || !(maxDist > 1e-4f) || !isFiniteVec3(origin) || !isFiniteVec3(direction)) return out;
  const float dLen = glm::length(direction);
  if (dLen < 1e-5f) return out;
  const glm::vec3 dir = direction / dLen;
  JPH::RRayCast ray(
    JPH::RVec3(origin.x, origin.y, origin.z),
    JPH::Vec3(dir.x * maxDist, dir.y * maxDist, dir.z * maxDist)
  );
  JPH::RayCastResult hitRes;
  if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hitRes)) {
    out.hit = true;
    out.distance = hitRes.mFraction * maxDist;
    out.position = origin + dir * out.distance;
    const JPH::BodyLockRead lock(impl_->physicsSystem->GetBodyLockInterface(), hitRes.mBodyID);
    if (lock.Succeeded()) {
      const JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(hitRes.mSubShapeID2, ray.GetPointOnRay(hitRes.mFraction));
      out.normal = glm::vec3(n.GetX(), n.GetY(), n.GetZ());
    }
  }
  return out;
}

RaycastHit PhysicsWorld::raycastWorldNoVehicles(const glm::vec3& origin, const glm::vec3& direction, float maxDist) const {
  RaycastHit out;
  if (!impl_->initialized || !(maxDist > 1e-4f) || !isFiniteVec3(origin) || !isFiniteVec3(direction)) return out;
  const float dLen = glm::length(direction);
  if (dLen < 1e-5f) return out;
  const glm::vec3 dir = direction / dLen;
  const NonVehicleObjectLayerFilter nonVehFilter;
  JPH::RRayCast ray(
    JPH::RVec3(origin.x, origin.y, origin.z),
    JPH::Vec3(dir.x * maxDist, dir.y * maxDist, dir.z * maxDist)
  );
  JPH::RayCastResult hitRes;
  if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hitRes, {}, nonVehFilter)) {
    out.hit = true;
    out.distance = hitRes.mFraction * maxDist;
    out.position = origin + dir * out.distance;
    const JPH::BodyLockRead lock(impl_->physicsSystem->GetBodyLockInterface(), hitRes.mBodyID);
    if (lock.Succeeded()) {
      const JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(hitRes.mSubShapeID2, ray.GetPointOnRay(hitRes.mFraction));
      out.normal = glm::vec3(n.GetX(), n.GetY(), n.GetZ());
    }
  }
  return out;
}

RaycastHit PhysicsWorld::raycastStatic(const glm::vec3& origin, const glm::vec3& direction, float maxDist) const {
  RaycastHit out;
  if (!impl_->initialized || !(maxDist > 1e-4f) || !isFiniteVec3(origin) || !isFiniteVec3(direction)) return out;
  const float dLen = glm::length(direction);
  if (dLen < 1e-5f) return out;
  const glm::vec3 dir = direction / dLen;
  const JPH::SpecifiedObjectLayerFilter staticFilter(Layers::NON_MOVING);
  const JPH::SpecifiedBroadPhaseLayerFilter bpStaticFilter(BroadPhaseLayers::NON_MOVING);
  JPH::RRayCast ray(
    JPH::RVec3(origin.x, origin.y, origin.z),
    JPH::Vec3(dir.x * maxDist, dir.y * maxDist, dir.z * maxDist)
  );
  JPH::RayCastResult hitRes;
  if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hitRes, bpStaticFilter, staticFilter)) {
    out.hit = true;
    out.distance = hitRes.mFraction * maxDist;
    out.position = origin + dir * out.distance;
    const JPH::BodyLockRead lock(impl_->physicsSystem->GetBodyLockInterface(), hitRes.mBodyID);
    if (lock.Succeeded()) {
      const JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(hitRes.mSubShapeID2, ray.GetPointOnRay(hitRes.mFraction));
      out.normal = glm::vec3(n.GetX(), n.GetY(), n.GetZ());
    }
  }
  return out;
}

float PhysicsWorld::groundHeightAt(float x, float z, float fallbackY, float probeAbove) const {
  if (!impl_->initialized || !std::isfinite(x) || !std::isfinite(z) || !std::isfinite(fallbackY)) return fallbackY;
  const float startY = fallbackY + std::max(2.0f, probeAbove);
  const float maxLen = std::max(4.0f, probeAbove + 16.0f);
  const JPH::SpecifiedObjectLayerFilter staticFilter(Layers::NON_MOVING);
  const JPH::SpecifiedBroadPhaseLayerFilter bpStaticFilter(BroadPhaseLayers::NON_MOVING);
  JPH::RRayCast ray(JPH::RVec3(x, startY, z), JPH::Vec3(0.0f, -maxLen, 0.0f));
  JPH::RayCastResult res;
  if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, res, bpStaticFilter, staticFilter)) {
    const float hitY = startY - res.mFraction * maxLen;
    if (hitY <= fallbackY + 2.4f) {
      return hitY;
    }
    const float subStartY = fallbackY + 2.2f;
    const float subLen = 14.0f;
    JPH::RRayCast subRay(JPH::RVec3(x, subStartY, z), JPH::Vec3(0.0f, -subLen, 0.0f));
    JPH::RayCastResult subRes;
    if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(subRay, subRes, bpStaticFilter, staticFilter)) {
      return subStartY - subRes.mFraction * subLen;
    }
  }
  return fallbackY;
}

void PhysicsWorld::applyImpulseNear(const glm::vec3& pos, const glm::vec3& impulse, float radius) {
  if (!impl_->initialized) return;
  JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
  const float rSq = radius * radius;
  auto pushPool = [&](const std::vector<DynamicBodyEntry>& pool) {
    for (const auto& entry : pool) {
      if (entry.id.IsInvalid()) continue;
      const JPH::RVec3 bp = bi.GetPosition(entry.id);
      const glm::vec3 p(static_cast<float>(bp.GetX()), static_cast<float>(bp.GetY()), static_cast<float>(bp.GetZ()));
      const glm::vec3 d = p - pos;
      const float dSq = glm::dot(d, d);
      if (dSq <= rSq) {
        const float falloff = 1.0f - std::sqrt(dSq) / std::max(0.01f, radius);
        const JPH::Vec3 imp(impulse.x * falloff, (impulse.y + 1.8f) * falloff, impulse.z * falloff);
        bi.ActivateBody(entry.id);
        bi.AddImpulse(entry.id, imp);
        bi.AddAngularImpulse(entry.id, JPH::Vec3(impulse.z * 0.25f * falloff, 0.3f * falloff, -impulse.x * 0.25f * falloff));
      }
    }
  };
  pushPool(impl_->dynamicBodies);
  pushPool(impl_->transientDebris);
}

void PhysicsWorld::applyExplosionBlast(const glm::vec3& center, float radius, float peakImpulse) {
  if (!impl_->initialized || !(radius > 0.1f)) return;
  JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
  const float rSq = radius * radius;
  auto blastPool = [&](const std::vector<DynamicBodyEntry>& pool, float scale) {
    for (const auto& entry : pool) {
      if (entry.id.IsInvalid()) continue;
      const JPH::RVec3 bp = bi.GetPosition(entry.id);
      const glm::vec3 p(static_cast<float>(bp.GetX()), static_cast<float>(bp.GetY()), static_cast<float>(bp.GetZ()));
      glm::vec3 d = p - center;
      const float dSq = glm::dot(d, d);
      if (dSq > rSq) continue;
      const float dist = std::sqrt(std::max(1e-4f, dSq));
      const glm::vec3 dir = (dist > 0.05f) ? (d / dist) : glm::vec3(0.0f, 1.0f, 0.0f);
      const float falloff = std::pow(1.0f - std::min(1.0f, dist / radius), 1.3f);
      const float mag = peakImpulse * falloff * scale;
      const glm::vec3 imp = glm::normalize(glm::vec3(dir.x, std::max(0.42f, dir.y + 0.55f), dir.z)) * mag;
      bi.ActivateBody(entry.id);
      bi.AddImpulse(entry.id, JPH::Vec3(imp.x, imp.y, imp.z));
      bi.AddAngularImpulse(entry.id, JPH::Vec3(imp.z * 0.22f, mag * 0.14f, -imp.x * 0.22f));
    }
  };
  blastPool(impl_->dynamicBodies, 1.0f);
  blastPool(impl_->transientDebris, 0.35f);
}

void PhysicsWorld::spawnDebrisBurst(
  const glm::vec3& origin,
  uint32_t count,
  float speedMin,
  float speedMax,
  const glm::vec3& baseHalfExtents,
  const glm::vec3& colorTint,
  float emissiveGlow
) {
  if (!impl_->initialized || count == 0 || !isFiniteVec3(origin)) return;
  JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();

  const uint32_t nSpawn = std::min<uint32_t>(count, 24u);
  for (uint32_t i = 0; i < nSpawn; ++i) {
    if (impl_->transientDebris.size() >= kMaxTransientDebrisBodies) {
      const auto oldest = impl_->transientDebris.front();
      if (!oldest.id.IsInvalid()) {
        bi.RemoveBody(oldest.id);
        bi.DestroyBody(oldest.id);
      }
      impl_->transientDebris.erase(impl_->transientDebris.begin());
    }

    const float sx = std::max(0.05f, baseHalfExtents.x * (0.65f + 0.75f * impl_->nextRand01()));
    const float sy = std::max(0.03f, baseHalfExtents.y * (0.55f + 0.85f * impl_->nextRand01()));
    const float sz = std::max(0.05f, baseHalfExtents.z * (0.65f + 0.80f * impl_->nextRand01()));
    const float convexR = std::min({0.015f, sx * 0.35f, sy * 0.35f, sz * 0.35f});
    JPH::ShapeSettings::ShapeResult sRes = JPH::BoxShapeSettings(JPH::Vec3(sx, sy, sz), convexR).Create();
    if (!sRes.IsValid()) continue;

    const float theta = impl_->nextRand01() * 6.2831853f;
    const float elev = 0.28f + impl_->nextRand01() * 0.68f;
    const glm::vec3 launchDir = glm::normalize(glm::vec3(std::cos(theta) * (1.0f - elev * 0.45f), elev, std::sin(theta) * (1.0f - elev * 0.45f)));
    const float spd = speedMin + (speedMax - speedMin) * impl_->nextRand01();
    const glm::vec3 spawnPos = origin + launchDir * (0.35f + 0.45f * impl_->nextRand01());

    const JPH::Quat initRot = JPH::Quat::sEulerAngles(JPH::Vec3(
      impl_->nextRand01() * 6.28f,
      impl_->nextRand01() * 6.28f,
      impl_->nextRand01() * 6.28f
    ));
    JPH::BodyCreationSettings bcs(
      sRes.Get(),
      JPH::RVec3(spawnPos.x, spawnPos.y, spawnPos.z),
      initRot,
      JPH::EMotionType::Dynamic,
      Layers::MOVING
    );
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = std::clamp(sx * sy * sz * 420.0f, 3.5f, 38.0f);
    bcs.mRestitution = 0.34f;
    bcs.mFriction = 0.54f;
    bcs.mLinearDamping = 0.08f;
    bcs.mAngularDamping = 0.10f;
    bcs.mLinearVelocity = JPH::Vec3(launchDir.x * spd, launchDir.y * spd, launchDir.z * spd);
    bcs.mAngularVelocity = JPH::Vec3(
      (impl_->nextRand01() - 0.5f) * 22.0f,
      (impl_->nextRand01() - 0.5f) * 22.0f,
      (impl_->nextRand01() - 0.5f) * 22.0f
    );

    const JPH::BodyID id = bi.CreateAndAddBody(bcs, JPH::EActivation::Activate);
    if (!id.IsInvalid()) {
      const float shade = 0.72f + 0.36f * impl_->nextRand01();
      impl_->transientDebris.push_back({
        id,
        DynamicPropKind::Debris,
        glm::vec3(sx, sy, sz),
        glm::clamp(colorTint * shade, glm::vec3(0.02f), glm::vec3(1.0f)),
        emissiveGlow,
        0.42f,
        7.5f + 3.5f * impl_->nextRand01()
      });
    }
  }
  dynamicBodyCount_ = static_cast<uint32_t>(impl_->dynamicBodies.size() + impl_->transientDebris.size());
}

VehicleCollisionContact PhysicsWorld::collideVehicleBox(
  const glm::vec3& chassisCenter,
  const glm::quat& chassisRot,
  const glm::vec3& halfExtents,
  const glm::vec3& vehicleLinearVel,
  float vehicleMassKg
) {
  VehicleCollisionContact out;
  if (!impl_->initialized || !isFiniteVec3(chassisCenter)) return out;

  const glm::vec3 he = glm::max(halfExtents, glm::vec3(0.25f, 0.20f, 0.40f));
  const float convexR = std::min({0.03f, he.x * 0.25f, he.y * 0.25f, he.z * 0.25f});
  JPH::ShapeSettings::ShapeResult boxRes = JPH::BoxShapeSettings(JPH::Vec3(he.x, he.y, he.z), convexR).Create();
  if (!boxRes.IsValid()) return out;

  const glm::quat qn = glm::length(chassisRot) > 1e-4f ? glm::normalize(chassisRot) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  const JPH::Quat jRot(qn.x, qn.y, qn.z, qn.w);
  const JPH::RMat44 comTransform = JPH::RMat44::sRotationTranslation(jRot, JPH::RVec3(chassisCenter.x, chassisCenter.y, chassisCenter.z));

  JPH::CollideShapeSettings settings;
  settings.mMaxSeparationDistance = 0.0f;
  settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideOnlyWithActive;
  settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;

  JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
  const NonVehicleObjectLayerFilter nonVehFilter;
  impl_->physicsSystem->GetNarrowPhaseQuery().CollideShape(
    boxRes.Get(),
    JPH::Vec3::sReplicate(1.0f),
    comTransform,
    settings,
    JPH::RVec3::sZero(),
    collector,
    impl_->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
    nonVehFilter
  );

  if (!collector.HadHit()) return out;

  JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
  float deepestStaticPen = 0.0f;
  glm::vec3 accumPush(0.0f);
  glm::vec3 bestContactPt = chassisCenter;
  glm::vec3 bestNormal(0.0f, 0.0f, 1.0f);

  for (const JPH::CollideShapeResult& hit : collector.mHits) {
    if (hit.mPenetrationDepth <= 0.004f) continue;
    const float axisLen = hit.mPenetrationAxis.Length();
    if (axisLen < 1e-5f) continue;
    // Outward normal pushing shape 1 (vehicle) away from shape 2 (world/body)
    const JPH::Vec3 nJ = -hit.mPenetrationAxis / axisLen;
    const glm::vec3 n(nJ.GetX(), nJ.GetY(), nJ.GetZ());

    // Ignore walkable road/ground/ramp surfaces below the belly (handled by 4-corner suspension!)
    if (n.y > 0.68f) continue;

    const JPH::EMotionType motionType = bi.GetMotionType(hit.mBodyID2);
    const glm::vec3 cPt(hit.mContactPointOn2.GetX(), hit.mContactPointOn2.GetY(), hit.mContactPointOn2.GetZ());

    if (motionType == JPH::EMotionType::Dynamic) {
      // Real rigid-body vehicle -> dynamic prop impact: hurl crates/barrels/cones out of the car's path!
      out.hitDynamicBody = true;
      const float approachSpd = std::max(2.5f, -glm::dot(vehicleLinearVel, n));
      const float propImpulseMag = std::min(vehicleMassKg * 0.28f, 380.0f) * (0.35f + 0.16f * approachSpd);
      const glm::vec3 propImp = (-n + glm::vec3(0.0f, 0.38f, 0.0f)) * propImpulseMag;
      bi.ActivateBody(hit.mBodyID2);
      bi.AddImpulse(hit.mBodyID2, JPH::Vec3(propImp.x, propImp.y, propImp.z), JPH::RVec3(cPt.x, cPt.y, cPt.z));
      continue;
    }

    // Static building/wall/guardrail/tree contact: flatten slight vertical component so walls don't launch cars into orbit
    glm::vec3 horizN(n.x, n.y * 0.18f, n.z);
    const float hnLen = glm::length(horizN);
    if (hnLen < 1e-4f) continue;
    horizN /= hnLen;

    if (hit.mPenetrationDepth > deepestStaticPen) {
      deepestStaticPen = hit.mPenetrationDepth;
      bestNormal = horizN;
      bestContactPt = cPt;
    }
    // Max-projection depenetration across simultaneous corner walls
    const float alreadyPushed = glm::dot(accumPush, horizN);
    if (hit.mPenetrationDepth > alreadyPushed) {
      accumPush += horizN * (hit.mPenetrationDepth - std::max(0.0f, alreadyPushed));
    }
  }

  if (deepestStaticPen > 0.004f) {
    out.hit = true;
    out.penetrationDepth = deepestStaticPen;
    out.depenetration = accumPush;
    out.contactPoint = bestContactPt;
    out.contactNormal = bestNormal;
  }
  return out;
}

bool PhysicsWorld::resolveVehicleCollision(const glm::vec3& center, float radius, glm::vec3& outPushXZ, float& outImpactSpeedScale) const {
  outPushXZ = glm::vec3(0.0f);
  outImpactSpeedScale = 1.0f;
  if (!impl_->initialized) return false;

  bool hitAny = false;
  const glm::vec3 probeOrig = center + glm::vec3(0.0f, 0.95f, 0.0f);
  const JPH::SpecifiedObjectLayerFilter staticFilter(Layers::NON_MOVING);
  const JPH::SpecifiedBroadPhaseLayerFilter bpStaticFilter(BroadPhaseLayers::NON_MOVING);

  for (int i = 0; i < 8; ++i) {
    const float a = static_cast<float>(i) * (6.2831853f / 8.0f);
    const glm::vec3 dir(std::sin(a), 0.0f, std::cos(a));
    JPH::RRayCast ray(JPH::RVec3(probeOrig.x, probeOrig.y, probeOrig.z), JPH::Vec3(dir.x * radius, 0.0f, dir.z * radius));
    JPH::RayCastResult res;
    if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, res, bpStaticFilter, staticFilter)) {
      const float pen = radius * (1.0f - res.mFraction);
      if (pen > 0.01f) {
        outPushXZ.x -= dir.x * pen;
        outPushXZ.z -= dir.z * pen;
        hitAny = true;
      }
    }
  }
  if (hitAny) outImpactSpeedScale = 0.42f;
  return hitAny;
}

void PhysicsWorld::gatherDynamicProps(std::vector<DynamicPropPose>& outProps) const {
  outProps.clear();
  if (!impl_->initialized) return;
  outProps.reserve(impl_->dynamicBodies.size() + impl_->transientDebris.size());
  const JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
  auto appendPool = [&](const std::vector<DynamicBodyEntry>& pool) {
    for (const auto& entry : pool) {
      if (entry.id.IsInvalid()) continue;
      JPH::RVec3 pos;
      JPH::Quat rot;
      bi.GetPositionAndRotation(entry.id, pos, rot);
      DynamicPropPose p;
      p.kind = entry.kind;
      p.position = glm::vec3(static_cast<float>(pos.GetX()), static_cast<float>(pos.GetY()), static_cast<float>(pos.GetZ()));
      p.rotation = glm::quat(rot.GetW(), rot.GetX(), rot.GetY(), rot.GetZ());
      p.halfExtents = entry.halfExtents;
      p.color = entry.color;
      p.emissive = entry.emissive;
      p.roughness = entry.roughness;
      outProps.push_back(p);
    }
  };
  appendPool(impl_->dynamicBodies);
  appendPool(impl_->transientDebris);
}

} // namespace westgate
