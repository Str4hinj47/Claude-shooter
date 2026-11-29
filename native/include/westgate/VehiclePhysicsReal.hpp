#pragma once

#include <array>
#include <cstdint>
#include <glm/glm.hpp>

namespace westgate {

enum class VehicleModelKind : uint8_t;

enum class DrivetrainLayout : uint8_t {
  FWD = 0,
  RWD = 1,
  AWD = 2,
};

struct RealVehicleSpec {
  const char* id = "sedan";
  const char* displayName = "Sedan";
  float massKg = 1580.0f;
  float yawInertia = 2650.0f;
  float wheelbase = 2.78f;
  float cgToFront = 1.28f;
  float cgToRear = 1.50f;
  float frontTrack = 1.58f;
  float rearTrack = 1.59f;
  float cgHeight = 0.52f;
  float frontRollShare = 0.55f;
  float chassisHalfWidth = 0.94f;
  float chassisHalfHeight = 0.62f;
  float chassisHalfLength = 2.28f;

  DrivetrainLayout drivetrain = DrivetrainLayout::RWD;
  float awdFrontSplit = 0.0f;

  float idleRpm = 800.0f;
  float peakTorqueNm = 420.0f;
  float peakTorqueRpm = 4200.0f;
  float peakPowerKw = 220.0f;
  float peakPowerRpm = 6200.0f;
  float redlineRpm = 6800.0f;
  float engineInertia = 0.22f;
  float engineBrakeTorque = 78.0f;

  uint8_t numGears = 6;
  std::array<float, 9> gearRatios{3.60f, 2.19f, 1.52f, 1.18f, 0.96f, 0.79f, 0.0f, 0.0f, 0.0f};
  float reverseRatio = 3.25f;
  float finalDrive = 3.55f;
  float shiftTimeSec = 0.14f;
  float drivelineEfficiency = 0.89f;

  float lsdPreloadNm = 65.0f;
  float lsdPowerLock = 0.35f;
  float lsdViscous = 14.0f;

  float wheelRadius = 0.34f;
  float wheelInertia = 1.15f;
  float tireFrictionFront = 1.24f;
  float tireFrictionRear = 1.26f;
  float corneringStiffnessFront = 15.5f;
  float corneringStiffnessRear = 16.5f;
  float longitudinalStiffness = 22.0f;
  float loadSensitivity = 0.11f;
  float relaxationLength = 0.24f;

  float maxSteerRad = 0.58f;
  float highSpeedSteerFactor = 0.30f;
  float ackermann = 0.72f;
  float brakeTorqueFront = 2900.0f;
  float brakeTorqueRear = 1750.0f;
  float handbrakeTorque = 3600.0f;

  float dragAreaCdA = 0.66f;
  float rollingResistance = 0.013f;
  float downforceClA = 0.16f;
  float suspSpringHz = 1.75f;
  float suspTravelM = 0.16f;
};

struct WheelRuntimeState {
  float omega = 0.0f;
  float slipRatio = 0.0f;
  float slipAngle = 0.0f;
  float normalLoad = 3800.0f;
  float fx = 0.0f;
  float fy = 0.0f;
  float combinedSlip = 0.0f;
  float deflectionX = 0.0f;
  float deflectionY = 0.0f;
  bool skidding = false;
};

struct RealVehicleSimState {
  float vx = 0.0f;          // Chassis-local lateral velocity (+right, m/s)
  float vz = 0.0f;          // Chassis-local forward velocity (+forward, m/s)
  float yawRate = 0.0f;     // rad/s
  float steerAngle = 0.0f;  // rad
  float axFiltered = 0.0f;  // m/s^2
  float ayFiltered = 0.0f;  // m/s^2

  float rpm = 800.0f;
  float engineOmega = 83.78f;
  int8_t gear = 1;          // -1 = Reverse, 1..numGears = Forward
  float shiftTimer = 0.0f;
  float clutchLock = 0.0f;

  float throttleOut = 0.0f;
  float brakeOut = 0.0f;
  float handbrakeOut = 0.0f;

  float bodyPitchRad = 0.0f;
  float bodyRollRad = 0.0f;
  float bodyHeaveM = 0.0f;
  float bodyHeaveVel = 0.0f;

  bool absActive = false;
  bool tcsActive = false;
  bool escActive = false;
  bool initialized = false;

  std::array<WheelRuntimeState, 4> wheels{}; // 0=FL, 1=FR, 2=RL, 3=RR
};

struct VehicleDamageState {
  float frontCrush = 0.0f;  // [0..1] bumper/hood inward crumple
  float rearCrush = 0.0f;   // [0..1] trunk/rear bumper inward crumple
  float leftCrush = 0.0f;   // [0..1] driver-side sill/door denting
  float rightCrush = 0.0f;  // [0..1] passenger-side sill/door denting
  float roofCrush = 0.0f;   // [0..1] roof/pillar buckle
  float paintScrape = 0.0f; // [0..1] bare metal scratches & soot

  float steerBias = 0.0f;   // Bent tie-rod steering pull (rad)
  float powerMult = 1.0f;   // Engine power retention [0.42..1.0]
  float gripMult = 1.0f;    // Tire/alignment grip retention [0.68..1.0]

  uint8_t glassBulletHits = 0;
  bool windshieldShattered = false;
  bool headlightBrokenL = false;
  bool headlightBrokenR = false;
  bool taillightBrokenL = false;
  bool taillightBrokenR = false;
  bool doorAjarFL = false;
  bool doorAjarFR = false;
  bool doorDetachedFL = false;
  bool doorDetachedFR = false;
  float doorSwingFL = 0.0f;
  float doorSwingFR = 0.0f;

  void resetRepair() { *this = VehicleDamageState{}; }
  bool hasAnyVisualDamage() const {
    return frontCrush > 0.01f || rearCrush > 0.01f || leftCrush > 0.01f || rightCrush > 0.01f ||
           roofCrush > 0.01f || paintScrape > 0.01f || windshieldShattered ||
           headlightBrokenL || headlightBrokenR || taillightBrokenL || taillightBrokenR ||
           doorAjarFL || doorAjarFR || doorDetachedFL || doorDetachedFR;
  }
};

struct RealVehicleControlInput {
  float throttle = 0.0f;    // [0..1]
  float brake = 0.0f;       // [0..1]
  float steer = 0.0f;       // [-1..1] (+left, -right matching yaw convention)
  float handbrake = 0.0f;   // [0..1]
  float surfaceGrip = 1.0f; // 1.0 dry asphalt, 0.78 dirt/grass, 0.55 sand/wet
  float slopePitch = 0.0f;  // rad (+nose up)
  float slopeRoll = 0.0f;   // rad (+right side down)
  bool absEnabled = true;
  bool tcsEnabled = true;
  bool escEnabled = true;
};

struct CrashImpactOutcome {
  float normalImpactSpeed = 0.0f;
  float hpLoss = 0.0f;
  bool shatteredGlassNow = false;
  bool detachedDoorNow = false;
  glm::vec3 detachedDoorWorldPos{0.0f};
};

const RealVehicleSpec& getRealVehicleSpec(VehicleModelKind kind);

void initRealVehicleState(RealVehicleSimState& state, const RealVehicleSpec& spec);

/** Step 960 Hz 4-wheel combined-slip Pacejka + clutch/gearbox/LSD/ABS/TCS/ESC physics & update world XZ/yaw. */
void stepRealVehiclePhysics(
  const RealVehicleSpec& spec,
  RealVehicleSimState& state,
  const VehicleDamageState& damage,
  const RealVehicleControlInput& ctrl,
  float dt,
  glm::vec3& ioWorldPos,
  float& ioYawRad
);

/** Resolve rigid-body linear + yaw-angular wall/vehicle crash impulse and apply 5-zone structural/mechanical damage. */
CrashImpactOutcome applyVehicleCrashImpact(
  const RealVehicleSpec& spec,
  RealVehicleSimState& state,
  VehicleDamageState& damage,
  const glm::vec3& chassisCenterWorld,
  float yawRad,
  const glm::vec3& contactPointWorld,
  const glm::vec3& contactNormalWorld,
  float restitution = 0.16f,
  float wallFriction = 0.38f
);

/** Pack 6 vehicle damage channels into InstanceAttrib::overrideRoughness & familyAndMetal without changing VBO stride. */
void packVehicleDamageShaderAttribs(
  const VehicleDamageState& dmg,
  bool destroyed,
  float& outOverrideRoughness,
  float& outFamilyAndMetal
);

} // namespace westgate
