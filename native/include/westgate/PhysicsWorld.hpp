#pragma once

#include "WorldData.hpp"
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <vector>

namespace westgate {

struct RaycastHit {
  bool hit = false;
  float distance = 0.0f;
  glm::vec3 position{0.0f};
  glm::vec3 normal{0.0f, 1.0f, 0.0f};
};

enum class DynamicPropKind : uint8_t {
  Crate = 0,
  Barrel = 1,
  Cone = 2,
  TrashBin = 3,
  Bench = 4,
  Debris = 5,
};

struct DynamicPropPose {
  DynamicPropKind kind = DynamicPropKind::Crate;
  glm::vec3 position{0.0f};
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 halfExtents{0.35f};
  glm::vec3 color{0.7f, 0.5f, 0.3f};
  float emissive = 0.0f;
  float roughness = 0.78f;
};

struct VehicleCollisionContact {
  bool hit = false;
  bool hitDynamicBody = false;
  float penetrationDepth = 0.0f;
  glm::vec3 depenetration{0.0f};
  glm::vec3 contactPoint{0.0f};
  glm::vec3 contactNormal{0.0f, 0.0f, 1.0f}; // Outward normal pushing vehicle away from obstacle
};

struct KinematicVehicleColliderDesc {
  uint32_t id = 0;
  uint8_t shapeClass = 0; // VehicleModelKind or archetype key for cached compound shape
  bool active = true;     // false when occupied by player or despawned
  glm::vec3 position{0.0f};
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 hullHalfExtents{0.95f, 0.42f, 2.20f};
  glm::vec3 hullOffset{0.0f, 0.48f, 0.0f};
  bool hasUpperBox = false;
  glm::vec3 upperHalfExtents{0.82f, 0.28f, 1.25f};
  glm::vec3 upperOffset{0.0f, 1.12f, -0.10f};
};

struct DestructibleObstacleDesc {
  uint32_t id = 0;
  bool active = true;
  bool isCylinder = false;
  glm::vec3 position{0.0f};   // Base ground position (x, groundY, z)
  float yawRad = 0.0f;
  glm::vec3 halfExtents{0.4f, 0.6f, 0.4f}; // For cylinder: x = radius, y = halfHeight
};

/**
 * Native JoltPhysics v5.7.0 simulation world for Westgate Bay.
 * Hosts the 512x512 HeightFieldShape terrain, exact oriented architectural/GLB colliders,
 * dynamic rigid-body crates/barrels/shrapnel, CharacterVirtual player capsule, and 3D OBB vehicle contacts.
 */
class PhysicsWorld {
 public:
  PhysicsWorld();
  ~PhysicsWorld();

  PhysicsWorld(const PhysicsWorld&) = delete;
  PhysicsWorld& operator=(const PhysicsWorld&) = delete;

  bool initFromWorld(const WorldData& world, std::string* err = nullptr);
  void shutdown();

  void step(float dt);

  /** Sync live compound 3D Jolt kinematic colliders for all world vehicles (cars, trucks, boats, aircraft). */
  void syncVehicles(const std::vector<KinematicVehicleColliderDesc>& vehicles);

  /** Sync destructible session obstacles (fuel tanks, gas cans, fire hydrants, sabotage cabinets). */
  void syncDestructibleObstacles(const std::vector<DestructibleObstacleDesc>& obstacles);

  void spawnCharacter(const glm::vec3& pos);
  void setCharacterPosition(const glm::vec3& pos);
  void updateCharacter(float dt, const glm::vec3& desiredVelocity, bool jumpRequested);

  glm::vec3 characterPosition() const;
  glm::vec3 characterVelocity() const;
  bool isCharacterGrounded() const;

  RaycastHit raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDist) const;

  /** Raycast against world + dynamic bodies while excluding kinematic vehicle colliders (for exact OBB gunfire). */
  RaycastHit raycastWorldNoVehicles(const glm::vec3& origin, const glm::vec3& direction, float maxDist) const;

  /** Raycast against static world architecture/terrain only (for camera occlusion & out-of-sight police spawning). */
  RaycastHit raycastStatic(const glm::vec3& origin, const glm::vec3& direction, float maxDist) const;

  /** Sample exact walkable NON_MOVING world surface height (including plazas, terraces, stairs & bridges) at `(x, z)`. */
  float groundHeightAt(float x, float z, float fallbackY, float probeAbove = 22.0f) const;

  /** Apply an impulse to any dynamic Jolt rigid bodies within `radius` of `pos` (gunshots, melee, vehicle nudges). */
  void applyImpulseNear(const glm::vec3& pos, const glm::vec3& impulse, float radius);

  /** Apply radial 3D shockwave impulse + spin to all dynamic Jolt rigid bodies within `radius` of `center`. */
  void applyExplosionBlast(const glm::vec3& center, float radius, float peakImpulse);

  /** Spawn tumbling 3D Jolt dynamic rigid-body shrapnel/panel debris chunks (recycled automatically after lifetime). */
  void spawnDebrisBurst(
    const glm::vec3& origin,
    uint32_t count,
    float speedMin,
    float speedMax,
    const glm::vec3& baseHalfExtents,
    const glm::vec3& colorTint,
    float emissiveGlow = 0.0f
  );

  /** Collide a 3D oriented vehicle chassis BoxShape against Jolt static & dynamic bodies (returns exact contact & impulse). */
  VehicleCollisionContact collideVehicleBox(
    const glm::vec3& chassisCenter,
    const glm::quat& chassisRot,
    const glm::vec3& halfExtents,
    const glm::vec3& vehicleLinearVel,
    float vehicleMassKg
  );

  /** Legacy horizontal circle collision query (delegates to oriented box collision). */
  bool resolveVehicleCollision(const glm::vec3& center, float radius, glm::vec3& outPushXZ, float& outImpactSpeedScale) const;

  /** Read live simulated transforms of all dynamic Jolt rigid bodies (props + active explosion/crash debris). */
  void gatherDynamicProps(std::vector<DynamicPropPose>& outProps) const;

  uint32_t staticBodyCount() const { return staticBodyCount_; }
  uint32_t dynamicBodyCount() const { return dynamicBodyCount_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  uint32_t staticBodyCount_ = 0;
  uint32_t dynamicBodyCount_ = 0;
};

} // namespace westgate
