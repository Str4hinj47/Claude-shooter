#pragma once

#include "westgate/AudioEngine.hpp"
#include <cstddef>
#include <cstdint>
#include <string>

namespace westgate {

enum class NpcPersonality : uint8_t {
  Friendly  = 0, // Warm, polite, compliments nice rides/suits, runs if gunfire breaks out
  Timid     = 1, // Skittish/cowardly: bolts away screaming on bumps, horns, speeding, drawn guns, or fights
  Sarcastic = 2, // Dry cynical Westgate local: roasts reckless driving, sprinting, staring, and ego
  Hothead   = 3, // Short-fused street brawler! Starts fistfights if bumped, honked at, stared down, or insulted
  Tough     = 4, // Fearless dockworker/athlete/off-duty security: stands ground and fights back hard if provoked
  Nosy      = 5, // Pulls out PearPhone to film chaos, street fights, sirens & supercars ("Straight to Bleeter!")
};
static constexpr size_t kNpcPersonalityCount = 6;

enum class NpcReactionEvent : uint8_t {
  AmbientChatter     = 0,  // Overheard Westgate street talk
  SocialReply        = 1,  // Two-person sidewalk conversation replies
  ProximityGreet     = 2,  // Player walks closely past
  PersonalSpaceStare = 3,  // Player stands right in NPC's face staring
  ShoulderBump       = 4,  // Player sprints/walks into NPC
  WeaponAimedAt      = 5,  // Player points a gun directly at NPC
  WeaponBrandished   = 6,  // Player walks around holding an unholstered firearm
  GunfirePanic       = 7,  // Gunshots or explosions nearby
  MeleeBrawlWitness  = 8,  // Witnessing a street fistfight
  BrawlerStartFight  = 9,  // Aggressive/Tough NPC squaring up to start a fight with player
  BrawlerCombatTaunt = 10, // Mid-fight trash talk while swinging at player
  BrawlerRetreat     = 11, // Brawler hurt badly and losing nerve
  PainReaction       = 12, // Hit/punched/grazed reaction
  RecklessNearMiss   = 13, // Player speeds past / drives on sidewalk / drifts near NPC
  CarHornHonked      = 14, // Player honks horn right near NPC
  VehicleCrashShock  = 15, // Nearby car wreck or explosion
  CarjackVictim      = 16, // Driver yanked out of their car by player
  CarjackWitness     = 17, // Bystander witnessing a carjacking
  NiceRideCompliment = 18, // Player drives past in supercar / muscle / custom chrome / heli
  SharpSuitComment   = 19, // Player walks by in Savile Row suit
  CorpseShock        = 20, // Player carrying a body or standing over fresh corpse
  WantedSirens       = 21, // Police sirens / high wanted pursuit nearby
  WeatherComment     = 22, // Rain, storm, snow, or late-night neon commentary
};
static constexpr size_t kNpcReactionEventCount = 23;

struct NpcBarkSelection {
  const char* line = "";
  const char* speakerTag = "CITIZEN";
  NpcVoiceTone tone = NpcVoiceTone::CalmChat;
};

const char* npcPersonalityLabel(NpcPersonality p);

/** Deterministically assign personality & vocal pitch scale (0.72..1.42) from seed and district/archetype. */
void assignNpcPersonalityAndVoice(
  uint32_t seed,
  uint8_t modelKindRaw,
  bool isIndustrial,
  bool isCoastal,
  NpcPersonality& outPersonality,
  float& outVoicePitch
);

/** Select an authentic, personality-matched voice line & vocal tone for any player action or world state. */
NpcBarkSelection pickNpcReactionLine(
  NpcPersonality personality,
  NpcReactionEvent event,
  uint32_t seed
);

/** Total count of distinct authored NPC voice lines across all tables (for test verification). */
size_t totalAuthoredNpcVoiceLineCount();

} // namespace westgate
