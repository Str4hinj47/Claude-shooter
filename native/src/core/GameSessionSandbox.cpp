#include "westgate/GameSession.hpp"
#include "westgate/AudioEngine.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace westgate {

namespace {

struct RawXZ {
  float x;
  float z;
};

constexpr RawXZ kHydrantCoords[24] = {
  {  24.0f, -158.0f}, { -36.0f, -162.0f}, {  68.0f, -112.0f}, { 138.0f, -138.0f},
  { 182.0f,   52.0f}, { -62.0f, -238.0f}, {-148.0f, -198.0f}, {-172.0f, -318.0f},
  {-242.0f,    6.0f}, {-268.0f,   32.0f}, {-388.0f,  -88.0f}, {-422.0f,  -62.0f},
  {-292.0f,  332.0f}, {-218.0f,  268.0f}, {-118.0f,  348.0f}, {-408.0f,  598.0f},
  {-668.0f,  -68.0f}, {-695.0f,   28.0f}, {-638.0f,  158.0f}, { 382.0f,  -62.0f},
  { 578.0f,  408.0f}, { 642.0f,  438.0f}, { 708.0f,  116.0f}, { -96.0f,  868.0f},
};

float raySphereSimple(const glm::vec3& ro, const glm::vec3& rd, const glm::vec3& center, float rad) {
  const glm::vec3 oc = ro - center;
  const float b = glm::dot(oc, rd);
  const float c = glm::dot(oc, oc) - rad * rad;
  const float disc = b * b - c;
  if (disc < 0.0f) return -1.0f;
  const float s = std::sqrt(disc);
  const float t0 = -b - s;
  return (t0 > 0.2f) ? t0 : (-b + s);
}

} // namespace

const char* GameSession::radioStationName(RadioStationId st) {
  switch (st) {
    case RadioStationId::Off:         return "RADIO OFF";
    case RadioStationId::WestgateFm:  return "WESTGATE FM 101.9";
    case RadioStationId::Bayshore96:  return "BAYSHORE 96.1";
    case RadioStationId::Pulse104:    return "PULSE 104.5";
    case RadioStationId::CruiserTalk: return "CRUISER TALK 98.4";
  }
  return "WESTGATE FM 101.9";
}

const char* GameSession::radioStationGenre(RadioStationId st) {
  switch (st) {
    case RadioStationId::Off:         return "Transmitter Muted";
    case RadioStationId::WestgateFm:  return "Nocturnal Synthwave & Retrowave";
    case RadioStationId::Bayshore96:  return "Del Sol West Coast Funk & Cruise";
    case RadioStationId::Pulse104:    return "Underground Harbor Warehouse Club";
    case RadioStationId::CruiserTalk: return "Live Westgate Public Radio & WPD Bulletins";
  }
  return "";
}

void GameSession::setRadioStation(RadioStationId st, AudioEngine* audio) {
  radioStation_ = st;
  radioBannerTimer_ = 3.6f;
  switch (st) {
    case RadioStationId::Off:         radioNowPlaying_ = "AUDIO MUTED"; break;
    case RadioStationId::WestgateFm:  radioNowPlaying_ = "CHROMA DRIVE - MIDNIGHT OVER DEL SOL"; break;
    case RadioStationId::Bayshore96:  radioNowPlaying_ = "PACIFIC GROOVE - PALM BOULEVARD 96"; break;
    case RadioStationId::Pulse104:    radioNowPlaying_ = "KINETIC DOCKS - SUBTERRANEAN 128"; break;
    case RadioStationId::CruiserTalk: radioNowPlaying_ = "WESTGATE TONIGHT - LIVE CIVIC DESK"; break;
  }
  if (audio) {
    audio->playRadioTuneSweep();
    audio->setCarRadioState(inVehicle(), static_cast<int>(radioStation_));
  }
}

void GameSession::cycleRadioStation(AudioEngine* audio) {
  const int next = (static_cast<int>(radioStation_) + 1) % kRadioStationCount;
  setRadioStation(static_cast<RadioStationId>(next), audio);
}

void GameSession::setWeaponSerialTag(int slotIdx, const std::string& serialTag) {
  if (slotIdx < 0 || slotIdx >= static_cast<int>(weapons_.size())) return;
  std::string clean;
  for (char c : serialTag) {
    if (clean.size() >= 12) break;
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
      clean.push_back(c);
    } else if (c >= 'a' && c <= 'z') {
      clean.push_back(static_cast<char>(c - 'a' + 'A'));
    }
  }
  if (clean.empty()) clean = "VOSS-001";
  weapons_[static_cast<size_t>(slotIdx)].serialTag = clean;
}

bool GameSession::deployParachute(AudioEngine* audio) {
  if (inVehicle() || parachute_.deployed || parachute_.aglMeters < 8.5f) return false;
  parachute_.deployed = true;
  parachute_.freefalling = false;
  parachute_.forwardSpeed = 14.5f;
  parachute_.sinkRate = 4.5f;
  parachute_.canopyBankRad = 0.0f;
  parachute_.canopyPitchRad = 0.0f;
  parachute_.chutesDeployedCount++;
  if (audio) audio->playParachuteDeploy();
  pushToast("PARACHUTE DEPLOYED - [A/D] Bank Turn | [W] Dive | [S] Flare Brake | [G] Cutaway", 3.5f);
  return true;
}

void GameSession::cutawayParachute() {
  parachute_.deployed = false;
  parachute_.freefalling = false;
  parachute_.canopyBankRad = 0.0f;
  parachute_.canopyPitchRad = 0.0f;
}

void GameSession::startCinematicFlyover(
  const glm::vec3& fromPos,
  const glm::vec3& toPos,
  const glm::vec3& lookTarget,
  const std::string& header,
  const std::string& subtitle,
  float duration
) {
  cinematicCam_.active = true;
  cinematicCam_.timer = 0.0f;
  cinematicCam_.duration = std::max(1.2f, duration);
  cinematicCam_.startPos = fromPos;
  cinematicCam_.endPos = toPos;
  cinematicCam_.lookTarget = lookTarget;
  cinematicCam_.header = header;
  cinematicCam_.subtitle = subtitle;
}

void GameSession::triggerIncomingPhoneCall(
  const std::string& caller,
  const std::string& roleTitle,
  const std::string& subtitleLine,
  const std::string& voiceMp3,
  AudioEngine* audio
) {
  incomingCall_.ringing = true;
  incomingCall_.connected = false;
  incomingCall_.caller = caller;
  incomingCall_.roleTitle = roleTitle;
  incomingCall_.subtitleLine = subtitleLine;
  incomingCall_.voiceMp3 = voiceMp3;
  incomingCall_.timer = 11.0f;
  incomingCall_.ringBeepAccum = 0.0f;
  if (audio) audio->playPhoneRingPulse();
}

void GameSession::answerIncomingPhoneCall(AudioEngine* audio) {
  if (!incomingCall_.ringing) return;
  incomingCall_.ringing = false;
  incomingCall_.connected = true;
  incomingCall_.timer = 7.5f;
  triggerCommsLine(incomingCall_.caller, incomingCall_.subtitleLine, incomingCall_.voiceMp3, audio, nullptr);
  pushPhoneMessage(incomingCall_.caller, incomingCall_.roleTitle, incomingCall_.subtitleLine, 0x38BDF8u);
}

void GameSession::declineIncomingPhoneCall(AudioEngine* audio) {
  if (!incomingCall_.ringing && !incomingCall_.connected) return;
  if (incomingCall_.ringing) {
    pushPhoneMessage(incomingCall_.caller, "Missed Call · " + incomingCall_.roleTitle, incomingCall_.subtitleLine, 0xF59E0Bu);
  }
  incomingCall_.ringing = false;
  incomingCall_.connected = false;
  incomingCall_.timer = 0.0f;
  if (audio) audio->playUiClick();
}

void GameSession::initOpenWorldSandbox(const WorldData& world) {
  radioStation_ = RadioStationId::WestgateFm;
  radioBannerTimer_ = 0.0f;
  radioBulletinCooldown_ = 20.0f;
  parachute_ = ParachuteState{};
  policeChopper_ = PoliceChopperState{};
  cinematicCam_ = CinematicCamState{};
  incomingCall_ = IncomingPhoneCall{};
  cctvDisabledCount_ = 0;
  sabotagesCompletedCount_ = 0;
  missionHaloCooldown_ = 2.0f;
  lastAutoPromptChapter_ = -1;

  // 24 Shootable / Smashable Cast-Iron Street Fire Hydrants
  fireHydrants_.clear();
  fireHydrants_.reserve(24);
  for (const auto& hc : kHydrantCoords) {
    FireHydrantEntity fh{};
    const float hy = std::max(0.2f, world.heightfield.sampleHeight(hc.x, hc.z));
    fh.pos = glm::vec3(hc.x, hy, hc.z);
    fh.intact = true;
    fireHydrants_.push_back(fh);
  }

  // Shootable Security CCTV Cameras at High-Security Landmarks (Seaport, Vault Plaza, Police HQ, Citadel, Observatory)
  cctvCameras_.clear();
  constexpr RawXZ kCctvSpots[10] = {
    {  34.0f, -172.0f}, { -22.0f, -218.0f}, { 178.0f,   56.0f}, { 590.0f,  416.0f}, { 645.0f,  440.0f},
    {-492.0f, -412.0f}, {-118.0f, -968.0f}, {-204.0f,  182.0f}, { -82.0f,  892.0f}, { 392.0f, -112.0f},
  };
  for (int i = 0; i < 10; ++i) {
    CctvCameraNode cam{};
    const float gy = std::max(0.2f, world.heightfield.sampleHeight(kCctvSpots[i].x, kCctvSpots[i].z));
    cam.pos = glm::vec3(kCctvSpots[i].x, gy + 3.65f, kCctvSpots[i].z);
    cam.yawRad = static_cast<float>(i) * 0.9f;
    cctvCameras_.push_back(cam);
  }

  // Hitman-Style Environmental Sabotage Nodes (Seaport Crane, Mirror Park Espresso Stand, Observatory Balcony, Vault Transformer)
  sabotageNodes_ = {
    {"sab_seaport_crane",   "Container Gantry Winch",     "[B] Rig Crane Cable Release (Silent Accident)",   { 632.0f, std::max(0.2f, world.heightfield.sampleHeight( 632.0f,  428.0f)),  428.0f}, false, false},
    {"sab_mirror_thermos",  "Artisan Kiosk Decanter",     "[B] Spike VIP Espresso Thermos (Stealth Poison)", {-116.0f, std::max(0.2f, world.heightfield.sampleHeight(-116.0f,  346.0f)),  346.0f}, false, false},
    {"sab_obs_railing",     "Overlook Glass Balustrade",  "[B] Loosen Overlook Anchor Bolts (Drop Hazard)",  {-114.0f, std::max(0.2f, world.heightfield.sampleHeight(-114.0f, -970.0f)), -970.0f}, false, false},
    {"sab_vault_substation","Substation HV Transformer",  "[B] Overload Grid Relay (EMP Blackout)",          {  28.0f, std::max(0.2f, world.heightfield.sampleHeight(  28.0f, -182.0f)), -182.0f}, false, false},
  };

  // Default custom serial plates per firearm slot
  static const char* kDefaultSerials[6] = {"UNARMED", "VOSS-P226", "VNG-M4A1", "APX-MP5K", "TAC-M870", "OBS-SR25"};
  for (size_t i = 0; i < weapons_.size() && i < 6; ++i) {
    weapons_[i].serialTag = kDefaultSerials[i];
  }
}

bool GameSession::damageSandboxTargetsOnRay(
  const glm::vec3& rayOrig,
  const glm::vec3& rayDir,
  float maxDist,
  float dmg,
  const WorldData& world,
  PlayerController* /*player*/,
  AudioEngine* audio
) {
  bool hitAny = false;

  // 1. Shootable Fire Hydrants -> 12-second pressurized water geyser!
  for (auto& fh : fireHydrants_) {
    if (!fh.intact) continue;
    const float t = raySphereSimple(rayOrig, rayDir, fh.pos + glm::vec3(0.0f, 0.42f, 0.0f), 0.42f);
    if (t > 0.2f && t < maxDist) {
      fh.intact = false;
      fh.geyserTimer = 12.0f;
      fh.respawnTimer = 45.0f;
      if (audio) audio->playHydrantBurst(fh.pos);
      spawnSparks(fh.pos + glm::vec3(0.0f, 0.5f, 0.0f), {0.0f, 1.0f, 0.0f}, {0.72f, 0.90f, 1.0f}, 10);
      hitAny = true;
    }
  }

  // 2. Shootable Security CCTV Cameras -> disables alarm escalation & grants Stealth XP!
  for (auto& cam : cctvCameras_) {
    if (cam.destroyed) continue;
    const float t = raySphereSimple(rayOrig, rayDir, cam.pos, 0.38f);
    if (t > 0.2f && t < maxDist) {
      cam.destroyed = true;
      cctvDisabledCount_++;
      hitmarkerTimer_ = 0.20f;
      addBodyStatXp(BodyStatKind::Stealth, 8.0f);
      addBodyStatXp(BodyStatKind::Marksmanship, 5.0f);
      spawnSparks(cam.pos, -rayDir, {0.35f, 0.92f, 1.0f}, 8);
      if (audio) audio->playSpatialImpact(cam.pos, 0.9f);
      pushToast("CCTV CAMERA DISABLED (+Stealth XP - Local Guard Alert Suppressed)", 2.6f);
      hitAny = true;
    }
  }

  // 3. 3★–5★ Police Pursuit Chopper Damage & Tail-Rotor Shootdown!
  if (policeChopper_.active && !policeChopper_.crashing) {
    const float t = raySphereSimple(rayOrig, rayDir, policeChopper_.pos, 3.6f);
    if (t > 0.5f && t < maxDist) {
      policeChopper_.hp = std::max(0.0f, policeChopper_.hp - dmg);
      hitmarkerTimer_ = 0.18f;
      spawnSparks(policeChopper_.pos - rayDir * 1.5f, -rayDir, {1.0f, 0.78f, 0.28f}, 6);
      if (policeChopper_.hp <= 0.0f) {
        policeChopper_.crashing = true;
        policeChopper_.crashTimer = 2.1f;
        pushToast("POLICE CHOPPER TAIL ROTOR HIT - GOING DOWN!", 3.2f);
      }
      hitAny = true;
    }
  }

  (void)world;
  return hitAny;
}

void GameSession::updateOpenWorldSandbox(
  float dt,
  const GameInputFrame& input,
  PlayerController& player,
  PhysicsWorld& physics,
  const WorldData& world,
  AudioEngine* audio
) {
  const float clampedDt = std::min(dt, 0.05f);
  const glm::vec3 pPos = player.position();

  // 1. Cinematic Camera Flyover Timer
  if (cinematicCam_.active) {
    cinematicCam_.timer += clampedDt;
    if (cinematicCam_.timer >= cinematicCam_.duration || input.interactPressed) {
      cinematicCam_.active = false;
    }
  }

  // 2. Ringing Incoming Story / Handler Phone Calls
  if (incomingCall_.ringing || incomingCall_.connected) {
    incomingCall_.timer -= clampedDt;
    if (incomingCall_.ringing) {
      incomingCall_.ringBeepAccum += clampedDt;
      if (incomingCall_.ringBeepAccum >= 1.65f) {
        incomingCall_.ringBeepAccum = 0.0f;
        if (audio) audio->playPhoneRingPulse();
      }
      if (input.answerPhonePressed) {
        answerIncomingPhoneCall(audio);
      } else if (input.declinePhonePressed) {
        declineIncomingPhoneCall(audio);
      } else if (incomingCall_.timer <= 0.0f) {
        declineIncomingPhoneCall(nullptr);
      }
    } else if (incomingCall_.timer <= 0.0f || input.declinePhonePressed) {
      incomingCall_.connected = false;
    }
  }

  // 3. Car Radio Station Cycling ([Z]) & Live Cruiser Talk 98.4 News Bulletins
  radioBannerTimer_ = std::max(0.0f, radioBannerTimer_ - clampedDt);
  if (inVehicle()) {
    if (input.cycleRadioPressed) {
      cycleRadioStation(audio);
    }
    if (audio) {
      audio->setCarRadioState(!currentVehicle()->destroyed, static_cast<int>(radioStation_));
    }
    if (radioStation_ == RadioStationId::CruiserTalk) {
      radioBulletinCooldown_ -= clampedDt;
      if (radioBulletinCooldown_ <= 0.0f) {
        radioBulletinCooldown_ = 32.0f;
        if (wantedStars_ >= 3) {
          radioNowPlaying_ = "BREAKING: WPD AIR UNIT TRACKING ARMED SUSPECT IN WESTGATE!";
        } else if (storyStep_ >= 5) {
          radioNowPlaying_ = "SPECIAL REPORT: SOVEREIGN CONSORTIUM SHARES SHAKE AFTER LEAKS";
        } else {
          radioNowPlaying_ = "TRAFFIC & WEATHER: CLEAR RUNWAYS AT SOUTH AIRPORT & DEL SOL";
        }
        radioBannerTimer_ = 3.8f;
      }
    }

    // 4. Drive-By Shooting from Cars & Boats ([RMB] Aim + [LMB] Fire)
    const auto* cv = currentVehicle();
    if (cv && !cv->isAircraft && !cv->destroyed && input.aimDown) {
      // Ensure a one-handed sidearm or compact SMG is selected for drive-by
      const auto& curW = weapons_[static_cast<size_t>(activeWeapon_)];
      if (curW.isMelee || (curW.id != "pistol" && curW.id != "pistol_sd" && curW.id != "smg")) {
        for (int s : {3, 1}) { // Prefer SMG (slot 3) or Pistol (slot 1)
          if (s < static_cast<int>(weapons_.size()) && weapons_[static_cast<size_t>(s)].unlocked) {
            activeWeapon_ = s;
            break;
          }
        }
      }
      const auto& dbW = weapons_[static_cast<size_t>(activeWeapon_)];
      if (!dbW.isMelee && fireCooldown_ <= 0.0f &&
          ((dbW.automatic && input.fireDown) || (!dbW.automatic && input.firePressed))) {
        fireActiveWeapon(player, physics, world, audio);
      }
    }
  } else if (audio) {
    audio->setCarRadioState(false, static_cast<int>(radioStation_));
  }

  // 5. Mid-Air Freefall & Steerable 9-Cell Parachute System (> 12m AGL)
  if (!inVehicle() && activeApartmentIdx_ < 0 && !anyStudioModalOpen()) {
    const float terrH = std::max(0.0f, world.heightfield.sampleHeight(pPos.x, pPos.z));
    const RaycastHit downHit = physics.raycast(pPos + glm::vec3(0.0f, 0.4f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 320.0f);
    const float surfaceY = downHit.hit ? std::max(terrH, pPos.y + 0.4f - downHit.distance) : terrH;
    parachute_.aglMeters = std::max(0.0f, pPos.y - surfaceY);

    if (parachute_.deployed) {
      if (parachute_.aglMeters <= 1.25f || player.grounded() || input.interactPressed) {
        const bool cleanTouchdown = (parachute_.aglMeters <= 1.5f || player.grounded());
        cutawayParachute();
        if (cleanTouchdown) {
          addBodyStatXp(BodyStatKind::Agility, 10.0f);
          pushToast("Touchdown! (+Agility XP)", 2.2f);
        }
      } else {
        const float steer = -input.moveInput.moveRight; // A = +1 left, D = -1 right
        const float pitchCmd = input.moveInput.moveForward; // W = +1 dive fast, S = -1 flare slow
        const float newYawRad = player.yaw() + steer * 1.18f * clampedDt;
        parachute_.canopyBankRad += (-steer * 0.42f - parachute_.canopyBankRad) * std::min(1.0f, clampedDt * 6.0f);
        parachute_.canopyPitchRad += (pitchCmd * 0.24f - parachute_.canopyPitchRad) * std::min(1.0f, clampedDt * 5.0f);
        parachute_.forwardSpeed = 14.2f + pitchCmd * 5.5f;
        parachute_.sinkRate = (pitchCmd < -0.25f) ? 2.35f : (4.6f + std::max(0.0f, pitchCmd) * 3.4f);

        const glm::vec3 glideFwd(std::sin(newYawRad), 0.0f, std::cos(newYawRad));
        glm::vec3 nextPos = pPos + glideFwd * (parachute_.forwardSpeed * clampedDt);
        nextPos.y = std::max(surfaceY + 0.95f, pPos.y - parachute_.sinkRate * clampedDt);
        player.teleport(nextPos, glm::degrees(newYawRad));
        parachute_.harnessPos = nextPos + glm::vec3(0.0f, 1.48f, 0.0f);
        parachute_.yawRad = newYawRad;
        contextPrompt_ = "[A/D] Bank Canopy  |  [W] Speed Dive  |  [S] Flare Landing  |  [G] Cutaway";
      }
    } else if (!player.grounded() && parachute_.aglMeters > 12.0f) {
      parachute_.freefalling = true;
      if (contextPrompt_.empty()) {
        contextPrompt_ = "[SPACE] Deploy Parachute (" + std::to_string(static_cast<int>(parachute_.aglMeters)) + "m AGL)";
      }
      if (input.moveInput.jump || input.powerRepPressed) {
        deployParachute(audio);
      }
    } else {
      parachute_.freefalling = false;
    }
  } else {
    cutawayParachute();
  }

  // 6. 3★–5★ Police Pursuit Helicopter (Air Support, Sweeping Searchlight & Shootdown Bounty)
  if (wantedStars_ >= 3 && !policeChopper_.active) {
    // Spawn dedicated WPD Air Unit overhead
    VehicleEntity heli{};
    heli.id = nextVehicleId_++;
    heli.kind = VehicleModelKind::Helicopter;
    heli.isAircraft = true;
    heli.isPolicePursuit = true;
    heli.sirenActive = true;
    heli.headlightsOn = true;
    heli.colorTint = glm::vec3(0.12f, 0.16f, 0.26f);
    heli.pos = pPos + glm::vec3(42.0f, 38.0f, -36.0f);
    heli.hp = 260.0f;
    heli.maxSpeed = 54.0f;
    heli.rotorRpm01 = 1.0f;
    policeChopper_.vehicleSlot = static_cast<int>(vehicles_.size());
    vehicles_.push_back(heli);

    policeChopper_.active = true;
    policeChopper_.pos = heli.pos;
    policeChopper_.hp = 260.0f;
    policeChopper_.maxHp = 260.0f;
    policeChopper_.crashing = false;
    policeChopper_.burstCooldown = 2.5f;
  } else if (policeChopper_.active) {
    // Sync with backing vehicle entity if valid
    VehicleEntity* hv = (policeChopper_.vehicleSlot >= 0 &&
                         policeChopper_.vehicleSlot < static_cast<int>(vehicles_.size()) &&
                         vehicles_[static_cast<size_t>(policeChopper_.vehicleSlot)].isAircraft &&
                         vehicles_[static_cast<size_t>(policeChopper_.vehicleSlot)].isPolicePursuit)
                          ? &vehicles_[static_cast<size_t>(policeChopper_.vehicleSlot)]
                          : nullptr;
    if (hv && hv->destroyed && !policeChopper_.crashing) {
      policeChopper_.crashing = true;
      policeChopper_.crashTimer = 0.25f;
    }

    if (wantedStars_ < 3 && !policeChopper_.crashing) {
      policeChopper_.active = false;
      if (hv) hv->pos.y = -500.0f;
    } else if (policeChopper_.crashing) {
      policeChopper_.crashTimer -= clampedDt;
      policeChopper_.yawRad += 7.5f * clampedDt;
      policeChopper_.pos.y -= 18.0f * clampedDt;
      if (hv) {
        hv->pos = policeChopper_.pos;
        hv->yawRad = policeChopper_.yawRad;
        hv->rollRad = 0.45f;
      }
      vfx_.spawnVehicleDamagePlume(policeChopper_.pos, glm::vec3(0.0f), 0.10f, true);
      const float groundH = world.heightfield.sampleHeight(policeChopper_.pos.x, policeChopper_.pos.z);
      if (policeChopper_.crashTimer <= 0.0f || policeChopper_.pos.y <= groundH + 1.5f) {
        vfx_.spawnExplosion(policeChopper_.pos, 1.45f);
        if (audio) audio->playExplosion(policeChopper_.pos);
        if (hv) {
          hv->destroyed = true;
          hv->pos.y = -500.0f;
        }
        policeChopper_.active = false;
        policeChopper_.crashing = false;
        policeChopper_.choppersShotDown++;
        grantCash(1000, "WPD Air Unit Neutralized");
        pushToast("AIR UNIT DESTROYED! +$1,000 Bounty", 3.8f);
      }
    } else {
      policeChopper_.orbitPhase += clampedDt * 0.48f;
      const glm::vec3 focus = inVehicle() && currentVehicle() ? currentVehicle()->pos : pPos;
      const float orbitR = 32.0f;
      const glm::vec3 desiredPos(
        focus.x + std::cos(policeChopper_.orbitPhase) * orbitR,
        std::max(focus.y, world.heightfield.sampleHeight(focus.x, focus.z)) + 34.0f + std::sin(policeChopper_.orbitPhase * 1.7f) * 2.5f,
        focus.z + std::sin(policeChopper_.orbitPhase) * orbitR
      );
      policeChopper_.pos += (desiredPos - policeChopper_.pos) * std::min(1.0f, clampedDt * 1.8f);
      const glm::vec3 toFocus = focus - policeChopper_.pos;
      policeChopper_.yawRad = std::atan2(toFocus.x, toFocus.z);
      policeChopper_.searchlightGroundPos = focus + glm::vec3(
        std::sin(policeChopper_.orbitPhase * 2.3f) * 3.2f,
        0.15f,
        std::cos(policeChopper_.orbitPhase * 1.9f) * 3.2f
      );
      if (hv) {
        hv->pos = policeChopper_.pos;
        hv->yawRad = policeChopper_.yawRad;
        hv->pitchRad = 0.10f;
        hv->rotorAngleRad += clampedDt * 28.0f;
      }

      // At 4★–5★, tactical marksman fires suppressive bursts from the helicopter door
      if (wantedStars_ >= 4 && activeApartmentIdx_ < 0) {
        policeChopper_.burstCooldown -= clampedDt;
        if (policeChopper_.burstCooldown <= 0.0f) {
          policeChopper_.burstCooldown = (wantedStars_ >= 5) ? 1.55f : 2.35f;
          const glm::vec3 muzzle = policeChopper_.pos + glm::vec3(0.0f, -1.1f, 0.0f);
          const glm::vec3 endPt = focus + glm::vec3(std::sin(animClock_ * 7.0f) * 1.6f, 0.9f, std::cos(animClock_ * 5.0f) * 1.6f);
          tracers_.push_back(BulletTracer{muzzle, endPt, {1.0f, 0.72f, 0.30f}, 0.11f});
          if (audio) audio->playSpatialGunshot(muzzle, false, 0.92f);
          if (glm::distance(endPt, focus) < 2.2f) {
            damagePlayer(6.5f, world, player, audio);
          }
        }
      }
    }
  }

  // 7. Fire Hydrant Vehicle Smash & Active 12-Second High-Pressure Water Geyser Physics
  for (auto& fh : fireHydrants_) {
    if (fh.intact) {
      // Check fast vehicle impact
      for (const auto& v : vehicles_) {
        if (v.destroyed || std::abs(v.speed) < 5.5f) continue;
        if (glm::distance(glm::vec2(v.pos.x, v.pos.z), glm::vec2(fh.pos.x, fh.pos.z)) < 1.85f) {
          fh.intact = false;
          fh.geyserTimer = 12.0f;
          fh.respawnTimer = 45.0f;
          if (audio) audio->playHydrantBurst(fh.pos);
          break;
        }
      }
    } else if (fh.geyserTimer > 0.0f) {
      fh.geyserTimer = std::max(0.0f, fh.geyserTimer - clampedDt);
      if (std::fmod(fh.geyserTimer * 18.0f, 1.0f) < clampedDt * 18.0f) {
        SparkParticle drop{};
        drop.pos = fh.pos + glm::vec3(0.0f, 0.45f, 0.0f);
        drop.vel = glm::vec3(
          std::sin(animClock_ * 19.0f + fh.pos.x) * 1.6f,
          13.5f,
          std::cos(animClock_ * 17.0f + fh.pos.z) * 1.6f
        );
        drop.color = glm::vec3(0.76f, 0.92f, 1.0f);
        drop.ttl = 0.72f;
        drop.size = 0.16f;
        sparks_.push_back(drop);
      }
      // Knock fleeing/nearby NPCs off their feet if they walk directly into the geyser jet
      for (auto& n : npcs_) {
        if (!n.alive) continue;
        if (glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(fh.pos.x, fh.pos.z)) < 1.35f) {
          n.animClip = "hit";
          n.animTime = 0.0f;
          n.fleeing = true;
        }
      }
    } else {
      fh.respawnTimer -= clampedDt;
      if (fh.respawnTimer <= 0.0f) fh.intact = true;
    }
  }

  // 8. Hitman-Style Environmental Sabotage Interactions
  if (!inVehicle()) {
    for (auto& sb : sabotageNodes_) {
      if (sb.rigged) {
        // Trigger accidental takedown if any hostile guard or contract target walks near the rigged hazard!
        if (!sb.triggered) {
          for (auto& n : npcs_) {
            if (!n.alive || (!n.isContractTarget && !n.isContractGuard)) continue;
            if (glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(sb.pos.x, sb.pos.z)) < 5.5f) {
              sb.triggered = true;
              n.alive = false;
              n.hp = 0.0f;
              n.animClip = "knockdown";
              n.bodyHidden = true; // Ruled an accident — never triggers corpse alert!
              stealthKills_++;
              addBodyStatXp(BodyStatKind::Stealth, 18.0f);
              vfx_.spawnExplosion(sb.pos + glm::vec3(0.0f, 1.0f, 0.0f), 0.75f);
              pushToast("ACCIDENT KILL TRIGGERED (" + sb.label + ") - UNDETECTED!", 4.0f);
              break;
            }
          }
        }
        continue;
      }
      if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(sb.pos.x, sb.pos.z)) < 2.6f) {
        if (contextPrompt_.empty()) contextPrompt_ = sb.actionHint;
        if (input.actionPressed) {
          sb.rigged = true;
          sabotagesCompletedCount_++;
          addBodyStatXp(BodyStatKind::Stealth, 12.0f);
          if (audio) audio->playReloadStage(1);
          pushToast("SABOTAGE RIGGED: " + sb.label + " (+Stealth XP)", 3.4f);
        }
      }
    }
  }

  // 9. GTA V Mission Letter Ground Halo Walk/Drive-In Auto-Start + Cinematic Intro Flyover!
  missionHaloCooldown_ = std::max(0.0f, missionHaloCooldown_ - clampedDt);
  if (!activeMission_.active && !activeSurveillance_.active && !activeHeist_.active &&
      missionHaloCooldown_ <= 0.0f && storyStep_ >= 0 && storyStep_ < static_cast<int>(storyChapters_.size())) {
    // Allow stepping into the current unlocked chapter's golden GTA-style Mission Letter Halo!
    const auto& ch = storyChapters_[static_cast<size_t>(storyStep_)];
    if (!ch.completed) {
      const glm::vec3 checkPos = inVehicle() && currentVehicle() ? currentVehicle()->pos : pPos;
      const float dXZ = glm::distance(glm::vec2(checkPos.x, checkPos.z), glm::vec2(ch.beaconPos.x, ch.beaconPos.z));
      const float speedOk = inVehicle() && currentVehicle() ? (std::abs(currentVehicle()->speed) < 8.0f) : true;
      if (dXZ < 3.6f && speedOk) {
        missionHaloCooldown_ = 6.0f;
        const glm::vec3 tgt = ch.beaconPos + glm::vec3(0.0f, 2.0f, 0.0f);
        startCinematicFlyover(
          ch.beaconPos + glm::vec3(-18.0f, 14.5f, -18.0f),
          ch.beaconPos + glm::vec3( -6.5f,  4.2f,  -6.5f),
          tgt,
          "[" + ch.letter + "] " + ch.title,
          ch.client + " · " + ch.district,
          3.0f
        );
        startStoryChapter(storyStep_, player, world, audio, false);
      } else if (dXZ < 28.0f && lastAutoPromptChapter_ != storyStep_) {
        lastAutoPromptChapter_ = storyStep_;
        // Ring handler call on approaching major chapter marker!
        triggerIncomingPhoneCall(
          ch.client,
          "Encrypted Handler Line · [" + ch.letter + "]",
          ch.summary,
          ch.introMp3,
          audio
        );
      }
    }
  }
}

void GameSession::appendSandboxGlbProps(float /*elapsedSec*/, std::vector<DynamicGlbPropInstance>& out) const {
  if (parachute_.deployed) {
    DynamicGlbPropInstance can{};
    can.kind = DynamicGlbPropKind::ParachuteCanopy;
    can.pos = parachute_.harnessPos;
    can.scale = 1.0f;
    can.useQuat = true;
    can.rot = glm::angleAxis(parachute_.yawRad, glm::vec3(0.0f, 1.0f, 0.0f)) *
              glm::angleAxis(parachute_.canopyPitchRad, glm::vec3(1.0f, 0.0f, 0.0f)) *
              glm::angleAxis(parachute_.canopyBankRad, glm::vec3(0.0f, 0.0f, 1.0f));
    out.push_back(can);
  }
}

void GameSession::appendSandboxMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const {
  const float pulse = 0.5f + 0.5f * std::sin(elapsedSec * 3.8f);

  // 1. Cast-Iron Street Fire Hydrants + Active 12s Water Geyser Column
  for (const auto& fh : fireHydrants_) {
    if (fh.intact) {
      out.push_back(WorldMarkerBox{fh.pos + glm::vec3(0.0f, 0.34f, 0.0f), {0.26f, 0.68f, 0.26f}, 0.0f, {0.82f, 0.14f, 0.14f}, 0.0f, 0.0f, 0.42f, 0.55f});
      out.push_back(WorldMarkerBox{fh.pos + glm::vec3(0.0f, 0.70f, 0.0f), {0.32f, 0.12f, 0.32f}, 0.0f, {0.88f, 0.88f, 0.90f}, 0.0f, 0.0f, 0.35f, 0.75f});
    } else if (fh.geyserTimer > 0.0f) {
      const float hJet = 6.8f + std::sin(elapsedSec * 22.0f + fh.pos.x) * 0.65f;
      out.push_back(WorldMarkerBox{
        fh.pos + glm::vec3(0.0f, hJet * 0.5f, 0.0f),
        {0.34f, hJet, 0.34f},
        elapsedSec * 7.0f,
        {0.72f, 0.92f, 1.0f},
        0.0f,
        1.8f
      });
    }
  }

  // 2. Shootable Security CCTV Cameras (glowing red LED while active)
  for (const auto& cam : cctvCameras_) {
    if (cam.destroyed) continue;
    const float panYaw = cam.yawRad + std::sin(elapsedSec * 0.85f) * 0.55f;
    out.push_back(WorldMarkerBox{cam.pos, {0.22f, 0.18f, 0.38f}, panYaw, {0.88f, 0.90f, 0.94f}, 0.22f, 0.0f, 0.38f, 0.65f});
    out.push_back(WorldMarkerBox{cam.pos + glm::vec3(0.0f, 0.04f, 0.0f), {0.09f, 0.09f, 0.09f}, panYaw, {1.0f, 0.15f, 0.18f}, 0.0f, 4.2f});
  }

  // 3. Hitman Sabotage Nodes (subtle amber tactical highlight)
  for (const auto& sb : sabotageNodes_) {
    if (sb.triggered) continue;
    const glm::vec3 col = sb.rigged ? glm::vec3(0.18f, 0.94f, 0.52f) : glm::vec3(0.98f, 0.68f, 0.14f);
    out.push_back(WorldMarkerBox{sb.pos + glm::vec3(0.0f, 0.45f, 0.0f), {0.42f, 0.85f, 0.42f}, 0.0f, col, 0.0f, 1.8f + pulse * 0.8f});
  }

  // 4. 3★–5★ Police Chopper Volumetric Searchlight Beam
  if (policeChopper_.active && !policeChopper_.crashing) {
    const glm::vec3 beamVec = policeChopper_.searchlightGroundPos - policeChopper_.pos;
    const float beamLen = glm::length(beamVec);
    if (beamLen > 2.0f) {
      const glm::vec3 mid = 0.5f * (policeChopper_.pos + policeChopper_.searchlightGroundPos);
      const glm::vec3 dNorm = beamVec / beamLen;
      const glm::vec3 axis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), dNorm);
      const float wq = 1.0f + glm::dot(glm::vec3(0.0f, 1.0f, 0.0f), dNorm);
      const glm::quat qBeam = (wq > 1e-4f)
        ? glm::normalize(glm::quat(wq, axis.x, axis.y, axis.z))
        : glm::angleAxis(glm::pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
      WorldMarkerBox beam{};
      beam.pos = mid;
      beam.scale = glm::vec3(0.65f, beamLen, 0.65f);
      beam.color = glm::vec3(0.86f, 0.94f, 1.0f);
      beam.emissive = 2.6f;
      beam.useQuat = true;
      beam.rot = qBeam;
      out.push_back(beam);

      // Ground spotlight disc
      out.push_back(WorldMarkerBox{
        policeChopper_.searchlightGroundPos,
        {3.8f, 0.05f, 3.8f},
        elapsedSec * 0.5f,
        {0.88f, 0.95f, 1.0f},
        0.0f,
        3.2f
      });
    }
  }

  // 5. Golden GTA V Mission Letter Ground Trigger Halo on Active Next Chapter
  if (!activeMission_.active && !activeSurveillance_.active &&
      storyStep_ >= 0 && storyStep_ < static_cast<int>(storyChapters_.size())) {
    const auto& ch = storyChapters_[static_cast<size_t>(storyStep_)];
    if (!ch.completed) {
      out.push_back(WorldMarkerBox{
        ch.beaconPos + glm::vec3(0.0f, 0.08f, 0.0f),
        {3.4f, 0.10f, 3.4f},
        elapsedSec * 0.9f,
        {0.98f, 0.78f, 0.16f},
        0.0f,
        3.4f + pulse * 1.1f
      });
    }
  }
}

void GameSession::appendSandboxLights(float /*elapsedSec*/, std::vector<DynamicPointLight>& out) const {
  if (policeChopper_.active && !policeChopper_.crashing) {
    out.push_back(DynamicPointLight{
      policeChopper_.searchlightGroundPos + glm::vec3(0.0f, 2.2f, 0.0f),
      22.0f,
      {0.88f, 0.95f, 1.0f},
      4.2f
    });
  }
}

} // namespace westgate
