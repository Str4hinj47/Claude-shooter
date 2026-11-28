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
static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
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
    if (inLayer1 == Layers::NON_MOVING) return inLayer2 == BroadPhaseLayers::MOVING;
    return true;
  }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
 public:
  bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
    if (inObject1 == Layers::NON_MOVING) return inObject2 == Layers::MOVING;
    return true;
  }
};

struct DynamicBodyEntry {
  JPH::BodyID id;
  DynamicPropKind kind = DynamicPropKind::Crate;
  glm::vec3 halfExtents{0.35f};
  glm::vec3 color{0.7f, 0.5f, 0.3f};
};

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
  bool initialized = false;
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
              const JPH::Vec3 e1(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z);
              const JPH::Vec3 e2(p2.x - p0.x, p2.y - p0.y, p2.z - p0.z);
              if (e1.Cross(e2).LengthSq() > 1e-7f) {
                tris.emplace_back(p0, p1, p2);
              }
            }
          }
          if (!tris.empty()) {
            JPH::MeshShapeSettings ms(std::move(tris));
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

  // 2b. Static building & thin-slab colliders across all 225 Westgate Bay chunks
  for (const auto& chunk : world.chunks) {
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

    // 2c. Per-chunk StaticCompoundShape for rotated architectural boxes (`nearBoxes`: Safehouse stairs/walls, MissionCompound_M1..M6 stairs/decks, park terraces!)
    if (!chunk.nearBoxes.empty()) {
      JPH::StaticCompoundShapeSettings compound;
      uint32_t addedSubShapes = 0;
      for (const auto& nb : chunk.nearBoxes) {
        if (nb.family == 8) continue;
        if (nb.hx < 0.08f || nb.hy < 0.018f || nb.hz < 0.08f) continue;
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

  // 2d. Walkable Custom Mesh Colliders (`westgate_meshes.bin`: raised cul-de-sacs, roundabouts, plazas, ramps & bridge decks!)
  if (world.hasCustomMeshes && world.customMeshIndices.size() >= 3 && !world.customMeshVertices.empty()) {
    JPH::TriangleList customTris;
    customTris.reserve(world.customMeshIndices.size() / 12);
    const size_t vCount = world.customMeshVertices.size();
    for (size_t ii = 0; ii + 2 < world.customMeshIndices.size(); ii += 3) {
      const uint32_t i0 = world.customMeshIndices[ii];
      const uint32_t i1 = world.customMeshIndices[ii + 1];
      const uint32_t i2 = world.customMeshIndices[ii + 2];
      if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
      const auto& v0 = world.customMeshVertices[i0];
      if (v0.nw == 8 || (v0.flags & 2u) != 0u) continue;
      const auto& v1 = world.customMeshVertices[i1];
      const auto& v2 = world.customMeshVertices[i2];

      const JPH::Vec3 p0(v0.px, v0.py, v0.pz);
      const JPH::Vec3 p1(v1.px, v1.py, v1.pz);
      const JPH::Vec3 p2(v2.px, v2.py, v2.pz);
      const JPH::Vec3 nrm = (p1 - p0).Cross(p2 - p0);
      const float lenSq = nrm.LengthSq();
      if (lenSq < 1e-6f) continue;
      const float absNy = std::abs(nrm.GetY()) / std::sqrt(lenSq);
      if (absNy < 0.42f) continue;

      const float dh0 = std::abs(v0.py - world.heightfield.sampleHeight(v0.px, v0.pz));
      const float dh1 = std::abs(v1.py - world.heightfield.sampleHeight(v1.px, v1.pz));
      const float dh2 = std::abs(v2.py - world.heightfield.sampleHeight(v2.px, v2.pz));
      if (std::max({dh0, dh1, dh2}) < 0.045f) continue;

      customTris.emplace_back(JPH::Float3(v0.px, v0.py, v0.pz), JPH::Float3(v1.px, v1.py, v1.pz), JPH::Float3(v2.px, v2.py, v2.pz));
    }
    if (!customTris.empty()) {
      JPH::MeshShapeSettings customMeshSettings(std::move(customTris));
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

  // 3. Static prop colliders (trees, dumpsters, benches & trashcans — ZERO duplicate untextured boxes overlapping PBR GLBs!)
  std::vector<std::tuple<DynamicPropKind, glm::vec3, glm::vec3, glm::vec3, float>> streetDynamics;
  {
    JPH::ShapeRefC trunkShape = JPH::CylinderShapeSettings(2.1f, 0.35f).Create().Get();
    JPH::ShapeRefC dumpsterShape = JPH::BoxShapeSettings(JPH::Vec3(0.84f, 0.68f, 0.58f)).Create().Get();
    JPH::ShapeRefC benchShape = JPH::BoxShapeSettings(JPH::Vec3(0.82f, 0.44f, 0.30f)).Create().Get();
    JPH::ShapeRefC trashcanShape = JPH::CylinderShapeSettings(0.48f, 0.28f).Create().Get();

    for (const auto& p : world.props) {
      JPH::ShapeRefC shape;
      float yOff = 0.0f;
      if (p.proto == "palm_tree" || p.proto == "oak_tree" || p.proto == "pine_tree") {
        shape = trunkShape;
        yOff = 2.1f;
      } else if (p.proto == "dumpster") {
        shape = dumpsterShape;
        yOff = 0.68f;
      } else if (p.proto == "park_bench") {
        shape = benchShape;
        yOff = 0.44f;
      } else if (p.proto == "trashcan") {
        shape = trashcanShape;
        yOff = 0.48f;
      }
      if (!shape) continue;
      const JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), p.ry);
      JPH::BodyCreationSettings bcs(
        shape,
        JPH::RVec3(p.pos.x, p.pos.y + yOff, p.pos.z),
        rot,
        JPH::EMotionType::Static,
        Layers::NON_MOVING
      );
      bodyInterface.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
      ++staticBodyCount_;
    }
  }

  // 3b. Bridge road deck colliders (so elevated causeway bridges over ocean have solid driveable decks)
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

  // 3c. Del Sol Ocean Pier deck + approach ramp & Observatory Overlook Terrace Jolt colliders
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
    // Legacy synthetic fallback rooms when custom mesh pack is absent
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

  // 3b. Luxury Apartment Sky-Suites (y = 260m): solid floor slab + 4 perimeter walls so Voss walks inside!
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
      {-360.0f, 260.0f,  180.0f}, // Crescent Brick Flat
      {-342.0f, 260.0f,  -78.0f}, // Midtown Horizon Loft
      {-620.0f, 260.0f,  -25.0f}, // Del Sol Oceanfront Condo
      { -18.0f, 260.0f, -238.0f}, // Sovereign Sky Penthouse
    };
    constexpr float kHalfW = 9.0f;
    constexpr float kHalfD = 7.5f;
    constexpr float kWallH = 3.6f;
    for (const auto& ao : aptOrigins) {
      addSkyBox({ao.x, ao.y - 0.20f, ao.z}, {kHalfW + 0.4f, 0.20f, kHalfD + 0.4f}); // Floor slab (top at y = 260.0)
      addSkyBox({ao.x, ao.y + kWallH + 0.20f, ao.z}, {kHalfW + 0.4f, 0.20f, kHalfD + 0.4f}); // Ceiling slab
      addSkyBox({ao.x - kHalfW, ao.y + kWallH * 0.5f, ao.z}, {0.20f, kWallH * 0.5f, kHalfD});
      addSkyBox({ao.x + kHalfW, ao.y + kWallH * 0.5f, ao.z}, {0.20f, kWallH * 0.5f, kHalfD});
      addSkyBox({ao.x, ao.y + kWallH * 0.5f, ao.z - kHalfD}, {kHalfW, kWallH * 0.5f, 0.20f});
      addSkyBox({ao.x, ao.y + kWallH * 0.5f, ao.z + kHalfD}, {kHalfW, kWallH * 0.5f, 0.20f});
    }
  }

  // 4. Iron Pit Arena Platform + Bleachers + Cage Posts colliders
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

  // 5. Dynamic Jolt Rigid Bodies (smashable wooden crates & steel barrels around Safehouse, Iron Pit & Seaport)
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
        impl_->dynamicBodies.push_back({id, kind, halfExt, color});
        ++dynamicBodyCount_;
      }
    };

    const float pitY = world.heightfield.sampleHeight(world.fightPitPos.x, world.fightPitPos.z);
    // Iron Pit dockyard stacks & barrels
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

    // Safehouse driveway & Seaport cargo dynamic stacks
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

    // Breakable/knockable street furniture (trash bins, benches, road cones)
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
  impl_->dynamicBodies.clear();
  impl_->character = nullptr;
  impl_->physicsSystem.reset();
  impl_->jobSystem.reset();
  impl_->tempAllocator.reset();
  impl_->initialized = false;
  staticBodyCount_ = 0;
  dynamicBodyCount_ = 0;
}

void PhysicsWorld::spawnCharacter(const glm::vec3& pos) {
  if (!impl_->initialized) return;
  JPH::CharacterVirtualSettings settings;
  settings.mShape = new JPH::CapsuleShape(0.6f, 0.35f);
  settings.mMaxSlopeAngle = JPH::DegreesToRadians(48.0f);
  settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -0.35f);
  impl_->character = new JPH::CharacterVirtual(
    &settings,
    JPH::RVec3(pos.x, pos.y + 0.95f, pos.z),
    JPH::Quat::sIdentity(),
    impl_->physicsSystem.get()
  );
}

void PhysicsWorld::setCharacterPosition(const glm::vec3& pos) {
  if (!impl_->character || !impl_->initialized) return;
  impl_->character->SetPosition(JPH::RVec3(pos.x, pos.y + 0.95f, pos.z));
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
  JPH::Vec3 currentVel = impl_->character->GetLinearVelocity();
  float vy = currentVel.GetY();
  const bool grounded = impl_->character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
  if (grounded) {
    vy = jumpRequested ? 7.4f : -0.5f;
  } else {
    vy = std::max(-45.0f, vy - 20.0f * dt);
  }
  impl_->character->SetLinearVelocity(JPH::Vec3(desiredVelocity.x, vy, desiredVelocity.z));

  JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
  updateSettings.mStickToFloorStepDown = JPH::Vec3(0.0f, -0.5f, 0.0f);
  updateSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, 0.4f, 0.0f);

  impl_->character->ExtendedUpdate(
    dt,
    JPH::Vec3(0.0f, -20.0f, 0.0f),
    updateSettings,
    impl_->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
    impl_->physicsSystem->GetDefaultLayerFilter(Layers::MOVING),
    {},
    {},
    *impl_->tempAllocator
  );
}

void PhysicsWorld::step(float dt) {
  if (!impl_->initialized) return;
  impl_->physicsSystem->Update(dt, 1, impl_->tempAllocator.get(), impl_->jobSystem.get());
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
  if (!impl_->initialized) return out;
  const glm::vec3 dir = glm::normalize(direction);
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

float PhysicsWorld::groundHeightAt(float x, float z, float fallbackY, float probeAbove) const {
  if (!impl_->initialized) return fallbackY;
  const float startY = fallbackY + std::max(2.0f, probeAbove);
  const float maxLen = std::max(4.0f, probeAbove + 16.0f);
  const JPH::SpecifiedObjectLayerFilter staticFilter(Layers::NON_MOVING);
  const JPH::SpecifiedBroadPhaseLayerFilter bpStaticFilter(BroadPhaseLayers::NON_MOVING);
  JPH::RRayCast ray(JPH::RVec3(x, startY, z), JPH::Vec3(0.0f, -maxLen, 0.0f));
  JPH::RayCastResult res;
  if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, res, bpStaticFilter, staticFilter)) {
    const float hitY = startY - res.mFraction * maxLen;
    // Reject high ceilings/roofs (> 2.4m above expected local terrain) so sidewalk/park probes land on walkable plazas & decks
    if (hitY <= fallbackY + 2.4f) {
      return hitY;
    }
    // Second probe from just below that overhang/roof down to ground/plaza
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
  if (!impl_->initialized || impl_->dynamicBodies.empty()) return;
  JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
  const float rSq = radius * radius;
  for (const auto& entry : impl_->dynamicBodies) {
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
}

bool PhysicsWorld::resolveVehicleCollision(const glm::vec3& center, float radius, glm::vec3& outPushXZ, float& outImpactSpeedScale) const {
  outPushXZ = glm::vec3(0.0f);
  outImpactSpeedScale = 1.0f;
  if (!impl_->initialized) return false;

  // 8-direction horizontal perimeter raycasts against NON_MOVING world geometry (buildings, trees, pit walls)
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
  if (!impl_->initialized || impl_->dynamicBodies.empty()) return;
  outProps.reserve(impl_->dynamicBodies.size());
  const JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
  for (const auto& entry : impl_->dynamicBodies) {
    JPH::RVec3 pos;
    JPH::Quat rot;
    bi.GetPositionAndRotation(entry.id, pos, rot);
    DynamicPropPose p;
    p.kind = entry.kind;
    p.position = glm::vec3(static_cast<float>(pos.GetX()), static_cast<float>(pos.GetY()), static_cast<float>(pos.GetZ()));
    p.rotation = glm::quat(rot.GetW(), rot.GetX(), rot.GetY(), rot.GetZ());
    p.halfExtents = entry.halfExtents;
    p.color = entry.color;
    outProps.push_back(p);
  }
}

} // namespace westgate
