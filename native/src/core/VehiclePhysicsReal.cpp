#include "westgate/VehiclePhysicsReal.hpp"
#include "westgate/GameSession.hpp"
#include <algorithm>
#include <cmath>

namespace westgate {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kAirDensity = 1.225f;
constexpr float kTwoPi = 6.28318530718f;
constexpr float kRpmToRad = kTwoPi / 60.0f;
constexpr float kRadToRpm = 60.0f / kTwoPi;
constexpr float kTargetSubstepHz = 960.0f;

float engineTorqueAtRpm(const RealVehicleSpec& s, float rpm) {
  const float r = std::clamp(rpm, s.idleRpm * 0.7f, s.redlineRpm * 1.05f);
  if (r > s.redlineRpm * 1.015f) return 0.0f;
  const float idleTorque = s.peakTorqueNm * 0.64f;
  const float powerTorqueAtPeakPower = (s.peakPowerKw * 1000.0f) / std::max(1.0f, s.peakPowerRpm * kRpmToRad);

  if (r <= s.peakTorqueRpm) {
    const float span = std::max(100.0f, s.peakTorqueRpm - s.idleRpm);
    const float t = std::clamp((r - s.idleRpm) / span, 0.0f, 1.0f);
    const float smooth = t * t * (3.0f - 2.0f * t);
    return idleTorque + (s.peakTorqueNm - idleTorque) * smooth;
  }
  if (r <= s.peakPowerRpm) {
    const float span = std::max(100.0f, s.peakPowerRpm - s.peakTorqueRpm);
    const float t = std::clamp((r - s.peakTorqueRpm) / span, 0.0f, 1.0f);
    return s.peakTorqueNm + (powerTorqueAtPeakPower - s.peakTorqueNm) * (t * t * (3.0f - 2.0f * t));
  }
  const float span = std::max(100.0f, s.redlineRpm - s.peakPowerRpm);
  const float t = std::clamp((r - s.peakPowerRpm) / span, 0.0f, 1.2f);
  return std::max(0.0f, powerTorqueAtPeakPower * (1.0f - 0.30f * t * t));
}

float pacejkaCurve(float normSlip) {
  constexpr float B = 1.18f;
  constexpr float C = 1.45f;
  constexpr float E = 0.28f;
  const float bx = B * normSlip;
  return std::sin(C * std::atan(bx - E * (bx - std::atan(bx))));
}

struct TireEvalOut {
  float fx = 0.0f;
  float fy = 0.0f;
  float slipRatio = 0.0f;
  float slipAngle = 0.0f;
  float combinedSlip = 0.0f;
};

TireEvalOut evaluateCombinedSlipTire(
  float omega,
  float wheelRadius,
  float vLong,
  float vLat,
  float fz,
  float baseMu,
  float cAlpha,
  float cKappa,
  float loadSens,
  float refLoad,
  float surfaceGrip,
  float handbrakeLateralPenalty,
  float relaxationLen,
  float subDt,
  float& ioDeflectX,
  float& ioDeflectY
) {
  TireEvalOut res{};
  if (fz <= 5.0f) {
    ioDeflectX *= 0.85f;
    ioDeflectY *= 0.85f;
    return res;
  }

  const float loadRatio = fz / std::max(500.0f, refLoad);
  const float mu = baseMu * surfaceGrip * std::clamp(1.0f - loadSens * (loadRatio - 1.0f), 0.68f, 1.18f);
  const float fMax = mu * fz;

  const float vRoll = omega * wheelRadius;
  const float denomLong = std::max({std::abs(vLong), std::abs(vRoll) * 0.45f, 1.35f});
  const float rawKappa = std::clamp((vRoll - vLong) / denomLong, -2.5f, 2.5f);

  const float denomLat = std::max(std::abs(vLong), 1.45f);
  const float rawAlpha = std::atan2(vLat, denomLat);

  // Implicit first-order contact-patch transient relaxation (eliminates low-speed chatter at 960 Hz!)
  const float speedScale = std::max({std::abs(vLong), std::abs(vLat), 1.6f});
  const float tau = std::max(0.0025f, relaxationLen / speedScale);
  const float alphaBlend = subDt / (tau + subDt);
  ioDeflectX += (rawKappa - ioDeflectX) * alphaBlend;
  ioDeflectY += (rawAlpha - ioDeflectY) * alphaBlend;

  const float kappa = ioDeflectX;
  const float alpha = ioDeflectY;
  const float kappaPeak = std::max(0.065f, mu / std::max(4.0f, cKappa) * 2.1f);
  const float alphaPeak = std::max(0.085f, mu / std::max(4.0f, cAlpha) * 2.1f);

  const float sx = kappa / kappaPeak;
  const float sy = (-alpha) / alphaPeak; // -alpha so negative slip angle produces +left restoring force
  const float sMag = std::hypot(sx, sy);

  if (sMag > 1e-5f) {
    const float fTotal = fMax * pacejkaCurve(sMag);
    res.fx = fTotal * (sx / sMag);
    res.fy = fTotal * (sy / sMag) * handbrakeLateralPenalty;
  }

  res.slipRatio = kappa;
  res.slipAngle = alpha;
  res.combinedSlip = sMag;
  return res;
}

void splitAxleLsdTorque(
  float driveTorqueAxle,
  float omegaLeft,
  float omegaRight,
  float preloadNm,
  float powerLock,
  float viscous,
  float& outTorqueLeft,
  float& outTorqueRight
) {
  const float baseHalf = 0.5f * driveTorqueAxle;
  const float dOmega = omegaLeft - omegaRight;
  const float lockMag = preloadNm + powerLock * std::max(0.0f, driveTorqueAxle) + viscous * std::abs(dOmega);
  const float bias = std::clamp(dOmega * 18.0f, -lockMag, lockMag);
  outTorqueLeft = baseHalf - 0.5f * bias;
  outTorqueRight = baseHalf + 0.5f * bias;
}

std::array<RealVehicleSpec, kVehicleModelCount> buildCatalogSpecs() {
  std::array<RealVehicleSpec, kVehicleModelCount> t{};

  // 0: WSPD Police Interceptor (Ford Explorer Police Interceptor Utility EcoBoost Twin-Turbo AWD)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::PoliceCruiser)];
    s.id = "police_cruiser"; s.displayName = "WSPD Pursuit Interceptor";
    s.massKg = 1940.0f; s.yawInertia = 3350.0f; s.wheelbase = 2.86f; s.cgToFront = 1.32f; s.cgToRear = 1.54f;
    s.frontTrack = 1.66f; s.rearTrack = 1.67f; s.cgHeight = 0.56f; s.frontRollShare = 0.56f;
    s.chassisHalfWidth = 0.98f; s.chassisHalfHeight = 0.68f; s.chassisHalfLength = 2.42f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.36f;
    s.idleRpm = 780.0f; s.peakTorqueNm = 563.0f; s.peakTorqueRpm = 3500.0f;
    s.peakPowerKw = 298.0f; s.peakPowerRpm = 5600.0f; s.redlineRpm = 6500.0f;
    s.numGears = 7; s.gearRatios = {3.92f, 2.54f, 1.78f, 1.34f, 1.06f, 0.87f, 0.72f, 0.0f, 0.0f};
    s.finalDrive = 3.58f; s.tireFrictionFront = 1.29f; s.tireFrictionRear = 1.31f;
    s.brakeTorqueFront = 3450.0f; s.brakeTorqueRear = 2100.0f; s.handbrakeTorque = 4100.0f;
  }

  // 1: Crown Metro Taxi (RWD Full-Size Sedan)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Taxi)];
    s.id = "taxi"; s.displayName = "Crown Metro Cab";
    s.massKg = 1785.0f; s.yawInertia = 3180.0f; s.wheelbase = 2.91f; s.cgToFront = 1.36f; s.cgToRear = 1.55f;
    s.frontTrack = 1.60f; s.rearTrack = 1.61f; s.cgHeight = 0.54f;
    s.chassisHalfWidth = 0.96f; s.chassisHalfHeight = 0.64f; s.chassisHalfLength = 2.46f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 720.0f; s.peakTorqueNm = 390.0f; s.peakTorqueRpm = 3800.0f;
    s.peakPowerKw = 186.0f; s.peakPowerRpm = 5400.0f; s.redlineRpm = 6100.0f;
    s.numGears = 6; s.gearRatios = {3.52f, 2.22f, 1.54f, 1.16f, 0.92f, 0.75f, 0.0f, 0.0f, 0.0f};
    s.finalDrive = 3.31f; s.tireFrictionFront = 1.18f; s.tireFrictionRear = 1.19f;
  }

  // 2: Thunderbolt '96 Sedan (RWD Sport Sedan)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Sedan)];
    s.id = "sedan"; s.displayName = "Thunderbolt '96";
    s.massKg = 1525.0f; s.yawInertia = 2580.0f; s.wheelbase = 2.74f; s.cgToFront = 1.29f; s.cgToRear = 1.45f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.peakTorqueNm = 345.0f; s.peakTorqueRpm = 4100.0f; s.peakPowerKw = 176.0f; s.peakPowerRpm = 5900.0f; s.redlineRpm = 6500.0f;
    s.tireFrictionFront = 1.21f; s.tireFrictionRear = 1.22f;
  }

  // 3: Ford Mustang GT 5.0 Coyote V8 (RWD, 6-speed MT-82, Torsen LSD)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Mustang)];
    s.id = "mustang"; s.displayName = "Mustang GT 5.0";
    s.massKg = 1732.0f; s.yawInertia = 2960.0f; s.wheelbase = 2.720f; s.cgToFront = 1.25f; s.cgToRear = 1.47f;
    s.frontTrack = 1.585f; s.rearTrack = 1.648f; s.cgHeight = 0.50f; s.frontRollShare = 0.56f;
    s.chassisHalfWidth = 0.96f; s.chassisHalfHeight = 0.58f; s.chassisHalfLength = 2.36f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 750.0f; s.peakTorqueNm = 569.0f; s.peakTorqueRpm = 4600.0f;
    s.peakPowerKw = 343.0f; s.peakPowerRpm = 7000.0f; s.redlineRpm = 7500.0f;
    s.numGears = 6; s.gearRatios = {3.24f, 2.10f, 1.42f, 1.00f, 0.81f, 0.62f, 0.0f, 0.0f, 0.0f};
    s.finalDrive = 3.73f; s.lsdPreloadNm = 95.0f; s.lsdPowerLock = 0.46f;
    s.tireFrictionFront = 1.30f; s.tireFrictionRear = 1.31f;
    s.brakeTorqueFront = 3550.0f; s.brakeTorqueRear = 2150.0f; s.handbrakeTorque = 4200.0f;
  }

  // 4: Ferrari 488 GTB 3.9 Twin-Turbo V8 (Mid-Engine RWD, 7-speed F1 DCT)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Ferrari)];
    s.id = "ferrari"; s.displayName = "488 GTB";
    s.massKg = 1475.0f; s.yawInertia = 2190.0f; s.wheelbase = 2.650f; s.cgToFront = 1.51f; s.cgToRear = 1.14f;
    s.frontTrack = 1.679f; s.rearTrack = 1.647f; s.cgHeight = 0.43f; s.frontRollShare = 0.47f;
    s.chassisHalfWidth = 0.98f; s.chassisHalfHeight = 0.52f; s.chassisHalfLength = 2.26f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 880.0f; s.peakTorqueNm = 760.0f; s.peakTorqueRpm = 3250.0f;
    s.peakPowerKw = 492.0f; s.peakPowerRpm = 7600.0f; s.redlineRpm = 8000.0f;
    s.engineInertia = 0.15f; s.shiftTimeSec = 0.065f;
    s.numGears = 7; s.gearRatios = {3.40f, 2.39f, 1.80f, 1.41f, 1.15f, 0.96f, 0.81f, 0.0f, 0.0f};
    s.finalDrive = 3.44f; s.lsdPreloadNm = 120.0f; s.lsdPowerLock = 0.52f;
    s.tireFrictionFront = 1.42f; s.tireFrictionRear = 1.46f;
    s.corneringStiffnessFront = 19.5f; s.corneringStiffnessRear = 21.0f;
    s.downforceClA = 0.62f; s.dragAreaCdA = 0.58f;
    s.brakeTorqueFront = 4150.0f; s.brakeTorqueRear = 2850.0f; s.handbrakeTorque = 4300.0f;
  }

  // 5: Range Rover Autobiography 5.0 Supercharged AWD
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::RangeRover)];
    s.id = "rangerover"; s.displayName = "Range Rover Autobiography";
    s.massKg = 2360.0f; s.yawInertia = 4250.0f; s.wheelbase = 2.922f; s.cgToFront = 1.40f; s.cgToRear = 1.522f;
    s.frontTrack = 1.69f; s.rearTrack = 1.685f; s.cgHeight = 0.66f; s.frontRollShare = 0.54f;
    s.chassisHalfWidth = 1.02f; s.chassisHalfHeight = 0.78f; s.chassisHalfLength = 2.48f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.48f;
    s.idleRpm = 720.0f; s.peakTorqueNm = 625.0f; s.peakTorqueRpm = 3500.0f;
    s.peakPowerKw = 386.0f; s.peakPowerRpm = 6000.0f; s.redlineRpm = 6500.0f;
    s.numGears = 8; s.gearRatios = {4.71f, 3.14f, 2.11f, 1.67f, 1.29f, 1.00f, 0.84f, 0.67f, 0.0f};
    s.finalDrive = 3.54f; s.wheelRadius = 0.39f; s.suspSpringHz = 1.45f; s.suspTravelM = 0.22f;
    s.tireFrictionFront = 1.22f; s.tireFrictionRear = 1.24f;
    s.brakeTorqueFront = 3900.0f; s.brakeTorqueRear = 2450.0f;
  }

  // 6..8: Boats / Helicopter fallback entries (handled by marine/heli solvers)
  t[static_cast<size_t>(VehicleModelKind::Speedboat)].id = "speedboat";
  t[static_cast<size_t>(VehicleModelKind::CruiserBoat)].id = "cruiser_boat";
  t[static_cast<size_t>(VehicleModelKind::Helicopter)].id = "heli";

  // 9: Emergency Ambulance (RWD Dual-Rear-Wheel Box Chassis)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Ambulance)];
    s.id = "ambulance"; s.displayName = "St. Jude EMS Unit";
    s.massKg = 3850.0f; s.yawInertia = 8600.0f; s.wheelbase = 3.68f; s.cgToFront = 1.72f; s.cgToRear = 1.96f;
    s.frontTrack = 1.78f; s.rearTrack = 1.86f; s.cgHeight = 0.82f;
    s.chassisHalfWidth = 1.16f; s.chassisHalfHeight = 1.05f; s.chassisHalfLength = 3.05f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 680.0f; s.peakTorqueNm = 860.0f; s.peakTorqueRpm = 2200.0f;
    s.peakPowerKw = 245.0f; s.peakPowerRpm = 3600.0f; s.redlineRpm = 4200.0f;
    s.numGears = 6; s.gearRatios = {4.10f, 2.45f, 1.62f, 1.18f, 0.90f, 0.72f, 0.0f, 0.0f, 0.0f};
    s.finalDrive = 3.73f; s.wheelRadius = 0.41f; s.tireFrictionFront = 1.12f; s.tireFrictionRear = 1.14f;
    s.brakeTorqueFront = 5200.0f; s.brakeTorqueRear = 3900.0f; s.dragAreaCdA = 1.48f;
  }

  // 10: WFD Heavy Fire Engine
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Firetruck)];
    s.id = "firetruck"; s.displayName = "WFD Engine 04";
    s.massKg = 8400.0f; s.yawInertia = 24500.0f; s.wheelbase = 4.55f; s.cgToFront = 2.15f; s.cgToRear = 2.40f;
    s.frontTrack = 1.98f; s.rearTrack = 2.02f; s.cgHeight = 0.96f;
    s.chassisHalfWidth = 1.26f; s.chassisHalfHeight = 1.24f; s.chassisHalfLength = 3.95f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 650.0f; s.peakTorqueNm = 1650.0f; s.peakTorqueRpm = 1600.0f;
    s.peakPowerKw = 335.0f; s.peakPowerRpm = 2600.0f; s.redlineRpm = 3100.0f;
    s.numGears = 6; s.gearRatios = {4.59f, 2.75f, 1.82f, 1.30f, 1.00f, 0.78f, 0.0f, 0.0f, 0.0f};
    s.finalDrive = 4.11f; s.wheelRadius = 0.50f; s.wheelInertia = 4.2f;
    s.tireFrictionFront = 1.06f; s.tireFrictionRear = 1.08f;
    s.brakeTorqueFront = 10500.0f; s.brakeTorqueRear = 8800.0f; s.dragAreaCdA = 2.35f;
  }

  // 11: Commercial Delivery Box Van
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Delivery)];
    s.id = "delivery"; s.displayName = "Metro Cargo Van";
    s.massKg = 2950.0f; s.yawInertia = 6200.0f; s.wheelbase = 3.45f; s.cgToFront = 1.58f; s.cgToRear = 1.87f;
    s.cgHeight = 0.78f; s.chassisHalfWidth = 1.08f; s.chassisHalfHeight = 1.02f; s.chassisHalfLength = 2.88f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 700.0f; s.peakTorqueNm = 620.0f; s.peakTorqueRpm = 2200.0f;
    s.peakPowerKw = 190.0f; s.peakPowerRpm = 3800.0f; s.redlineRpm = 4400.0f;
    s.wheelRadius = 0.39f; s.tireFrictionFront = 1.10f; s.tireFrictionRear = 1.12f;
    s.brakeTorqueFront = 4200.0f; s.brakeTorqueRear = 3100.0f; s.dragAreaCdA = 1.38f;
  }

  // 12: Heavy Port Semi / Municipal Hauler
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Semi)];
    s.id = "garbage_truck"; s.displayName = "Harbor Heavy Hauler";
    s.massKg = 7600.0f; s.yawInertia = 21000.0f; s.wheelbase = 4.25f; s.cgToFront = 1.95f; s.cgToRear = 2.30f;
    s.cgHeight = 0.94f; s.chassisHalfWidth = 1.24f; s.chassisHalfHeight = 1.22f; s.chassisHalfLength = 3.65f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 640.0f; s.peakTorqueNm = 1520.0f; s.peakTorqueRpm = 1550.0f;
    s.peakPowerKw = 310.0f; s.peakPowerRpm = 2500.0f; s.redlineRpm = 3000.0f;
    s.numGears = 6; s.gearRatios = {4.70f, 2.82f, 1.88f, 1.34f, 1.00f, 0.79f, 0.0f, 0.0f, 0.0f};
    s.finalDrive = 4.10f; s.wheelRadius = 0.49f; s.wheelInertia = 3.9f;
    s.tireFrictionFront = 1.04f; s.tireFrictionRear = 1.06f;
    s.brakeTorqueFront = 9600.0f; s.brakeTorqueRear = 8200.0f; s.dragAreaCdA = 2.25f;
  }

  // 13: Audi RS6 Avant C8 (4.0 TFSI Twin-Turbo V8 Quattro AWD 40/60)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Audi)];
    s.id = "audi"; s.displayName = "RS6 Avant Quattro";
    s.massKg = 2075.0f; s.yawInertia = 3620.0f; s.wheelbase = 2.929f; s.cgToFront = 1.32f; s.cgToRear = 1.609f;
    s.frontTrack = 1.668f; s.rearTrack = 1.651f; s.cgHeight = 0.50f; s.frontRollShare = 0.56f;
    s.chassisHalfWidth = 0.98f; s.chassisHalfHeight = 0.58f; s.chassisHalfLength = 2.46f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.40f;
    s.idleRpm = 760.0f; s.peakTorqueNm = 800.0f; s.peakTorqueRpm = 2800.0f;
    s.peakPowerKw = 441.0f; s.peakPowerRpm = 6100.0f; s.redlineRpm = 6800.0f;
    s.numGears = 8; s.gearRatios = {4.71f, 3.14f, 2.11f, 1.67f, 1.29f, 1.00f, 0.84f, 0.67f, 0.0f};
    s.finalDrive = 3.20f; s.shiftTimeSec = 0.095f;
    s.tireFrictionFront = 1.36f; s.tireFrictionRear = 1.38f;
    s.brakeTorqueFront = 4200.0f; s.brakeTorqueRear = 2650.0f;
  }

  // 14: Dodge Challenger R/T Scat Pack 6.4L HEMI V8 (RWD Muscle)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Challenger)];
    s.id = "challenger"; s.displayName = "Challenger Scat Pack 6.4";
    s.massKg = 1924.0f; s.yawInertia = 3490.0f; s.wheelbase = 2.946f; s.cgToFront = 1.35f; s.cgToRear = 1.596f;
    s.frontTrack = 1.61f; s.rearTrack = 1.62f; s.cgHeight = 0.53f; s.frontRollShare = 0.57f;
    s.chassisHalfWidth = 0.98f; s.chassisHalfHeight = 0.60f; s.chassisHalfLength = 2.48f;
    s.drivetrain = DrivetrainLayout::RWD;
    s.idleRpm = 720.0f; s.peakTorqueNm = 644.0f; s.peakTorqueRpm = 4300.0f;
    s.peakPowerKw = 362.0f; s.peakPowerRpm = 6100.0f; s.redlineRpm = 6400.0f;
    s.numGears = 8; s.gearRatios = {4.71f, 3.14f, 2.11f, 1.67f, 1.29f, 1.00f, 0.84f, 0.67f, 0.0f};
    s.finalDrive = 3.09f; s.lsdPreloadNm = 105.0f; s.lsdPowerLock = 0.48f;
    s.tireFrictionFront = 1.27f; s.tireFrictionRear = 1.26f;
    s.brakeTorqueFront = 3700.0f; s.brakeTorqueRear = 2300.0f; s.handbrakeTorque = 4400.0f;
  }

  // 15: Audi R8 V10 Performance Quattro (Mid-Engine V10, 8700 RPM, AWD 24/76)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::R8)];
    s.id = "r8"; s.displayName = "R8 V10 Performance";
    s.massKg = 1670.0f; s.yawInertia = 2480.0f; s.wheelbase = 2.650f; s.cgToFront = 1.48f; s.cgToRear = 1.17f;
    s.frontTrack = 1.645f; s.rearTrack = 1.599f; s.cgHeight = 0.44f; s.frontRollShare = 0.48f;
    s.chassisHalfWidth = 0.98f; s.chassisHalfHeight = 0.52f; s.chassisHalfLength = 2.22f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.24f;
    s.idleRpm = 900.0f; s.peakTorqueNm = 580.0f; s.peakTorqueRpm = 6600.0f;
    s.peakPowerKw = 456.0f; s.peakPowerRpm = 8100.0f; s.redlineRpm = 8700.0f;
    s.engineInertia = 0.16f; s.shiftTimeSec = 0.070f;
    s.numGears = 7; s.gearRatios = {3.58f, 2.52f, 1.91f, 1.49f, 1.20f, 0.99f, 0.83f, 0.0f, 0.0f};
    s.finalDrive = 3.59f; s.lsdPreloadNm = 115.0f; s.lsdPowerLock = 0.50f;
    s.tireFrictionFront = 1.40f; s.tireFrictionRear = 1.44f;
    s.corneringStiffnessFront = 19.0f; s.corneringStiffnessRear = 20.5f;
    s.downforceClA = 0.56f; s.dragAreaCdA = 0.59f;
    s.brakeTorqueFront = 4100.0f; s.brakeTorqueRear = 2800.0f;
  }

  // 16: Volkswagen Golf R Mk7.5 (2.0 TSI AWD Haldex, 7-speed DSG)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Golf)];
    s.id = "golf"; s.displayName = "Golf R 2.0 TSI";
    s.massKg = 1483.0f; s.yawInertia = 2260.0f; s.wheelbase = 2.630f; s.cgToFront = 1.09f; s.cgToRear = 1.54f;
    s.frontTrack = 1.549f; s.rearTrack = 1.520f; s.cgHeight = 0.49f; s.frontRollShare = 0.58f;
    s.chassisHalfWidth = 0.90f; s.chassisHalfHeight = 0.58f; s.chassisHalfLength = 2.12f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.55f;
    s.idleRpm = 820.0f; s.peakTorqueNm = 400.0f; s.peakTorqueRpm = 2800.0f;
    s.peakPowerKw = 228.0f; s.peakPowerRpm = 5800.0f; s.redlineRpm = 6700.0f;
    s.numGears = 7; s.gearRatios = {3.40f, 2.28f, 1.62f, 1.22f, 0.96f, 0.79f, 0.66f, 0.0f, 0.0f};
    s.finalDrive = 3.94f; s.shiftTimeSec = 0.085f;
    s.tireFrictionFront = 1.31f; s.tireFrictionRear = 1.32f;
    s.brakeTorqueFront = 3150.0f; s.brakeTorqueRear = 1900.0f;
  }

  // 17: Mercedes-AMG E 63 S 4MATIC+ (4.0 Biturbo V8 AWD 32/68)
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Mercedes)];
    s.id = "mercedes"; s.displayName = "AMG E 63 S 4MATIC+";
    s.massKg = 2015.0f; s.yawInertia = 3540.0f; s.wheelbase = 2.939f; s.cgToFront = 1.34f; s.cgToRear = 1.599f;
    s.frontTrack = 1.638f; s.rearTrack = 1.608f; s.cgHeight = 0.50f; s.frontRollShare = 0.55f;
    s.chassisHalfWidth = 0.97f; s.chassisHalfHeight = 0.59f; s.chassisHalfLength = 2.47f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.32f;
    s.idleRpm = 740.0f; s.peakTorqueNm = 850.0f; s.peakTorqueRpm = 3000.0f;
    s.peakPowerKw = 450.0f; s.peakPowerRpm = 6000.0f; s.redlineRpm = 6800.0f;
    s.numGears = 8; s.gearRatios = {4.85f, 3.18f, 2.15f, 1.65f, 1.28f, 1.00f, 0.84f, 0.68f, 0.0f};
    s.finalDrive = 3.06f; s.shiftTimeSec = 0.090f; s.lsdPreloadNm = 100.0f; s.lsdPowerLock = 0.45f;
    s.tireFrictionFront = 1.35f; s.tireFrictionRear = 1.37f;
    s.brakeTorqueFront = 4150.0f; s.brakeTorqueRear = 2600.0f;
  }

  // 18: Bokaroo '67 4x4 Offroad Pickup
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Offroad)];
    s.id = "offroad"; s.displayName = "Bokaroo 4x4 Trail";
    s.massKg = 1910.0f; s.yawInertia = 3380.0f; s.wheelbase = 2.88f; s.cgToFront = 1.32f; s.cgToRear = 1.56f;
    s.frontTrack = 1.66f; s.rearTrack = 1.66f; s.cgHeight = 0.66f;
    s.chassisHalfWidth = 0.98f; s.chassisHalfHeight = 0.74f; s.chassisHalfLength = 2.38f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.50f;
    s.idleRpm = 720.0f; s.peakTorqueNm = 460.0f; s.peakTorqueRpm = 3100.0f;
    s.peakPowerKw = 205.0f; s.peakPowerRpm = 5100.0f; s.redlineRpm = 5800.0f;
    s.wheelRadius = 0.41f; s.suspSpringHz = 1.38f; s.suspTravelM = 0.26f;
    s.tireFrictionFront = 1.22f; s.tireFrictionRear = 1.24f;
  }

  // 19: KrAZ-255 6x6 Heavy Tactical Truck
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::Kraz)];
    s.id = "kraz"; s.displayName = "KrAZ 6x6 Heavy";
    s.massKg = 6800.0f; s.yawInertia = 18500.0f; s.wheelbase = 4.10f; s.cgToFront = 1.88f; s.cgToRear = 2.22f;
    s.cgHeight = 0.92f; s.chassisHalfWidth = 1.25f; s.chassisHalfHeight = 1.18f; s.chassisHalfLength = 3.70f;
    s.drivetrain = DrivetrainLayout::AWD; s.awdFrontSplit = 0.42f;
    s.idleRpm = 620.0f; s.peakTorqueNm = 1380.0f; s.peakTorqueRpm = 1500.0f;
    s.peakPowerKw = 265.0f; s.peakPowerRpm = 2300.0f; s.redlineRpm = 2800.0f;
    s.numGears = 6; s.gearRatios = {5.12f, 3.05f, 1.98f, 1.38f, 1.00f, 0.78f, 0.0f, 0.0f, 0.0f};
    s.finalDrive = 4.30f; s.wheelRadius = 0.54f; s.wheelInertia = 4.6f;
    s.tireFrictionFront = 1.12f; s.tireFrictionRear = 1.15f;
    s.brakeTorqueFront = 8800.0f; s.brakeTorqueRear = 7600.0f; s.dragAreaCdA = 2.40f;
  }

  // 20: Skyhawk Single-Engine Prop Plane
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::PropPlane)];
    s.id = "prop_plane"; s.displayName = "Westgate Skyhawk 172";
    s.massKg = 1120.0f; s.yawInertia = 1850.0f; s.wheelbase = 2.40f; s.cgToFront = 1.05f; s.cgToRear = 1.35f;
    s.cgHeight = 0.72f; s.chassisHalfWidth = 1.40f; s.chassisHalfHeight = 0.85f; s.chassisHalfLength = 3.80f;
    s.idleRpm = 900.0f; s.peakTorqueNm = 420.0f; s.peakTorqueRpm = 2400.0f;
    s.peakPowerKw = 180.0f; s.peakPowerRpm = 2700.0f; s.redlineRpm = 2900.0f;
    s.numGears = 1; s.gearRatios = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
  }

  // 21: Sovereign Executive Twin-Turbofan Jet
  {
    auto& s = t[static_cast<size_t>(VehicleModelKind::ExecutiveJet)];
    s.id = "exec_jet"; s.displayName = "Sovereign G650 Jet";
    s.massKg = 6400.0f; s.yawInertia = 12400.0f; s.wheelbase = 5.40f; s.cgToFront = 2.60f; s.cgToRear = 2.80f;
    s.cgHeight = 1.15f; s.chassisHalfWidth = 1.90f; s.chassisHalfHeight = 1.45f; s.chassisHalfLength = 6.80f;
    s.idleRpm = 1800.0f; s.peakTorqueNm = 2200.0f; s.peakTorqueRpm = 6500.0f;
    s.peakPowerKw = 1450.0f; s.peakPowerRpm = 8800.0f; s.redlineRpm = 9500.0f;
    s.numGears = 1; s.gearRatios = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
  }

  // --- shared handling model -------------------------------------------------
  // Every street vehicle drives with the same grip, differential and handbrake behaviour. Mass,
  // engine and gearing stay per-car (that is what makes a car feel like itself in a straight
  // line), but nothing in the catalogue may slide or break traction differently from the rest.
  // This replaces the old per-car tuning, where the Challenger was set up to drift while the
  // rest of the garage gripped.
  for (auto& s : t) {
    s.tireFrictionFront = 1.42f;
    s.tireFrictionRear = 1.45f;
    s.corneringStiffnessFront = 18.5f;
    s.corneringStiffnessRear = 19.5f;
    s.maxSteerRad = 0.52f;
    s.lsdPreloadNm = 110.0f;
    s.lsdPowerLock = 0.40f;
    s.lsdViscous = 16.0f;
    s.handbrakeTorque = 2600.0f;
  }

  return t;
}

} // namespace

const RealVehicleSpec& getRealVehicleSpec(VehicleModelKind kind) {
  static const std::array<RealVehicleSpec, kVehicleModelCount> kSpecs = buildCatalogSpecs();
  const size_t idx = static_cast<size_t>(kind);
  return kSpecs[idx < kVehicleModelCount ? idx : static_cast<size_t>(VehicleModelKind::Sedan)];
}

void initRealVehicleState(RealVehicleSimState& state, const RealVehicleSpec& spec) {
  state = RealVehicleSimState{};
  state.rpm = spec.idleRpm;
  state.engineOmega = spec.idleRpm * kRpmToRad;
  state.gear = 1;
  const float fzFront = 0.5f * spec.massKg * kGravity * (spec.cgToRear / std::max(1.0f, spec.wheelbase));
  const float fzRear = 0.5f * spec.massKg * kGravity * (spec.cgToFront / std::max(1.0f, spec.wheelbase));
  state.wheels[0].normalLoad = fzFront;
  state.wheels[1].normalLoad = fzFront;
  state.wheels[2].normalLoad = fzRear;
  state.wheels[3].normalLoad = fzRear;
  state.initialized = true;
}

void stepRealVehiclePhysics(
  const RealVehicleSpec& spec,
  RealVehicleSimState& state,
  const VehicleDamageState& damage,
  const RealVehicleControlInput& ctrl,
  float dt,
  glm::vec3& ioWorldPos,
  float& ioYawRad
) {
  if (!state.initialized) {
    initRealVehicleState(state, spec);
  }
  const float frameDt = std::clamp(std::isfinite(dt) ? dt : (1.0f / 60.0f), 0.0001f, 0.05f);

  // Automatic forward / reverse direction latch + pedal arbitration (`W` forward, `S` brake-then-reverse!)
  float throttleIn = std::clamp(ctrl.throttle, 0.0f, 1.0f);
  float brakeIn = std::clamp(ctrl.brake, 0.0f, 1.0f);
  const float handbrakeIn = std::clamp(ctrl.handbrake, 0.0f, 1.0f);
  const float steerCmd = std::clamp(ctrl.steer, -1.0f, 1.0f);

  if (state.gear >= 1) {
    if (brakeIn > 0.1f && throttleIn < 0.05f && state.vz < 0.85f) {
      state.gear = -1;
      state.shiftTimer = 0.08f;
      throttleIn = brakeIn;
      brakeIn = 0.0f;
    }
  } else if (state.gear == -1) {
    if (throttleIn > 0.1f && brakeIn < 0.05f && state.vz > -0.85f) {
      state.gear = 1;
      state.shiftTimer = 0.08f;
    } else {
      // In reverse gear, `S` (brakeIn) is reverse throttle and `W` (throttleIn) is service brake!
      std::swap(throttleIn, brakeIn);
    }
  }

  state.throttleOut = throttleIn;
  state.brakeOut = brakeIn;
  state.handbrakeOut = handbrakeIn;

  // Automatic multi-speed transmission shift logic (load-sensitive upshift & rev-matched downshift)
  if (state.gear >= 1 && state.shiftTimer <= 0.0f) {
    const float upshiftRpm = spec.redlineRpm * (0.64f + 0.30f * throttleIn);
    const float downshiftRpm = spec.idleRpm + (spec.redlineRpm - spec.idleRpm) * (0.24f + 0.22f * throttleIn);
    if (state.rpm > upshiftRpm && state.gear < static_cast<int8_t>(spec.numGears) && state.vz > 3.0f) {
      ++state.gear;
      state.shiftTimer = spec.shiftTimeSec;
    } else if (state.rpm < downshiftRpm && state.gear > 1) {
      --state.gear;
      state.shiftTimer = spec.shiftTimeSec * 0.85f;
    }
  }

  const int substeps = std::clamp(static_cast<int>(std::ceil(frameDt * kTargetSubstepHz)), 4, 64);
  const float subDt = frameDt / static_cast<float>(substeps);

  const float L = std::max(1.5f, spec.wheelbase);
  const float halfTf = 0.5f * spec.frontTrack;
  const float halfTr = 0.5f * spec.rearTrack;
  const float staticFrontLoad = spec.massKg * kGravity * (spec.cgToRear / L);
  const float staticRearLoad = spec.massKg * kGravity * (spec.cgToFront / L);
  const float refCornerLoad = 0.25f * spec.massKg * kGravity;
  const float gripScale = std::clamp(ctrl.surfaceGrip * damage.gripMult, 0.35f, 1.25f);
  const float powerScale = std::clamp(damage.powerMult, 0.35f, 1.0f);

  bool anyAbs = false;
  bool anyTcs = false;
  bool anyEsc = false;

  for (int step = 0; step < substeps; ++step) {
    if (state.shiftTimer > 0.0f) {
      state.shiftTimer = std::max(0.0f, state.shiftTimer - subDt);
    }

    const float speedAbs = std::hypot(state.vx, state.vz);

    // 1. Speed-sensitive steering + pneumatic-trail caster self-centering + damaged tie-rod pull
    const float speedRatio = std::clamp(speedAbs / 42.0f, 0.0f, 1.0f);
    const float maxSteerNow = spec.maxSteerRad * (1.0f - (1.0f - spec.highSpeedSteerFactor) * speedRatio * speedRatio);
    const float targetSteer = steerCmd * maxSteerNow + damage.steerBias * maxSteerNow;

    // Pneumatic trail self-aligning caster helps natural drift countersteer when player releases stick/keys
    float steerRate = ( std::abs(steerCmd) > 0.04f ) ? 3.8f : 5.2f;
    if (std::abs(steerCmd) < 0.04f && state.vz > 3.5f) {
      const float frontSlip = std::atan2(state.vx + state.yawRate * spec.cgToFront, std::max(2.0f, state.vz));
      const float selfAlignTarget = std::clamp(frontSlip * 0.55f, -maxSteerNow * 0.85f, maxSteerNow * 0.85f);
      state.steerAngle += (selfAlignTarget + damage.steerBias * 0.3f - state.steerAngle) * std::min(1.0f, 6.5f * subDt);
    } else {
      const float maxDelta = steerRate * maxSteerNow * subDt * 2.4f;
      state.steerAngle += std::clamp(targetSteer - state.steerAngle, -maxDelta, maxDelta);
    }
    state.steerAngle = std::clamp(state.steerAngle, -spec.maxSteerRad, spec.maxSteerRad);

    // Ackermann inner/outer front wheel geometry (+steer = left turn -> FL is inner, FR is outer)
    float steerFL = state.steerAngle;
    float steerFR = state.steerAngle;
    if (std::abs(state.steerAngle) > 1e-4f) {
      const float sAbs = std::abs(state.steerAngle);
      const float turnR = L / std::tan(sAbs);
      const float inner = std::atan(L / std::max(0.8f, turnR - halfTf * spec.ackermann));
      const float outer = std::atan(L / (turnR + halfTf * spec.ackermann));
      if (state.steerAngle > 0.0f) {
        steerFL = inner;
        steerFR = outer;
      } else {
        steerFL = -outer;
        steerFR = -inner;
      }
    }
    const float wheelSteer[4] = {steerFL, steerFR, 0.0f, 0.0f};
    const float wheelX[4] = {+halfTf, -halfTf, +halfTr, -halfTr}; // +X = chassis LEFT
    const float wheelZ[4] = {+spec.cgToFront, +spec.cgToFront, -spec.cgToRear, -spec.cgToRear};

    // 2. Aerodynamic downforce + 65ms filtered longitudinal & lateral load transfer
    const float aeroDownforce = 0.5f * kAirDensity * spec.downforceClA * state.vz * state.vz;
    const float slopeLongShift = spec.massKg * kGravity * std::sin(ctrl.slopePitch) * (spec.cgHeight / L);
    const float longTransfer = (spec.massKg * state.axFiltered * spec.cgHeight) / L + slopeLongShift;
    const float fzFrontAxle = std::max(120.0f, staticFrontLoad - longTransfer + 0.45f * aeroDownforce);
    const float fzRearAxle = std::max(120.0f, staticRearLoad + longTransfer + 0.55f * aeroDownforce);

    // Positive ayFiltered = accelerating LEFT -> inertial roll shifts weight onto RIGHT wheels (FR, RR)
    const float totalLatShift = spec.massKg * (state.ayFiltered + kGravity * std::sin(ctrl.slopeRoll)) * spec.cgHeight;
    const float latFront = (totalLatShift * spec.frontRollShare) / std::max(1.0f, spec.frontTrack);
    const float latRear = (totalLatShift * (1.0f - spec.frontRollShare)) / std::max(1.0f, spec.rearTrack);

    state.wheels[0].normalLoad = std::clamp(0.5f * fzFrontAxle - latFront, 60.0f, spec.massKg * kGravity * 0.85f);
    state.wheels[1].normalLoad = std::clamp(0.5f * fzFrontAxle + latFront, 60.0f, spec.massKg * kGravity * 0.85f);
    state.wheels[2].normalLoad = std::clamp(0.5f * fzRearAxle - latRear, 60.0f, spec.massKg * kGravity * 0.85f);
    state.wheels[3].normalLoad = std::clamp(0.5f * fzRearAxle + latRear, 60.0f, spec.massKg * kGravity * 0.85f);

    // 3. TCS + Engine + Velocity-Constraint Clutch + Gearbox + LSD
    float maxDrivenSlip = 0.0f;
    const bool frontDriven = (spec.drivetrain == DrivetrainLayout::FWD || spec.drivetrain == DrivetrainLayout::AWD);
    const bool rearDriven = (spec.drivetrain == DrivetrainLayout::RWD || spec.drivetrain == DrivetrainLayout::AWD);
    for (int wi = 0; wi < 4; ++wi) {
      const bool driven = (wi < 2) ? frontDriven : rearDriven;
      if (driven) maxDrivenSlip = std::max(maxDrivenSlip, state.wheels[wi].slipRatio);
    }

    float effThrottle = throttleIn;
    if (ctrl.tcsEnabled && handbrakeIn < 0.1f && speedAbs > 3.5f && maxDrivenSlip > 0.24f) {
      const float cut = std::clamp((maxDrivenSlip - 0.24f) * 2.4f, 0.0f, 0.72f);
      effThrottle *= (1.0f - cut);
      anyTcs = true;
    }

    const float gearSign = (state.gear < 0) ? -1.0f : 1.0f;
    const float gearRatioMag = (state.gear < 0)
      ? spec.reverseRatio
      : spec.gearRatios[std::clamp<int>(state.gear - 1, 0, static_cast<int>(spec.numGears) - 1)];
    const float totalRatio = gearSign * gearRatioMag * spec.finalDrive;
    const float absTotalRatio = std::max(0.5f, std::abs(totalRatio));

    // Average driven wheel angular speed reflected to clutch shaft
    float avgDrivenWheelOmega = 0.0f;
    if (spec.drivetrain == DrivetrainLayout::FWD) {
      avgDrivenWheelOmega = 0.5f * (state.wheels[0].omega + state.wheels[1].omega);
    } else if (spec.drivetrain == DrivetrainLayout::RWD) {
      avgDrivenWheelOmega = 0.5f * (state.wheels[2].omega + state.wheels[3].omega);
    } else {
      avgDrivenWheelOmega = spec.awdFrontSplit * 0.5f * (state.wheels[0].omega + state.wheels[1].omega) +
                            (1.0f - spec.awdFrontSplit) * 0.5f * (state.wheels[2].omega + state.wheels[3].omega);
    }
    const float clutchShaftOmega = avgDrivenWheelOmega * totalRatio;

    const float idleOmega = spec.idleRpm * kRpmToRad;
    const float redlineOmega = spec.redlineRpm * kRpmToRad;
    const float rpmNow = std::clamp(state.engineOmega * kRadToRpm, spec.idleRpm * 0.7f, spec.redlineRpm * 1.06f);
    const float availEngineTorque = engineTorqueAtRpm(spec, rpmNow) * powerScale;
    const float closedEngineBrake = spec.engineBrakeTorque * (0.35f + 0.65f * (rpmNow / spec.redlineRpm));
    float netEngineTorque = effThrottle * availEngineTorque - (1.0f - effThrottle) * closedEngineBrake;
    if (state.engineOmega < idleOmega) {
      netEngineTorque += (idleOmega - state.engineOmega) * 3.2f;
    }

    // Smooth auto-clutch engagement (slips cleanly off the line & during shifts, locks solidly at speed)
    float clutchEngage = 1.0f;
    if (state.shiftTimer > 0.0f) {
      clutchEngage = 0.12f;
    } else if (speedAbs < 4.5f) {
      const float launchRpmWindow = std::clamp((rpmNow - spec.idleRpm) / 1450.0f, 0.0f, 1.0f);
      clutchEngage = std::clamp(0.18f + 0.82f * std::max(launchRpmWindow * effThrottle, speedAbs / 4.5f), 0.0f, 1.0f);
      if (effThrottle < 0.03f && brakeIn > 0.1f) clutchEngage = 0.0f;
    }
    state.clutchLock = clutchEngage;

    // Velocity-constraint clutch impulse (unconditionally stable at 960 Hz!)
    state.engineOmega = std::clamp(state.engineOmega + (netEngineTorque / spec.engineInertia) * subDt, idleOmega * 0.85f, redlineOmega * 1.03f);
    const float maxClutchTorque = spec.peakTorqueNm * 1.65f * clutchEngage;
    const float reflectedWheelInertia = (2.0f * spec.wheelInertia) / (absTotalRatio * absTotalRatio);
    const float effInertia = (spec.engineInertia * reflectedWheelInertia) / std::max(1e-4f, spec.engineInertia + reflectedWheelInertia);
    const float omegaErr = state.engineOmega - std::max(idleOmega * 0.9f, clutchShaftOmega);
    const float desiredClutchImpulseTorque = (omegaErr * effInertia) / subDt;
    const float clutchTorque = (clutchEngage > 0.01f)
      ? std::clamp(desiredClutchImpulseTorque, -maxClutchTorque * 0.55f, maxClutchTorque)
      : 0.0f;

    state.engineOmega = std::clamp(state.engineOmega - (clutchTorque / spec.engineInertia) * subDt, idleOmega * 0.90f, redlineOmega * 1.02f);
    state.rpm = state.engineOmega * kRadToRpm;

    const float totalWheelDriveTorque = clutchTorque * totalRatio * spec.drivelineEfficiency;
    float driveTorque[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (spec.drivetrain == DrivetrainLayout::FWD) {
      splitAxleLsdTorque(totalWheelDriveTorque, state.wheels[0].omega, state.wheels[1].omega, spec.lsdPreloadNm, spec.lsdPowerLock, spec.lsdViscous, driveTorque[0], driveTorque[1]);
    } else if (spec.drivetrain == DrivetrainLayout::RWD) {
      splitAxleLsdTorque(totalWheelDriveTorque, state.wheels[2].omega, state.wheels[3].omega, spec.lsdPreloadNm, spec.lsdPowerLock, spec.lsdViscous, driveTorque[2], driveTorque[3]);
    } else {
      splitAxleLsdTorque(totalWheelDriveTorque * spec.awdFrontSplit, state.wheels[0].omega, state.wheels[1].omega, spec.lsdPreloadNm * 0.6f, spec.lsdPowerLock * 0.6f, spec.lsdViscous, driveTorque[0], driveTorque[1]);
      splitAxleLsdTorque(totalWheelDriveTorque * (1.0f - spec.awdFrontSplit), state.wheels[2].omega, state.wheels[3].omega, spec.lsdPreloadNm, spec.lsdPowerLock, spec.lsdViscous, driveTorque[2], driveTorque[3]);
    }

    // 4. Stability controller. Runs whatever the driver does with the handbrake: the street cars all
    // share one handling model, so no car is allowed to break away into a drift just because the
    // handbrake is held.
    float escBrake[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (ctrl.escEnabled && state.vz > 8.0f) {
      const float understeerK = 0.0018f;
      const float desiredYawRate = (state.vz / L) * std::tan(state.steerAngle) / (1.0f + understeerK * state.vz * state.vz);
      const float yawErr = state.yawRate - desiredYawRate;
      if (std::abs(yawErr) > 0.20f) {
        anyEsc = true;
        const float escTorque = std::min(1900.0f, (std::abs(yawErr) - 0.20f) * 2600.0f);
        // Over-rotating left (yawErr > 0) -> brake front-right outer wheel (index 1) to create right-restoring yaw moment!
        if (yawErr > 0.0f) escBrake[1] = escTorque;
        else escBrake[0] = escTorque;
      }
    }

    // 5. Evaluate all 4 tires (ABS + Combined-Slip Pacejka + Wheel Spin Integration + Chassis Forces/Moments)
    float sumFLeft = 0.0f;
    float sumFFwd = 0.0f;
    float sumMz = 0.0f;

    for (int wi = 0; wi < 4; ++wi) {
      auto& w = state.wheels[wi];
      const bool isFront = (wi < 2);
      const float delta = wheelSteer[wi];
      const float cosD = std::cos(delta);
      const float sinD = std::sin(delta);

      // Chassis-frame hub velocity: +X = left, +Z = forward
      const float vLeftHub = state.vx + state.yawRate * wheelZ[wi];
      const float vFwdHub = state.vz - state.yawRate * wheelX[wi];

      // Rotate into steered wheel frame
      const float vLongW = vFwdHub * cosD + vLeftHub * sinD;
      const float vLatW = vLeftHub * cosD - vFwdHub * sinD;

      float wheelBrakeTorque = brakeIn * (isFront ? spec.brakeTorqueFront : spec.brakeTorqueRear) + escBrake[wi];
      if (!isFront && handbrakeIn > 0.01f) {
        wheelBrakeTorque += handbrakeIn * spec.handbrakeTorque;
      }

      // Per-wheel ABS modulation when locking under service braking
      if (ctrl.absEnabled && brakeIn > 0.08f && (isFront || handbrakeIn < 0.1f) && speedAbs > 2.5f && w.slipRatio < -0.18f) {
        const float absScale = std::clamp(1.0f - (-w.slipRatio - 0.18f) * 3.2f, 0.12f, 1.0f);
        wheelBrakeTorque *= absScale;
        anyAbs = true;
      }

      // Shared handling model: the handbrake is a brake, not a drift lever. Every car keeps its
      // lateral grip when the handbrake is pulled (previously the rear axle lost 34% lateral grip,
      // which turned any RWD car - the Challenger worst of all - into a drift machine).
      const float hbLatPenalty = 1.0f;
      const TireEvalOut tire = evaluateCombinedSlipTire(
        w.omega,
        spec.wheelRadius,
        vLongW,
        vLatW,
        w.normalLoad,
        isFront ? spec.tireFrictionFront : spec.tireFrictionRear,
        isFront ? spec.corneringStiffnessFront : spec.corneringStiffnessRear,
        spec.longitudinalStiffness,
        spec.loadSensitivity,
        refCornerLoad,
        gripScale,
        hbLatPenalty,
        spec.relaxationLength,
        subDt,
        w.deflectionX,
        w.deflectionY
      );

      w.fx = tire.fx;
      w.fy = tire.fy;
      w.slipRatio = tire.slipRatio;
      w.slipAngle = tire.slipAngle;
      w.combinedSlip = tire.combinedSlip;
      w.skidding = (tire.combinedSlip > 1.05f && speedAbs > 2.2f) || (!isFront && handbrakeIn > 0.45f && speedAbs > 3.0f);

      // Integrate wheel angular velocity with exact zero-crossing brake clamp (zero creep/oscillation when parked!)
      const float netDriveAndRoadTorque = driveTorque[wi] - tire.fx * spec.wheelRadius;
      float omegaNext = w.omega + (netDriveAndRoadTorque / spec.wheelInertia) * subDt;
      if (wheelBrakeTorque > 0.1f) {
        const float maxBrakeDeltaOmega = (wheelBrakeTorque / spec.wheelInertia) * subDt;
        if (std::abs(omegaNext) <= maxBrakeDeltaOmega && std::abs(driveTorque[wi]) < wheelBrakeTorque * 0.65f) {
          omegaNext = 0.0f;
        } else {
          omegaNext -= std::copysign(maxBrakeDeltaOmega, omegaNext);
        }
      }
      w.omega = std::clamp(omegaNext, -240.0f, 240.0f);

      // Rotate tire forces back to chassis frame (+left, +fwd) & accumulate yaw moment Mz
      const float fLeft = tire.fx * sinD + tire.fy * cosD;
      const float fFwd = tire.fx * cosD - tire.fy * sinD;
      sumFLeft += fLeft;
      sumFFwd += fFwd;
      // Torque about +Y (left-turn positive): r = (x_left, z_fwd), F = (f_left, f_fwd) -> M_y = z * f_left - x * f_fwd
      sumMz += wheelZ[wi] * fLeft - wheelX[wi] * fFwd;
    }

    // 6. Aerodynamic drag + rolling resistance + terrain slope gravity
    const float fAeroDrag = -0.5f * kAirDensity * spec.dragAreaCdA * state.vz * std::abs(state.vz);
    const float rollDir = (std::abs(state.vz) > 0.15f) ? std::copysign(1.0f, state.vz) : state.vz / 0.15f;
    const float fRollRes = -spec.rollingResistance * spec.massKg * kGravity * rollDir;
    const float fSlopeFwd = -spec.massKg * kGravity * std::sin(ctrl.slopePitch);
    const float fSlopeLeft = +spec.massKg * kGravity * std::sin(ctrl.slopeRoll);

    const float totalFFwd = sumFFwd + fAeroDrag + fRollRes + fSlopeFwd;
    const float totalFLeft = sumFLeft + fSlopeLeft;

    const float axInertial = totalFFwd / spec.massKg;
    const float ayInertial = totalFLeft / spec.massKg;

    // 65ms first-order filter for smooth suspension weight transfer
    const float wtAlpha = subDt / (0.065f + subDt);
    state.axFiltered += (axInertial - state.axFiltered) * wtAlpha;
    state.ayFiltered += (ayInertial - state.ayFiltered) * wtAlpha;

    // Newton-Euler rigid-body integration in rotating chassis frame
    state.vz += (axInertial + state.vx * state.yawRate) * subDt;
    state.vx += (ayInertial - state.vz * state.yawRate) * subDt;
    state.yawRate += ((sumMz / spec.yawInertia) - state.yawRate * 0.22f) * subDt;

    // Complete stationary hold when braked at near-zero speed
    if (effThrottle < 0.02f && (brakeIn > 0.2f || handbrakeIn > 0.4f) && std::hypot(state.vx, state.vz) < 0.18f && std::abs(ctrl.slopePitch) < 0.12f) {
      state.vx = 0.0f;
      state.vz = 0.0f;
      state.yawRate = 0.0f;
    }

    // Integrate world XZ pose
    ioYawRad = std::remainder(ioYawRad + state.yawRate * subDt, kTwoPi);
    const float sinY = std::sin(ioYawRad);
    const float cosY = std::cos(ioYawRad);
    // fwd = (sinY, 0, cosY), left = (cosY, 0, -sinY)
    ioWorldPos.x += (sinY * state.vz + cosY * state.vx) * subDt;
    ioWorldPos.z += (cosY * state.vz - sinY * state.vx) * subDt;
  }

  state.absActive = anyAbs;
  state.tcsActive = anyTcs;
  state.escActive = anyEsc;

  // Smooth, planted visual chassis squat/dive & cornering roll from filtered accelerations (~1.5 deg pitch, ~2.2 deg roll max)
  const float targetPitch = std::clamp(state.axFiltered * 0.0020f, -0.028f, 0.028f);
  const float targetRoll = std::clamp(-state.ayFiltered * 0.0026f, -0.038f, 0.038f);
  const float bodyBlend = std::min(1.0f, 10.0f * frameDt);
  state.bodyPitchRad += (targetPitch - state.bodyPitchRad) * bodyBlend;
  state.bodyRollRad += (targetRoll - state.bodyRollRad) * bodyBlend;
}

CrashImpactOutcome applyVehicleCrashImpact(
  const RealVehicleSpec& spec,
  RealVehicleSimState& state,
  VehicleDamageState& damage,
  const glm::vec3& chassisCenterWorld,
  float yawRad,
  const glm::vec3& contactPointWorld,
  const glm::vec3& contactNormalWorld,
  float restitution,
  float wallFriction
) {
  CrashImpactOutcome out{};
  const float sinY = std::sin(yawRad);
  const float cosY = std::cos(yawRad);
  // Chassis basis in world XZ: left = (cosY, 0, -sinY), fwd = (sinY, 0, cosY)
  const glm::vec3 leftW(cosY, 0.0f, -sinY);
  const glm::vec3 fwdW(sinY, 0.0f, cosY);

  glm::vec3 nW(contactNormalWorld.x, 0.0f, contactNormalWorld.z);
  const float nLen = glm::length(nW);
  if (nLen < 1e-4f) return out;
  nW /= nLen;

  // Contact lever arm & normal in chassis local (+X = left, +Z = forward)
  const glm::vec3 relW = contactPointWorld - chassisCenterWorld;
  const float rLeft = std::clamp(glm::dot(relW, leftW), -spec.chassisHalfWidth, spec.chassisHalfWidth);
  const float rFwd = std::clamp(glm::dot(relW, fwdW), -spec.chassisHalfLength, spec.chassisHalfLength);
  const float rUp = std::clamp(relW.y, -spec.chassisHalfHeight, spec.chassisHalfHeight);

  const float nLeft = glm::dot(nW, leftW);
  const float nFwd = glm::dot(nW, fwdW);

  // Velocity of contact point on chassis before impact
  const float vPtLeft = state.vx + state.yawRate * rFwd;
  const float vPtFwd = state.vz - state.yawRate * rLeft;
  const float vNormal = vPtLeft * nLeft + vPtFwd * nFwd; // < 0 means moving INTO obstacle

  if (vNormal >= -0.15f) return out;
  const float approachSpeed = -vNormal;
  out.normalImpactSpeed = approachSpeed;

  // Rigid-body normal impulse: r x n along +Y is (rFwd * nLeft - rLeft * nFwd)
  const float rCrossN = rFwd * nLeft - rLeft * nFwd;
  const float invEffMass = (1.0f / spec.massKg) + (rCrossN * rCrossN) / spec.yawInertia;
  const float jNormal = (1.0f + restitution) * approachSpeed / std::max(1e-5f, invEffMass);

  // Coulomb tangential wall friction impulse (scrubs speed & induces realistic corner spin)
  const float tLeft = -nFwd;
  const float tFwd = nLeft;
  const float vTang = vPtLeft * tLeft + vPtFwd * tFwd;
  const float rCrossT = rFwd * tLeft - rLeft * tFwd;
  const float invEffMassT = (1.0f / spec.massKg) + (rCrossT * rCrossT) / spec.yawInertia;
  const float maxFrictionJ = wallFriction * jNormal;
  const float jTang = std::clamp(-vTang / std::max(1e-5f, invEffMassT), -maxFrictionJ, maxFrictionJ);

  const float impLeft = jNormal * nLeft + jTang * tLeft;
  const float impFwd = jNormal * nFwd + jTang * tFwd;

  state.vx += impLeft / spec.massKg;
  state.vz += impFwd / spec.massKg;
  state.yawRate = std::clamp(
    state.yawRate + (rFwd * impLeft - rLeft * impFwd) / spec.yawInertia,
    -4.8f,
    4.8f
  );

  // Sync wheel spin downward slightly after hard longitudinal slam so tires don't launch car back into wall
  if (approachSpeed > 4.0f) {
    for (auto& w : state.wheels) {
      w.omega = glm::mix(w.omega, state.vz / std::max(0.2f, spec.wheelRadius), 0.55f);
    }
  }

  // Structural 5-zone crumple + mechanical/visual damage above 2.6 m/s normal impact (~9.5 km/h)
  if (approachSpeed < 2.6f) return out;

  const float severity = std::clamp((approachSpeed - 2.6f) / 24.0f, 0.0f, 1.0f);
  const float massArmorScale = std::clamp(1750.0f / std::max(1100.0f, spec.massKg), 0.48f, 1.15f);
  out.hpLoss = (approachSpeed - 2.6f) * 1.65f * massArmorScale;

  const float normZ = rFwd / std::max(0.5f, spec.chassisHalfLength); // [-1 rear .. +1 front]
  const float normX = rLeft / std::max(0.4f, spec.chassisHalfWidth); // [-1 right .. +1 left]

  if (normZ > 0.22f) {
    damage.frontCrush = std::min(1.0f, damage.frontCrush + severity * (0.42f + 0.45f * normZ));
    if (approachSpeed > 13.5f) {
      if (normX >= -0.25f) damage.headlightBrokenL = true;
      if (normX <=  0.25f) damage.headlightBrokenR = true;
    }
    if (approachSpeed > 16.5f && !damage.windshieldShattered) {
      damage.windshieldShattered = true;
      out.shatteredGlassNow = true;
    }
    // Asymmetric front corner hit bends tie-rod steering alignment!
    if (approachSpeed > 9.5f && std::abs(normX) > 0.25f) {
      damage.steerBias = std::clamp(damage.steerBias - std::copysign(severity * 0.085f, normX), -0.16f, 0.16f);
    }
  }
  if (normZ < -0.22f) {
    damage.rearCrush = std::min(1.0f, damage.rearCrush + severity * (0.42f + 0.45f * (-normZ)));
    if (approachSpeed > 13.0f) {
      if (normX >= -0.25f) damage.taillightBrokenL = true;
      if (normX <=  0.25f) damage.taillightBrokenR = true;
    }
  }
  if (normX > 0.24f) {
    damage.leftCrush = std::min(1.0f, damage.leftCrush + severity * 0.72f);
    if (approachSpeed >= 8.5f) damage.doorAjarFL = true;
    if ((approachSpeed >= 18.0f || damage.leftCrush > 0.68f) && !damage.doorDetachedFL) {
      damage.doorDetachedFL = true;
      out.detachedDoorNow = true;
      out.detachedDoorWorldPos = chassisCenterWorld + leftW * spec.chassisHalfWidth + glm::vec3(0.0f, 0.55f, 0.0f);
    }
  }
  if (normX < -0.24f) {
    damage.rightCrush = std::min(1.0f, damage.rightCrush + severity * 0.72f);
    if (approachSpeed >= 8.5f) damage.doorAjarFR = true;
    if ((approachSpeed >= 18.0f || damage.rightCrush > 0.68f) && !damage.doorDetachedFR) {
      damage.doorDetachedFR = true;
      out.detachedDoorNow = true;
      out.detachedDoorWorldPos = chassisCenterWorld - leftW * spec.chassisHalfWidth + glm::vec3(0.0f, 0.55f, 0.0f);
    }
  }
  if (rUp > spec.chassisHalfHeight * 0.45f) {
    damage.roofCrush = std::min(1.0f, damage.roofCrush + severity * 0.55f);
  }

  damage.paintScrape = std::min(1.0f, damage.paintScrape + severity * 0.48f + 0.06f);
  const float totalStruct = 0.45f * damage.frontCrush + 0.20f * damage.rearCrush + 0.175f * (damage.leftCrush + damage.rightCrush);
  damage.powerMult = std::clamp(1.0f - 0.52f * damage.frontCrush, 0.44f, 1.0f);
  damage.gripMult = std::clamp(1.0f - 0.28f * totalStruct, 0.68f, 1.0f);

  return out;
}

void packVehicleDamageShaderAttribs(
  const VehicleDamageState& dmg,
  bool destroyed,
  float& outOverrideRoughness,
  float& outFamilyAndMetal
) {
  const float fc = destroyed ? std::max(dmg.frontCrush, 0.72f) : dmg.frontCrush;
  const float rc = destroyed ? std::max(dmg.rearCrush, 0.58f) : dmg.rearCrush;
  const float lc = destroyed ? std::max(dmg.leftCrush, 0.48f) : dmg.leftCrush;
  const float rrc = destroyed ? std::max(dmg.rightCrush, 0.48f) : dmg.rightCrush;
  const float gs = (destroyed || dmg.windshieldShattered) ? 1.0f : std::clamp(static_cast<float>(dmg.glassBulletHits) * 0.25f, 0.0f, 1.0f);
  const float sc = destroyed ? 1.0f : dmg.paintScrape;

  const uint32_t qF = static_cast<uint32_t>(std::round(std::clamp(fc, 0.0f, 1.0f) * 63.0f));
  const uint32_t qR = static_cast<uint32_t>(std::round(std::clamp(rc, 0.0f, 1.0f) * 63.0f));
  const uint32_t qG = static_cast<uint32_t>(std::round(std::clamp(gs, 0.0f, 1.0f) * 63.0f));

  const uint32_t qL = static_cast<uint32_t>(std::round(std::clamp(lc, 0.0f, 1.0f) * 63.0f));
  const uint32_t qRR = static_cast<uint32_t>(std::round(std::clamp(rrc, 0.0f, 1.0f) * 63.0f));
  const uint32_t qS = static_cast<uint32_t>(std::round(std::clamp(sc, 0.0f, 1.0f) * 63.0f));

  // 3 x 6-bit integers = 18 bits -> 100% exact inside IEEE-754 24-bit float mantissa!
  // Range [-5.9999 .. -2.0] sits strictly inside (-10.0, -1.0), colliding with neither weapons (<= -10) nor archBoxes (>= 0)!
  const uint32_t packA = qF | (qR << 6u) | (qG << 12u);
  const uint32_t packB = qL | (qRR << 6u) | (qS << 12u);

  if (packA == 0u && packB == 0u) {
    outOverrideRoughness = -1.0f;
    outFamilyAndMetal = 0.0f;
    return;
  }
  outOverrideRoughness = -2.0f - static_cast<float>(packA) / 65536.0f;
  outFamilyAndMetal = static_cast<float>(packB) / 65536.0f;
}

} // namespace westgate
