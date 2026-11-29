#include "westgate/GameSession.hpp"
#include "westgate/AudioEngine.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/constants.hpp>

namespace westgate {

const char* GameSession::heistApproachName(HeistApproach ap) {
  switch (ap) {
    case HeistApproach::SilentVent:     return "Silent Vent Infiltration";
    case HeistApproach::SocialDisguise: return "Executive Social Disguise";
    case HeistApproach::LoudBreach:     return "Heavy Thermite Breach";
  }
  return "Silent Vent Infiltration";
}

void GameSession::initEmpireAndHeists(const WorldData& world) {
  auto gY = [&](float x, float z) {
    return std::max(0.25f, world.heightfield.sampleHeight(x, z));
  };

  // 1. Three Multi-Stage Grand Heists (2 Prep Missions + Vault Finale + Getaway Extraction)
  heists_ = {
    {
      "heist_pacific_vault",
      "The Sovereign Reserve Job",
      "Downtown Financial Bullion Vault",
      "Downtown",
      {-208.0f, gY(-208.0f,  180.0f),  180.0f},
      { 182.0f, gY( 182.0f,   56.0f),   56.0f},
      { -58.0f, gY( -58.0f, -382.0f), -382.0f},
      {-645.0f, gY(-645.0f,  160.0f),  160.0f},
      "Prep 1: Steal Encrypted Thermal Lance Blueprints",
      "Prep 2: Intercept WPD Frequency Scrambler Module",
      32000,
      {false, false},
      0
    },
    {
      "heist_harbor_bullion",
      "Eastgate Manifest Heist",
      "Seaport Bonded Container Berth 4",
      "Seaport",
      { 342.0f, gY( 342.0f,  262.0f),  262.0f},
      { -82.0f, gY( -82.0f,  892.0f),  892.0f},
      { 638.0f, gY( 638.0f,  436.0f),  436.0f},
      { 748.0f, gY( 748.0f,  112.0f),  112.0f},
      "Prep 1: Clone Harbor Master Transponder Key",
      "Prep 2: Acquire Unmarked Airport Getaway Rig",
      45000,
      {false, false},
      0
    },
    {
      "heist_observatory_black",
      "Black-Budget Mainframe Raid",
      "Foothills Observatory Cryo-Server",
      "North Foothills",
      {-166.0f, gY(-166.0f, -328.0f), -328.0f},
      {-492.0f, gY(-492.0f, -412.0f), -412.0f},
      {-118.0f, gY(-118.0f, -972.0f), -972.0f},
      {  30.0f, gY(  30.0f, -106.0f), -106.0f},
      "Prep 1: Extract University Quantum Decryption Seed",
      "Prep 2: Disable Citadel Relay Uplink",
      68000,
      {false, false},
      0
    },
  };
  activeHeist_ = ActiveHeistState{};

  // 2. Five Purchasable Open-World Businesses with Hourly Passive Income & Contraband Runs
  businesses_ = {
    {"biz_docks",      "Eastgate Cold Storage",      "Logistics & Contraband", "Seaport",     { 586.0f, gY( 586.0f,  406.0f),  406.0f},  1800,  340, 0,  4500, 1, false, "WGTL"},
    {"biz_autohaus",   "Midtown Bespoke Auto Haus",  "Exotic Import / Export", "Midtown",     {-386.0f, gY(-386.0f,  -86.0f),  -86.0f},  3200,  580, 0,  7500, 1, false, "APXH"},
    {"biz_ironlab",    "Ironworks Performance Lab",  "Athletic Nutraceuticals","Midtown",     {-274.0f, gY(-274.0f,   18.0f),   18.0f},  2400,  450, 0,  6000, 1, false, "IRON"},
    {"biz_nightclub",  "Eclipse Lounge & Club",      "VIP Nightlife Front",    "Mirror Park", {-112.0f, gY(-112.0f,  352.0f),  352.0f},  4800,  860, 0, 11000, 1, false, "SOVR"},
    {"biz_marina",     "Del Sol Charter Marina",     "Coastal Smuggling Slip", "West Coast",  {-682.0f, gY(-682.0f,  -62.0f),  -62.0f},  6500, 1180, 0, 15000, 1, false, "WGTL"},
  };
  businessIncomeAccumSec_ = 0.0f;
  contrabandActive_ = false;
  contrabandBizIdx_ = -1;
  contrabandVehicleId_ = -1;
  contrabandTimer_ = 0.0f;

  // 3. Four Live BAWSAQ Equities (affected dynamically by Heists, Contraband & Sabotage!)
  bawsaqStocks_ = {
    {"SOVR", "Sovereign Consortium",  "Finance & Private Security", 142.50f, 140.00f, 28.0f, 380.0f, 0, 0.0f, {}},
    {"WGTL", "Westgate Bay Logistics","Maritime & Air Freight",      86.20f,  85.10f, 18.0f, 260.0f, 0, 0.0f, {}},
    {"APXH", "Apex Defense Holdings", "Precision Ballistics & Tech", 118.40f, 119.00f, 24.0f, 340.0f, 0, 0.0f, {}},
    {"IRON", "Ironworks Athletics",   "Sports & Combat Media",        64.80f,  63.90f, 15.0f, 220.0f, 0, 0.0f, {}},
  };
  for (auto& st : bawsaqStocks_) {
    for (size_t i = 0; i < st.history.size(); ++i) {
      st.history[i] = st.price * (0.96f + 0.0035f * static_cast<float>(i));
    }
  }
  stockTickAccumSec_ = 0.0f;

  // 4. Dense Ambient Micro-Events (AI Police vs Criminal, EMS Paramedics, Armored Convoys)
  microEvent_ = AmbientMicroEvent{};
  microEventCooldown_ = 26.0f;
  microEventsCompleted_ = 0;
}

bool GameSession::configureHeistPlan(
  int heistIdx,
  HeistApproach approach,
  int driverTier,
  int hackerTier,
  int gunmanTier
) {
  if (heistIdx < 0 || heistIdx >= static_cast<int>(heists_.size())) return false;
  activeHeist_.heistIdx = heistIdx;
  activeHeist_.approach = approach;
  activeHeist_.driverTier = std::clamp(driverTier, 0, 2);
  activeHeist_.hackerTier = std::clamp(hackerTier, 0, 2);
  activeHeist_.gunmanTier = std::clamp(gunmanTier, 0, 2);
  return true;
}

bool GameSession::launchHeistStage(
  int heistIdx,
  PlayerController& player,
  const WorldData& world,
  AudioEngine* audio
) {
  if (heistIdx < 0 || heistIdx >= static_cast<int>(heists_.size())) return false;
  if (activeMission_.active || activeSurveillance_.active) return false;

  auto& h = heists_[static_cast<size_t>(heistIdx)];
  activeHeist_.active = true;
  activeHeist_.heistIdx = heistIdx;
  activeHeist_.vaultProgress01 = 0.0f;
  activeHeist_.alarmTripped = (activeHeist_.approach == HeistApproach::LoudBreach);
  activeHeist_.takeRemainingUsd = h.potentialTakeUsd;

  if (!h.prepDone[0]) {
    activeHeist_.stage = 0;
    activeHeist_.objectivePos = h.prepPosA;
    activeHeist_.directiveText = h.prepLabelA;
  } else if (!h.prepDone[1]) {
    activeHeist_.stage = 1;
    activeHeist_.objectivePos = h.prepPosB;
    activeHeist_.directiveText = h.prepLabelB;
  } else {
    activeHeist_.stage = 2;
    activeHeist_.objectivePos = h.vaultPos;
    activeHeist_.directiveText = std::string("FINALE (") + heistApproachName(activeHeist_.approach) + "): Crack Target Vault [Hold F/E]";
    // Spawn heist security detail around the vault (fewer guards on Social Disguise / Silent Vent!)
    const int guardCnt = (activeHeist_.approach == HeistApproach::LoudBreach) ? 6 : 3;
    for (int g = 0; g < guardCnt; ++g) {
      const float ang = static_cast<float>(g) * (glm::two_pi<float>() / static_cast<float>(guardCnt));
      NpcEntity sec{};
      sec.id = nextNpcId_++;
      sec.kind = (g % 2 == 0) ? NpcModelKind::Security : NpcModelKind::Military;
      sec.pos = h.vaultPos + glm::vec3(std::cos(ang) * 7.5f, 0.0f, std::sin(ang) * 7.5f);
      sec.pos.y = std::max(0.25f, world.heightfield.sampleHeight(sec.pos.x, sec.pos.z));
      sec.homePos = sec.pos;
      sec.yawRad = ang + glm::pi<float>();
      sec.hp = 115.0f;
      sec.maxHp = 115.0f;
      sec.isContractGuard = true;
      sec.role = EnemyRole::Guard;
      sec.roadIdx = static_cast<size_t>(-1);
      sec.alerted = (activeHeist_.approach == HeistApproach::LoudBreach);
      sec.suspicion = sec.alerted ? 1.0f : 0.0f;
      sec.displayName = "Vault Security";
      npcs_.push_back(sec);
    }
    // High-tier Driver pre-stages a tuned getaway car outside the facility!
    const VehicleModelKind getKind = (activeHeist_.driverTier == 2) ? VehicleModelKind::Audi
                                   : (activeHeist_.driverTier == 1) ? VehicleModelKind::Challenger
                                                                     : VehicleModelKind::Sedan;
    VehicleEntity getCar{};
    const auto& sp = vehicleSpec(getKind);
    getCar.id = nextVehicleId_++;
    getCar.kind = getKind;
    getCar.pos = h.vaultPos + glm::vec3(11.5f, 0.05f, 6.0f);
    getCar.pos.y = std::max(0.25f, world.heightfield.sampleHeight(getCar.pos.x, getCar.pos.z)) + 0.04f;
    getCar.colorTint = glm::vec3(0.12f, 0.14f, 0.18f);
    getCar.maxSpeed = sp.maxSpeed * (1.0f + 0.06f * activeHeist_.driverTier);
    getCar.accel = sp.accel * 1.12f;
    getCar.rpm = sp.idleRpm;
    vehicles_.push_back(getCar);
  }

  setGpsWaypoint(activeHeist_.objectivePos, h.title);
  if (audio) audio->playUiClick();
  pushToast("HEIST OPERATION ACTIVE: " + activeHeist_.directiveText, 4.0f);
  (void)player;
  return true;
}

void GameSession::abortActiveHeist() {
  activeHeist_.active = false;
  activeHeist_.vaultProgress01 = 0.0f;
}

bool GameSession::buyBusinessProperty(int bizIdx, AudioEngine* audio) {
  if (bizIdx < 0 || bizIdx >= static_cast<int>(businesses_.size())) return false;
  auto& b = businesses_[static_cast<size_t>(bizIdx)];
  if (b.owned || playerCash_ < b.purchasePriceUsd) return false;
  playerCash_ -= b.purchasePriceUsd;
  b.owned = true;
  b.vaultBalanceUsd = b.hourlyIncomeUsd / 2;
  recordBankEntry(-b.purchasePriceUsd, "Property Deed: " + b.name);
  applyMarketCatalyst(b.linkedTicker, 0.045f);
  if (audio) audio->playCashChime();
  pushToast("ACQUIRED BUSINESS: " + b.name + " (+$" + std::to_string(b.hourlyIncomeUsd) + "/cycle)", 4.0f);
  return true;
}

bool GameSession::upgradeBusinessProperty(int bizIdx, AudioEngine* audio) {
  if (bizIdx < 0 || bizIdx >= static_cast<int>(businesses_.size())) return false;
  auto& b = businesses_[static_cast<size_t>(bizIdx)];
  if (!b.owned || b.upgradeLevel >= 3) return false;
  const int cost = b.purchasePriceUsd / 2;
  if (playerCash_ < cost) return false;
  playerCash_ -= cost;
  b.upgradeLevel++;
  b.hourlyIncomeUsd = static_cast<int>(std::round(b.hourlyIncomeUsd * 1.42f));
  b.maxVaultUsd = static_cast<int>(std::round(b.maxVaultUsd * 1.45f));
  recordBankEntry(-cost, "Facility Upgrade L" + std::to_string(b.upgradeLevel) + ": " + b.name);
  if (audio) audio->playCashChime();
  pushToast(b.name + " upgraded to Tier " + std::to_string(b.upgradeLevel) + "!", 3.2f);
  return true;
}

int GameSession::collectBusinessVault(int bizIdx, AudioEngine* audio) {
  if (bizIdx < 0 || bizIdx >= static_cast<int>(businesses_.size())) return 0;
  auto& b = businesses_[static_cast<size_t>(bizIdx)];
  if (!b.owned || b.vaultBalanceUsd <= 0) return 0;
  const int amt = b.vaultBalanceUsd;
  b.vaultBalanceUsd = 0;
  grantCash(amt, "Business Revenue: " + b.name);
  if (audio) audio->playCashChime();
  return amt;
}

int GameSession::collectAllBusinessVaults(AudioEngine* audio) {
  int total = 0;
  for (size_t i = 0; i < businesses_.size(); ++i) {
    if (businesses_[i].owned && businesses_[i].vaultBalanceUsd > 0) {
      total += businesses_[i].vaultBalanceUsd;
      businesses_[i].vaultBalanceUsd = 0;
    }
  }
  if (total > 0) {
    grantCash(total, "Empire Consolidated Wire");
    if (audio) audio->playCashChime();
    pushToast("COLLECTED $" + std::to_string(total) + " FROM EMPIRE VAULTS!", 3.4f);
  }
  return total;
}

bool GameSession::startContrabandRun(
  int bizIdx,
  PlayerController& /*player*/,
  const WorldData& world,
  AudioEngine* audio
) {
  if (contrabandActive_ || bizIdx < 0 || bizIdx >= static_cast<int>(businesses_.size())) return false;
  const auto& b = businesses_[static_cast<size_t>(bizIdx)];
  if (!b.owned) return false;

  // Spawn high-speed contraband delivery van outside the property
  VehicleEntity van{};
  const auto& sp = vehicleSpec(VehicleModelKind::Delivery);
  van.id = nextVehicleId_++;
  van.kind = VehicleModelKind::Delivery;
  van.pos = b.pos + glm::vec3(5.5f, 0.05f, 4.5f);
  van.pos.y = std::max(0.25f, world.heightfield.sampleHeight(van.pos.x, van.pos.z)) + 0.04f;
  van.colorTint = glm::vec3(0.14f, 0.16f, 0.20f);
  van.maxSpeed = sp.maxSpeed * 1.18f;
  van.accel = sp.accel * 1.20f;
  van.rpm = sp.idleRpm;
  contrabandVehicleId_ = van.id;
  vehicles_.push_back(van);

  // Pick a cross-city dropoff point far from the origin business
  const glm::vec2 candDrops[4] = {{642.0f, 440.0f}, {-672.0f, -68.0f}, {-84.0f, 890.0f}, {38.0f, -168.0f}};
  glm::vec2 bestXZ = candDrops[0];
  float bestD = -1.0f;
  for (const auto& c : candDrops) {
    const float d = glm::distance(glm::vec2(b.pos.x, b.pos.z), c);
    if (d > bestD) { bestD = d; bestXZ = c; }
  }
  contrabandDropPos_ = glm::vec3(bestXZ.x, std::max(0.25f, world.heightfield.sampleHeight(bestXZ.x, bestXZ.y)), bestXZ.y);
  contrabandActive_ = true;
  contrabandBizIdx_ = bizIdx;
  contrabandTimer_ = 150.0f;
  setGpsWaypoint(contrabandDropPos_, "Contraband Buyer Dropoff");
  if (audio) audio->playUiClick();
  pushToast("CONTRABAND RUN: Deliver cargo to the buyer before timer expires!", 4.0f);
  return true;
}

bool GameSession::buyBawsaqShares(int stockIdx, int shares, AudioEngine* audio) {
  if (stockIdx < 0 || stockIdx >= static_cast<int>(bawsaqStocks_.size()) || shares <= 0) return false;
  auto& st = bawsaqStocks_[static_cast<size_t>(stockIdx)];
  const int cost = static_cast<int>(std::ceil(st.price * static_cast<float>(shares)));
  if (playerCash_ < cost) return false;
  playerCash_ -= cost;
  const float prevVal = st.avgCostBasis * static_cast<float>(st.sharesOwned);
  st.sharesOwned += shares;
  st.avgCostBasis = (prevVal + static_cast<float>(cost)) / static_cast<float>(st.sharesOwned);
  recordBankEntry(-cost, "BAWSAQ BUY " + std::to_string(shares) + " " + st.ticker);
  if (audio) audio->playUiClick();
  return true;
}

bool GameSession::sellBawsaqShares(int stockIdx, int shares, AudioEngine* audio) {
  if (stockIdx < 0 || stockIdx >= static_cast<int>(bawsaqStocks_.size()) || shares <= 0) return false;
  auto& st = bawsaqStocks_[static_cast<size_t>(stockIdx)];
  const int toSell = std::min(shares, st.sharesOwned);
  if (toSell <= 0) return false;
  const int proceeds = static_cast<int>(std::floor(st.price * static_cast<float>(toSell)));
  st.sharesOwned -= toSell;
  if (st.sharesOwned == 0) st.avgCostBasis = 0.0f;
  grantCash(proceeds, "BAWSAQ SELL " + std::to_string(toSell) + " " + st.ticker);
  if (audio) audio->playCashChime();
  return true;
}

void GameSession::applyMarketCatalyst(const std::string& ticker, float pctDelta) {
  for (auto& st : bawsaqStocks_) {
    if (st.ticker == ticker) {
      st.prevPrice = st.price;
      st.price = std::clamp(st.price * (1.0f + pctDelta), st.minPrice, st.maxPrice);
      for (size_t i = 0; i + 1 < st.history.size(); ++i) st.history[i] = st.history[i + 1];
      st.history.back() = st.price;
    }
  }
}

int GameSession::totalPortfolioValueUsd() const {
  float sum = 0.0f;
  for (const auto& st : bawsaqStocks_) {
    sum += st.price * static_cast<float>(st.sharesOwned);
  }
  return static_cast<int>(std::round(sum));
}

bool GameSession::spawnAmbientMicroEvent(
  MicroEventKind kind,
  const glm::vec3& nearPos,
  const WorldData& world,
  AudioEngine* audio
) {
  microEvent_ = AmbientMicroEvent{};
  microEvent_.active = true;
  microEvent_.kind = kind;
  microEvent_.timer = 75.0f;

  const glm::vec3 spawnBase = nearPos + glm::vec3(36.0f, 0.0f, 28.0f);
  const float gy = std::max(0.25f, world.heightfield.sampleHeight(spawnBase.x, spawnBase.z));
  microEvent_.pos = glm::vec3(spawnBase.x, gy, spawnBase.z);

  if (kind == MicroEventKind::AiPolicePursuit) {
    microEvent_.label = "WPD High-Speed Pursuit (Stop Rogue Suspect for $750)";
    VehicleEntity rogue{};
    const auto& rSp = vehicleSpec(VehicleModelKind::Challenger);
    rogue.id = nextVehicleId_++;
    rogue.kind = VehicleModelKind::Challenger;
    rogue.pos = microEvent_.pos;
    rogue.colorTint = glm::vec3(0.92f, 0.18f, 0.14f);
    rogue.speed = 21.0f;
    rogue.maxSpeed = rSp.maxSpeed;
    rogue.accel = rSp.accel;
    rogue.headlightsOn = true;
    microEvent_.primaryVehicleId = rogue.id;
    vehicles_.push_back(rogue);

    VehicleEntity cop{};
    const auto& cSp = vehicleSpec(VehicleModelKind::PoliceCruiser);
    cop.id = nextVehicleId_++;
    cop.kind = VehicleModelKind::PoliceCruiser;
    cop.pos = microEvent_.pos - glm::vec3(0.0f, 0.0f, 11.0f);
    cop.colorTint = glm::vec3(1.0f);
    cop.speed = 21.5f;
    cop.maxSpeed = cSp.maxSpeed;
    cop.accel = cSp.accel;
    cop.sirenActive = true;
    cop.headlightsOn = true;
    microEvent_.secondaryVehicleId = cop.id;
    vehicles_.push_back(cop);
    if (audio) audio->playSpatialSiren(cop.pos);
  } else if (kind == MicroEventKind::EmsParamedicRescue) {
    microEvent_.label = "Westgate EMS Paramedic Response";
    // Find an existing downed NPC nearby, or stage a collapsed pedestrian casualty
    int downedId = -1;
    for (const auto& n : npcs_) {
      if (!n.alive && !n.bodyHidden && glm::distance(n.pos, nearPos) < 95.0f) {
        downedId = n.id;
        microEvent_.pos = n.pos;
        break;
      }
    }
    if (downedId < 0) {
      NpcEntity pat{};
      pat.id = nextNpcId_++;
      pat.kind = NpcModelKind::Civilian;
      pat.roadIdx = static_cast<size_t>(-1);
      pat.pos = microEvent_.pos;
      pat.alive = false;
      pat.hp = 0.0f;
      pat.animClip = "knockdown";
      downedId = pat.id;
      npcs_.push_back(pat);
    }
    microEvent_.patientNpcId = downedId;

    VehicleEntity amb{};
    const auto& aSp = vehicleSpec(VehicleModelKind::Ambulance);
    amb.id = nextVehicleId_++;
    amb.kind = VehicleModelKind::Ambulance;
    amb.pos = microEvent_.pos + glm::vec3(8.5f, 0.04f, 4.0f);
    amb.pos.y = std::max(0.25f, world.heightfield.sampleHeight(amb.pos.x, amb.pos.z)) + 0.04f;
    amb.sirenActive = true;
    amb.headlightsOn = true;
    amb.maxSpeed = aSp.maxSpeed;
    amb.accel = aSp.accel;
    microEvent_.primaryVehicleId = amb.id;
    vehicles_.push_back(amb);

    NpcEntity med{};
    med.id = nextNpcId_++;
    med.kind = NpcModelKind::Firefighter; // EMT Rescue Responder
    med.variantIdx = 1;
    med.roadIdx = static_cast<size_t>(-1);
    med.pos = amb.pos + glm::vec3(-2.0f, 0.0f, 0.0f);
    med.homePos = microEvent_.pos;
    med.hp = 100.0f;
    med.maxHp = 100.0f;
    med.animClip = "Run";
    med.displayName = "Westgate Paramedic";
    microEvent_.medicNpcId = med.id;
    npcs_.push_back(med);
  } else {
    microEvent_.label = "Armored Bullion Transport (Breach Van for $1,500)";
    VehicleEntity van{};
    const auto& vSp = vehicleSpec(VehicleModelKind::Kraz);
    van.id = nextVehicleId_++;
    van.kind = VehicleModelKind::Kraz;
    van.pos = microEvent_.pos;
    van.colorTint = glm::vec3(0.16f, 0.24f, 0.34f);
    van.hp = 180.0f;
    van.speed = 13.0f;
    van.maxSpeed = vSp.maxSpeed;
    van.accel = vSp.accel;
    van.headlightsOn = true;
    microEvent_.primaryVehicleId = van.id;
    vehicles_.push_back(van);
  }
  return true;
}

void GameSession::updateEmpireAndHeists(
  float dt,
  const GameInputFrame& input,
  PlayerController& player,
  PhysicsWorld& /*physics*/,
  const WorldData& world,
  AudioEngine* audio
) {
  const float clampedDt = std::min(dt, 0.05f);
  const glm::vec3 pPos = player.position();
  const glm::vec3 actorPos = (inVehicle() && currentVehicle()) ? currentVehicle()->pos : pPos;

  // 1. Passive Business Vault Accrual (ticks every 45 seconds of play)
  businessIncomeAccumSec_ += clampedDt;
  if (businessIncomeAccumSec_ >= 45.0f) {
    businessIncomeAccumSec_ -= 45.0f;
    for (auto& b : businesses_) {
      if (b.owned && b.vaultBalanceUsd < b.maxVaultUsd) {
        b.vaultBalanceUsd = std::min(b.maxVaultUsd, b.vaultBalanceUsd + b.hourlyIncomeUsd);
      }
    }
  }

  // On-foot Business Property Purchase / Collect Prompts
  if (!inVehicle()) {
    for (size_t bi = 0; bi < businesses_.size(); ++bi) {
      auto& b = businesses_[bi];
      if (glm::distance(glm::vec2(pPos.x, pPos.z), glm::vec2(b.pos.x, b.pos.z)) < 3.4f) {
        if (!b.owned) {
          if (contextPrompt_.empty()) {
            contextPrompt_ = "[B] Buy " + b.name + " ($" + std::to_string(b.purchasePriceUsd) + " - Earns $" + std::to_string(b.hourlyIncomeUsd) + "/cycle)";
          }
          if (input.actionPressed) buyBusinessProperty(static_cast<int>(bi), audio);
        } else if (b.vaultBalanceUsd > 0) {
          if (contextPrompt_.empty()) {
            contextPrompt_ = "[B] Collect Vault ($" + std::to_string(b.vaultBalanceUsd) + ") at " + b.name;
          }
          if (input.actionPressed) collectBusinessVault(static_cast<int>(bi), audio);
        }
      }
    }
  }

  // 2. Active Contraband Supply Run
  if (contrabandActive_) {
    contrabandTimer_ -= clampedDt;
    if (contrabandTimer_ <= 0.0f) {
      contrabandActive_ = false;
      pushToast("Contraband run expired - buyer left the drop point.", 3.4f);
    } else if (glm::distance(glm::vec2(actorPos.x, actorPos.z), glm::vec2(contrabandDropPos_.x, contrabandDropPos_.z)) < 6.5f) {
      contrabandActive_ = false;
      const int payout = 2200 + (contrabandBizIdx_ >= 0 ? businesses_[static_cast<size_t>(contrabandBizIdx_)].upgradeLevel * 650 : 0);
      grantCash(payout, "Contraband Shipment Delivered");
      if (contrabandBizIdx_ >= 0) {
        applyMarketCatalyst(businesses_[static_cast<size_t>(contrabandBizIdx_)].linkedTicker, 0.085f);
      }
      clearGpsWaypoint();
      if (audio) audio->playCashChime();
      pushToast("CONTRABAND DELIVERED! +$" + std::to_string(payout) + " & Stock Surge!", 4.2f);
    }
  }

  // 3. Live BAWSAQ Equity Market Micro-Ticks (every 8 seconds)
  stockTickAccumSec_ += clampedDt;
  if (stockTickAccumSec_ >= 8.0f) {
    stockTickAccumSec_ -= 8.0f;
    for (auto& st : bawsaqStocks_) {
      rng_ = rng_ * 1664525u + 1013904223u;
      const float r = (static_cast<float>((rng_ >> 8) & 0xFFFF) / 32768.0f) - 0.992f; // slight upward drift
      const float pct = r * 0.024f;
      st.prevPrice = st.price;
      st.price = std::clamp(st.price * (1.0f + pct), st.minPrice, st.maxPrice);
      for (size_t i = 0; i + 1 < st.history.size(); ++i) st.history[i] = st.history[i + 1];
      st.history.back() = st.price;
    }
  }

  // 4. Multi-Stage Grand Heist Execution (Prep A -> Prep B -> Vault Hack/Thermite -> Getaway)
  if (activeHeist_.active && activeHeist_.heistIdx >= 0 && activeHeist_.heistIdx < static_cast<int>(heists_.size())) {
    auto& h = heists_[static_cast<size_t>(activeHeist_.heistIdx)];
    const float dObj = glm::distance(glm::vec2(actorPos.x, actorPos.z), glm::vec2(activeHeist_.objectivePos.x, activeHeist_.objectivePos.z));

    if (activeHeist_.stage == 0 || activeHeist_.stage == 1) {
      if (dObj < 3.6f) {
        if (contextPrompt_.empty()) contextPrompt_ = "[Hold F / B] Secure Heist Prep Equipment";
        if (input.useHeld || input.actionPressed) {
          h.prepDone[static_cast<size_t>(activeHeist_.stage)] = true;
          activeHeist_.active = false;
          grantCash(850, "Heist Prep Bonus");
          clearGpsWaypoint();
          if (audio) audio->playCashChime();
          pushToast("HEIST PREP COMPLETE! Open Phone -> Heists to launch next stage!", 4.2f);
        }
      }
    } else if (activeHeist_.stage == 2) {
      if (wantedStars_ > 0) activeHeist_.alarmTripped = true;
      if (!inVehicle() && dObj < 4.2f) {
        if (contextPrompt_.empty()) contextPrompt_ = "[Hold F / B] Drill & Loot Vault (" + std::to_string(static_cast<int>(activeHeist_.vaultProgress01 * 100.0f)) + "%)";
        if (input.useHeld || input.actionPressed) {
          // Better Hacker Tier accelerates vault cracking!
          const float crackSpeed = 0.28f + 0.12f * static_cast<float>(activeHeist_.hackerTier);
          activeHeist_.vaultProgress01 = std::min(1.0f, activeHeist_.vaultProgress01 + crackSpeed * clampedDt);
          if (activeHeist_.vaultProgress01 >= 1.0f) {
            activeHeist_.stage = 3;
            activeHeist_.objectivePos = h.getawayPos;
            activeHeist_.directiveText = "GETAWAY: Escape to the clean drop zone & lose WPD tail!";
            setGpsWaypoint(h.getawayPos, "Heist Clean Dropoff");
            if (activeHeist_.approach == HeistApproach::LoudBreach || activeHeist_.alarmTripped) {
              wantedStars_ = std::max(wantedStars_, 3);
              wantedHeat_ = std::max(wantedHeat_, 3.0f);
            }
            if (audio) audio->playCashChime();
            pushToast("VAULT LOOTED! Escape to Getaway Zone!", 4.0f);
          }
        }
      }
    } else if (activeHeist_.stage == 3) {
      if (dObj < 7.5f) {
        const float crewCutPct = 0.06f * (activeHeist_.driverTier + 1) +
                                 0.05f * (activeHeist_.hackerTier + 1) +
                                 0.05f * (activeHeist_.gunmanTier + 1);
        const int netTake = static_cast<int>(std::round(static_cast<float>(activeHeist_.takeRemainingUsd) * (1.0f - crewCutPct)));
        h.completions++;
        h.prepDone = {false, false}; // Ready to replay anytime!
        activeHeist_.active = false;
        wantedStars_ = 0;
        wantedHeat_ = 0.0f;
        grantCash(netTake, "Grand Heist Payout: " + h.title);
        // Market reaction: Sovereign crashes when raided, rival defense surges!
        applyMarketCatalyst("SOVR", -0.16f);
        applyMarketCatalyst("APXH", +0.12f);
        clearGpsWaypoint();
        if (audio) {
          audio->playCashChime();
          audio->playCrowdCheer(0.9f);
        }
        pushToast("HEIST COMPLETE! Net Cut: +$" + std::to_string(netTake) + " (SOVR -16%, APXH +12%!)", 5.0f);
      }
    }
  }

  // 5. Dense Ambient Micro-Events Spawner & Live Simulation
  if (!microEvent_.active) {
    microEventCooldown_ -= clampedDt;
    if (microEventCooldown_ <= 0.0f && !activeMission_.active && activeApartmentIdx_ < 0) {
      microEventCooldown_ = 52.0f;
      // Prefer EMS Paramedic Rescue if there's an unhidden downed NPC nearby!
      bool hasNearbyCasualty = false;
      for (const auto& n : npcs_) {
        if (!n.alive && !n.bodyHidden && glm::distance(n.pos, actorPos) < 75.0f) {
          hasNearbyCasualty = true;
          break;
        }
      }
      const MicroEventKind nextKind = hasNearbyCasualty
        ? MicroEventKind::EmsParamedicRescue
        : static_cast<MicroEventKind>(microEventsCompleted_ % 3);
      spawnAmbientMicroEvent(nextKind, actorPos, world, audio);
    }
  } else {
    microEvent_.timer -= clampedDt;
    if (microEvent_.timer <= 0.0f) {
      microEvent_.active = false;
      return;
    }

    auto findVeh = [&](int id) -> VehicleEntity* {
      for (auto& v : vehicles_) if (v.id == id) return &v;
      return nullptr;
    };
    auto findNpc = [&](int id) -> NpcEntity* {
      for (auto& n : npcs_) if (n.id == id) return &n;
      return nullptr;
    };

    if (microEvent_.kind == MicroEventKind::AiPolicePursuit) {
      VehicleEntity* rogue = findVeh(microEvent_.primaryVehicleId);
      VehicleEntity* cop = findVeh(microEvent_.secondaryVehicleId);
      if (!rogue || rogue->destroyed || rogue->occupiedByPlayer || rogue->hp < 55.0f) {
        microEvent_.active = false;
        microEventsCompleted_++;
        grantCash(750, "WPD Good Citizen Pursuit Assist");
        if (audio) audio->playCashChime();
        pushToast("PURSUIT SUSPECT STOPPED! +$750 WPD Good Samaritan Reward!", 3.8f);
      } else {
        // Advance AI getaway car & pursuing WPD cruiser along forward heading
        const glm::vec3 fwd(std::sin(rogue->yawRad), 0.0f, std::cos(rogue->yawRad));
        rogue->pos += fwd * (18.5f * clampedDt);
        rogue->pos.y = std::max(0.25f, world.heightfield.sampleHeight(rogue->pos.x, rogue->pos.z)) + 0.04f;
        microEvent_.pos = rogue->pos;
        if (cop && !cop->destroyed && !cop->occupiedByPlayer) {
          const glm::vec3 toR = rogue->pos - cop->pos;
          const float d = glm::length(glm::vec2(toR.x, toR.z));
          if (d > 0.5f) cop->yawRad = std::atan2(toR.x, toR.z);
          if (d > 8.5f) {
            cop->pos += glm::normalize(glm::vec3(toR.x, 0.0f, toR.z)) * (19.2f * clampedDt);
            cop->pos.y = std::max(0.25f, world.heightfield.sampleHeight(cop->pos.x, cop->pos.z)) + 0.04f;
          }
        }
      }
    } else if (microEvent_.kind == MicroEventKind::EmsParamedicRescue) {
      NpcEntity* med = findNpc(microEvent_.medicNpcId);
      NpcEntity* pat = findNpc(microEvent_.patientNpcId);
      if (!med || !med->alive || !pat) {
        microEvent_.active = false;
      } else {
        const glm::vec3 toPat = pat->pos - med->pos;
        const float d = glm::length(glm::vec2(toPat.x, toPat.z));
        if (d > 1.15f) {
          med->yawRad = std::atan2(toPat.x, toPat.z);
          med->pos += glm::normalize(glm::vec3(toPat.x, 0.0f, toPat.z)) * (3.6f * clampedDt);
          med->pos.y = std::max(0.25f, world.heightfield.sampleHeight(med->pos.x, med->pos.z));
          med->animClip = "Run";
        } else {
          // Paramedic performs chest compressions & revives downed casualty!
          med->animClip = "crouch_idle";
          if (microEvent_.timer < 69.5f) {
            pat->alive = true;
            pat->hp = 85.0f;
            pat->animClip = "Walk";
            microEvent_.active = false;
            microEventsCompleted_++;
            if (glm::distance(actorPos, pat->pos) < 38.0f) {
              pushToast("Westgate EMS Paramedic revived the injured pedestrian.", 2.8f);
            }
          }
        }
      }
    } else if (microEvent_.kind == MicroEventKind::ArmoredConvoy) {
      VehicleEntity* van = findVeh(microEvent_.primaryVehicleId);
      if (!microEvent_.rewardDropped) {
        if (!van || van->destroyed || van->hp < 75.0f) {
          microEvent_.rewardDropped = true;
          microEvent_.briefcasePos = van ? (van->pos - glm::vec3(0.0f, 0.0f, 4.2f)) : microEvent_.pos;
          microEvent_.briefcasePos.y = std::max(0.25f, world.heightfield.sampleHeight(microEvent_.briefcasePos.x, microEvent_.briefcasePos.z));
          pushToast("ARMORED VAN BREACHED! Collect the $1,500 Bullion Case!", 3.8f);
        } else if (!van->occupiedByPlayer) {
          const glm::vec3 fwd(std::sin(van->yawRad), 0.0f, std::cos(van->yawRad));
          van->pos += fwd * (11.5f * clampedDt);
          van->pos.y = std::max(0.25f, world.heightfield.sampleHeight(van->pos.x, van->pos.z)) + 0.04f;
          microEvent_.pos = van->pos;
        }
      } else if (glm::distance(actorPos, microEvent_.briefcasePos) < 2.8f) {
        microEvent_.active = false;
        microEventsCompleted_++;
        grantCash(1500, "Intercepted Bullion Briefcase");
        applyMarketCatalyst("SOVR", -0.05f);
        if (audio) audio->playCashChime();
        pushToast("COLLECTED $1,500 BULLION BRIEFCASE!", 3.5f);
      }
    }
  }
}

void GameSession::appendEmpireGlbProps(float elapsedSec, std::vector<DynamicGlbPropInstance>& out) const {
  const float bob = std::sin(elapsedSec * 3.0f) * 0.10f;
  if (microEvent_.active && microEvent_.rewardDropped) {
    DynamicGlbPropInstance bag{};
    bag.kind = DynamicGlbPropKind::StashBag;
    bag.pos = microEvent_.briefcasePos + glm::vec3(0.0f, 0.48f + bob, 0.0f);
    bag.yawRad = elapsedSec * 1.8f;
    bag.scale = 1.35f;
    bag.emissive = 0.75f;
    out.push_back(bag);
  }
}

void GameSession::appendEmpireMarkers(float elapsedSec, std::vector<WorldMarkerBox>& out) const {
  const float pulse = 0.5f + 0.5f * std::sin(elapsedSec * 3.2f);

  // 1. Business Property Markers (Emerald = Owned, Cyan = For Sale)
  for (const auto& b : businesses_) {
    const glm::vec3 col = b.owned ? glm::vec3(0.14f, 0.92f, 0.54f) : glm::vec3(0.22f, 0.78f, 0.98f);
    out.push_back(WorldMarkerBox{
      b.pos + glm::vec3(0.0f, 0.08f, 0.0f),
      {2.2f, 0.09f, 2.2f},
      elapsedSec * 0.65f,
      col,
      0.0f,
      2.4f + pulse * 0.8f
    });
  }

  // 2. Active Contraband Dropoff Beacon
  if (contrabandActive_) {
    out.push_back(WorldMarkerBox{
      contrabandDropPos_ + glm::vec3(0.0f, 0.12f, 0.0f),
      {3.8f, 0.12f, 3.8f},
      elapsedSec * 1.2f,
      {0.98f, 0.52f, 0.14f},
      0.0f,
      3.5f + pulse
    });
  }

  // 3. Active Heist Objective Beacon
  if (activeHeist_.active) {
    out.push_back(WorldMarkerBox{
      activeHeist_.objectivePos + glm::vec3(0.0f, 0.12f, 0.0f),
      {3.4f, 0.12f, 3.4f},
      elapsedSec * 1.4f,
      {0.96f, 0.26f, 0.32f},
      0.0f,
      3.8f + pulse
    });
  }
}

void GameSession::appendEmpireLights(float /*elapsedSec*/, std::vector<DynamicPointLight>& out) const {
  if (activeHeist_.active) {
    out.push_back(DynamicPointLight{
      activeHeist_.objectivePos + glm::vec3(0.0f, 2.0f, 0.0f),
      14.0f,
      {0.98f, 0.28f, 0.34f},
      2.6f
    });
  }
}

} // namespace westgate
