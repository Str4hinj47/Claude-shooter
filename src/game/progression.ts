import type { WeaponId, WeaponSpec } from "../character/rifle";
import { CARS, isCarId, type CarId } from "./vehicles/catalog";
import { getStoryChapterForMission, getStoryChapterForSurveillance, STORYLINE_CHAPTERS } from "./story";
import type { SuitPresetId } from "./characters";
import {
  DEFAULT_BODY_STATS,
  getBodyStatEffects,
  sanitizeBodyStats,
  type BodyStatsProgress,
} from "./bodyStats";

export type CurrencyKey = "credits" | "intel" | "salvage";

export type Currencies = Record<CurrencyKey, number>;

export type UpgradeCategory = "weapons" | "armour" | "stealth" | "precision";

export interface UpgradeDef {
  id: string;
  category: UpgradeCategory;
  name: string;
  subtitle: string;
  maxLevel: number;
  effectLabels: string[]; // 1-indexed per tier (len = maxLevel)
  costs: Partial<Currencies>[]; // per tier (0 -> 1, 1 -> 2, ...)
}

export interface MissionRecord {
  completed: boolean;
  ghost: boolean;
  bestKills: number;
  bestStealthKills: number;
}

export type ArmorFinish = "matte" | "tactical" | "titanium";
export type WeaponFinish = "obsidian" | "coyote" | "arctic" | "crimson" | "gold";
export type WeaponPartFinish = WeaponFinish | "olive" | "cobalt" | "titanium";
export type WeaponOpticId = "holo" | "reddot" | "acog" | "sniper";
export type WeaponMuzzleId = "suppressor" | "osprey" | "wrapped" | "comp";
export type WeaponUnderbarrelId = "none" | "vfg" | "angled" | "laser";
export type WeaponMagId = "standard" | "extended" | "drum";
export type WeaponSlotId = "pistol" | "carbine" | "smg" | "shotgun" | "dmr";

export interface WeaponCustomConfig {
  optic: WeaponOpticId;
  muzzle: WeaponMuzzleId;
  underbarrel: WeaponUnderbarrelId;
  magazine: WeaponMagId;
  bodyFinish: WeaponPartFinish;
  accentFinish: WeaponPartFinish;
  hardwareFinish: WeaponPartFinish;
  reticleColor: string;
}

export const DEFAULT_WEAPON_CONFIGS: Record<WeaponSlotId, WeaponCustomConfig> = {
  pistol: {
    optic: "reddot",
    muzzle: "suppressor",
    underbarrel: "laser",
    magazine: "standard",
    bodyFinish: "obsidian",
    accentFinish: "titanium",
    hardwareFinish: "titanium",
    reticleColor: "#22d3ee",
  },
  carbine: {
    optic: "holo",
    muzzle: "suppressor",
    underbarrel: "vfg",
    magazine: "standard",
    bodyFinish: "obsidian",
    accentFinish: "coyote",
    hardwareFinish: "titanium",
    reticleColor: "#22d3ee",
  },
  smg: {
    optic: "reddot",
    muzzle: "wrapped",
    underbarrel: "vfg",
    magazine: "extended",
    bodyFinish: "obsidian",
    accentFinish: "obsidian",
    hardwareFinish: "titanium",
    reticleColor: "#38bdf8",
  },
  shotgun: {
    optic: "reddot",
    muzzle: "osprey",
    underbarrel: "angled",
    magazine: "standard",
    bodyFinish: "titanium",
    accentFinish: "coyote",
    hardwareFinish: "obsidian",
    reticleColor: "#ff3b30",
  },
  dmr: {
    optic: "sniper",
    muzzle: "suppressor",
    underbarrel: "laser",
    magazine: "standard",
    bodyFinish: "coyote",
    accentFinish: "coyote",
    hardwareFinish: "obsidian",
    reticleColor: "#2dd4bf",
  },
};

/** what each custom part adds to the gun on the scales, kg */
export const WEAPON_PART_KG = {
  optic: { reddot: 0.09, holo: 0.18, acog: 0.33, sniper: 0.52 },
  muzzle: { comp: 0.16, wrapped: 0.28, suppressor: 0.42, osprey: 0.5 },
  underbarrel: { none: 0, angled: 0.08, vfg: 0.11, laser: 0.16 },
  magazine: { standard: 0, extended: 0.12, drum: 0.42 },
} as const;

/** a loaded round, kg — 9 mm, 5.56, 7.62 and 12-gauge */
export const ROUND_KG: Record<WeaponId, number> = {
  pistol: 0.011,
  carbine: 0.012,
  smg: 0.011,
  shotgun: 0.045,
  dmr: 0.024,
};

/**
 * Combat load of the primary: the gun, its furniture, the loaded magazine and the spare
 * ammunition he carries on the rig. This is the mass the body actually has to move.
 */
export function weaponCarryKg(spec: WeaponSpec, cfg: WeaponCustomConfig, magRounds: number, reserveRounds: number): number {
  const kit =
    (WEAPON_PART_KG.optic[cfg.optic] ?? 0) +
    (WEAPON_PART_KG.muzzle[cfg.muzzle] ?? 0) +
    (WEAPON_PART_KG.underbarrel[cfg.underbarrel] ?? 0) +
    (WEAPON_PART_KG.magazine[cfg.magazine] ?? 0);
  // the loaded mag plus roughly half the reserve travels with him
  const rounds = (magRounds + reserveRounds * 0.55) * (ROUND_KG[spec.id] ?? 0.012);
  return spec.weight + kit + rounds;
}

/** handiness of that load, 0 = light kit, 1 = a scoped DMR at full stretch */
export function loadFactor(kg: number): number {
  return Math.min(1, Math.max(0, (kg - 1.2) / 5.6));
}

/** how much the sights wander with this load, relative to a naked pistol (×1 … ×4.8) */
export function swayFactor(kg: number): number {
  return 1 + loadFactor(kg) * 3.818;
}

/** the speed this load costs him, as a fraction (0.24 = 24% slower) */
export function loadSpeedPenalty(kg: number, sprint: boolean): number {
  const p = sprint ? Math.min(0.32, Math.max(0, (kg - 0.9) * 0.055)) : Math.min(0.2, Math.max(0, (kg - 0.9) * 0.038));
  return Math.max(0, 1 - ((sprint ? 1.06 : 1.03) - p));
}

export interface WeaponModEffects {
  magMult: number;
  recoilMult: number;
  spreadMult: number;
  adsFovBonus: number;
  suppressed: boolean;
}

export function getWeaponCustomConfig(save: SaveData, id: WeaponSlotId): WeaponCustomConfig {
  const base = DEFAULT_WEAPON_CONFIGS[id];
  const saved = save.weaponConfigs?.[id];
  if (!saved) return { ...base };
  return {
    optic: saved.optic ?? base.optic,
    muzzle: saved.muzzle ?? base.muzzle,
    underbarrel: saved.underbarrel ?? base.underbarrel,
    magazine: saved.magazine ?? base.magazine,
    bodyFinish: saved.bodyFinish ?? base.bodyFinish,
    accentFinish: saved.accentFinish ?? base.accentFinish,
    hardwareFinish: saved.hardwareFinish ?? base.hardwareFinish,
    reticleColor: typeof saved.reticleColor === "string" ? saved.reticleColor : base.reticleColor,
  };
}

export function getWeaponModEffects(cfg: WeaponCustomConfig): WeaponModEffects {
  const magMult = cfg.magazine === "drum" ? 1.45 : cfg.magazine === "extended" ? 1.2 : 1.0;
  let recoilMult = 1.0;
  let spreadMult = 1.0;
  let suppressed = true;
  if (cfg.muzzle === "comp") {
    recoilMult *= 0.84;
    suppressed = false;
  } else if (cfg.muzzle === "wrapped") {
    recoilMult *= 0.94;
  }
  if (cfg.underbarrel === "vfg") recoilMult *= 0.9;
  else if (cfg.underbarrel === "angled") spreadMult *= 0.92;
  else if (cfg.underbarrel === "laser") spreadMult *= 0.84;

  const adsFovBonus = cfg.optic === "sniper" ? -10 : cfg.optic === "acog" ? -5 : 0;
  return { magMult, recoilMult, spreadMult, adsFovBonus, suppressed };
}

export type NvgMode = "flipped" | "deployed" | "none";

export interface SoldierAppearance {
  suitPreset?: SuitPresetId;
  armorColor: string;
  armorFinish: ArmorFinish;
  gearColor: string;
  visorColor: string;
  visorGlow: number; // 0.15 .. 1.4
  weaponFinish: WeaponFinish;
  nvg: NvgMode;
  backpack: boolean;
  chestRig: boolean;
  holster: boolean;
  headset: boolean;
}

export const DEFAULT_APPEARANCE: SoldierAppearance = {
  suitPreset: "noir",
  armorColor: "#e6e8ec",
  armorFinish: "tactical",
  gearColor: "#2e3338",
  visorColor: "#22d3ee",
  visorGlow: 0.55,
  weaponFinish: "coyote",
  nvg: "flipped",
  backpack: true,
  chestRig: true,
  holster: true,
  headset: true,
};

export type CarPaintFinish = "metallic" | "gloss" | "matte" | "chrome";
export type CarTrimFinish = "black" | "chrome" | "carbon" | "bronze";

export interface CarCustomConfig {
  paintHex?: string;
  paintFinish: CarPaintFinish;
  rimColor: string;
  windowTint: number; // 0 = factory clear, 1 = dark limo
  trimFinish: CarTrimFinish;
  engineLevel: number; // 0..3
  handlingLevel: number; // 0..3
  brakeLevel: number; // 0..3
}

export const DEFAULT_CAR_CUSTOM: CarCustomConfig = {
  paintFinish: "metallic",
  rimColor: "#c8cdd6",
  windowTint: 0.35,
  trimFinish: "black",
  engineLevel: 0,
  handlingLevel: 0,
  brakeLevel: 0,
};

export type ApartmentId = "apt_oldquarter" | "apt_midtown" | "apt_westcoast" | "apt_downtown";

export interface ApartmentDef {
  id: ApartmentId;
  name: string;
  district: string;
  address: string;
  style: string;
  description: string;
  price: number;
  sqft: number;
  /** World-space exterior building entrance door where the player sees [F] Enter / Buy. */
  doorPos: { x: number; y: number; z: number };
  /** Facing angle (radians, matching Three.js box/door yaw) of the exterior entrance facade. */
  doorYaw: number;
  /** World-space spot right outside the door where the player spawns when exiting. */
  exitStreetPos: { x: number; y: number; z: number };
  /** Isolated high-altitude interior center directly over the building (y = 260m). */
  interiorOrigin: { x: number; y: number; z: number };
  /** Street-level Building Multi-Car Garage shutter door position. */
  garageDoorPos: { x: number; y: number; z: number };
  garageDoorYaw: number;
  /** Street-level drive-out exit spot in front of the Building Garage shutter. */
  garageExitPos: { x: number; y: number; z: number };
  /** Multi-Car (8-bay) Building Garage interior center directly beneath the apartment (y = 240m). */
  garageOrigin: { x: number; y: number; z: number };
  /** Accent hex color for Realty / Minimap pins. */
  accentHex: string;
}

export const APARTMENTS: ApartmentDef[] = [
  {
    id: "apt_oldquarter",
    name: "Crescent Brick Flat",
    district: "Old Quarter & Suburbs",
    address: "114 Crescent Row",
    style: "Industrial Warm Brick Loft",
    description:
      "Exposed red brick walls, herringbone walnut floors, brass pendant lighting, custom gunsmith bench, walk-in wardrobe, and panoramic terrace windows overlooking Old Quarter.",
    price: 120,
    sqft: 1450,
    doorPos: { x: -347, y: 4.0, z: 187.4 },
    doorYaw: 0,
    exitStreetPos: { x: -347, y: 4.0, z: 189.8 },
    interiorOrigin: { x: -360, y: 260, z: 180 },
    garageDoorPos: { x: -373, y: 4.0, z: 187.4 },
    garageDoorYaw: 0,
    garageExitPos: { x: -373, y: 4.0, z: 192.0 },
    garageOrigin: { x: -360, y: 240, z: 180 },
    accentHex: "#f59e0b",
  },
  {
    id: "apt_midtown",
    name: "Midtown Horizon Loft",
    district: "Midtown & Del Sol",
    address: "88 Del Sol Avenue (Regal Tower)",
    style: "Art-Deco Slate & Brass Residence",
    description:
      "High-rise Art-Deco suite above Regal Cinema with fluted marble island, sunken lounge, fireplace hearth, tactical armory bench, and skyline view down Del Sol Avenue.",
    price: 320,
    sqft: 2150,
    doorPos: { x: -342, y: 4.5, z: -91.4 },
    doorYaw: Math.PI,
    exitStreetPos: { x: -342, y: 4.5, z: -93.8 },
    interiorOrigin: { x: -342, y: 260, z: -78 },
    garageDoorPos: { x: -331, y: 4.5, z: -91.4 },
    garageDoorYaw: Math.PI,
    garageExitPos: { x: -331, y: 4.5, z: -96.0 },
    garageOrigin: { x: -342, y: 240, z: -78 },
    accentHex: "#38bdf8",
  },
  {
    id: "apt_westcoast",
    name: "Del Sol Oceanfront Condo",
    district: "West Coast & Oceanfront",
    address: "1 Boardwalk Pier Tower",
    style: "Coastal Modern Glass Villa",
    description:
      "Sunlit coastal residence inside the Del Sol Beachfront Resort with bleached oak decking, travertine stone kitchen, ocean-view king suite, walk-in closet, and gunsmith bay.",
    price: 550,
    sqft: 2700,
    doorPos: { x: -628.4, y: 4.5, z: -19 },
    doorYaw: -Math.PI / 2,
    exitStreetPos: { x: -630.8, y: 4.5, z: -19 },
    interiorOrigin: { x: -620, y: 260, z: -25 },
    garageDoorPos: { x: -628.4, y: 4.5, z: -9 },
    garageDoorYaw: -Math.PI / 2,
    garageExitPos: { x: -633.0, y: 4.5, z: -9 },
    garageOrigin: { x: -620, y: 240, z: -25 },
    accentHex: "#22d3ee",
  },
  {
    id: "apt_downtown",
    name: "Sovereign Sky Penthouse",
    district: "Downtown Financial Core",
    address: "1 Sovereign Spire Plaza",
    style: "Ultra-Luxury Obsidian & Marble Sky Suite",
    description:
      "Flagship penthouse atop Sovereign Spire featuring black vein marble waterfall counters, panoramic 270-degree Downtown glass walls, illuminated armory vault, and private master suite.",
    price: 950,
    sqft: 3600,
    doorPos: { x: -18, y: 4.5, z: -222.6 },
    doorYaw: 0,
    exitStreetPos: { x: -18, y: 4.5, z: -220.2 },
    interiorOrigin: { x: -18, y: 260, z: -238 },
    garageDoorPos: { x: -7, y: 4.5, z: -222.6 },
    garageDoorYaw: 0,
    garageExitPos: { x: -7, y: 4.5, z: -218.0 },
    garageOrigin: { x: -18, y: 240, z: -238 },
    accentHex: "#a855f7",
  },
];

export const CAR_TUNING_COSTS: Record<"engine" | "handling" | "brake", number[]> = {
  engine: [75, 145, 240],
  handling: [65, 125, 210],
  brake: [55, 105, 180],
};

export type BoatId = "skiff" | "sunseeker" | "cruiser";

export type DifficultyMode = "operative" | "veteran" | "shadow";

export const DIFFICULTY_PROFILES: Record<
  DifficultyMode,
  { label: string; subtitle: string; hp: number; damage: number; accuracy: number; vision: number; rewardMult: number }
> = {
  operative: {
    label: "OPERATIVE",
    subtitle: "Standard contract threat · 1.0× payout",
    hp: 1.0,
    damage: 1.0,
    accuracy: 1.0,
    vision: 1.0,
    rewardMult: 1.0,
  },
  veteran: {
    label: "VETERAN",
    subtitle: "Hardened patrols · +25% payout",
    hp: 1.2,
    damage: 1.25,
    accuracy: 1.12,
    vision: 1.1,
    rewardMult: 1.25,
  },
  shadow: {
    label: "SHADOW",
    subtitle: "Lethal alerts & optics · +60% payout",
    hp: 1.38,
    damage: 1.55,
    accuracy: 1.25,
    vision: 1.22,
    rewardMult: 1.6,
  },
};

export interface SurveillanceRecord {
  completed: boolean;
  unseen: boolean;
  deepSea: boolean;
  bestTimeSec?: number;
}

export interface SaveData {
  unlocked: number;
  storyStep?: number;
  prologueSeen?: boolean;
  ledgerChoice?: "burn" | "claim" | null;
  escrowClaimed?: boolean;
  currencies: Currencies;
  upgrades: Record<string, number>;
  records: Record<number, MissionRecord>;
  surveillanceRecords?: Record<string, SurveillanceRecord>;
  selectedWeapon: number;
  difficulty?: DifficultyMode;
  appearance: SoldierAppearance;
  weaponConfigs?: Partial<Record<WeaponSlotId, WeaponCustomConfig>>;
  ownedCars: CarId[];
  selectedCar: CarId;
  carPaints: Partial<Record<CarId, string>>;
  carCustoms?: Partial<Record<CarId, CarCustomConfig>>;
  ownedBoats?: BoatId[];
  selectedBoat?: BoatId;
  ownedApartments?: ApartmentId[];
  discoveredDistricts?: string[];
  speedTrapBests?: Record<string, number>;
  bodyStats?: BodyStatsProgress;
  pitRank?: number;
  pitWins?: number;
  pitWinStreak?: number;
  pitBetWins?: number;
  pitBetProfit?: number;
}

export const SAVE_KEY = "vanguard_blackout_save_v1";

export const UPGRADES: UpgradeDef[] = [
  // ---- WEAPONS ----
  {
    id: "barrel_damage",
    category: "weapons",
    name: "Subsonic Hollow-Point",
    subtitle: "Heavy-jacketed subsonic rounds increase per-shot ballistic damage",
    maxLevel: 4,
    effectLabels: ["+12% Damage", "+24% Damage", "+38% Damage", "+55% Damage"],
    costs: [
      { credits: 100, salvage: 15 },
      { credits: 180, salvage: 30 },
      { credits: 290, salvage: 50 },
      { credits: 440, salvage: 80 },
    ],
  },
  {
    id: "silencer_baffle",
    category: "weapons",
    name: "Titanium Baffle Core",
    subtitle: "Multi-stage suppressor baffles shrink gunshot noise radius",
    maxLevel: 4,
    effectLabels: ["-16% Shot Noise", "-30% Shot Noise", "-42% Shot Noise", "-54% Shot Noise"],
    costs: [
      { credits: 90, intel: 10 },
      { credits: 160, intel: 22 },
      { credits: 260, intel: 38 },
      { credits: 390, intel: 60 },
    ],
  },
  {
    id: "extended_mags",
    category: "weapons",
    name: "High-Cap Magazines",
    subtitle: "Expanded magazine wells & reserve pouches across all 4 weapons",
    maxLevel: 4,
    effectLabels: ["+15% Capacity", "+30% Capacity", "+45% Capacity", "+60% Capacity"],
    costs: [
      { credits: 85, salvage: 12 },
      { credits: 155, salvage: 25 },
      { credits: 250, salvage: 45 },
      { credits: 380, salvage: 70 },
    ],
  },
  {
    id: "bolt_cycling",
    category: "weapons",
    name: "Match-Grade Bolt",
    subtitle: "Polished carrier group increases cyclic fire rate (RPM)",
    maxLevel: 4,
    effectLabels: ["+8% Fire Rate", "+16% Fire Rate", "+25% Fire Rate", "+35% Fire Rate"],
    costs: [
      { credits: 95, salvage: 12 },
      { credits: 170, salvage: 28 },
      { credits: 275, salvage: 48 },
      { credits: 420, salvage: 75 },
    ],
  },

  // ---- ARMOUR ----
  {
    id: "ballistic_plates",
    category: "armour",
    name: "Ceramic Ballistic Plates",
    subtitle: "Reinforced chest & back inserts raise maximum operator HP",
    maxLevel: 4,
    effectLabels: ["120 Max HP", "145 Max HP", "175 Max HP", "210 Max HP"],
    costs: [
      { credits: 110, salvage: 18 },
      { credits: 200, salvage: 35 },
      { credits: 320, salvage: 55 },
      { credits: 480, salvage: 85 },
    ],
  },
  {
    id: "kevlar_weave",
    category: "armour",
    name: "Reactive Kevlar Weave",
    subtitle: "Layered aramid trauma liner reduces incoming enemy damage",
    maxLevel: 4,
    effectLabels: ["-10% Dmg Taken", "-20% Dmg Taken", "-30% Dmg Taken", "-40% Dmg Taken"],
    costs: [
      { credits: 100, salvage: 15 },
      { credits: 185, salvage: 30 },
      { credits: 300, salvage: 50 },
      { credits: 450, salvage: 80 },
    ],
  },

  // ---- STEALTH ----
  {
    id: "stealth_boots",
    category: "stealth",
    name: "Soft-Sole Tact-Boots",
    subtitle: "Acoustic dampening soles cut footstep noise & boost crouch speed",
    maxLevel: 4,
    effectLabels: ["-22% Noise · +10% Crouch", "-42% Noise · +20% Crouch", "-62% Noise · +30% Crouch", "-82% Noise · +40% Crouch"],
    costs: [
      { credits: 95, intel: 16 },
      { credits: 175, intel: 30 },
      { credits: 280, intel: 48 },
      { credits: 420, intel: 75 },
    ],
  },
  {
    id: "shadow_cloak",
    category: "stealth",
    name: "Adaptive Thermal Camo",
    subtitle: "Matte light-absorbing rig slows enemy detection & cuts sight range",
    maxLevel: 4,
    effectLabels: ["-12% Detect · -10% Range", "-22% Detect · -18% Range", "-32% Detect · -26% Range", "-42% Detect · -34% Range"],
    costs: [
      { credits: 115, intel: 20 },
      { credits: 210, intel: 38 },
      { credits: 340, intel: 60 },
      { credits: 500, intel: 90 },
    ],
  },

  // ---- PRECISION ----
  {
    id: "recoil_comp",
    category: "precision",
    name: "Gyroscopic Foregrip",
    subtitle: "Counter-balanced weapon stabilization reduces recoil kick",
    maxLevel: 4,
    effectLabels: ["-15% Recoil", "-28% Recoil", "-40% Recoil", "-52% Recoil"],
    costs: [
      { credits: 90, intel: 12, salvage: 10 },
      { credits: 165, intel: 22, salvage: 22 },
      { credits: 265, intel: 36, salvage: 36 },
      { credits: 400, intel: 55, salvage: 55 },
    ],
  },
  {
    id: "optic_calib",
    category: "precision",
    name: "Zero-Shift Optic Rig",
    subtitle: "Precision-aligned glass tightens bullet spread & steadies aim",
    maxLevel: 4,
    effectLabels: ["-18% Spread", "-34% Spread", "-48% Spread", "-60% Spread"],
    costs: [
      { credits: 95, intel: 14, salvage: 10 },
      { credits: 175, intel: 26, salvage: 20 },
      { credits: 280, intel: 42, salvage: 32 },
      { credits: 420, intel: 65, salvage: 50 },
    ],
  },
];

export interface PlayerStats {
  damageMult: number;
  shotNoiseMult: number;
  magMult: number;
  rpmMult: number;
  maxHp: number;
  damageTakenMult: number;
  footstepNoiseMult: number;
  crouchSpeedMult: number;
  enemyDetectSpeedMult: number;
  enemyVisionRangeMult: number;
  recoilMult: number;
  spreadMult: number;
  sprintSpeedMult: number;
  walkSpeedMult: number;
  maxStamina: number;
  staminaRegenMult: number;
  staminaDrainMult: number;
  meleeDamageMult: number;
  meleeKnockbackMult: number;
  dodgeBurstMult: number;
  dodgeCostMult: number;
  reloadSpeedMult: number;
  swimSpeedMult: number;
  swimDrainMult: number;
}

const DEFAULT_SAVE = (): SaveData => ({
  unlocked: 1,
  storyStep: 1,
  prologueSeen: false,
  ledgerChoice: null,
  escrowClaimed: false,
  currencies: { credits: 180, intel: 25, salvage: 25 },
  upgrades: {},
  records: {},
  selectedWeapon: 0,
  difficulty: "operative",
  appearance: { ...DEFAULT_APPEARANCE },
  weaponConfigs: {
    pistol: { ...DEFAULT_WEAPON_CONFIGS.pistol },
    carbine: { ...DEFAULT_WEAPON_CONFIGS.carbine },
    smg: { ...DEFAULT_WEAPON_CONFIGS.smg },
    shotgun: { ...DEFAULT_WEAPON_CONFIGS.shotgun },
    dmr: { ...DEFAULT_WEAPON_CONFIGS.dmr },
  },
  ownedCars: ["golf"],
  selectedCar: "golf",
  carPaints: {},
  carCustoms: {},
  ownedBoats: ["skiff"],
  selectedBoat: "skiff",
  surveillanceRecords: {},
  ownedApartments: [],
  discoveredDistricts: [],
  speedTrapBests: {},
  bodyStats: DEFAULT_BODY_STATS(),
  pitRank: 0,
  pitWins: 0,
});

function isApartmentId(id: string): id is ApartmentId {
  return APARTMENTS.some((a) => a.id === id);
}

function sanitizeCarCustoms(
  raw: unknown,
  legacyPaints: Partial<Record<CarId, string>>,
): Partial<Record<CarId, CarCustomConfig>> {
  const out: Partial<Record<CarId, CarCustomConfig>> = {};
  const src = raw && typeof raw === "object" ? (raw as Record<string, Partial<CarCustomConfig>>) : {};
  for (const spec of CARS) {
    const p = src[spec.id];
    const paint =
      p && typeof p.paintHex === "string" && /^#[0-9a-fA-F]{6}$/.test(p.paintHex)
        ? p.paintHex
        : legacyPaints[spec.id];
    if (!p && !paint) continue;
    out[spec.id] = {
      paintHex: paint,
      paintFinish:
        p?.paintFinish === "gloss" || p?.paintFinish === "matte" || p?.paintFinish === "chrome"
          ? p.paintFinish
          : "metallic",
      rimColor: typeof p?.rimColor === "string" && /^#[0-9a-fA-F]{6}$/.test(p.rimColor) ? p.rimColor : DEFAULT_CAR_CUSTOM.rimColor,
      windowTint: Math.max(0, Math.min(1, Number(p?.windowTint ?? DEFAULT_CAR_CUSTOM.windowTint))),
      trimFinish:
        p?.trimFinish === "chrome" || p?.trimFinish === "carbon" || p?.trimFinish === "bronze"
          ? p.trimFinish
          : "black",
      engineLevel: Math.max(0, Math.min(3, Math.floor(Number(p?.engineLevel ?? 0)))),
      handlingLevel: Math.max(0, Math.min(3, Math.floor(Number(p?.handlingLevel ?? 0)))),
      brakeLevel: Math.max(0, Math.min(3, Math.floor(Number(p?.brakeLevel ?? 0)))),
    };
  }
  return out;
}

function sanitizeWeaponConfigs(raw: unknown): Partial<Record<WeaponSlotId, WeaponCustomConfig>> {
  const out: Partial<Record<WeaponSlotId, WeaponCustomConfig>> = {};
  const src = raw && typeof raw === "object" ? (raw as Record<string, Partial<WeaponCustomConfig>>) : {};
  (["pistol", "carbine", "smg", "shotgun", "dmr"] as WeaponSlotId[]).forEach((id) => {
    const base = DEFAULT_WEAPON_CONFIGS[id];
    const p = src[id];
    out[id] = p && typeof p === "object"
      ? {
          optic: p.optic ?? base.optic,
          muzzle: p.muzzle ?? base.muzzle,
          underbarrel: p.underbarrel ?? base.underbarrel,
          magazine: p.magazine ?? base.magazine,
          bodyFinish: p.bodyFinish ?? base.bodyFinish,
          accentFinish: p.accentFinish ?? base.accentFinish,
          hardwareFinish: p.hardwareFinish ?? base.hardwareFinish,
          reticleColor: typeof p.reticleColor === "string" ? p.reticleColor : base.reticleColor,
        }
      : { ...base };
  });
  return out;
}

export function loadSave(): SaveData {
  try {
    const raw = localStorage.getItem(SAVE_KEY);
    if (!raw) return DEFAULT_SAVE();
    const p = JSON.parse(raw) as Partial<SaveData>;
    const rawOwned = Array.isArray(p.ownedCars) ? p.ownedCars.filter((c): c is CarId => typeof c === "string" && isCarId(c)) : [];
    const ownedCars: CarId[] = ["golf", ...rawOwned.filter((c) => c !== "golf")];
    const selectedCar: CarId =
      typeof p.selectedCar === "string" && isCarId(p.selectedCar) && ownedCars.includes(p.selectedCar)
        ? p.selectedCar
        : "golf";
    const carPaints: Partial<Record<CarId, string>> = {};
    if (p.carPaints && typeof p.carPaints === "object") {
      for (const [k, v] of Object.entries(p.carPaints)) {
        if (isCarId(k) && typeof v === "string" && /^#[0-9a-fA-F]{6}$/.test(v)) {
          carPaints[k] = v;
        }
      }
    }
    const rawApts = Array.isArray(p.ownedApartments)
      ? p.ownedApartments.filter((id): id is ApartmentId => typeof id === "string" && isApartmentId(id))
      : [];
    const ownedApartments = Array.from(new Set(rawApts));
    const rawBoats = Array.isArray(p.ownedBoats)
      ? p.ownedBoats.filter((b): b is BoatId => b === "skiff" || b === "sunseeker" || b === "cruiser")
      : [];
    const ownedBoats: BoatId[] = ["skiff", ...rawBoats.filter((b) => b !== "skiff")];
    const selectedBoat: BoatId =
      p.selectedBoat === "sunseeker" || p.selectedBoat === "cruiser"
        ? ownedBoats.includes(p.selectedBoat)
          ? p.selectedBoat
          : "skiff"
        : "skiff";
    const surveillanceRecords: Record<string, SurveillanceRecord> =
      p.surveillanceRecords && typeof p.surveillanceRecords === "object"
        ? { ...p.surveillanceRecords }
        : {};
    const discoveredDistricts = Array.isArray(p.discoveredDistricts)
      ? Array.from(new Set(p.discoveredDistricts.filter((d): d is string => typeof d === "string")))
      : [];
    const speedTrapBests: Record<string, number> = {};
    if (p.speedTrapBests && typeof p.speedTrapBests === "object") {
      for (const [k, v] of Object.entries(p.speedTrapBests)) {
        if (typeof v === "number" && Number.isFinite(v) && v > 0) speedTrapBests[k] = v;
      }
    }
    const records: Record<number, MissionRecord> =
      p.records && typeof p.records === "object" ? { ...p.records } : {};
    let derivedStep = typeof p.storyStep === "number" && Number.isFinite(p.storyStep) ? Math.max(1, Math.floor(p.storyStep)) : 1;
    if (p.storyStep === undefined) {
      for (const ch of STORYLINE_CHAPTERS) {
        if (ch.chapter <= 0) continue;
        const done =
          (ch.kind === "mission" && ch.missionId !== undefined && records[ch.missionId]?.completed) ||
          (ch.kind === "surveillance" && ch.surveillanceId && surveillanceRecords[ch.surveillanceId]?.completed);
        if (done) derivedStep = Math.max(derivedStep, ch.chapter + 1);
      }
    }
    return {
      unlocked: Math.max(1, Number(p.unlocked ?? 1)),
      storyStep: derivedStep,
      prologueSeen:
        typeof p.prologueSeen === "boolean"
          ? p.prologueSeen
          : Number(p.unlocked ?? 1) > 1 || Object.keys(records).length > 0,
      ledgerChoice: p.ledgerChoice === "burn" || p.ledgerChoice === "claim" ? p.ledgerChoice : null,
      escrowClaimed: Boolean(p.escrowClaimed),
      currencies: {
        credits: Number(p.currencies?.credits ?? 180),
        intel: Number(p.currencies?.intel ?? 25),
        salvage: Number(p.currencies?.salvage ?? 25),
      },
      upgrades: p.upgrades && typeof p.upgrades === "object" ? { ...p.upgrades } : {},
      records,
      surveillanceRecords,
      selectedWeapon: Number(p.selectedWeapon ?? 0),
      difficulty:
        p.difficulty === "veteran" || p.difficulty === "shadow" || p.difficulty === "operative"
          ? p.difficulty
          : "operative",
      appearance: {
        ...DEFAULT_APPEARANCE,
        ...(p.appearance && typeof p.appearance === "object" ? p.appearance : {}),
      },
      weaponConfigs: sanitizeWeaponConfigs(p.weaponConfigs),
      ownedCars,
      selectedCar,
      carPaints,
      carCustoms: sanitizeCarCustoms(p.carCustoms, carPaints),
      ownedBoats,
      selectedBoat,
      ownedApartments,
      discoveredDistricts,
      speedTrapBests,
      bodyStats: sanitizeBodyStats(p.bodyStats),
      pitRank: Math.max(0, Math.floor(Number(p.pitRank ?? 0))),
      pitWins: Math.max(0, Math.floor(Number(p.pitWins ?? 0))),
      pitWinStreak: Math.max(0, Math.floor(Number(p.pitWinStreak ?? 0))),
      pitBetWins: Math.max(0, Math.floor(Number(p.pitBetWins ?? 0))),
      pitBetProfit: Math.round(Number(p.pitBetProfit ?? 0)),
    };
  } catch {
    return DEFAULT_SAVE();
  }
}

export function writeSave(data: SaveData) {
  try {
    localStorage.setItem(SAVE_KEY, JSON.stringify(data));
  } catch {}
}

export function resetSave(): SaveData {
  const fresh = DEFAULT_SAVE();
  writeSave(fresh);
  return fresh;
}

export function markPrologueSeen(): SaveData {
  const save = loadSave();
  save.prologueSeen = true;
  writeSave(save);
  return save;
}

export function setLedgerChoice(choice: "burn" | "claim"): SaveData {
  const save = loadSave();
  save.ledgerChoice = choice;
  if (choice === "claim" && !save.escrowClaimed) {
    save.escrowClaimed = true;
    save.currencies.credits += 25000;
  }
  writeSave(save);
  return save;
}

export interface MissionConsequence {
  visionRangeMult: number;
  detectSpeedMult: number;
  enemyHpMult: number;
  preClearedTerminalId?: string;
  bannerTitle?: string;
  bannerText?: string;
  bannerTone?: "advantage" | "alert";
}

export function getMissionConsequences(save: SaveData, missionId: number): MissionConsequence {
  const out: MissionConsequence = {
    visionRangeMult: 1,
    detectSpeedMult: 1,
    enemyHpMult: 1,
  };

  // Ch 01 (M1 Paper Trail) + Ch 02 (Bell) -> Ch 03 (M4 Black Ledger)
  if (missionId === 4) {
    const r1 = save.records?.[1];
    const h1 = save.surveillanceRecords?.hit_port_auditor;
    if (r1?.completed) {
      if (r1.ghost) {
        out.visionRangeMult *= 0.85;
        out.bannerTone = "advantage";
        out.bannerTitle = "GHOST INTEL ADVANTAGE";
        out.bannerText = "Highland Village stayed quiet — Eastgate Port patrols are relaxed (-15% guard vision).";
      } else {
        out.visionRangeMult *= 1.15;
        out.bannerTone = "alert";
        out.bannerTitle = "HIGHLAND BLOWBACK";
        out.bannerText = "Highland gunshots alerted port security — Eastgate guards sweep further (+15% vision).";
      }
    }
    if (h1?.completed) {
      if (h1.unseen) {
        out.detectSpeedMult *= 0.88;
        out.bannerTone = out.bannerTone ?? "advantage";
        out.bannerTitle = out.bannerTitle ?? "PORT SEALS SILENCED";
        out.bannerText = `${out.bannerText ? out.bannerText + " " : ""}Bell vanished unseen (-12% port detection speed).`;
      } else {
        out.enemyHpMult *= 1.12;
        out.bannerTone = "alert";
        out.bannerTitle = "HARBOR REINFORCEMENTS";
        out.bannerText = `${out.bannerText ? out.bannerText + " " : ""}Bell's noisy hit put Ren's deck crew in flak vests (+12% HP).`;
      }
    }
  }

  // Ch 03 (M4 Black Ledger) -> Ch 04 (M2 Glass Vault)
  if (missionId === 2 && save.records?.[4]?.completed) {
    if (save.records[4].ghost) {
      out.detectSpeedMult *= 0.88;
      out.bannerTone = "advantage";
      out.bannerTitle = "SILENT HARBOR EXTRACTION";
      out.bannerText = "Eastgate Docks went unalerted — Midtown site security is off guard (-12% detection speed).";
    } else {
      out.detectSpeedMult *= 1.15;
      out.bannerTone = "alert";
      out.bannerTitle = "DOCKSIDE ALERT SPILLOVER";
      out.bannerText = "Harbor alarms rippled into Midtown — construction guards react faster (+15% detection speed).";
    }
  }

  // Ch 04 (M2 Glass Vault) + Ch 05 (Dr. Kaine) -> Ch 06 (M3 Dead Drop)
  if (missionId === 3) {
    const r2 = save.records?.[2];
    const h2 = save.surveillanceRecords?.hit_pharma_fixer;
    if (r2?.completed) {
      if (r2.ghost) {
        out.visionRangeMult *= 0.88;
        out.bannerTone = "advantage";
        out.bannerTitle = "UNTRACED CIPHER";
        out.bannerText = "Midtown Vault stayed dark — Kroll's rooftop snipers have no track on you (-12% vision).";
      } else {
        out.detectSpeedMult *= 1.15;
        out.bannerTone = "alert";
        out.bannerTitle = "KROLL ON HIGH ALERT";
        out.bannerText = "Midtown shootout tipped Kroll off — NVG units spot threats faster (+15% detection speed).";
      }
    }
    if (h2?.completed) {
      if (h2.unseen) {
        out.enemyHpMult *= 0.85;
        out.bannerTone = out.bannerTone ?? "advantage";
        out.bannerTitle = out.bannerTitle ?? "STIM SUPPLY COLLAPSED";
        out.bannerText = `${out.bannerText ? out.bannerText + " " : ""}Dr. Kaine disappeared unseen (-15% enemy stim endurance).`;
      } else {
        out.enemyHpMult *= 1.12;
        out.bannerTone = "alert";
        out.bannerTitle = "DOUBLE-DOSED NVG DETAIL";
        out.bannerText = `${out.bannerText ? out.bannerText + " " : ""}Kaine's noisy hit put Kroll's guards on combat stims (+12% HP).`;
      }
    }
  }

  // Ch 07 (Damon Vale) -> Ch 08 (M5 Hostile Takeover)
  if (missionId === 5 && save.surveillanceRecords?.hit_syndicate_architect?.completed) {
    if (save.surveillanceRecords.hit_syndicate_architect.unseen) {
      out.preClearedTerminalId = "m5_t1";
      out.bannerTone = "advantage";
      out.bannerTitle = "VALE OVERRIDE ACTIVE";
      out.bannerText = "Damon Vale vanished unseen — West Security Terminal starts pre-compromised (1/3 cleared).";
    } else {
      out.enemyHpMult = 1.15;
      out.bannerTone = "alert";
      out.bannerTitle = "APEX LOCKDOWN SURGE";
      out.bannerText = "Vale's noisy hit tipped Sorin off — Apex black-ops wear heavy trauma plates (+15% HP).";
    }
  }

  // Ch 08 (M5 Hostile Takeover) -> Ch 09 (M6 The Sovereign Contract)
  if (missionId === 6 && save.records?.[5]?.completed) {
    if (save.records[5].ghost) {
      out.visionRangeMult *= 0.88;
      out.bannerTone = "advantage";
      out.bannerTitle = "CLEAN TOWER BREACH";
      out.bannerText = "Sorin's fall never triggered a Consortium beacon — Ironridge patrols are relaxed (-12% vision).";
    } else {
      out.visionRangeMult *= 1.15;
      out.detectSpeedMult *= 1.12;
      out.bannerTone = "alert";
      out.bannerTitle = "CITADEL RED ALERT";
      out.bannerText = "Apex Tower gunfire triggered Sorin's Ironridge beacon (+15% Praetorian vision, +12% detection).";
    }
  }

  return out;
}

export function getUpgradeLevel(save: SaveData, id: string): number {
  return Math.max(0, Math.min(4, save.upgrades[id] ?? 0));
}

export function canAfford(currencies: Currencies, cost: Partial<Currencies>): boolean {
  return (
    currencies.credits >= (cost.credits ?? 0) &&
    currencies.intel >= (cost.intel ?? 0) &&
    currencies.salvage >= (cost.salvage ?? 0)
  );
}

export function purchaseUpgrade(id: string): SaveData | null {
  const def = UPGRADES.find((u) => u.id === id);
  if (!def) return null;
  const save = loadSave();
  const lvl = getUpgradeLevel(save, id);
  if (lvl >= def.maxLevel) return null;
  const cost = def.costs[lvl];
  if (!canAfford(save.currencies, cost)) return null;
  save.currencies.credits -= cost.credits ?? 0;
  save.currencies.intel -= cost.intel ?? 0;
  save.currencies.salvage -= cost.salvage ?? 0;
  save.upgrades[id] = lvl + 1;
  writeSave(save);
  return save;
}

export function purchaseCar(carId: CarId): SaveData | null {
  const spec = CARS.find((c) => c.id === carId);
  if (!spec) return null;
  const save = loadSave();
  if (save.ownedCars.includes(carId)) return null;
  if (save.currencies.credits < spec.price) return null;
  save.currencies.credits -= spec.price;
  save.ownedCars.push(carId);
  save.selectedCar = carId;
  writeSave(save);
  return save;
}

export function selectOwnedCar(carId: CarId, paintHex?: string | null): SaveData | null {
  const save = loadSave();
  if (!save.ownedCars.includes(carId)) return null;
  save.selectedCar = carId;
  if (!save.carCustoms) save.carCustoms = {};
  const prev = getCarCustomConfig(save, carId);
  if (paintHex === null) {
    delete save.carPaints[carId];
    save.carCustoms[carId] = { ...prev, paintHex: undefined };
  } else if (typeof paintHex === "string" && /^#[0-9a-fA-F]{6}$/.test(paintHex)) {
    save.carPaints[carId] = paintHex;
    save.carCustoms[carId] = { ...prev, paintHex };
  }
  writeSave(save);
  return save;
}

export function getCarCustomConfig(save: SaveData, carId: CarId): CarCustomConfig {
  const existing = save.carCustoms?.[carId];
  const legacyPaint = save.carPaints?.[carId];
  return {
    ...DEFAULT_CAR_CUSTOM,
    ...(existing ?? {}),
    paintHex: existing?.paintHex ?? legacyPaint,
  };
}

export function updateCarCustomConfig(
  carId: CarId,
  patch: Partial<Omit<CarCustomConfig, "engineLevel" | "handlingLevel" | "brakeLevel">>,
): SaveData | null {
  const save = loadSave();
  if (!save.ownedCars.includes(carId)) return null;
  if (!save.carCustoms) save.carCustoms = {};
  const next = { ...getCarCustomConfig(save, carId), ...patch };
  if (patch.paintHex === undefined && "paintHex" in patch) {
    delete save.carPaints[carId];
  } else if (next.paintHex && /^#[0-9a-fA-F]{6}$/.test(next.paintHex)) {
    save.carPaints[carId] = next.paintHex;
  }
  save.carCustoms[carId] = next;
  writeSave(save);
  return save;
}

export function upgradeCarTuning(carId: CarId, stat: "engine" | "handling" | "brake"): SaveData | null {
  const save = loadSave();
  if (!save.ownedCars.includes(carId)) return null;
  const cur = getCarCustomConfig(save, carId);
  const key = stat === "engine" ? "engineLevel" : stat === "handling" ? "handlingLevel" : "brakeLevel";
  const lvl = cur[key];
  if (lvl >= 3) return null;
  const cost = CAR_TUNING_COSTS[stat][lvl];
  if (save.currencies.credits < cost) return null;
  save.currencies.credits -= cost;
  if (!save.carCustoms) save.carCustoms = {};
  save.carCustoms[carId] = { ...cur, [key]: lvl + 1 };
  writeSave(save);
  return save;
}

export function purchaseApartment(id: ApartmentId): SaveData | null {
  const def = APARTMENTS.find((a) => a.id === id);
  if (!def) return null;
  const save = loadSave();
  const owned = save.ownedApartments ?? [];
  if (owned.includes(id)) return null;
  if (save.currencies.credits < def.price) return null;
  save.currencies.credits -= def.price;
  save.ownedApartments = [...owned, id];
  writeSave(save);
  return save;
}

export function awardDrivingCredits(credits: number): SaveData {
  const save = loadSave();
  const gain = Math.max(0, Math.floor(credits));
  if (gain > 0) {
    save.currencies.credits += gain;
    writeSave(save);
  }
  return save;
}

export function recordDiscoveredDistrict(districtId: string): boolean {
  const save = loadSave();
  const list = save.discoveredDistricts ?? [];
  if (list.includes(districtId)) return false;
  save.discoveredDistricts = [...list, districtId];
  writeSave(save);
  return true;
}

export function recordSpeedTrapBest(trapId: string, kmh: number): void {
  const save = loadSave();
  const map = save.speedTrapBests ?? {};
  if (kmh > (map[trapId] ?? 0)) {
    save.speedTrapBests = { ...map, [trapId]: kmh };
    writeSave(save);
  }
}

export function saveBodyStats(bodyStats: BodyStatsProgress): void {
  const save = loadSave();
  save.bodyStats = sanitizeBodyStats(bodyStats);
  writeSave(save);
}

export function getPlayerStats(save = loadSave()): PlayerStats {
  const lv = (id: string) => getUpgradeLevel(save, id);
  const body = getBodyStatEffects(sanitizeBodyStats(save.bodyStats).values);
  const dmgT = [1, 1.12, 1.24, 1.38, 1.55];
  const shotNT = [1, 0.84, 0.7, 0.58, 0.46];
  const magT = [1, 1.15, 1.3, 1.45, 1.6];
  const rpmT = [1, 1.08, 1.16, 1.25, 1.35];
  const hpT = [100, 120, 145, 175, 210];
  const defT = [1, 0.9, 0.8, 0.7, 0.6];
  const footT = [1, 0.78, 0.58, 0.38, 0.18];
  const crSpdT = [1, 1.1, 1.2, 1.3, 1.4];
  const detSpdT = [1, 0.88, 0.78, 0.68, 0.58];
  const visRngT = [1, 0.9, 0.82, 0.74, 0.66];
  const recT = [1, 0.85, 0.72, 0.6, 0.48];
  const sprT = [1, 0.82, 0.66, 0.52, 0.4];
  return {
    damageMult: dmgT[lv("barrel_damage")],
    shotNoiseMult: shotNT[lv("silencer_baffle")],
    magMult: magT[lv("extended_mags")],
    rpmMult: rpmT[lv("bolt_cycling")],
    maxHp: hpT[lv("ballistic_plates")] + body.bonusMaxHp,
    damageTakenMult: defT[lv("kevlar_weave")] * body.damageTakenMult,
    footstepNoiseMult: footT[lv("stealth_boots")] * body.footstepNoiseMult,
    crouchSpeedMult: crSpdT[lv("stealth_boots")] * body.crouchSpeedMult,
    enemyDetectSpeedMult: detSpdT[lv("shadow_cloak")] * body.detectSpeedMult,
    enemyVisionRangeMult: visRngT[lv("shadow_cloak")],
    recoilMult: recT[lv("recoil_comp")] * body.recoilMult,
    spreadMult: sprT[lv("optic_calib")] * body.spreadMult,
    sprintSpeedMult: body.sprintSpeedMult,
    walkSpeedMult: body.walkSpeedMult,
    maxStamina: body.maxStamina,
    staminaRegenMult: body.staminaRegenMult,
    staminaDrainMult: body.staminaDrainMult,
    meleeDamageMult: body.meleeDamageMult,
    meleeKnockbackMult: body.meleeKnockbackMult,
    dodgeBurstMult: body.dodgeBurstMult,
    dodgeCostMult: body.dodgeCostMult,
    reloadSpeedMult: body.reloadSpeedMult,
    swimSpeedMult: body.swimSpeedMult,
    swimDrainMult: body.swimDrainMult,
  };
}

export interface MissionReward {
  credits: number;
  intel: number;
  salvage: number;
  ghostBonus: boolean;
  rank?: "S" | "A" | "B" | "C";
  accuracyPct?: number;
  headshots?: number;
  durationSec?: number;
  difficulty?: DifficultyMode;
}

export function setDifficultyMode(mode: DifficultyMode): SaveData {
  const save = loadSave();
  save.difficulty = mode;
  writeSave(save);
  return save;
}

export function previewMissionBaseReward(missionId: number, difficulty: DifficultyMode = "operative"): Currencies {
  const mult = DIFFICULTY_PROFILES[difficulty]?.rewardMult ?? 1;
  if (missionId === 0) return { credits: Math.round(40 * mult), intel: 8, salvage: 8 };
  return {
    credits: Math.round((120 + missionId * 55) * mult),
    intel: Math.round((15 + missionId * 8) * mult),
    salvage: Math.round((18 + missionId * 9) * mult),
  };
}

export function awardMissionReward(
  missionId: number,
  kills: number,
  stealthKills: number,
  alerts: number,
  success: boolean,
  stats?: { shotsFired?: number; shotsHit?: number; headshots?: number; durationSec?: number },
): { save: SaveData; reward: MissionReward } {
  const save = loadSave();
  const difficulty: DifficultyMode = save.difficulty ?? "operative";
  const mult = DIFFICULTY_PROFILES[difficulty]?.rewardMult ?? 1;
  const fired = stats?.shotsFired ?? 0;
  const hit = stats?.shotsHit ?? 0;
  const accuracyPct = fired > 0 ? Math.min(100, Math.round((hit / fired) * 100)) : 100;
  const headshots = stats?.headshots ?? 0;
  const durationSec = Math.max(0, Math.round(stats?.durationSec ?? 0));

  if (!success) {
    // Partial salvage/intel on abort or KIA so runs still progress slightly
    const reward: MissionReward = {
      credits: kills * 8 + stealthKills * 6,
      intel: stealthKills * 3,
      salvage: kills * 3,
      ghostBonus: false,
      accuracyPct,
      headshots,
      durationSec,
      difficulty,
    };
    save.currencies.credits += reward.credits;
    save.currencies.intel += reward.intel;
    save.currencies.salvage += reward.salvage;
    writeSave(save);
    return { save, reward };
  }

  const base = previewMissionBaseReward(missionId, difficulty);
  const ghostBonus = missionId > 0 && alerts === 0;
  let score = 0;
  if (alerts === 0) score += 45;
  else if (alerts === 1) score += 22;
  if (accuracyPct >= 55) score += 20;
  else if (accuracyPct >= 35) score += 10;
  if (stealthKills >= 2 || headshots >= 2) score += 15;
  if (durationSec > 0 && durationSec <= 300) score += 20;
  else if (durationSec <= 480) score += 10;
  const rank: "S" | "A" | "B" | "C" = score >= 80 ? "S" : score >= 55 ? "A" : score >= 30 ? "B" : "C";

  const reward: MissionReward = {
    credits: base.credits + Math.round((kills * 10 + stealthKills * 14 + (ghostBonus ? 120 : 0)) * mult),
    intel: base.intel + stealthKills * 5 + (ghostBonus ? 35 : 0),
    salvage: base.salvage + kills * 4 + (ghostBonus ? 20 : 0),
    ghostBonus,
    rank,
    accuracyPct,
    headshots,
    durationSec,
    difficulty,
  };

  save.currencies.credits += reward.credits;
  save.currencies.intel += reward.intel;
  save.currencies.salvage += reward.salvage;

  if (missionId > 0) {
    save.unlocked = Math.max(save.unlocked, missionId + 1);
    const chapter = getStoryChapterForMission(missionId);
    if (chapter) {
      save.storyStep = Math.max(save.storyStep ?? 1, chapter.chapter + 1);
    }
    const prev = save.records[missionId];
    save.records[missionId] = {
      completed: true,
      ghost: Boolean(prev?.ghost || ghostBonus),
      bestKills: Math.max(prev?.bestKills ?? 0, kills),
      bestStealthKills: Math.max(prev?.bestStealthKills ?? 0, stealthKills),
    };
  }
  writeSave(save);
  return { save, reward };
}

export function recordSurveillanceContract(
  contractId: string,
  rewardCredits: number,
  unseen: boolean,
  deepSea: boolean,
  elapsedSec: number,
): SaveData {
  const save = loadSave();
  save.currencies.credits += Math.max(0, Math.floor(rewardCredits));
  save.currencies.intel += unseen ? 40 : 20;
  if (!save.surveillanceRecords) save.surveillanceRecords = {};
  const prev = save.surveillanceRecords[contractId];
  save.surveillanceRecords[contractId] = {
    completed: true,
    unseen: Boolean(prev?.unseen || unseen),
    deepSea: Boolean(prev?.deepSea || deepSea),
    bestTimeSec:
      prev?.bestTimeSec != null
        ? Math.min(prev.bestTimeSec, Math.round(elapsedSec))
        : Math.round(elapsedSec),
  };
  const chapter = getStoryChapterForSurveillance(contractId);
  if (chapter) {
    save.storyStep = Math.max(save.storyStep ?? 1, chapter.chapter + 1);
  }
  writeSave(save);
  return save;
}

export function recordFightPitWin(tierIndex: number, rewardCredits: number): SaveData {
  const save = loadSave();
  save.currencies.credits += Math.max(0, Math.floor(rewardCredits));
  save.pitWins = (save.pitWins ?? 0) + 1;
  save.pitWinStreak = (save.pitWinStreak ?? 0) + 1;
  save.pitRank = Math.max(save.pitRank ?? 0, tierIndex + 1);
  writeSave(save);
  return save;
}

export function resetFightPitStreak(): SaveData {
  const save = loadSave();
  save.pitWinStreak = 0;
  writeSave(save);
  return save;
}

export function spendPitCredits(amount: number): { ok: boolean; save: SaveData } {
  const save = loadSave();
  const cost = Math.max(0, Math.floor(amount));
  if (save.currencies.credits < cost) return { ok: false, save };
  save.currencies.credits -= cost;
  writeSave(save);
  return { ok: true, save };
}

export function recordFightPitBetResult(wager: number, payout: number): SaveData {
  const save = loadSave();
  const cleanPayout = Math.max(0, Math.round(payout));
  const cleanWager = Math.max(0, Math.round(wager));
  save.currencies.credits += cleanPayout;
  if (cleanPayout > 0) {
    save.pitBetWins = (save.pitBetWins ?? 0) + 1;
  }
  save.pitBetProfit = (save.pitBetProfit ?? 0) + (cleanPayout - cleanWager);
  writeSave(save);
  return save;
}
