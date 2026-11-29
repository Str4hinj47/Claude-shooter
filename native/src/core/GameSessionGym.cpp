#include "westgate/GameSession.hpp"
#include "westgate/AudioEngine.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace westgate {

bool GameSession::isInsideGymProtectedZone(const glm::vec3& pos) const {
  const float dx = pos.x - gymOrigin_.x;
  const float dz = pos.z - gymOrigin_.z;
  return (dx * dx + dz * dz) <= (kGymProtectedRadius * kGymProtectedRadius);
}

void GameSession::initIronworksGym(const WorldData& world) {
  const float gy = std::max(0.25f, world.heightfield.sampleHeight(kGymOrigin.x, kGymOrigin.z));
  gymOrigin_ = glm::vec3(kGymOrigin.x, gy, kGymOrigin.z);

  // 4 Spring-Pendulum Heavy Punching Bags suspended from a 3.35m overhead steel rig I-beam
  heavyBags_.clear();
  for (int i = 0; i < 4; ++i) {
    HeavyBagEntity bag{};
    const float bx = gymOrigin_.x - 8.4f + static_cast<float>(i) * 2.55f;
    const float bz = gymOrigin_.z - 8.2f;
    bag.ceilingPivot = glm::vec3(bx, gy + 3.22f, bz);
    bag.bagLengthM = 1.92f;
    // Slight ambient micro-sway so bags look alive on arrival
    bag.thetaX = 0.015f * static_cast<float>((i % 2 == 0) ? 1 : -1);
    heavyBags_.push_back(bag);
  }

  // 6 Interactive Stat-Training Stations covering all 8 BodyStats
  gymStations_ = {
    {GymStationKind::DumbbellRack,  "Pro Dumbbell Curl & Press Rack",  gymOrigin_ + glm::vec3(-10.5f, 0.0f,  2.4f),  1.5708f, BodyStatKind::Strength,     BodyStatKind::Toughness},
    {GymStationKind::PowerRack,     "REP PR-5000 Olympic Squat Cage",  gymOrigin_ + glm::vec3( -5.2f, 0.0f,  8.8f),  3.1416f, BodyStatKind::Strength,     BodyStatKind::Stamina},
    {GymStationKind::Treadmill,     "Slat-Belt Sprint Treadmill",      gymOrigin_ + glm::vec3(  3.2f, 0.0f, -8.4f),  0.0f,    BodyStatKind::Speed,        BodyStatKind::Stamina},
    {GymStationKind::Rower,         "Concept Ergometer Rower",         gymOrigin_ + glm::vec3(  8.6f, 0.0f, -8.2f),  0.0f,    BodyStatKind::Lung,         BodyStatKind::Toughness},
    {GymStationKind::AgilityLadder, "Pro Footwork Agility Ladder",     gymOrigin_ + glm::vec3( -0.8f, 0.0f,  1.2f),  0.0f,    BodyStatKind::Agility,      BodyStatKind::Stealth},
    {GymStationKind::ReflexBoard,   "BlazePod LED Reflex Strike Wall", gymOrigin_ + glm::vec3( 11.2f, 0.0f,  1.8f), -1.5708f, BodyStatKind::Marksmanship, BodyStatKind::Agility},
  };

  gymWorkout_ = GymWorkoutState{};
  gymSparring_ = GymSparringState{};
  gymMemberNpcIds_.clear();

  // Spawn 6 Unarmed Athletic Gym Member NPCs actively working out inside Ironworks
  struct MemberSpot {
    glm::vec3 offset;
    float yaw;
    const char* clip;
    uint8_t variant;
  };
  constexpr MemberSpot kMembers[6] = {
    {{-8.4f + 2.55f * 3.0f, 0.0f, -6.9f}, 3.1416f, "jab",        1}, // Hitting bag #4
    {{-9.4f,                0.0f,  4.8f}, 1.5708f, "Idle",       2}, // Curling dumbbells
    {{-2.2f,                0.0f,  8.5f}, 3.1416f, "Idle",       3}, // Spotting bench/rack
    {{ 5.6f,                0.0f, -8.4f}, 0.0f,    "Run",        1}, // Running treadmill #2
    {{ 8.4f,                0.0f,  6.2f}, -0.78f,  "fight_idle", 2}, // Shadowboxing near ring
    {{ 5.2f,                0.0f,  9.2f},  2.35f,  "fight_idle", 3}, // Ring corner trainer
  };
  for (int i = 0; i < 6; ++i) {
    NpcEntity m{};
    m.id = nextNpcId_++;
    m.kind = NpcModelKind::Sports;
    m.variantIdx = kMembers[i].variant;
    m.pos = gymOrigin_ + kMembers[i].offset;
    m.yawRad = kMembers[i].yaw;
    m.homePos = m.pos;
    m.hp = 120.0f;
    m.maxHp = 120.0f;
    m.animClip = kMembers[i].clip;
    m.displayName = "Ironworks Athlete";
    m.role = EnemyRole::Civilian;
    m.roadIdx = static_cast<size_t>(-1);
    m.walkSpeed = 0.0f;
    gymMemberNpcIds_.push_back(m.id);
    npcs_.push_back(m);
  }
}

void GameSession::impulseHeavyBagsNear(
  const glm::vec3& origin,
  const glm::vec3& dir,
  float maxRange,
  float impulseN,
  AudioEngine* audio
) {
  const glm::vec2 dirXZ = glm::length(glm::vec2(dir.x, dir.z)) > 1e-4f
    ? glm::normalize(glm::vec2(dir.x, dir.z))
    : glm::vec2(0.0f, 1.0f);

  for (auto& bag : heavyBags_) {
    const glm::vec3 bagCenter = bag.ceilingPivot + glm::vec3(
      std::sin(bag.thetaX) * bag.bagLengthM * 0.68f,
      -std::cos(bag.thetaX) * std::cos(bag.thetaZ) * bag.bagLengthM * 0.68f,
      std::sin(bag.thetaZ) * bag.bagLengthM * 0.68f
    );
    const float d = glm::distance(origin, bagCenter);
    if (d > maxRange) continue;

    // Convert impulse [N*s scaled] into angular velocity delta around ceiling swivel
    const float angGain = std::clamp(impulseN / 290.0f, 0.35f, 3.6f);
    bag.omegaX = std::clamp(bag.omegaX + dirXZ.x * angGain, -5.8f, 5.8f);
    bag.omegaZ = std::clamp(bag.omegaZ + dirXZ.y * angGain, -5.8f, 5.8f);
    bag.hitCombo = (bag.comboTimer > 0.0f) ? (bag.hitCombo + 1) : 1;
    bag.comboTimer = 2.6f;
    bag.lastHitForceN = impulseN * (1.0f + 0.04f * std::min(10, bag.hitCombo));
    bag.hitFlash = 1.0f;
    hitmarkerTimer_ = std::max(hitmarkerTimer_, 0.12f);

    addBodyStatXp(BodyStatKind::Strength, 2.8f);
    addBodyStatXp(BodyStatKind::Stamina, 1.8f);
    if (audio) audio->playHeavyBagHit(bagCenter, std::clamp(impulseN / 420.0f, 0.45f, 1.3f));
    spawnSparks(bagCenter, -glm::vec3(dirXZ.x, -0.25f, dirXZ.y), {0.95f, 0.86f, 0.72f}, 3);
  }
}

bool GameSession::damageHeavyBagsOnRay(
  const glm::vec3& rayOrig,
  const glm::vec3& rayDir,
  float maxDist,
  float dmg,
  AudioEngine* audio
) {
  bool hitAny = false;
  for (auto& bag : heavyBags_) {
    const glm::quat qSwing =
      glm::angleAxis(bag.thetaZ, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(-bag.thetaX, glm::vec3(0.0f, 0.0f, 1.0f));
    // Full swinging leather bag cylinder from top collar (0.34m below swivel) to bottom seam (1.88m below swivel)
    const glm::vec3 segTop = bag.ceilingPivot - (qSwing * glm::vec3(0.0f, 0.34f, 0.0f));
    const glm::vec3 segBot = bag.ceilingPivot - (qSwing * glm::vec3(0.0f, bag.bagLengthM - 0.08f, 0.0f));
    const glm::vec3 bagBody = 0.5f * (segTop + segBot);

    const glm::vec3 ba = segBot - segTop;
    const glm::vec3 oa = rayOrig - segTop;
    const float baba = glm::dot(ba, ba);
    const float bard = glm::dot(ba, rayDir);
    const float baoa = glm::dot(ba, oa);
    const float rdoa = glm::dot(rayDir, oa);
    const float oaoa = glm::dot(oa, oa);
    constexpr float kBagR = 0.30f;
    const float A = baba - bard * bard;
    const float B = baba * rdoa - baoa * bard;
    const float C = baba * oaoa - baoa * baoa - kBagR * kBagR * baba;
    float t = -1.0f;
    if (std::abs(A) > 1e-6f) {
      const float h = B * B - A * C;
      if (h >= 0.0f) {
        const float tc = (-B - std::sqrt(h)) / A;
        const float y = baoa + tc * bard;
        if (y >= 0.0f && y <= baba && tc > 0.0f) t = tc;
      }
    }
    if (t < 0.0f) {
      for (const glm::vec3& cap : {segTop, segBot}) {
        const glm::vec3 oc = rayOrig - cap;
        const float b = glm::dot(oc, rayDir);
        const float c = glm::dot(oc, oc) - kBagR * kBagR;
        const float disc = b * b - c;
        if (disc >= 0.0f) {
          const float ts = -b - std::sqrt(disc);
          if (ts > 0.0f && (t < 0.0f || ts < t)) t = ts;
        }
      }
    }
    if (t > 0.25f && t < maxDist) {
      const float imp = 240.0f + dmg * 6.5f;
      bag.omegaX = std::clamp(bag.omegaX + rayDir.x * (imp / 280.0f), -6.0f, 6.0f);
      bag.omegaZ = std::clamp(bag.omegaZ + rayDir.z * (imp / 280.0f), -6.0f, 6.0f);
      bag.lastHitForceN = imp;
      bag.hitFlash = 1.0f;
      bag.comboTimer = 2.2f;
      bag.hitCombo++;
      if (audio) audio->playHeavyBagHit(bagBody, 0.95f);
      hitAny = true;
    }
  }
  return hitAny;
}

bool GameSession::startGymStation(int stationIdx, PlayerController& player, AudioEngine* audio) {
  if (stationIdx < 0 || stationIdx >= static_cast<int>(gymStations_.size()) || inVehicle()) return false;
  const auto& st = gymStations_[static_cast<size_t>(stationIdx)];
  gymWorkout_ = GymWorkoutState{};
  gymWorkout_.active = true;
  gymWorkout_.stationIdx = stationIdx;
  gymWorkout_.kind = st.kind;
  gymWorkout_.cursor01 = 0.12f;
  gymWorkout_.cursorDir = 1.0f;
  gymWorkout_.sweetCenter01 = 0.54f;
  gymWorkout_.sweetHalfWidth = 0.115f;

  // Snap Julian Voss cleanly onto the workout station pad/machine
  glm::vec3 standPos = st.pos;
  if (st.kind == GymStationKind::DumbbellRack) {
    standPos += glm::vec3(1.15f, 0.0f, 0.0f);
  } else if (st.kind == GymStationKind::ReflexBoard) {
    standPos += glm::vec3(-1.05f, 0.0f, 0.0f);
  } else if (st.kind == GymStationKind::PowerRack) {
    standPos += glm::vec3(0.0f, 0.0f, 0.25f);
  }
  player.teleport(standPos + glm::vec3(0.0f, 0.95f, 0.0f), glm::degrees(st.yawRad));
  activeWeapon_ = 0; // Unarmed athletic grip
  if (audio) audio->playUiClick();
  pushToast("TRAINING: " + st.name + " - Hit [SPACE] or [LMB] in the GOLD SWEET SPOT!", 3.8f);
  return true;
}

void GameSession::stopGymStation() {
  gymWorkout_.active = false;
  gymWorkout_.stationIdx = -1;
}

bool GameSession::triggerGymPowerRep(AudioEngine* audio) {
  if (!gymWorkout_.active || gymWorkout_.stationIdx < 0 ||
      gymWorkout_.stationIdx >= static_cast<int>(gymStations_.size())) {
    return false;
  }
  const auto& st = gymStations_[static_cast<size_t>(gymWorkout_.stationIdx)];
  const float distFromSweet = std::abs(gymWorkout_.cursor01 - gymWorkout_.sweetCenter01);
  const bool sweet = (distFromSweet <= gymWorkout_.sweetHalfWidth);

  gymWorkout_.repsCompleted++;
  gymWorkout_.lastWasSweet = sweet;
  gymWorkout_.feedbackTimer = 0.85f;
  gymWorkout_.repAnimProgress = 1.0f;

  if (sweet) {
    gymWorkout_.sweetStreak++;
    // Shift sweet spot slightly each rep to keep timing engaging
    gymWorkout_.sweetCenter01 = 0.34f + std::fmod(static_cast<float>(gymWorkout_.repsCompleted) * 0.19f, 0.42f);
    const float streakMul = 1.0f + 0.12f * std::min(6, gymWorkout_.sweetStreak);
    addBodyStatXp(st.primaryStat, 14.0f * streakMul);
    addBodyStatXp(st.secondaryStat, 8.5f * streakMul);
    if (audio) audio->playPowerRepChime(true);
    pushToast(
      std::string("POWER REP! x") + std::to_string(gymWorkout_.sweetStreak) + " +" +
      bodyStatShort(st.primaryStat) + " / +" + bodyStatShort(st.secondaryStat),
      1.8f
    );
  } else {
    gymWorkout_.sweetStreak = 0;
    addBodyStatXp(st.primaryStat, 5.5f);
    addBodyStatXp(st.secondaryStat, 3.2f);
    if (audio) audio->playPowerRepChime(false);
  }
  return sweet;
}

bool GameSession::startGymSparring(int tier, PlayerController& player, const WorldData& /*world*/, AudioEngine* audio) {
  if (inVehicle()) return false;
  stopGymStation();
  const int clampedTier = std::clamp(tier, 1, 3);
  static const char* kSparNames[3] = {
    "\"Southpaw\" Danny Vega",
    "Marcus \"Anvil\" Cole",
    "Viktor \"Ironworks\" Drago",
  };
  static constexpr int kPurse[3] = {150, 500, 1500};
  static constexpr float kHp[3]  = {115.0f, 165.0f, 235.0f};

  // Remove any previous sparring opponent
  if (gymSparring_.opponentNpcId > 0) {
    npcs_.erase(
      std::remove_if(npcs_.begin(), npcs_.end(), [&](const NpcEntity& n) { return n.id == gymSparring_.opponentNpcId; }),
      npcs_.end()
    );
  }

  const glm::vec3 ringCenter = gymOrigin_ + glm::vec3(7.4f, 0.72f, 7.6f);
  NpcEntity opp{};
  opp.id = nextNpcId_++;
  opp.kind = NpcModelKind::Sports;
  opp.variantIdx = static_cast<uint8_t>(clampedTier);
  opp.pos = ringCenter + glm::vec3(1.25f, 0.0f, 1.25f);
  opp.homePos = opp.pos;
  opp.yawRad = -2.356f;
  opp.hp = kHp[clampedTier - 1];
  opp.maxHp = opp.hp;
  opp.animClip = "fight_idle";
  opp.displayName = kSparNames[clampedTier - 1];
  opp.role = EnemyRole::Boss;
  opp.roadIdx = static_cast<size_t>(-1);
  opp.heightScale = 1.0f + 0.03f * static_cast<float>(clampedTier - 1);
  npcs_.push_back(opp);

  gymSparring_.active = true;
  gymSparring_.tier = clampedTier;
  gymSparring_.opponentNpcId = opp.id;
  gymSparring_.opponentName = opp.displayName;
  gymSparring_.rewardUsd = kPurse[clampedTier - 1];
  gymSparring_.roundTimer = 90.0f;

  activeWeapon_ = 0; // Fists-only sanctioned bout
  meleeCombatStanceTimer_ = 8.0f;
  playerHp_ = playerMaxHp_;
  playerStamina_ = 100.0f;
  player.teleport(ringCenter + glm::vec3(-1.25f, 0.95f, -1.25f), 45.0f);
  if (audio) audio->playPitBell(false);
  pushToast("SPARRING BOUT (TIER " + std::to_string(clampedTier) + "): " + opp.displayName + " - Fists Only!", 4.0f);
  return true;
}

void GameSession::updateIronworksGym(
  float dt,
  const GameInputFrame& input,
  PlayerController& player,
  const WorldData& world,
  AudioEngine* audio
) {
  const float clampedDt = std::min(dt, 0.05f);
  const glm::vec3 pPos = player.position();

  // 1. Integrate 2D Spring-Pendulum Physics on all 4 Heavy Punching Bags
  constexpr float kGravity = 9.81f;
  for (size_t bi = 0; bi < heavyBags_.size(); ++bi) {
    auto& bag = heavyBags_[bi];
    bag.hitFlash = std::max(0.0f, bag.hitFlash - clampedDt * 4.2f);
    if (bag.comboTimer > 0.0f) {
      bag.comboTimer = std::max(0.0f, bag.comboTimer - clampedDt);
      if (bag.comboTimer <= 0.0f) bag.hitCombo = 0;
    }

    // Periodic gym-member punch on Bag #4 when player isn't right next to it
    if (bi == 3 && glm::distance(pPos, bag.ceilingPivot) > 3.5f && std::fmod(animClock_ + 0.3f, 1.65f) < clampedDt) {
      bag.omegaZ -= 0.95f;
    }

    const float effLen = std::max(0.8f, bag.bagLengthM * 0.72f);
    const float alphaX = -(kGravity / effLen) * std::sin(bag.thetaX) - 1.55f * bag.omegaX;
    const float alphaZ = -(kGravity / effLen) * std::sin(bag.thetaZ) - 1.55f * bag.omegaZ;
    bag.omegaX += alphaX * clampedDt;
    bag.omegaZ += alphaZ * clampedDt;
    bag.thetaX = std::clamp(bag.thetaX + bag.omegaX * clampedDt, -1.08f, 1.08f);
    bag.thetaZ = std::clamp(bag.thetaZ + bag.omegaZ * clampedDt, -1.08f, 1.08f);

    // Player body-bump collision against hanging heavy bag cylinder
    const glm::vec3 bagMid = bag.ceilingPivot + glm::vec3(
      std::sin(bag.thetaX) * bag.bagLengthM * 0.65f,
      -bag.bagLengthM * 0.65f,
      std::sin(bag.thetaZ) * bag.bagLengthM * 0.65f
    );
    const glm::vec2 toBagXZ(bagMid.x - pPos.x, bagMid.z - pPos.z);
    const float distXZ = glm::length(toBagXZ);
    if (!inVehicle() && distXZ < 0.68f && distXZ > 1e-4f && std::abs(pPos.y + 1.0f - bagMid.y) < 1.35f) {
      const glm::vec2 pushDir = toBagXZ / distXZ;
      const float bumpSpeed = std::max(1.2f, player.speed());
      bag.omegaX = std::clamp(bag.omegaX + pushDir.x * bumpSpeed * 0.32f, -4.5f, 4.5f);
      bag.omegaZ = std::clamp(bag.omegaZ + pushDir.y * bumpSpeed * 0.32f, -4.5f, 4.5f);
    }
  }

  // Keep unarmed gym members animated inside the club
  for (int mId : gymMemberNpcIds_) {
    for (auto& n : npcs_) {
      if (n.id != mId || !n.alive) continue;
      n.fleeing = false;
      n.animTime += clampedDt;
    }
  }

  // 2. Active Power-Rep Workout Minigame
  if (gymWorkout_.active) {
    // Freeze horizontal wander while on machine; press [G] (interact) to step off
    if (input.interactPressed || inVehicle()) {
      stopGymStation();
      pushToast("Finished workout set.", 2.0f);
      return;
    }
    const float oscSpeed = 0.92f + 0.07f * std::min(8, gymWorkout_.sweetStreak);
    gymWorkout_.cursor01 += gymWorkout_.cursorDir * oscSpeed * clampedDt;
    if (gymWorkout_.cursor01 >= 1.0f) {
      gymWorkout_.cursor01 = 1.0f;
      gymWorkout_.cursorDir = -1.0f;
    } else if (gymWorkout_.cursor01 <= 0.0f) {
      gymWorkout_.cursor01 = 0.0f;
      gymWorkout_.cursorDir = 1.0f;
    }
    gymWorkout_.repAnimProgress = std::max(0.0f, gymWorkout_.repAnimProgress - clampedDt * 1.9f);
    gymWorkout_.feedbackTimer = std::max(0.0f, gymWorkout_.feedbackTimer - clampedDt);

    if (input.powerRepPressed || input.firePressed) {
      triggerGymPowerRep(audio);
    }
    contextPrompt_ = "[SPACE / LMB] Power Rep (Hit Gold Zone!)  |  [G] Step Off Station";
    return;
  }

  // 3. Active Non-Lethal Sparring Ring Bout
  if (gymSparring_.active) {
    gymSparring_.roundTimer -= clampedDt;
    NpcEntity* opp = nullptr;
    for (auto& n : npcs_) {
      if (n.id == gymSparring_.opponentNpcId) {
        opp = &n;
        break;
      }
    }
    if (!opp || !opp->alive || opp->hp <= 0.0f) {
      if (opp) {
        opp->alive = false;
        opp->animClip = "knockdown";
      }
      const int reward = gymSparring_.rewardUsd;
      gymSparring_.active = false;
      gymSparring_.boutsWon++;
      grantCash(reward, "Ironworks Sparring Purse");
      addBodyStatXp(BodyStatKind::Strength, 22.0f);
      addBodyStatXp(BodyStatKind::Toughness, 18.0f);
      addBodyStatXp(BodyStatKind::Agility, 12.0f);
      if (audio) {
        audio->playPitBell(true);
        audio->playCrowdCheer(0.85f);
      }
      pushToast("SPARRING TKO VICTORY! +$" + std::to_string(reward) + " & +STR/TGH XP!", 4.2f);
    } else if (gymSparring_.roundTimer <= 0.0f || glm::distance(pPos, gymOrigin_ + glm::vec3(7.4f, 0.72f, 7.6f)) > 6.5f) {
      gymSparring_.active = false;
      opp->alive = false;
      if (audio) audio->playPitBell(true);
      pushToast("Sparring bout ended.", 2.5f);
    } else {
      // Sparring AI footwork + non-lethal punches inside the 5.8m boxing ring
      const glm::vec3 ringCenter = gymOrigin_ + glm::vec3(7.4f, 0.72f, 7.6f);
      const glm::vec3 toP = pPos - opp->pos;
      const float distXZ = glm::length(glm::vec2(toP.x, toP.z));
      if (distXZ > 0.05f) opp->yawRad = std::atan2(toP.x, toP.z);
      if (distXZ > 1.75f) {
        const glm::vec3 stepDir = glm::normalize(glm::vec3(toP.x, 0.0f, toP.z));
        opp->pos += stepDir * (2.2f * clampedDt);
        opp->pos.x = std::clamp(opp->pos.x, ringCenter.x - 2.3f, ringCenter.x + 2.3f);
        opp->pos.z = std::clamp(opp->pos.z, ringCenter.z - 2.3f, ringCenter.z + 2.3f);
        opp->pos.y = ringCenter.y;
        opp->animClip = "fight_idle";
      }
      opp->attackCooldown -= clampedDt;
      if (opp->attackCooldown <= 0.0f && distXZ < 2.25f) {
        opp->attackCooldown = std::max(0.75f, 1.55f - 0.22f * static_cast<float>(gymSparring_.tier));
        opp->animClip = (gymSparring_.tier >= 3 && (opp->id % 2 == 0)) ? "uppercut" : "jab";
        opp->animTime = 0.0f;
        const float rawDmg = 7.0f + 3.5f * static_cast<float>(gymSparring_.tier);
        const float effDmg = input.aimDown ? rawDmg * 0.25f : rawDmg;
        // Non-lethal sparring cap: never drops Julian below 12 HP (referee waves off bout instead)
        if (playerHp_ - effDmg <= 12.0f) {
          playerHp_ = 25.0f;
          gymSparring_.active = false;
          opp->alive = false;
          if (audio) audio->playPitBell(true);
          pushToast("Referee stoppage! Train Strength & Toughness and rematch!", 3.6f);
        } else {
          damagePlayer(effDmg, world, player, audio);
        }
      }
    }
  }

  // 4. Proximity Prompts inside Ironworks Athletic Club
  if (!inVehicle() && isInsideGymProtectedZone(pPos)) {
    int bestSt = -1;
    float bestDist = 2.45f;
    for (size_t si = 0; si < gymStations_.size(); ++si) {
      const float d = glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(gymStations_[si].pos.x, gymStations_[si].pos.z));
      if (d < bestDist) {
        bestDist = d;
        bestSt = static_cast<int>(si);
      }
    }
    if (bestSt >= 0) {
      const auto& st = gymStations_[static_cast<size_t>(bestSt)];
      if (contextPrompt_.empty()) {
        contextPrompt_ = std::string("[B] Train ") + st.name + " (+" + bodyStatShort(st.primaryStat) + "/" + bodyStatShort(st.secondaryStat) + ")";
      }
      if (input.actionPressed) {
        startGymStation(bestSt, player, audio);
        return;
      }
    }

    // Boxing Ring Sparring Trigger
    const glm::vec3 ringSteps = gymOrigin_ + glm::vec3(4.6f, 0.0f, 4.8f);
    if (!gymSparring_.active && glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(ringSteps.x, ringSteps.z)) < 3.4f) {
      const int nextTier = (gymSparring_.boutsWon % 3) + 1;
      static constexpr int kPurse[3] = {150, 500, 1500};
      if (contextPrompt_.empty()) {
        contextPrompt_ = "[B] Enter Sparring Ring (Tier " + std::to_string(nextTier) + " - Win $" + std::to_string(kPurse[nextTier - 1]) + ", Non-Lethal)";
      }
      if (input.actionPressed) {
        startGymSparring(nextTier, player, world, audio);
      }
    }
  }
}

void GameSession::appendGymGlbProps(float elapsedSec, std::vector<DynamicGlbPropInstance>& out) const {
  const float gy = gymOrigin_.y;

  // 1. 4 Spring-Pendulum Heavy Punching Bags (top swivel locked cleanly at ceilingPivot!)
  for (const auto& bag : heavyBags_) {
    const glm::quat qSwing =
      glm::angleAxis(bag.thetaZ, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(-bag.thetaX, glm::vec3(0.0f, 0.0f, 1.0f));

    DynamicGlbPropInstance inst{};
    inst.kind = DynamicGlbPropKind::PunchingBag;
    inst.scale = 1.0f;
    inst.useQuat = true;
    inst.rot = qSwing;
    // Top swivel of punching_bag.glb is at local (0, bagLengthM, 0), so pos = ceilingPivot - qSwing * (0, L, 0)
    inst.pos = bag.ceilingPivot - (qSwing * glm::vec3(0.0f, bag.bagLengthM, 0.0f));
    inst.emissive = bag.hitFlash * 0.45f;
    out.push_back(inst);
  }

  auto pushEquip = [&](DynamicGlbPropKind kind, const glm::vec3& offset, float yaw, float scale = 1.0f) {
    DynamicGlbPropInstance p{};
    p.kind = kind;
    p.pos = gymOrigin_ + offset;
    p.yawRad = yaw;
    p.scale = scale;
    out.push_back(p);
  };

  // 2. Competition Boxing Ring in SE quadrant
  pushEquip(DynamicGlbPropKind::GymBoxingRing,    { 7.4f, 0.0f,  7.6f},  0.0f,    1.0f);

  // 3. Free-Weight Zone (Power Racks, Bench Presses, Dumbbell Racks, Kettlebells, Cable Crossover)
  pushEquip(DynamicGlbPropKind::GymPowerRack,     {-5.2f, 0.0f,  8.8f},  3.1416f, 1.0f);
  pushEquip(DynamicGlbPropKind::GymPowerRack,     {-1.4f, 0.0f,  8.8f},  3.1416f, 1.0f);
  pushEquip(DynamicGlbPropKind::GymBenchPress,    {-9.2f, 0.0f,  8.6f},  3.1416f, 1.0f);
  pushEquip(DynamicGlbPropKind::GymBenchPress,    {-9.2f, 0.0f,  5.4f},  1.5708f, 1.0f);
  pushEquip(DynamicGlbPropKind::GymDumbbellRack,  {-11.2f, 0.0f, 2.4f},  1.5708f, 1.0f);
  pushEquip(DynamicGlbPropKind::GymDumbbellRack,  {-11.2f, 0.0f,-1.4f},  1.5708f, 1.0f);
  pushEquip(DynamicGlbPropKind::GymKettlebellSet, {-11.0f, 0.0f,-4.8f},  1.5708f, 1.0f);
  pushEquip(DynamicGlbPropKind::GymCableTower,    {-4.2f, 0.0f, -2.5f},  0.0f,    1.0f);
  pushEquip(DynamicGlbPropKind::GymBarbellHeavy,  {-5.2f, 0.0f,  5.6f},  0.0f,    1.0f);

  // 4. Cardio & Reflex Zone (3 Slat-Belt Treadmills, 2 Concept Rowers, BlazePod Reflex Wall)
  pushEquip(DynamicGlbPropKind::GymTreadmill,     { 3.2f, 0.0f, -8.4f},  0.0f,    1.0f);
  pushEquip(DynamicGlbPropKind::GymTreadmill,     { 5.6f, 0.0f, -8.4f},  0.0f,    1.0f);
  pushEquip(DynamicGlbPropKind::GymRower,         { 8.6f, 0.0f, -8.2f},  0.0f,    1.0f);
  pushEquip(DynamicGlbPropKind::GymRower,         {10.6f, 0.0f, -8.2f},  0.0f,    1.0f);
  pushEquip(DynamicGlbPropKind::GymReflexStation, {11.6f, 0.0f,  1.8f}, -1.5708f, 1.0f);

  // 5. Active Workout Hand Props (3D Dumbbells / Olympic Barbell moving dynamically during reps!)
  if (gymWorkout_.active && gymWorkout_.stationIdx >= 0 && gymWorkout_.stationIdx < static_cast<int>(gymStations_.size())) {
    const auto& st = gymStations_[static_cast<size_t>(gymWorkout_.stationIdx)];
    const float liftLift = std::sin(gymWorkout_.cursor01 * glm::pi<float>()) * 0.42f;
    if (st.kind == GymStationKind::DumbbellRack) {
      for (const float side : {-0.32f, 0.32f}) {
        DynamicGlbPropInstance db{};
        db.kind = DynamicGlbPropKind::GymDumbbellHand;
        db.pos = glm::vec3(st.pos.x + 1.15f, gy + 0.96f + liftLift, st.pos.z + side);
        db.yawRad = st.yawRad;
        db.scale = 1.0f;
        out.push_back(db);
      }
    } else if (st.kind == GymStationKind::PowerRack) {
      DynamicGlbPropInstance bb{};
      bb.kind = DynamicGlbPropKind::GymBarbellHeavy;
      bb.pos = glm::vec3(st.pos.x, gy + 0.95f + liftLift * 0.85f, st.pos.z + 0.25f);
      bb.yawRad = 0.0f;
      bb.scale = 1.0f;
      out.push_back(bb);
    }
  }
  (void)elapsedSec;
}

void GameSession::appendGymMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const {
  const glm::vec3 o = gymOrigin_;
  const float pulse = 0.5f + 0.5f * std::sin(elapsedSec * 3.2f);

  // Open-air modern industrial Ironworks Athletic Club Pavilion (26m x 24m)
  // Rubberized shock-absorbing gym floor slab
  out.push_back(WorldMarkerBox{o + glm::vec3(0.0f, 0.02f, 0.0f), {26.4f, 0.08f, 24.4f}, 0.0f, {0.11f, 0.12f, 0.15f}, 0.0f, 0.0f, 0.86f, 0.04f});
  // Agility Footwork Ladder rungs on center turf strip
  out.push_back(WorldMarkerBox{o + glm::vec3(-0.8f, 0.065f, 1.2f), {1.4f, 0.02f, 6.4f}, 0.0f, {0.12f, 0.36f, 0.22f}, 0.0f, 0.0f, 0.82f, 0.02f});
  for (int r = -4; r <= 4; ++r) {
    out.push_back(WorldMarkerBox{o + glm::vec3(-0.8f, 0.075f, 1.2f + r * 0.65f), {0.62f, 0.018f, 0.06f}, 0.0f, {0.95f, 0.78f, 0.16f}, 0.0f, 0.5f, 0.5f, 0.0f});
  }

  // 6 Structural Steel Columns + Overhead Roof Canopy + Heavy-Bag Steel Rig I-Beam
  constexpr float kColX[3] = {-12.8f, 0.0f, 12.8f};
  constexpr float kColZ[2] = {-11.8f, 11.8f};
  for (float cx : kColX) {
    for (float cz : kColZ) {
      out.push_back(WorldMarkerBox{o + glm::vec3(cx, 2.25f, cz), {0.36f, 4.5f, 0.36f}, 0.0f, {0.16f, 0.18f, 0.22f}, 0.0f, 0.0f, 0.42f, 0.82f});
    }
  }
  // Roof fascia + Skylight truss roof
  out.push_back(WorldMarkerBox{o + glm::vec3(0.0f, 4.58f, 0.0f), {26.8f, 0.28f, 24.8f}, 0.0f, {0.14f, 0.16f, 0.20f}, 0.0f, 0.0f, 0.48f, 0.65f});
  // Neon Crimson & Gold "IRONWORKS ATHLETIC CLUB" Entrance Fascia Bar (West & South fronts)
  out.push_back(WorldMarkerBox{o + glm::vec3(-13.25f, 4.18f, 0.0f), {0.16f, 0.42f, 14.5f}, 0.0f, {0.94f, 0.22f, 0.24f}, 0.0f, 3.8f + pulse * 0.8f});
  out.push_back(WorldMarkerBox{o + glm::vec3(0.0f, 4.18f, -12.25f), {14.5f, 0.42f, 0.16f}, 0.0f, {0.96f, 0.68f, 0.16f}, 0.0f, 3.4f + pulse * 0.6f});

  // Heavy-Bag Steel Suspension Rig I-Beam + Support Uprights
  out.push_back(WorldMarkerBox{o + glm::vec3(-4.58f, 3.28f, -8.2f), {9.4f, 0.16f, 0.22f}, 0.0f, {0.78f, 0.16f, 0.20f}, 0.0f, 0.0f, 0.38f, 0.85f});
  out.push_back(WorldMarkerBox{o + glm::vec3(-9.2f,  1.64f, -8.2f), {0.18f, 3.28f, 0.18f}, 0.0f, {0.18f, 0.20f, 0.25f}, 0.0f, 0.0f, 0.42f, 0.85f});
  out.push_back(WorldMarkerBox{o + glm::vec3( 0.05f, 1.64f, -8.2f), {0.18f, 3.28f, 0.18f}, 0.0f, {0.18f, 0.20f, 0.25f}, 0.0f, 0.0f, 0.42f, 0.85f});

  // Interactive Station Ground Halo Rings
  for (const auto& st : gymStations_) {
    out.push_back(WorldMarkerBox{
      st.pos + glm::vec3(0.0f, 0.06f, 0.0f),
      {1.15f, 0.04f, 1.15f},
      elapsedSec * 0.8f,
      {0.16f, 0.88f, 0.76f},
      0.0f,
      2.4f + pulse * 0.8f
    });
  }
}

void GameSession::appendGymLights(float /*elapsedSec*/, std::vector<DynamicPointLight>& out) const {
  out.push_back(DynamicPointLight{gymOrigin_ + glm::vec3(-5.0f, 4.1f,  0.0f), 18.0f, {1.0f, 0.94f, 0.86f}, 2.4f});
  out.push_back(DynamicPointLight{gymOrigin_ + glm::vec3( 7.4f, 4.2f,  7.6f), 16.0f, {0.92f, 0.96f, 1.0f}, 2.8f});
  out.push_back(DynamicPointLight{gymOrigin_ + glm::vec3(-13.4f, 4.1f, 0.0f), 12.0f, {0.96f, 0.24f, 0.26f}, 1.8f});
}

} // namespace westgate
