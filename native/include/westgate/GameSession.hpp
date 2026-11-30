#pragma once
#include "westgate/AudioEngine.hpp"
#include "westgate/NpcBehaviorAndDialogue.hpp"
#include "westgate/PhysicsWorld.hpp"
#include "westgate/PlayerController.hpp"
#include "westgate/VehiclePhysicsReal.hpp"
#include "westgate/VfxSystem.hpp"
#include "westgate/WorldData.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace westgate {

enum class TimeOfDayPreset : uint8_t {
  Afternoon = 0,
  Sunset = 1,
  Night = 2,
  Dawn = 3,
};

enum class WeatherPreset : uint8_t {
  Clear = 0,
  Overcast = 1,
  Rain = 2,
  Thunderstorm = 3,
  Snow = 4,
};
static constexpr int kWeatherPresetCount = 5;

enum class VehicleModelKind : uint8_t {
  PoliceCruiser = 0,
  Taxi = 1,
  Sedan = 2,
  Mustang = 3,
  Ferrari = 4,
  RangeRover = 5,
  Speedboat = 6,
  CruiserBoat = 7,
  Helicopter = 8,
  Ambulance = 9,
  Firetruck = 10,
  Delivery = 11,
  Semi = 12,
  Audi = 13,
  Challenger = 14,
  R8 = 15,
  Golf = 16,
  Mercedes = 17,
  Offroad = 18,
  Kraz = 19,
  PropPlane = 20,
  ExecutiveJet = 21,
};

constexpr size_t kVehicleModelCount = 22;

enum class TrafficSignalAspect : uint8_t {
  Green = 0,
  Amber = 1,
  Red = 2,
};

struct SignalIntersection {
  int id = 0;
  glm::vec3 pos{0.0f};
  int phaseOffset = 0; // 0..3 staggered 6s offsets on 24s cycle
};

struct VehicleSpec {
  VehicleModelKind kind = VehicleModelKind::Sedan;
  const char* id = "sedan";
  const char* displayName = "Executive Sedan";
  const char* glbFile = "models/sedan.glb";
  const char* category = "Sedan";
  float yawOffsetRad = 0.0f; // 0 for +Z native GLBs, pi for -Z native GLBs
  float visualScale = 1.0f;
  float width = 1.95f;
  float height = 1.45f;
  float length = 4.65f;
  float wheelbase = 2.78f;
  float maxSpeed = 38.0f;
  float accel = 18.0f;
  float brakeDecel = 28.0f;
  float grip = 1.0f;
  float driftFactor = 0.45f; // 0 = planted AWD/FWD, 1 = tail-happy RWD muscle/exotic
  int gears = 6;
  float idleRpm = 800.0f;
  float redlineRpm = 6800.0f;
  float suspOmega = 11.8f;
  float suspZeta = 0.38f;
  float pitchGain = 0.0040f;
  float rollGain = 0.0052f;
  int dealershipPrice = 12000;
  bool purchasable = true;
  bool hasEmergencyStrobe = false;
  bool isBoat = false;
  bool isAircraft = false;
  bool isFixedWing = false;
};

enum class NpcModelKind : uint8_t {
  Business = 0,
  Civilian = 1,
  Police = 2,
  Security = 3,
  Military = 4,
  Construction = 5,
  Sports = 6,
  Delivery = 7,
  Firefighter = 8,
};

enum class CivilianPropKind : uint8_t {
  None = 0,
  Phone = 1,
  Coffee = 2,
  Briefcase = 3,
  ShoppingBag = 4,
  Parcel = 5,
};

enum class CivilianActivity : uint8_t {
  Strolling = 0,
  BriskCommute = 1,
  Jogging = 2,
  Conversing = 3,
  CheckingPhone = 4,
  WindowShopping = 5,
  Cowering = 6,
};

enum class EnemyRole : uint8_t {
  Civilian = 0,
  Guard = 1,
  Police = 2,
  Sniper = 3,
  Heavy = 4,
  Target = 5,
  Ally = 6,
  Boss = 7,
};

enum class PlayerSuitPreset : uint8_t {
  VanguardObsidian = 0,
  VanguardUrban = 1,
  VanguardCoyote = 2,
  VanguardArctic = 3,
  VanguardCrimson = 4,
  IronPitBrawler = 5,
  MidnightExecutive = 6,
  EmeraldRanger = 7,
};
static constexpr int kPlayerSuitCount = 8;

enum class WeaponOpticKind : uint8_t {
  IronSights = 0,
  RedDot = 1,
  Holo = 2,
  Acog = 3,
  SniperScope = 4,
};
static constexpr int kWeaponOpticCount = 5;

enum class WeaponMuzzleKind : uint8_t {
  Standard = 0,
  Suppressor = 1,
  Compensator = 2,
  Osprey = 3,
  Wrapped = 4,
};
static constexpr int kWeaponMuzzleCount = 5;

enum class WeaponUnderbarrelKind : uint8_t {
  None = 0,
  VerticalGrip = 1,
  LaserSight = 2,
  AngledGrip = 3,
};
static constexpr int kWeaponUnderbarrelCount = 4;

enum class WeaponMagKind : uint8_t {
  Standard = 0,
  Extended = 1,
  Drum = 2,
};
static constexpr int kWeaponMagCount = 3;

enum class WeaponFinishKind : uint8_t {
  Obsidian = 0,
  Coyote = 1,
  Arctic = 2,
  Crimson = 3,
  Gold = 4,
  Titanium = 5,
  Olive = 6,
  Cobalt = 7,
};
static constexpr int kWeaponFinishCount = 8;
static constexpr int kWeaponReticleColorCount = 5;

enum class CrimeKind : uint8_t {
  Gunfire = 0,
  Carjack = 1,
  Assault = 2,
  Robbery = 3,
  CopHit = 4,
};

struct SkyLightingState {
  glm::vec3 clearColor{0.42f, 0.65f, 0.85f};
  glm::vec3 sunDir{0.55f, 0.72f, 0.42f};
  glm::vec3 sunColor{1.0f, 0.96f, 0.88f};
  glm::vec3 fogColor{0.58f, 0.73f, 0.86f};
  float nightFactor = 0.0f; // 0 = day, 1 = night (drives building window glow)
  float rainIntensity = 0.0f;
  float wetness = 0.0f;
  float lightningFlash = 0.0f;
  float snowCover = 0.0f;
  float cameraRollRad = 0.0f;
};

struct WeaponSlotState {
  std::string id;
  std::string name;
  std::string shortName;
  int price = 0;
  int ammoPrice = 60;
  float damage = 25.0f;
  int pellets = 1;
  float rpm = 400.0f;
  float spread = 0.008f;
  float adsSpread = 0.002f;
  float reloadTime = 1.6f;
  float noiseRadius = 4.0f;
  bool automatic = false;
  bool suppressed = true;
  bool isMelee = false;
  bool unlocked = false;
  int magSize = 15;
  int baseMagSize = 15;
  int magAmmo = 15;
  int reserveAmmo = 60;
  int reserveMax = 120;
  WeaponOpticKind optic = WeaponOpticKind::RedDot;
  WeaponMuzzleKind muzzle = WeaponMuzzleKind::Suppressor;
  WeaponUnderbarrelKind underbarrel = WeaponUnderbarrelKind::None;
  WeaponMagKind mag = WeaponMagKind::Standard;
  WeaponFinishKind finish = WeaponFinishKind::Obsidian;
  WeaponFinishKind bodyFinish = WeaponFinishKind::Obsidian;
  WeaponFinishKind accentFinish = WeaponFinishKind::Coyote;
  WeaponFinishKind hardwareFinish = WeaponFinishKind::Titanium;
  float surfaceSheen = 0.50f;
  uint8_t reticleColorIdx = 0;
  std::string serialTag = "VOSS-001";
};

enum class CarPaintFinish : uint8_t {
  Metallic = 0,
  Gloss = 1,
  Matte = 2,
  Chrome = 3,
};
static constexpr int kCarPaintFinishCount = 4;

struct BinocularScanInfo {
  bool hasHit = false;
  float distanceM = 0.0f;
  int npcId = -1;
  std::string name;
  std::string roleLabel;
  float hp = 0.0f;
  float maxHp = 100.0f;
  bool hostile = false;
  bool alerted = false;
};

struct VehicleEntity {
  int id = 0;
  VehicleModelKind kind = VehicleModelKind::Sedan;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  float pitchRad = 0.0f; // composite terrain + suspension pitch (+ = nose down, - = nose up)
  float rollRad = 0.0f;  // composite terrain + suspension roll
  float verticalVel = 0.0f;
  float speed = 0.0f;      // m/s signed forward velocity
  float vxLocal = 0.0f;    // body-frame forward velocity [m/s]
  float vyLocal = 0.0f;    // body-frame lateral velocity [m/s] (+ = left)
  float yawRate = 0.0f;    // angular velocity [rad/s]
  float steerAngle = 0.0f; // front wheel steer angle [rad] (+ = left)
  float wheelSpinRad = 0.0f; // cumulative tire rotation [rad]
  float suspHeave = 0.0f;
  float suspHeaveVel = 0.0f;
  float suspPitch = 0.0f;
  float suspPitchVel = 0.0f;
  float suspRoll = 0.0f;
  float suspRollVel = 0.0f;
  float smoothSlopePitch = 0.0f;
  float smoothSlopeRoll = 0.0f;
  std::array<float, 4> wheelSuspOffsets{0.0f, 0.0f, 0.0f, 0.0f}; // FL, FR, RL, RR
  float rpm = 850.0f;
  int gear = 1;            // -1 = R, 0 = N, 1..8
  float shiftTimer = 0.0f;
  float slipIntensity = 0.0f; // 0..1 tire slip / drift intensity
  glm::vec3 colorTint{1.0f};
  float hp = 100.0f;
  float maxSpeed = 34.0f;
  float accel = 18.0f;
  int engineStage = 0;     // 0..3 Westgate Customs engine stage
  int handlingStage = 0;   // 0..3 Westgate Customs suspension/tire stage
  int brakeStage = 0;      // 0..3 Westgate Customs carbon-ceramic brake stage
  CarPaintFinish paintFinish = CarPaintFinish::Metallic;
  bool braking = false;
  bool handbrakeDown = false;
  bool sirenActive = false;
  bool headlightsOn = false;
  bool destroyed = false;
  float wreckTimer = 0.0f;
  float smokeEmitAccum = 0.0f;
  bool occupiedByPlayer = false;
  bool isAmbientTraffic = false;
  bool isPolicePursuit = false;
  bool isRacer = false;
  bool isBoat = false;
  bool isAircraft = false;
  float rotorAngleRad = 0.0f;
  float rotorRpm01 = 0.0f;
  int racerRank = 0;
  int racerCheckpoint = 0;
  size_t roadIdx = 0;
  float samplePos = 0.0f;
  bool forward = true;
  float laneOffset = 3.1f;
  bool airborne = false;
  glm::vec3 airStartPos{0.0f};
  float airPeakY = 0.0f;
  RealVehicleSimState realPhys{};
  VehicleDamageState damage{};
  bool policeOfficersDismounted = false;
  float policePursuitStuckTimer = 0.0f;
  // --- law-abiding ambient-driver AI state ---
  int32_t aiLane = 0;         // lane index (0 = curb lane) for multi-lane discipline
  float aiLaneOffsetTarget = 0.0f;
  float aiStopHold = 0.0f;    // seconds already held at a STOP sign
  float aiStopRef = -1.0f;    // index of the STOP sign being observed
  float aiTurnBlend = 0.0f;   // smooth mid-intersection turn interpolation
  float aiHorn = 0.0f;
};

struct NpcEntity {
  int id = 0;
  NpcModelKind kind = NpcModelKind::Civilian;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  float hp = 100.0f;
  float maxHp = 100.0f;
  glm::vec3 colorTint{1.0f};
  std::string animClip = "Idle";
  float animTime = 0.0f;
  float attackCooldown = 1.5f;
  float hitFlash = 0.0f;
  bool alive = true;
  float deadTimer = 0.0f;
  bool fleeing = false;
  bool isPolice = false;
  bool isContractTarget = false;
  bool reviewStaged = false;   // --stage-npcs line member: always rendered, ignores distance culling
  bool isContractGuard = false;
  EnemyRole role = EnemyRole::Civilian;
  float suspicion = 0.0f;      // 0..1 stealth awareness meter (? above 0.18, ! at 1.0)
  bool alerted = false;
  bool bodyHidden = false;     // true once hidden in dumpster, trunk, or deep ocean
  bool disposedInOcean = false;
  bool corpseReported = false;
  bool sniperTracking = false;
  glm::vec3 sniperLaserEnd{0.0f};
  std::string displayName;
  int contractIdx = -1;
  size_t roadIdx = 0;
  float samplePos = 0.0f;
  bool forward = true;
  glm::vec3 homePos{0.0f};
  uint8_t variantIdx = 0;
  float heightScale = 1.0f;
  float walkSpeed = 1.52f;
  float sidewalkOffset = 6.5f;
  CivilianPropKind carriedProp = CivilianPropKind::None;
  CivilianActivity activity = CivilianActivity::Strolling;
  float activityTimer = 0.0f;
  int socialPartnerId = -1;

  // Living-Crowd Personality, Street Brawling & Reactive Voice Bark State
  NpcPersonality personality = NpcPersonality::Friendly;
  float voicePitch = 1.0f;
  bool brawlingPlayer = false;
  bool meleeHitApplied = false;
  float stareAngerTimer = 0.0f;
  float barkCooldown = 0.0f;
  float barkTimer = 0.0f;
  NpcVoiceTone barkTone = NpcVoiceTone::CalmChat;
  std::string barkSpeakerTag = "CITIZEN";
  std::string barkText;
};

struct IronPitFighterDef {
  std::string name;
  std::string style;
  std::string record;
  float power = 1.0f;
  float speed = 1.0f;
  float defense = 1.0f;
  glm::vec3 skinTint{0.82f, 0.65f, 0.52f};
  glm::vec3 shortsTint{0.85f, 0.15f, 0.18f};
  glm::vec3 hairTint{0.10f, 0.08f, 0.07f};
};

struct IronPitCardMatch {
  int redIdx = 0;
  int blueIdx = 1;
  float redOdds = 1.85f;
  float blueOdds = 1.95f;
  float koPropOdds = 2.60f;
  bool settled = false;
};

struct SpectatorFighterState {
  int fighterIdx = 0;
  float hp = 120.0f;
  float maxHp = 120.0f;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  std::string animClip = "fight_idle";
  float animTime = 0.0f;
  float attackCooldown = 1.0f;
  float hitFlash = 0.0f;
  bool hitApplied = false;
  bool downed = false;
};

struct SpectatorBoutState {
  bool active = false;
  int matchIdx = 0;
  SpectatorFighterState red;
  SpectatorFighterState blue;
  float elapsed = 0.0f;
  int winnerCorner = -1; // -1 none, 0 red, 1 blue
  int betCorner = 0;
  int betWager = 0;
  bool quickKoProp = false;
  float endBannerTimer = 0.0f;
};

struct IronPitState {
  int tier = 1;
  std::string opponentName = "\"Scrapyard\" Rico";
  glm::vec3 skinTint{0.80f, 0.62f, 0.48f};
  glm::vec3 shortsTint{0.84f, 0.16f, 0.16f};
  glm::vec3 hairTint{0.09f, 0.07f, 0.06f};
  float hp = 110.0f;
  float maxHp = 110.0f;
  int purse = 500;
  glm::vec3 pos{722.0f, 3.4f, 118.0f};
  float yawRad = 3.14159f;
  std::string animClip = "fight_idle";
  float animTime = 0.0f;
  float attackCooldown = 1.6f;
  float hitFlash = 0.0f;
  bool hitApplied = false;
  bool defeated = false;
  int wins = 0;
  int winStreak = 0;
  int betWager = 0;
  float betOdds = 1.65f;
  bool betActive = false;
  int betWins = 0;
  int betProfit = 0;
};

struct ContractDef {
  std::string id;
  std::string code;
  std::string title;
  std::string targetName;
  std::string district;
  glm::vec3 targetPos{0.0f};
  int rewardBase = 3000;
  int unseenBonus = 1000;
  bool completed = false;
};

enum class DifficultyMode : uint8_t {
  Operative = 0,
  Veteran = 1,
  Shadow = 2,
};

enum class BodyStatKind : uint8_t {
  Speed = 0,
  Stamina = 1,
  Strength = 2,
  Toughness = 3,
  Agility = 4,
  Stealth = 5,
  Marksmanship = 6,
  Lung = 7,
};
static constexpr size_t kBodyStatCount = 8;

enum class EpilogueChoice : uint8_t {
  None = 0,
  BurnLedger = 1,
  ClaimConsortium = 2,
};

struct TechUpgradeDef {
  std::string id;
  std::string category;
  std::string name;
  std::string subtitle;
  int maxLevel = 4;
  std::array<int, 4> dollarCosts{};
  std::array<std::string, 4> effectLabels{};
};

struct StoryChapterInfo {
  int chapter = 0; // 0..9
  std::string code;
  std::string act;
  bool isSurveillance = false;
  int missionId = -1;       // 0..6 for mission chapters
  int surveillanceIdx = -1; // 0..2 for H1..H3
  std::string letter;       // V, S, H, T, M, J, B, C
  std::string codename;
  std::string title;
  std::string client;
  std::string district;
  std::string summary;
  std::string tacticalFocus;
  glm::vec3 beaconPos{0.0f};
  glm::vec3 accentColor{0.22f, 0.85f, 0.95f};
  std::string introSpeaker;
  std::string introLine;
  std::string introMp3;
  std::string debriefSpeaker;
  std::string debriefLine;
  std::string debriefMp3;
  bool completed = false;
  char bestRank = '-';
  bool ghostCleared = false;
};

enum class MissionInteractKind : uint8_t {
  Terminal = 0,
  Files = 1,
  Diamond = 2,
  Relic = 3,
  SteelTarget = 4,
};

struct MissionInteractable {
  std::string id;
  std::string objectiveId;
  std::string label;
  MissionInteractKind kind = MissionInteractKind::Terminal;
  glm::vec3 pos{0.0f};
  float duration = 1.4f;
  float progress = 0.0f;
  bool completed = false;
};

struct MissionDestroyable {
  std::string id;
  std::string label;
  glm::vec3 pos{0.0f};
  float hp = 65.0f;
  float maxHp = 65.0f;
  bool destroyed = false;
};

struct MissionObjectiveRuntime {
  std::string id;
  std::string label;
  int current = 0;
  int required = 1;
  bool isExtraction = false;
  bool completed() const { return current >= required; }
};

struct MortarHazardZone {
  glm::vec3 pos{0.0f};
  float radius = 5.2f;
  float fuseTimer = 2.2f;
  float maxFuse = 2.2f;
};

struct MissionDebriefReport {
  bool visible = false;
  int chapter = 0;
  std::string codename;
  std::string title;
  char rank = 'A';
  bool ghost = true;
  int kills = 0;
  int headshots = 0;
  float elapsedSec = 0.0f;
  int cashEarned = 0;
  std::string narrativeNote;
  bool awaitsEpilogueChoice = false;
};

struct ActiveCampaignMission {
  bool active = false;
  int chapter = -1;
  int missionId = -1;
  std::string codename;
  std::string title;
  std::string client;
  glm::vec3 siteOrigin{0.0f};
  float siteYaw = 0.0f;
  glm::vec3 extractionPos{0.0f};
  float extractionRadius = 4.5f;
  std::vector<MissionObjectiveRuntime> objectives;
  std::vector<MissionInteractable> interactables;
  std::vector<MissionDestroyable> destroyables;
  std::vector<MortarHazardZone> mortarZones;
  int bossNpcId = -1;
  std::string bossName;
  bool bossEngageSpoken = false;
  bool bossPhaseTriggered = false;
  float mortarSpawnCooldown = 3.2f;
  int allyNpcId = -1;
  std::string allyName;
  bool firstContactSpoken = false;
  bool halfwaySpoken = false;
  bool extractionReadySpoken = false;
  bool playerAlertedAnyGuard = false;
  int missionKills = 0;
  int missionHeadshots = 0;
  float elapsedSec = 0.0f;
  int activeInteractIdx = -1;
};

enum class SurveillancePhase : uint8_t {
  Inactive = 0,
  TailingVehicle = 1,
  ObservingStop = 2,
  IsolatedWindow = 3,
  DisposeBody = 4,
};

struct ActiveSurveillanceState {
  bool active = false;
  int chapter = -1;
  int survIdx = -1;
  std::string code;
  std::string codename;
  std::string targetName;
  std::string roleTitle;
  std::string vehicleLabel;
  SurveillancePhase phase = SurveillancePhase::Inactive;
  int targetNpcId = -1;
  int targetVehicleId = -1;
  int waypointStep = 0;
  std::vector<glm::vec3> routeWaypoints;
  std::vector<bool> waypointIsolated;
  std::vector<std::string> waypointNames;
  std::vector<std::string> waypointAudioMp3;
  std::vector<std::string> waypointSubtitles;
  float stopDwellTimer = 0.0f;
  float distanceToTarget = 0.0f;
  float spookMeter = 0.0f;
  float signalLossTimer = 0.0f;
  bool unseen = true;
  float elapsedSec = 0.0f;
};

struct StreetRaceDef {
  std::string id;
  std::string name;
  glm::vec3 startPos{0.0f};
  float startYaw = 0.0f;
  std::vector<glm::vec3> checkpoints;
  int rewardFirst = 1500;
  bool won = false;
};

struct StuntJumpDef {
  std::string id;
  std::string name;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  bool completed = false;
};

enum class ShopKind : uint8_t {
  Mart = 0,
  Garage = 1,
  Armory = 2,   // Physical Open-World Gun Shop & 3D Gunsmith Bench
  Boutique = 3, // Physical Open-World Clothing Store & Walk-In Wardrobe
};

struct ShopDef {
  std::string id;
  std::string name;
  glm::vec3 pos{0.0f};
  bool isGarage = false;
  float robCooldown = 0.0f;
  ShopKind kind = ShopKind::Mart;
};

struct BankTransaction {
  std::string description;
  int amountUsd = 0;
  std::string timeLabel;
};

struct PhoneSmsItem {
  std::string sender;
  std::string subtitle;
  std::string body;
  std::string timeLabel;
  uint32_t avatarHex = 0x38BDF8u;
  bool unread = false;
};

struct BulletTracer {
  glm::vec3 start{0.0f};
  glm::vec3 end{0.0f};
  glm::vec3 color{1.0f, 0.88f, 0.35f};
  float ttl = 0.09f;
};

struct SparkParticle {
  glm::vec3 pos{0.0f};
  glm::vec3 vel{0.0f};
  glm::vec3 color{1.0f, 0.78f, 0.28f};
  float ttl = 0.35f;
  float size = 0.08f;
};

struct DynamicPointLight {
  glm::vec3 pos{0.0f};
  float radius = 12.0f;
  glm::vec3 color{1.0f};
  float intensity = 1.0f;
  glm::vec3 spotDir{0.0f, -1.0f, 0.0f};
  float spotCosOuter = -2.0f; // < -1.0f = omnidirectional point light; [-1..+1] = directional cone spotlight
};

struct GameInputFrame {
  PlayerInputState moveInput{};
  bool fireDown = false;
  bool firePressed = false;
  bool aimDown = false;
  bool reloadPressed = false;
  bool interactPressed = false;   // G: Enter/Exit vehicle
  bool actionPressed = false;     // B: Shop / Garage / Start Race
  bool secondaryAction = false;   // H: Horn/Siren or Rob Store
  bool uppercutPressed = false;   // Q
  bool kickPressed = false;       // E
  bool dodgePressed = false;      // X
  bool rematchPressed = false;    // R (when unarmed near pit)
  bool takedownPressed = false;   // V (silent takedown on unaware/flanked NPC)
  bool grapplePressed = false;    // Z (collar-tie clinch / body slam)
  bool takedownShootPressed = false; // U (double-leg takedown / guillotine choke)
  bool carryBodyPressed = false;  // J (pick up / drop / dispose dead body)
  bool useHeld = false;           // F or E held: scrub mission terminals / steal briefcases & diamonds
  bool cycleRadioPressed = false; // Z when driving/piloting
  bool powerRepPressed = false;   // Space / LMB during gym workout rep
  bool answerPhonePressed = false;// Return/Enter to answer incoming call
  bool declinePhonePressed = false;// Backspace to dismiss incoming call
  int selectWeaponSlot = -1;      // 0..5 or -1
};

struct WorldMarkerBox {
  glm::vec3 pos{0.0f};
  glm::vec3 scale{1.0f};
  float yawRad = 0.0f;
  glm::vec3 color{1.0f};
  float pitchRad = 0.0f;
  float emissive = 2.2f;
  float roughness = -1.0f;
  float metallic = 0.0f;
  bool useQuat = false;
  glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
};

enum class DynamicGlbPropKind : uint8_t {
  StashBag = 0,
  Medkit = 1,
  FuelTank = 2,
  GasCan = 3,
  Bird = 4,
  PunchingBag = 5,
  GymBoxingRing = 6,
  GymPowerRack = 7,
  GymBenchPress = 8,
  GymDumbbellHand = 9,
  GymDumbbellRack = 10,
  GymBarbellHeavy = 11,
  GymKettlebellSet = 12,
  GymCableTower = 13,
  GymTreadmill = 14,
  GymRower = 15,
  GymReflexStation = 16,
  ParachuteCanopy = 17,
};
constexpr size_t kDynamicGlbPropCount = 18;

struct DynamicGlbPropInstance {
  DynamicGlbPropKind kind = DynamicGlbPropKind::StashBag;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  float pitchRad = 0.0f;
  float rollRad = 0.0f;
  float scale = 1.0f;
  float emissive = 0.0f;
  glm::vec3 tint{1.0f};
  bool useQuat = false;
  glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
};

// ---------------------------------------------------------------------------
// Ironworks Athletic Club (Midtown City Gym at (-250, 20))
// ---------------------------------------------------------------------------
struct HeavyBagEntity {
  glm::vec3 ceilingPivot{0.0f};
  float bagLengthM = 1.92f;
  float thetaX = 0.0f; // swing angle in X [rad]
  float thetaZ = 0.0f; // swing angle in Z [rad]
  float omegaX = 0.0f;
  float omegaZ = 0.0f;
  int hitCombo = 0;
  float comboTimer = 0.0f;
  float lastHitForceN = 0.0f;
  float hitFlash = 0.0f;
};

enum class GymStationKind : uint8_t {
  DumbbellRack = 0,  // Strength + Toughness (3D dumbbells in hands)
  PowerRack = 1,     // Strength + Stamina (3D Olympic barbell squat/press)
  Treadmill = 2,     // Speed + Stamina
  Rower = 3,         // Lung + Toughness
  AgilityLadder = 4, // Agility + Stealth
  ReflexBoard = 5,   // Marksmanship + Agility
};
static constexpr size_t kGymStationCount = 6;

struct GymStationSpec {
  GymStationKind kind = GymStationKind::DumbbellRack;
  std::string name;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  BodyStatKind primaryStat = BodyStatKind::Strength;
  BodyStatKind secondaryStat = BodyStatKind::Stamina;
};

struct GymWorkoutState {
  bool active = false;
  int stationIdx = -1;
  GymStationKind kind = GymStationKind::DumbbellRack;
  float cursor01 = 0.15f;
  float cursorDir = 1.0f;
  float sweetCenter01 = 0.56f;
  float sweetHalfWidth = 0.11f;
  int repsCompleted = 0;
  int sweetStreak = 0;
  float repAnimProgress = 0.0f;
  float feedbackTimer = 0.0f;
  bool lastWasSweet = false;
};

struct GymSparringState {
  bool active = false;
  int tier = 1; // 1 = Rookie ($150), 2 = Contender ($500), 3 = Ironworks Champ ($1,500)
  int opponentNpcId = -1;
  std::string opponentName;
  int rewardUsd = 150;
  float roundTimer = 90.0f;
  int boutsWon = 0;
};

// ---------------------------------------------------------------------------
// Open-World GTA V Sandbox: Car Radio, Parachute, Police Chopper, Hydrants,
// Cinematic Camera, CCTV, Hitman Sabotage & Ringing Phone Calls
// ---------------------------------------------------------------------------
enum class RadioStationId : uint8_t {
  Off = 0,
  WestgateFm = 1,
  Bayshore96 = 2,
  Pulse104 = 3,
  CruiserTalk = 4,
};
static constexpr int kRadioStationCount = 5;

struct ParachuteState {
  bool freefalling = false;
  bool deployed = false;
  float aglMeters = 0.0f;
  float canopyBankRad = 0.0f;
  float canopyPitchRad = 0.0f;
  float yawRad = 0.0f;
  glm::vec3 harnessPos{0.0f};
  float forwardSpeed = 14.5f;
  float sinkRate = 4.6f;
  int chutesDeployedCount = 0;
};

struct PoliceChopperState {
  bool active = false;
  int vehicleSlot = -1;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  float orbitPhase = 0.0f;
  float hp = 260.0f;
  float maxHp = 260.0f;
  glm::vec3 searchlightGroundPos{0.0f};
  float burstCooldown = 2.4f;
  bool crashing = false;
  float crashTimer = 0.0f;
  int choppersShotDown = 0;
};

struct FireHydrantEntity {
  glm::vec3 pos{0.0f};
  bool intact = true;
  float geyserTimer = 0.0f;
  float respawnTimer = 0.0f;
};

struct CinematicCamState {
  bool active = false;
  float timer = 0.0f;
  float duration = 3.2f;
  glm::vec3 startPos{0.0f};
  glm::vec3 endPos{0.0f};
  glm::vec3 lookTarget{0.0f};
  std::string header;
  std::string subtitle;
};

struct CctvCameraNode {
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  bool destroyed = false;
};

struct SabotageNode {
  std::string id;
  std::string label;
  std::string actionHint;
  glm::vec3 pos{0.0f};
  bool rigged = false;
  bool triggered = false;
};

struct IncomingPhoneCall {
  bool ringing = false;
  bool connected = false;
  std::string caller;
  std::string roleTitle;
  std::string subtitleLine;
  std::string voiceMp3;
  float timer = 0.0f;
  float ringBeepAccum = 0.0f;
};

// ---------------------------------------------------------------------------
// Pillar #5: Multi-Stage Heists, Business Empire, BAWSAQ Market & Micro-Events
// ---------------------------------------------------------------------------
enum class HeistApproach : uint8_t {
  SilentVent = 0,
  SocialDisguise = 1,
  LoudBreach = 2,
};

struct HeistDef {
  std::string id;
  std::string title;
  std::string targetFacility;
  std::string district;
  glm::vec3 prepPosA{0.0f};
  glm::vec3 prepPosB{0.0f};
  glm::vec3 vaultPos{0.0f};
  glm::vec3 getawayPos{0.0f};
  std::string prepLabelA;
  std::string prepLabelB;
  int potentialTakeUsd = 25000;
  std::array<bool, 2> prepDone{false, false};
  int completions = 0;
};

struct ActiveHeistState {
  bool active = false;
  int heistIdx = 0;
  int stage = 0; // 0 = Prep A, 1 = Prep B, 2 = Grand Finale (Infiltrate/Vault), 3 = Getaway Extraction
  HeistApproach approach = HeistApproach::SilentVent;
  int driverTier = 1; // 0=Rookie(6%), 1=Pro(10%), 2=Ace(14%)
  int hackerTier = 1;
  int gunmanTier = 1;
  float vaultProgress01 = 0.0f;
  int takeRemainingUsd = 25000;
  bool alarmTripped = false;
  std::string directiveText;
  glm::vec3 objectivePos{0.0f};
};

struct BusinessProperty {
  std::string id;
  std::string name;
  std::string category;
  std::string district;
  glm::vec3 pos{0.0f};
  int purchasePriceUsd = 4500;
  int hourlyIncomeUsd = 420;
  int vaultBalanceUsd = 0;
  int maxVaultUsd = 5000;
  int upgradeLevel = 1;
  bool owned = false;
  std::string linkedTicker;
};

struct BawsaqStock {
  std::string ticker;
  std::string companyName;
  std::string sector;
  float price = 100.0f;
  float prevPrice = 100.0f;
  float minPrice = 20.0f;
  float maxPrice = 420.0f;
  int sharesOwned = 0;
  float avgCostBasis = 0.0f;
  std::array<float, 24> history{};
};

enum class MicroEventKind : uint8_t {
  AiPolicePursuit = 0,
  EmsParamedicRescue = 1,
  ArmoredConvoy = 2,
};

struct AmbientMicroEvent {
  bool active = false;
  MicroEventKind kind = MicroEventKind::AiPolicePursuit;
  std::string label;
  glm::vec3 pos{0.0f};
  int primaryVehicleId = -1;
  int secondaryVehicleId = -1;
  int medicNpcId = -1;
  int patientNpcId = -1;
  float timer = 0.0f;
  bool rewardDropped = false;
  glm::vec3 briefcasePos{0.0f};
};

struct ApartmentDef {
  std::string id;
  std::string name;
  std::string district;
  int price = 0;
  glm::vec3 doorPos{0.0f};
  float doorYaw = 0.0f;
  glm::vec3 interiorOrigin{0.0f};
  glm::vec3 accentColor{0.8f, 0.5f, 0.2f};
  std::string vibe;
  bool owned = false;
};

enum class CollectibleKind : uint8_t {
  Stash = 0,
  Medkit = 1,
  CashDrop = 2,
};

struct CollectiblePickup {
  std::string id;
  CollectibleKind kind = CollectibleKind::Stash;
  glm::vec3 pos{0.0f};
  int cashValue = 350;
  bool collected = false;
  float ttl = -1.0f;
};

struct ExplosivePropEntity {
  std::string id;
  DynamicGlbPropKind kind = DynamicGlbPropKind::FuelTank;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  float hp = 50.0f;
  float maxHp = 50.0f;
  bool exploded = false;
  float respawnTimer = 0.0f;
};

struct SpeedTrapSpec {
  std::string id;
  std::string name;
  glm::vec3 pos{0.0f};
  int targetKmh = 120;
  int bestKmh = 0;
  float cooldown = 0.0f;
};

enum class RandomEventKind : uint8_t {
  PurseSnatcher = 0,
  ArmoredTruck = 1,
  StreetBrawl = 2,
};

struct ActiveRandomEvent {
  bool active = false;
  RandomEventKind kind = RandomEventKind::PurseSnatcher;
  std::string title;
  glm::vec3 origin{0.0f};
  float timer = 0.0f;
  int rewardCash = 400;
  std::vector<int> npcIds;
  int vehicleId = -1;
  bool pickupReady = false;
  glm::vec3 pickupPos{0.0f};
};

enum class WildlifeKind : uint8_t {
  DogHusky = 0,
  Deer = 1,
};

struct WildlifeEntity {
  int id = 0;
  WildlifeKind kind = WildlifeKind::DogHusky;
  glm::vec3 center{0.0f};
  float radius = 9.0f;
  float phase = 0.0f;
  float speed = 0.35f;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
  float animClock = 0.0f;
  float pauseTimer = 0.0f;
  float fleeTimer = 0.0f;
  float fleeYaw = 0.0f;
  std::string activeClip = "Walk";
};

struct BirdFlockMember {
  glm::vec3 center{0.0f};
  float radius = 28.0f;
  float height = 34.0f;
  float phase = 0.0f;
  float angularSpeed = 0.32f;
  glm::vec3 pos{0.0f};
  float yawRad = 0.0f;
};

class GameSession {
public:
  void init(const WorldData& world, PlayerController* player, PhysicsWorld* physics);
  void update(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);

  // Actions callable from HUD / Tactical Phone
  void setTimeOfDayPreset(TimeOfDayPreset preset);
  void cycleTimeOfDay();
  void setWeatherPreset(WeatherPreset preset);
  void cycleWeather();
  WeatherPreset weatherPreset() const { return weatherPreset_; }
  std::string weatherLabel() const;
  float rainIntensity() const { return rainIntensity_; }
  float wetness() const { return wetness_; }
  static float oceanWaveHeight(float x, float z, float timeSec);
  void acceptContract(int idx, const WorldData& world);
  void startStreetRace(int idx, PlayerController& player, const WorldData& world);
  void cancelRace();
  bool buyWeaponOrAmmo(int slotIdx, AudioEngine* audio);
  bool buyArmorAndMedkit(AudioEngine* audio);
  void teleportTo(const glm::vec3& pos, float yawDeg, PlayerController& player);

  // Vehicle Catalog, Dealership, Personal Garage & Traffic Signals
  static const VehicleSpec& vehicleSpec(VehicleModelKind kind);
  static const glm::vec3& customPaintColor(int paintIdx, const char** outName = nullptr);
  static const char* carPaintFinishName(CarPaintFinish finish);
  static constexpr int kCustomPaintCount = 12;
  bool ownsVehicle(VehicleModelKind kind) const;
  bool buyDealershipVehicle(VehicleModelKind kind, AudioEngine* audio);
  int spawnPersonalVehicle(VehicleModelKind kind, int paintIdx, PlayerController& player, const WorldData& world, AudioEngine* audio, bool autoBoard = false);
  bool upgradeCurrentVehicleStage(AudioEngine* audio);
  bool upgradeVehicleTuningStat(int statKind, AudioEngine* audio); // 0=Engine, 1=Handling, 2=Brakes
  bool repairCurrentVehicle(AudioEngine* audio);
  void setVehiclePaintAndFinish(int paintIdx, CarPaintFinish finish);
  CarPaintFinish selectedPaintFinish() const { return selectedPaintFinish_; }
  void damageVehicle(size_t vehIdx, float amount, const WorldData& world, PlayerController* player, AudioEngine* audio, bool fromPlayer = false);
  const std::vector<SignalIntersection>& signalIntersections() const { return signalNodes_; }
  TrafficSignalAspect signalAspectForHeading(const SignalIntersection& node, const glm::vec2& headingXZ) const;
  void signalAspects(const SignalIntersection& node, TrafficSignalAspect& nsAxis, TrafficSignalAspect& ewAxis) const;
  void cycleDriveCameraMode() { driveCamMode_ = (driveCamMode_ + 1) % 3; }
  int driveCameraMode() const { return driveCamMode_; }
  int selectedPaintIdx() const { return selectedPaintIdx_; }
  void setSelectedPaintIdx(int idx) { selectedPaintIdx_ = std::clamp(idx, 0, kCustomPaintCount - 1); }
  int activePersonalVehicleId() const { return activePersonalVehicleId_; }
  void grantVehicleOwnership(VehicleModelKind kind) {
    const size_t idx = static_cast<size_t>(kind);
    if (idx < kVehicleModelCount) ownedVehicles_[idx] = true;
  }

  // Interactive 3D Westgate Customs Garage Studio, Fight Pit Bookie, Holster, Lean, Binoculars, Showcase Orbit & Road GPS
  bool garageOpen() const { return garageOpen_; }
  void setGarageOpen(bool open, PlayerController* player = nullptr, const WorldData* world = nullptr, AudioEngine* audio = nullptr);
  void orbitGarage(float dYawRad, float dPitchRad, float dZoom);
  bool garageAutoRotate() const { return garageAutoRotate_; }
  void setGarageAutoRotate(bool v) { garageAutoRotate_ = v; }

  bool bookieOpen() const { return bookieOpen_; }
  void setBookieOpen(bool open);
  bool startSelfCageTier(int tier, int selfWager, const WorldData& world, AudioEngine* audio);

  void toggleHolster();
  bool weaponHolstered() const { return activeWeapon_ == 0; }
  void selectWeaponSlotDirect(int slotIdx);
  int leanSide() const { return leanSide_; }
  float leanAmount() const { return leanAmount_; }
  void toggleLean(int dir); // -1 = left [Q], +1 = right [E], 0 = center

  bool leftTurnSignal() const { return leftTurnSignal_; }
  bool rightTurnSignal() const { return rightTurnSignal_; }
  void toggleTurnSignal(int side); // -1 = left [Q], +1 = right [E]

  bool binocularsOpen() const { return binocularsOpen_; }
  void setBinocularsOpen(bool open);
  void toggleBinoculars() { setBinocularsOpen(!binocularsOpen_); }
  float binocularsZoom() const { return binocularsZoom_; }
  void adjustBinocularsZoom(float delta) { binocularsZoom_ = std::clamp(binocularsZoom_ + delta, 2.0f, 8.0f); }
  BinocularScanInfo sampleBinocularScan(const PlayerController& player, const PhysicsWorld& physics) const;

  bool showcaseOrbitOpen() const { return showcaseOrbitOpen_; }
  void setShowcaseOrbitOpen(bool open);
  void toggleShowcaseOrbit() { setShowcaseOrbitOpen(!showcaseOrbitOpen_); }
  void orbitShowcase(float dYawRad, float dPitchRad, float dZoom);

  bool anyStudioModalOpen() const { return gunsmithOpen_ || wardrobeOpen_ || garageOpen_ || bookieOpen_; }
  const GpsRoute& navigationRoute(const WorldData& world, glm::vec3 from) const;
  void computeGpsRouteXZ(const WorldData& world, const glm::vec3& fromPos, std::vector<glm::vec2>& outPoints, float* outTotalDistM = nullptr) const;

  // Persistence
  // VOSS // BLACK CONTRACT 10-Chapter Campaign, Surveillance Hits, Bosses & Progression
  const std::vector<StoryChapterInfo>& storyChapters() const { return storyChapters_; }
  int storyStep() const { return storyStep_; }
  bool isChapterUnlocked(int chapter) const;
  bool startStoryChapter(int chapter, PlayerController& player, const WorldData& world, AudioEngine* audio, bool teleportToStart = true);
  void abortActiveMissionOrSurveillance();
  const ActiveCampaignMission& activeMission() const { return activeMission_; }
  const ActiveSurveillanceState& activeSurveillance() const { return activeSurveillance_; }
  const MissionDebriefReport& lastDebrief() const { return lastDebrief_; }
  void dismissDebrief() { lastDebrief_.visible = false; }
  void selectEpilogueChoice(EpilogueChoice choice, AudioEngine* audio);
  EpilogueChoice epilogueChoice() const { return epilogueChoice_; }
  const NpcEntity* activeBossNpc() const;
  const NpcEntity* activeAllyNpc() const;

  // USD Cash Economy, Bank Ledger, Phone OS Services, Difficulty, Upgrades & BodyStats
  void grantCash(int dollars, const std::string& label = "");
  void grantCurrencies(int dollars, int = 0, int = 0) { grantCash(dollars); }
  const std::vector<BankTransaction>& bankTransactions() const { return bankLedger_; }
  const std::vector<PhoneSmsItem>& phoneMessages() const { return phoneMessages_; }
  void pushPhoneMessage(const std::string& sender, const std::string& subtitle, const std::string& body, uint32_t avatarHex = 0x38BDF8u);
  int unreadPhoneMessageCount() const;
  void markPhoneMessagesRead();
  bool callBribePolice(AudioEngine* audio);
  bool callFieldMedic(AudioEngine* audio);
  bool callTaxiCab(const glm::vec3& destPos, float yawDeg, const std::string& destName, PlayerController& player, AudioEngine* audio);
  DifficultyMode difficulty() const { return difficulty_; }
  void setDifficulty(DifficultyMode mode);
  static const char* difficultyLabel(DifficultyMode mode);
  float difficultyHpMult() const;
  float difficultyDamageMult() const;
  float difficultyRewardMult() const;

  const std::vector<TechUpgradeDef>& techUpgrades() const { return techUpgrades_; }
  int upgradeLevel(const std::string& id) const;
  bool buyTechUpgrade(size_t upgradeIdx, AudioEngine* audio);
  float upgradeDamageMult() const;
  float upgradeNoiseMult() const;
  float upgradeFireRateMult() const;
  float upgradeDamageTakenMult() const;
  float upgradeSuspicionMult() const;

  float bodyStatValue(BodyStatKind stat) const { return bodyStats_[static_cast<size_t>(stat)]; }
  static const char* bodyStatName(BodyStatKind stat);
  static const char* bodyStatShort(BodyStatKind stat);
  void addBodyStatXp(BodyStatKind stat, float xpAmount);

  bool saveToFile(const std::string& path) const;
  bool loadFromFile(const std::string& path);

  // Queries for Renderer & HUD
  SkyLightingState skyLighting() const;
  std::vector<WorldMarkerBox> gatherWorldMarkers(float elapsedSec) const;
  std::vector<DynamicPointLight> gatherDynamicLights(const WorldData& world, const PlayerController& player, float elapsedSec) const;
  std::vector<DynamicGlbPropInstance> gatherDynamicGlbProps(float elapsedSec) const;

  // Milestone 5: Luxury Apartments, Stash Collectibles, Explosive Props, Speed Traps, Random Events & Wildlife
  const std::vector<ApartmentDef>& apartments() const { return apartments_; }
  int activeApartmentIdx() const { return activeApartmentIdx_; }
  bool buyApartment(int aptIdx, AudioEngine* audio);
  bool enterApartment(int aptIdx, PlayerController& player, AudioEngine* audio);
  void exitApartment(PlayerController& player, AudioEngine* audio);
  void useApartmentBed(AudioEngine* audio);
  void useApartmentWardrobe(AudioEngine* audio);
  void useApartmentArmoryBench(AudioEngine* audio);

  const std::vector<CollectiblePickup>& collectibles() const { return collectibles_; }
  int stashesFound() const { return stashesFound_; }
  int totalStashes() const { return totalStashes_; }
  const std::vector<ExplosivePropEntity>& explosiveProps() const { return explosiveProps_; }
  void spawnMedkitDrop(const glm::vec3& pos);
  void detonateExplosiveProp(size_t idx, const WorldData& world, PlayerController* player, PhysicsWorld* physics, AudioEngine* audio);

  const std::vector<SpeedTrapSpec>& speedTraps() const { return speedTraps_; }
  int speedTrapsBeatenCount() const;

  const ActiveRandomEvent& activeRandomEvent() const { return activeRandomEvent_; }
  int randomEventsResolved() const { return randomEventsResolved_; }
  bool spawnRandomEvent(RandomEventKind kind, const glm::vec3& nearPos, const WorldData& world, AudioEngine* audio);

  const std::vector<WildlifeEntity>& wildlife() const { return wildlife_; }
  const std::vector<BirdFlockMember>& birdFlocks() const { return birdFlocks_; }
  void alertWildlifeNear(const glm::vec3& pos, float radius = 26.0f);

  const std::vector<WeaponSlotState>& weapons() const { return weapons_; }
  int activeWeaponIdx() const { return activeWeapon_; }
  const WeaponSlotState& activeWeapon() const { return weapons_[static_cast<size_t>(activeWeapon_)]; }
  void unlockAllWeapons() {
    for (auto& w : weapons_) {
      w.unlocked = true;
      w.magAmmo = w.magSize;
      w.reserveAmmo = w.reserveMax;
    }
  }
  void configureWeaponSlot(
    int slotIdx,
    WeaponOpticKind optic,
    WeaponMuzzleKind muzzle,
    WeaponUnderbarrelKind underbarrel,
    WeaponMagKind mag,
    WeaponFinishKind finish
  );
  void configureWeaponZones(
    int slotIdx,
    WeaponFinishKind bodyFin,
    WeaponFinishKind accentFin,
    WeaponFinishKind hwFin,
    float sheen,
    uint8_t reticleColorIdx
  );
  void resetWeaponSlotDefaults(int slotIdx);
  static void weaponFinishPalette(WeaponFinishKind finish, glm::vec3& outBody, glm::vec3& outAccent, const char** outName = nullptr);
  static void weaponFinishPbr(WeaponFinishKind finish, float sheen, glm::vec3& outColor, float& outRoughness, float& outMetallic, const char** outName = nullptr);
  static glm::vec3 weaponReticleColor(uint8_t idx, const char** outName = nullptr);
  static void appendHeldWeaponMarkers(
    const glm::vec3& handWorldPos,
    float yawRad,
    float pitchRad,
    const WeaponSlotState& w,
    float recoil01,
    std::vector<WorldMarkerBox>& out
  );

  // Full On-Foot & Vehicle First-Person Mode & Smooth ADS / Reload State
  bool firstPersonMode() const { return firstPersonMode_; }
  void setFirstPersonMode(bool enabled) {
    firstPersonMode_ = enabled;
    if (inVehicle()) driveCamMode_ = enabled ? 2 : 0;
  }
  void toggleFirstPersonMode() {
    if (inVehicle()) {
      driveCamMode_ = (driveCamMode_ == 2) ? 0 : 2;
      firstPersonMode_ = (driveCamMode_ == 2);
      cockpitLookYawRad_ = 0.0f;
      cockpitLookPitchRad_ = 0.0f;
    } else {
      firstPersonMode_ = !firstPersonMode_;
    }
  }
  float snowIntensity() const { return snowIntensity_; }
  float snowCover() const { return snowCover_; }
  float adsBlend() const { return adsBlend_; }
  float reloadProgress01() const;

  // Interactive 3D Gunsmith Design Studio (Turntable Camera + Live PBR Customization)
  bool gunsmithOpen() const { return gunsmithOpen_; }
  void setGunsmithOpen(bool open);
  int gunsmithSlot() const { return gunsmithSlot_; }
  void setGunsmithSlot(int slotIdx);
  float gunsmithYaw() const { return gunsmithYaw_; }
  float gunsmithPitch() const { return gunsmithPitch_; }
  float gunsmithZoom() const { return gunsmithZoom_; }
  bool gunsmithAutoRotate() const { return gunsmithAutoRotate_; }
  void setGunsmithAutoRotate(bool autoRot) { gunsmithAutoRotate_ = autoRot; }
  void orbitGunsmith(float dYawRad, float dPitchRad, float dZoom);
  void setGunsmithCameraPreset(int preset); // 0=3/4 Beauty, 1=Side Profile, 2=Optic Zoom, 3=Muzzle Zoom
  void setGunsmithTargetOffset(const glm::vec3& off) { gunsmithTargetOffset_ = off; }
  int gunsmithCameraPreset() const { return gunsmithPreset_; }
  glm::vec3 gunsmithAnchorPos(const PlayerController& player) const;
  void triggerGunsmithTestFire(AudioEngine* audio = nullptr);

  // Open-World Wardrobe / Boutique Fitting Room & Character Outfits
  bool wardrobeOpen() const { return wardrobeOpen_; }
  void setWardrobeOpen(bool open);
  void orbitWardrobe(float dYawRad, float dPitchRad, float dZoom);
  float wardrobeYaw() const { return wardrobeYaw_; }
  PlayerSuitPreset playerSuit() const { return playerSuit_; }
  void setPlayerSuit(PlayerSuitPreset suit) {
    playerSuit_ = suit;
    ownedSuits_[static_cast<size_t>(suit)] = true;
  }
  bool ownsSuit(PlayerSuitPreset suit) const { return ownedSuits_[static_cast<size_t>(suit)]; }
  static int suitPriceUsd(PlayerSuitPreset suit);
  bool buyOrEquipSuit(PlayerSuitPreset suit, AudioEngine* audio);
  void cyclePlayerSuit() {
    playerSuit_ = static_cast<PlayerSuitPreset>((static_cast<int>(playerSuit_) + 1) % kPlayerSuitCount);
    ownedSuits_[static_cast<size_t>(playerSuit_)] = true;
  }
  static glm::vec4 suitTintColor(PlayerSuitPreset suit, const char** outName = nullptr);
  static const char* vossSuitPresetId(PlayerSuitPreset suit);
  bool shouldUseBareKnuckleRig(const WorldData& world, const glm::vec3& playerPos) const;

  // Body Carry & Stealth Disposal (BodyCarrySystem parity)
  int carriedNpcId() const { return carriedNpcId_; }
  bool isCarryingBody() const { return carriedNpcId_ > 0; }
  const NpcEntity* carriedCorpse() const;
  int bodiesDisposedCount() const { return bodiesDisposedCount_; }
  int oceanDisposalsCount() const { return oceanDisposalsCount_; }
  bool tryCarryOrDisposeBody(const PlayerController& player, const WorldData& world, AudioEngine* audio);

  // Tactical Comms, Street NPC Voice Subtitles & Ballistics Stats
  const std::string& commsSpeaker() const { return commsSpeaker_; }
  const std::string& commsSubtitle() const { return commsSubtitle_; }
  float commsTimer() const { return commsTimer_; }
  void triggerCommsLine(const std::string& speaker, const std::string& subtitle, const std::string& relMp3, AudioEngine* audio, const glm::vec3* spatialPos = nullptr);
  void triggerNpcBark(NpcEntity& npc, NpcReactionEvent event, AudioEngine* audio, bool forceInterrupt = false);
  const std::string& streetBarkSpeaker() const { return streetBarkSpeaker_; }
  const std::string& streetBarkText() const { return streetBarkText_; }
  float streetBarkTimer() const { return streetBarkTimer_; }
  NpcVoiceTone streetBarkTone() const { return streetBarkTone_; }
  int totalHeadshots() const { return totalHeadshots_; }
  int shotsFired() const { return shotsFired_; }
  int shotsHit() const { return shotsHit_; }
  bool lastHitHeadshot() const { return lastHitHeadshot_; }

  const std::vector<VehicleEntity>& vehicles() const { return vehicles_; }
  const std::vector<NpcEntity>& npcs() const { return npcs_; }
  // Model-review harness: drop an idle NPC of a chosen kind/variant at a fixed pose so each
  // character asset can be inspected on its own (see --stage-npcs).
  void stageReviewNpc(NpcModelKind kind, uint8_t variant, const glm::vec3& pos, float yawRad);
  void clearReviewStagedNpcs();
  const IronPitState& ironPit() const { return ironPit_; }
  const std::vector<IronPitFighterDef>& pitRoster() const { return pitRoster_; }
  const std::vector<IronPitCardMatch>& pitCard() const { return pitCard_; }
  const SpectatorBoutState& spectatorBout() const { return spectatorBout_; }
  const std::vector<ContractDef>& contracts() const { return contracts_; }
  const std::vector<StreetRaceDef>& races() const { return races_; }
  const std::vector<StuntJumpDef>& stuntJumps() const { return stuntJumps_; }
  const std::vector<ShopDef>& shops() const { return shops_; }
  const std::vector<BulletTracer>& tracers() const { return tracers_; }
  const std::vector<SparkParticle>& sparks() const { return sparks_; }

  float playerHp() const { return playerHp_; }
  float playerMaxHp() const { return playerMaxHp_; }
  float playerArmor() const { return playerArmor_; }
  float playerStamina() const { return playerStamina_; }
  int playerCash() const { return playerCash_; }
  float playerHitFlash() const { return playerHitFlash_; }
  float hitmarkerTimer() const { return hitmarkerTimer_; }

  // Death Screen & Trauma Respawn Sequence (`K.I.A.` / `FLATLINED` overlay)
  bool isPlayerDead() const { return playerDead_; }
  float playerDeathTimer() const { return playerDeathTimer_; }
  float respawnFadeAlpha() const { return respawnFadeTimer_ > 0.0f ? std::clamp(respawnFadeTimer_ / 1.1f, 0.0f, 1.0f) : 0.0f; }
  bool diedDuringMission() const { return diedDuringMission_; }
  int diedChapter() const { return diedChapter_; }
  const std::string& deathCause() const { return deathCause_; }
  void respawnAtHospital(PlayerController& player, const PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  void retryMissionFromDeath(PlayerController& player, const PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);

  // Effekseer + Multi-Layer Textured HDR VFX System
  const VfxSystem& vfx() const { return vfx_; }
  VfxSystem& vfxMutable() { return vfx_; }

  bool inVehicle() const { return activeVehicleIdx_ >= 0; }
  const VehicleEntity* currentVehicle() const {
    return (activeVehicleIdx_ >= 0 && activeVehicleIdx_ < static_cast<int>(vehicles_.size()))
             ? &vehicles_[static_cast<size_t>(activeVehicleIdx_)]
             : nullptr;
  }

  int wantedStars() const { return wantedStars_; }
  float wantedEvadeProgress() const { return wantedStars_ > 0 ? std::clamp(wantedEvadeTimer_ / 18.0f, 0.0f, 1.0f) : 0.0f; }

  int activeContractIdx() const { return activeContractIdx_; }
  int activeRaceIdx() const { return activeRaceIdx_; }
  int activeRaceCheckpoint() const { return raceCheckpointIdx_; }
  float activeRaceTime() const { return raceElapsed_; }
  int activeRacePlace() const { return racePlace_; }

  bool hasMapPin() const { return !pinLabel_.empty(); }
  bool hasGpsWaypoint() const { return hasMapPin() || hasWaypoint_; }
  glm::vec3 gpsWaypoint() const { return hasMapPin() ? pinPos_ : waypointPos_; }
  const std::string& gpsLabel() const { return hasMapPin() ? pinLabel_ : waypointLabel_; }
  bool objectiveNavigation() const;
  void placeMapPin(glm::vec3 pos, const std::string& label);
  void clearMapPin();
  void setGpsWaypoint(const glm::vec3& pos, const std::string& label);
  void clearGpsWaypoint() { hasWaypoint_ = false; waypointLabel_.clear(); }

  float timeOfDayHours() const { return timeOfDayHours_; }
  std::string timeOfDayLabel() const;
  std::string currentClockString() const;

  const std::string& contextPrompt() const { return contextPrompt_; }
  const std::string& toastText() const { return toastText_; }
  float toastTimer() const { return toastTimer_; }
  bool takedownReady() const { return takedownReady_; }
  int stealthKills() const { return stealthKills_; }
  bool inClinch() const { return inClinch_; }

  // Camera resolved for either on-foot or driving
  glm::vec3 cameraPosition(const PlayerController& player) const;
  glm::vec3 cameraTarget(const PlayerController& player) const;
  float cameraFovDeg(bool aiming) const;
  void setBaseFovDeg(float fovDeg) { baseFovDeg_ = std::clamp(fovDeg, 60.0f, 110.0f); }
  float baseFovDeg() const { return baseFovDeg_; }

  // Player animation clip evaluation helpers
  std::string playerAnimClip(const PlayerController& player, bool blocking) const;
  float playerAnimTime() const { return animClock_; }
  float playerLocomotionTime() const { return playerLocomotionClock_; }
  std::string playerAttackClip() const { return playerAttackClip_; }
  float playerAttackTime() const { return playerAttackTimer_; }
  float playerAttackDuration() const {
    if (playerAttackClip_ == "uppercut" || playerAttackClip_ == "kick") return 0.85f;
    if (playerAttackClip_ == "dodge") return 0.52f;
    return 0.58f;
  }
  float playerAttackProgress() const {
    return playerAttackClip_.empty() ? 0.0f : std::clamp(playerAttackTimer_ / playerAttackDuration(), 0.0f, 1.0f);
  }
  float playerHitAnimProgress() const {
    return (playerHitAnimTimer_ > 0.0f) ? std::clamp(1.0f - playerHitAnimTimer_ / 0.45f, 0.0f, 1.0f) : 0.0f;
  }
  bool isAiming() const { return aiming_; }
  bool inMeleeCombatStance() const { return meleeCombatStanceTimer_ > 0.0f; }
  void setWeaponLaserSocketWorld(const glm::vec3& emitterWorld, bool valid) {
    weaponLaserSocketWorld_ = emitterWorld;
    hasWeaponLaserSocket_ = valid;
  }
  bool isRangedWeapon() const { return !weapons_[static_cast<size_t>(activeWeapon_)].isMelee; }
  bool isTwoHandedWeapon() const {
    const auto& w = weapons_[static_cast<size_t>(activeWeapon_)];
    return !w.isMelee && w.id != "pistol" && w.id != "pistol_sd";
  }
  float recoilImpulse() const { return recoilImpulse_; }
  float reloadProgress() const {
    const auto& w = weapons_[static_cast<size_t>(activeWeapon_)];
    return (reloadTimer_ > 0.0f && w.reloadTime > 0.01f) ? std::clamp(1.0f - reloadTimer_ / w.reloadTime, 0.0f, 1.0f) : 0.0f;
  }
  bool isDodging() const { return playerDodgeTimer_ > 0.0f; }
  bool placeIronPitBet(int wager);
  bool buyCutmanHeal();
  bool startSpectatorBout(int matchIdx, int pickCorner, int wager, bool quickKoProp, const WorldData& world, AudioEngine* audio);
  void refreshFightCard();
  void reportCrime(CrimeKind kind, const glm::vec3& pos, const WorldData& world, AudioEngine* audio = nullptr);
  void damagePlayer(float amount, const WorldData& world, PlayerController& player, AudioEngine* audio);

  // -------------------------------------------------------------------------
  // Ironworks Athletic Club (City Gym at (-250, 20))
  // -------------------------------------------------------------------------
  static constexpr glm::vec3 kGymOrigin = IronworksPavilion::site;
  static constexpr float kGymProtectedRadius = 34.0f;
  glm::vec3 gymFloorCenter() const { return gymOrigin_; }
  bool isInsideGymProtectedZone(const glm::vec3& pos) const;
  const std::vector<HeavyBagEntity>& heavyBags() const { return heavyBags_; }
  const std::vector<GymStationSpec>& gymStations() const { return gymStations_; }
  const GymWorkoutState& gymWorkout() const { return gymWorkout_; }
  const GymSparringState& gymSparring() const { return gymSparring_; }
  bool startGymStation(int stationIdx, PlayerController& player, AudioEngine* audio);
  void stopGymStation();
  bool triggerGymPowerRep(AudioEngine* audio);
  bool startGymSparring(int tier, PlayerController& player, const WorldData& world, AudioEngine* audio);
  void impulseHeavyBagsNear(const glm::vec3& origin, const glm::vec3& dir, float maxRange, float impulseN, AudioEngine* audio);

  // -------------------------------------------------------------------------
  // GTA V Open-World Sandbox: Car Radio, Parachute, Chopper, Hydrants,
  // Engraved Serials, Mission Letters, CCTV, Sabotage & Ringing Phone Calls
  // -------------------------------------------------------------------------
  RadioStationId radioStation() const { return radioStation_; }
  void setRadioStation(RadioStationId st, AudioEngine* audio = nullptr);
  void cycleRadioStation(AudioEngine* audio = nullptr);
  static const char* radioStationName(RadioStationId st);
  static const char* radioStationGenre(RadioStationId st);
  float radioBannerTimer() const { return radioBannerTimer_; }
  const std::string& radioNowPlaying() const { return radioNowPlaying_; }

  const ParachuteState& parachute() const { return parachute_; }
  bool deployParachute(AudioEngine* audio = nullptr);
  void cutawayParachute();

  const PoliceChopperState& policeChopper() const { return policeChopper_; }
  const std::vector<FireHydrantEntity>& fireHydrants() const { return fireHydrants_; }
  void setWeaponSerialTag(int slotIdx, const std::string& serialTag);

  const CinematicCamState& cinematicCam() const { return cinematicCam_; }
  void startCinematicFlyover(const glm::vec3& fromPos, const glm::vec3& toPos, const glm::vec3& lookTarget, const std::string& header, const std::string& subtitle, float duration = 3.2f);
  const std::vector<CctvCameraNode>& cctvCameras() const { return cctvCameras_; }
  const std::vector<SabotageNode>& sabotageNodes() const { return sabotageNodes_; }
  int cctvDisabledCount() const { return cctvDisabledCount_; }
  int sabotagesCompletedCount() const { return sabotagesCompletedCount_; }

  const IncomingPhoneCall& incomingCall() const { return incomingCall_; }
  void triggerIncomingPhoneCall(const std::string& caller, const std::string& roleTitle, const std::string& subtitleLine, const std::string& voiceMp3, AudioEngine* audio);
  void answerIncomingPhoneCall(AudioEngine* audio);
  void declineIncomingPhoneCall(AudioEngine* audio);

  // -------------------------------------------------------------------------
  // Pillar #5: Multi-Stage Heists, Business Empire, BAWSAQ Market & Micro-Events
  // -------------------------------------------------------------------------
  const std::vector<HeistDef>& heists() const { return heists_; }
  const ActiveHeistState& activeHeist() const { return activeHeist_; }
  bool configureHeistPlan(int heistIdx, HeistApproach approach, int driverTier, int hackerTier, int gunmanTier);
  bool launchHeistStage(int heistIdx, PlayerController& player, const WorldData& world, AudioEngine* audio);
  void abortActiveHeist();
  static const char* heistApproachName(HeistApproach ap);

  const std::vector<BusinessProperty>& businesses() const { return businesses_; }
  bool buyBusinessProperty(int bizIdx, AudioEngine* audio);
  bool upgradeBusinessProperty(int bizIdx, AudioEngine* audio);
  int collectBusinessVault(int bizIdx, AudioEngine* audio);
  int collectAllBusinessVaults(AudioEngine* audio);
  bool startContrabandRun(int bizIdx, PlayerController& player, const WorldData& world, AudioEngine* audio);
  bool contrabandRunActive() const { return contrabandActive_; }
  int contrabandBizIdx() const { return contrabandBizIdx_; }
  glm::vec3 contrabandDropPos() const { return contrabandDropPos_; }
  float contrabandTimer() const { return contrabandTimer_; }

  const std::vector<BawsaqStock>& bawsaqStocks() const { return bawsaqStocks_; }
  bool buyBawsaqShares(int stockIdx, int shares, AudioEngine* audio);
  bool sellBawsaqShares(int stockIdx, int shares, AudioEngine* audio);
  void applyMarketCatalyst(const std::string& ticker, float pctDelta);
  int totalPortfolioValueUsd() const;

  const AmbientMicroEvent& microEvent() const { return microEvent_; }
  bool spawnAmbientMicroEvent(MicroEventKind kind, const glm::vec3& nearPos, const WorldData& world, AudioEngine* audio);
  int microEventsCompleted() const { return microEventsCompleted_; }

private:
  void spawnSparks(const glm::vec3& pos, const glm::vec3& normal, const glm::vec3& color, int count);
  void pushToast(const std::string& msg, float duration = 3.5f);
  void spawnIronPitTier(int tier, const WorldData& world);
  void fireActiveWeapon(PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  int findTakedownNpcIndex(const glm::vec3& playerPos) const;
  int findCarryableCorpseIndex(const glm::vec3& playerPos) const;
  bool trySilentTakedown(PlayerController& player, const WorldData& world, AudioEngine* audio);
  void updateTrafficAndVehicles(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  void updateNpcsAndPolice(float dt, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  void resolveCharacterAndVehicleSeparation(float dt, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  void syncPhysicsColliders(PhysicsWorld& physics) const;
  void updateIronPit(float dt, const GameInputFrame& input, PlayerController& player, const WorldData& world, AudioEngine* audio);
  void updateSpectatorBout(float dt, const WorldData& world, AudioEngine* audio);
  void updateActivitiesAndShops(float dt, const GameInputFrame& input, PlayerController& player, const WorldData& world, AudioEngine* audio);

  std::vector<WeaponSlotState> weapons_;
  int activeWeapon_ = 0; // 0 = Boxing / Unarmed, 1 = Apex P226-SD
  float fireCooldown_ = 0.0f;
  float reloadTimer_ = 0.0f;

  float playerHp_ = 100.0f;
  float playerMaxHp_ = 100.0f;
  float playerArmor_ = 50.0f;
  float playerStamina_ = 100.0f;
  int playerCash_ = 650;
  float playerHitFlash_ = 0.0f;
  float hitmarkerTimer_ = 0.0f;
  bool aiming_ = false;

  // Melee combat & procedural weapon animation state
  int comboStep_ = 0;
  std::string playerAttackClip_;
  float playerAttackTimer_ = 0.0f;
  bool playerAttackHitDone_ = false;
  float playerDodgeTimer_ = 0.0f;
  float playerHitAnimTimer_ = 0.0f;
  float takedownCooldown_ = 0.0f;
  bool takedownReady_ = false;
  int stealthKills_ = 0;
  bool inClinch_ = false;
  float clinchTimer_ = 0.0f;
  float recoilImpulse_ = 0.0f;
  float animClock_ = 0.0f;
  float playerLocomotionClock_ = 0.0f;

  // Vehicle driving state, traffic signals & garage ownership
  std::vector<VehicleEntity> vehicles_;
  std::vector<SignalIntersection> signalNodes_;
  std::vector<StreetSignalNode> signalGeo_;
  glm::vec3 hudPlayerPos_{0.0f};
  std::array<bool, kVehicleModelCount> ownedVehicles_{};
  int activePersonalVehicleId_ = -1;
  int selectedPaintIdx_ = 2;
  int driveCamMode_ = 0; // 0 = chase near, 1 = chase far, 2 = hood/bonnet cam
  bool firstPersonMode_ = false;
  float adsBlend_ = 0.0f;
  bool gunsmithOpen_ = false;
  int gunsmithSlot_ = 2; // defaults to Vanguard M4A1-S
  float gunsmithYaw_ = 1.18f;
  float gunsmithPitch_ = 0.16f;
  float gunsmithZoom_ = 0.62f;
  bool gunsmithAutoRotate_ = false;
  int gunsmithPreset_ = 0;
  glm::vec3 gunsmithTargetOffset_{0.0f, 0.05f, 0.14f};
  int activeVehicleIdx_ = -1;
  float sirenCooldown_ = 0.0f;

  // NPCs, Police, Contracts
  std::vector<NpcEntity> npcs_;
  int nextNpcId_ = 1;
  int nextVehicleId_ = 1;

  int wantedStars_ = 0;
  float wantedHeat_ = 0.0f;
  float wantedEvadeTimer_ = 0.0f;
  float policeSpawnCooldown_ = 0.0f;

  IronPitState ironPit_;
  std::vector<IronPitFighterDef> pitRoster_;
  std::vector<IronPitCardMatch> pitCard_;
  SpectatorBoutState spectatorBout_;
  std::vector<ContractDef> contracts_;
  int activeContractIdx_ = -1;
  bool contractSeenByWitness_ = false;

  std::vector<StreetRaceDef> races_;
  int activeRaceIdx_ = -1;
  int raceCheckpointIdx_ = 0;
  float raceElapsed_ = 0.0f;
  int racePlace_ = 1;

  std::vector<StuntJumpDef> stuntJumps_;
  std::vector<ShopDef> shops_;
  std::vector<BulletTracer> tracers_;
  std::vector<SparkParticle> sparks_;
  float muzzleFlashTimer_ = 0.0f;
  glm::vec3 muzzleFlashPos_{0.0f};

  glm::vec3 pinPos_{};
  std::string pinLabel_;
  bool hasWaypoint_ = true;
  glm::vec3 waypointPos_{722.0f, 2.8f, 115.0f};
  std::string waypointLabel_ = "Iron Pit Arena";

  float timeOfDayHours_ = 14.5f; // 2:30 PM sunny afternoon
  bool autoAdvanceTime_ = true;
  WeatherPreset weatherPreset_ = WeatherPreset::Clear;
  float rainIntensity_ = 0.0f;
  float wetness_ = 0.0f;
  float snowIntensity_ = 0.0f;
  float snowCover_ = 0.0f;
  float lightningFlash_ = 0.0f;
  float thunderCooldown_ = 6.0f;
  int reloadFoleyStage_ = 0;
  int prevAudioGear_ = 1;
  bool prevBlinkerTickPhase_ = false;
  float cockpitLookYawRad_ = 0.0f;
  float cockpitLookPitchRad_ = 0.0f;
  float cockpitLookIdleTimer_ = 0.0f;
  glm::vec3 lastCamFocus_{0.0f};

  std::string contextPrompt_;
  std::string toastText_;
  float toastTimer_ = 0.0f;
  PlayerSuitPreset playerSuit_ = PlayerSuitPreset::VanguardObsidian;
  int carriedNpcId_ = -1;
  int bodiesDisposedCount_ = 0;
  int oceanDisposalsCount_ = 0;
  int totalHeadshots_ = 0;
  int shotsFired_ = 0;
  int shotsHit_ = 0;
  bool lastHitHeadshot_ = false;
  bool hasAimLaserDot_ = false;
  bool hasWeaponLaserSocket_ = false;
  glm::vec3 weaponLaserSocketWorld_{0.0f};
  glm::vec3 aimLaserStart_{0.0f};
  glm::vec3 aimLaserEnd_{0.0f};
  float meleeCombatStanceTimer_ = 0.0f;
  float ambientStreamTimer_ = 0.0f;

  void streamActiveNeighborhoodPopulation(float dt, const PlayerController& player, const PhysicsWorld& physics, const WorldData& world);
  std::string commsSpeaker_;
  std::string commsSubtitle_;
  float commsTimer_ = 0.0f;
  float commsCooldown_ = 0.0f;

  std::string streetBarkSpeaker_;
  std::string streetBarkText_;
  float streetBarkTimer_ = 0.0f;
  NpcVoiceTone streetBarkTone_ = NpcVoiceTone::CalmChat;
  float globalAmbientBarkCooldown_ = 0.0f;
  float playerHornPulseTimer_ = 0.0f;
  float playerCrashPulseTimer_ = 0.0f;
  glm::vec3 playerCrashPulsePos_{0.0f};

  // Milestone 4: Campaign, Surveillance, Currencies, Tech Upgrades & BodyStats
  void initCampaignAndProgression(const WorldData& world);
  void updateCampaignAndSurveillance(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  void updateAllyAndBossCombat(float dt, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  bool damageMissionDestroyablesOnRay(const glm::vec3& rayOrig, const glm::vec3& rayDir, float maxDist, float dmg, AudioEngine* audio);
  void appendCampaignMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const;
  void appendCampaignLights(float elapsedSec, std::vector<DynamicPointLight>& out) const;
  void recomputePlayerDerivedStats();

  void recordBankEntry(int amountUsd, const std::string& description);

  std::vector<StoryChapterInfo> storyChapters_;
  int storyStep_ = 1; // Ch 00 & Ch 01 unlocked at start; advances to 9
  ActiveCampaignMission activeMission_;
  ActiveSurveillanceState activeSurveillance_;
  MissionDebriefReport lastDebrief_;
  EpilogueChoice epilogueChoice_ = EpilogueChoice::None;
  DifficultyMode difficulty_ = DifficultyMode::Operative;
  std::vector<TechUpgradeDef> techUpgrades_;
  std::array<int, 8> upgradeLevels_{};
  std::array<float, kBodyStatCount> bodyStats_{12.0f, 15.0f, 12.0f, 10.0f, 12.0f, 15.0f, 14.0f, 10.0f};
  std::array<float, kBodyStatCount> bodyStatsXp_{};
  std::array<bool, kPlayerSuitCount> ownedSuits_{true, false, false, false, false, true, false, false};
  bool wardrobeOpen_ = false;
  float wardrobeYaw_ = 0.35f;
  float wardrobePitch_ = 0.08f;
  float wardrobeZoom_ = 2.82f;
  std::vector<BankTransaction> bankLedger_;
  std::vector<PhoneSmsItem> phoneMessages_;
  uint32_t rng_ = 0x9E3779B9u;

  // Milestone 5: Living World Systems (GameSessionWorld.cpp)
  void initLivingWorld(const WorldData& world);
  void updateLivingWorld(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  bool damageExplosivePropsOnRay(const glm::vec3& rayOrig, const glm::vec3& rayDir, float maxDist, float dmg, const WorldData& world, PlayerController* player, PhysicsWorld* physics, AudioEngine* audio);
  void appendLivingWorldMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const;
  void appendLivingWorldLights(float elapsedSec, std::vector<DynamicPointLight>& out) const;

  std::vector<ApartmentDef> apartments_;
  int activeApartmentIdx_ = -1;
  std::vector<CollectiblePickup> collectibles_;
  int stashesFound_ = 0;
  int totalStashes_ = 15;
  int dropSeq_ = 1;
  std::vector<ExplosivePropEntity> explosiveProps_;
  std::vector<SpeedTrapSpec> speedTraps_;
  ActiveRandomEvent activeRandomEvent_;
  float randomEventCooldown_ = 28.0f;
  int randomEventsResolved_ = 0;
  std::vector<WildlifeEntity> wildlife_;
  std::vector<BirdFlockMember> birdFlocks_;
  float worldAnimClock_ = 0.0f;
  glm::vec3 gunsmithCachedAnchor_{0.0f, 318.0f, 0.0f};
  float baseFovDeg_ = 75.0f;
  PhysicsWorld* physics_ = nullptr;
  VfxSystem vfx_;
  bool playerDead_ = false;
  float playerDeathTimer_ = 0.0f;
  float respawnFadeTimer_ = 0.0f;
  bool diedDuringMission_ = false;
  int diedChapter_ = -1;
  std::string deathCause_ = "CRITICAL BALLISTIC TRAUMA";

  // Browser-Parity Studio Modals, Tactical Controls & Road GPS Cache
  CarPaintFinish selectedPaintFinish_ = CarPaintFinish::Metallic;
  bool garageOpen_ = false;
  float garageYaw_ = 0.68f;
  float garagePitch_ = 0.22f;
  float garageZoom_ = 6.2f;
  bool garageAutoRotate_ = true;

  bool bookieOpen_ = false;
  int lastHolsteredWeapon_ = 1;
  int leanSide_ = 0;
  float leanAmount_ = 0.0f;
  bool leftTurnSignal_ = false;
  bool rightTurnSignal_ = false;
  bool binocularsOpen_ = false;
  float binocularsZoom_ = 3.0f;
  bool showcaseOrbitOpen_ = false;
  float showcaseYaw_ = 0.55f;
  float showcasePitch_ = 0.16f;
  float showcaseZoom_ = 3.8f;

  mutable glm::vec3 routedFrom_{}, routedTo_{};
  mutable const WorldData* routedWorld_ = nullptr;
  mutable bool routedDirect_ = false;
  mutable GpsRoute cachedRoute_;

  // Ironworks Athletic Club (GameSessionGym.cpp)
  void initIronworksGym(const WorldData& world);
  void updateIronworksGym(float dt, const GameInputFrame& input, PlayerController& player, const WorldData& world, AudioEngine* audio);
  bool damageHeavyBagsOnRay(const glm::vec3& rayOrig, const glm::vec3& rayDir, float maxDist, float dmg, AudioEngine* audio);
  void appendGymMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const;
  void appendGymLights(float elapsedSec, std::vector<DynamicPointLight>& out) const;
  void appendGymGlbProps(float elapsedSec, std::vector<DynamicGlbPropInstance>& out) const;

  glm::vec3 gymOrigin_{-250.0f, 1.0f, 20.0f};
  std::vector<HeavyBagEntity> heavyBags_;
  std::vector<GymStationSpec> gymStations_;
  GymWorkoutState gymWorkout_;
  GymSparringState gymSparring_;
  std::vector<int> gymMemberNpcIds_;

  // Open-World GTA V Sandbox (GameSessionSandbox.cpp)
  void initOpenWorldSandbox(const WorldData& world);
  void updateOpenWorldSandbox(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  bool damageSandboxTargetsOnRay(const glm::vec3& rayOrig, const glm::vec3& rayDir, float maxDist, float dmg, const WorldData& world, PlayerController* player, AudioEngine* audio);
  void appendSandboxMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const;
  void appendSandboxLights(float elapsedSec, std::vector<DynamicPointLight>& out) const;
  void appendSandboxGlbProps(float elapsedSec, std::vector<DynamicGlbPropInstance>& out) const;

  RadioStationId radioStation_ = RadioStationId::WestgateFm;
  float radioBannerTimer_ = 0.0f;
  float radioBulletinCooldown_ = 22.0f;
  std::string radioNowPlaying_ = "NIGHT DRIVE OVER DEL SOL";
  ParachuteState parachute_;
  PoliceChopperState policeChopper_;
  std::vector<FireHydrantEntity> fireHydrants_;
  CinematicCamState cinematicCam_;
  std::vector<CctvCameraNode> cctvCameras_;
  std::vector<SabotageNode> sabotageNodes_;
  int cctvDisabledCount_ = 0;
  int sabotagesCompletedCount_ = 0;
  IncomingPhoneCall incomingCall_;
  float missionHaloCooldown_ = 0.0f;
  int lastAutoPromptChapter_ = -1;

  // Pillar #5: Multi-Stage Heists, Business Empire, BAWSAQ & Micro-Events (GameSessionEmpire.cpp)
  void initEmpireAndHeists(const WorldData& world);
  void updateEmpireAndHeists(float dt, const GameInputFrame& input, PlayerController& player, PhysicsWorld& physics, const WorldData& world, AudioEngine* audio);
  void appendEmpireMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const;
  void appendEmpireLights(float elapsedSec, std::vector<DynamicPointLight>& out) const;
  void appendEmpireGlbProps(float elapsedSec, std::vector<DynamicGlbPropInstance>& out) const;

  std::vector<HeistDef> heists_;
  ActiveHeistState activeHeist_;
  std::vector<BusinessProperty> businesses_;
  float businessIncomeAccumSec_ = 0.0f;
  bool contrabandActive_ = false;
  int contrabandBizIdx_ = -1;
  int contrabandVehicleId_ = -1;
  glm::vec3 contrabandDropPos_{0.0f};
  float contrabandTimer_ = 0.0f;
  std::vector<BawsaqStock> bawsaqStocks_;
  float stockTickAccumSec_ = 0.0f;
  AmbientMicroEvent microEvent_;
  float microEventCooldown_ = 34.0f;
  int microEventsCompleted_ = 0;
};

} // namespace westgate
