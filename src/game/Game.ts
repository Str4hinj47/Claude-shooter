import * as THREE from "three";
import { RoomEnvironment } from "three/examples/jsm/environments/RoomEnvironment.js";
import {
  BloomEffect,
  EffectComposer,
  EffectPass,
  RenderPass,
  SMAAEffect,
  SMAAPreset,
  ToneMappingEffect,
  ToneMappingMode,
} from "postprocessing";
import { N8AOPostPass } from "n8ao";
import { SoldierRig, MAG_SIZE, type RigStatus } from "../character/SoldierRig";
import { BallisticsSystem, type BulletHit, type BulletRound, type BulletSurface, type BulletCastHit } from "./combat/Ballistics";
import { GrenadeField } from "./combat/Grenades";
import type { MeleeMoveDef } from "../character/HandToHandCombat";
import { WEAPONS, type WeaponId } from "../character/rifle";
import { type World, type SurfaceKind } from "./world";
import { buildLevelAsync, type LevelResult } from "./levels";
import { CombatFX, Sfx } from "./fx";
import { NavMeshSystem } from "./ai/NavMeshSystem";
import { JoltPhysicsWorld } from "./physics/JoltPhysicsWorld";
import { buildBvhForObjects, disposeBvhForObjects, installBvhPatches } from "./physics/BvhAccelerator";
import { OrganicMotionNoise } from "../character/AnimationMotion";
import { MountAnimation, doorAmountFor, sampleSeated, type MountAnchors, type MountFrame } from "../character/VehicleMotion";
import { doorLocalFor, driverAnchors, seatCarOf, type DoorLocal } from "./vehicles/vehicleSeats";
import type { DriveableVehicle, WestgateVehicleManager } from "./city/VehicleSystem";
import { Spring, clamp, damp, lerp } from "../character/math";
import {
  CHECKPOINT_GRACE_SEC,
  checkpointLabel,
  checkpointResumeHint,
  makeCheckpoint,
  shouldReplaceCheckpoint,
  type MissionCheckpoint,
} from "./missionCheckpoint";
import {
  compassFromDelta,
  objectiveTally,
  reinforcementBudget,
  stageView,
  threatDetail,
  threatTargetLevel,
  THREAT_ACCENTS,
  THREAT_LABELS,
  waveInterval,
  waveSize,
} from "./missionDirection";
import { hazardPlanFor, type HazardHud } from "./missionHazards";
import { holdHud, newHold, stepHold, type HoldHud, type HoldRuntime } from "./missionHold";
import { SiteHazardSystem } from "./fx/siteHazards";
import { Ally, Enemy, Fighter, RescueNPC, resolveCircleAABBs, type CombatHost, type SoundKind, type SquadCommsKind } from "./Enemy";
import {
  BOSS_TAUNTS,
  getMissionLetter,
  getNextChapterAfterSurveillance,
  getStoryChapterForMission,
  getStoryChapterForSurveillance,
  isStoryChapterCompleted,
  isStoryChapterUnlocked,
  MISSIONS,
  OPEN_WORLD_MISSION,
  type DialogueLine,
  type MissionDef,
  type ObjectiveDef,
} from "./story";
import type { ContractSpotDef } from "./city/WestgateActivities";
import { FIGHT_PIT_CENTER, type FightPitHudState, type PitHudBookieInfo } from "./city/UndergroundFightPit";
import {
  getLauncherProfile,
  markBootStarted,
  markBootSucceeded,
  saveLauncherPreset,
} from "./launcherConfig";
import { westgateEngine, type EngineTelemetrySnapshot } from "../engine/WestgateCore";
import { createInteractableProp, type InteractableInstance } from "./interactables";
import { GuidanceBeacon } from "./fx/beacon";
import {
  APARTMENTS,
  awardDrivingCredits,
  awardMissionReward,
  DIFFICULTY_PROFILES,
  getMissionConsequences,
  getPlayerStats,
  getWeaponCustomConfig,
  getWeaponModEffects,
  weaponCarryKg,
  loadSave,
  recordDiscoveredDistrict,
  SAVE_KEY,
  saveBodyStats,
  writeSave,
  type ApartmentId,
  type DifficultyMode,
  type MissionReward,
  type PlayerStats,
  type SoldierAppearance,
  type WeaponCustomConfig,
} from "./progression";
import {
  DEFAULT_BODY_STATS,
  grantBodyStatXp,
  sanitizeBodyStats,
  type BodyStatId,
  type BodyStatsProgress,
} from "./bodyStats";
import { type CarId } from "./vehicles/catalog";
import { captureCarEnvironment, setCarEnvironment } from "./vehicles/carEnv";
import { WEATHER_MODES, type WeatherMode } from "./vehicles/weather";
import { VehicleAudio, type EngineHud } from "./vehicles/audio/VehicleAudio";
import { NpcVoiceSystem } from "./city/NpcVoices";
import { TIME_OF_DAY_LABELS, TIME_OF_DAY_MODES, type TimeOfDayMode } from "./city/WestgateMeta";
import type { MinimapData } from "./city/MinimapData";
import type { SurveillanceHudState } from "./city/ContractSurveillance";
import {
  SAFEHOUSE_CAR_SPOT,
  SAFEHOUSE_STATIONS,
  SAFEHOUSE_YAW,
  safehouseLocalToWorld,
  updateSafehouseGarageDoor,
} from "./city/SafehouseResidence";
import {
  getOpenWorldMissionSite,
  localToWorldMissionPos,
  localToWorldMissionYaw,
  type OpenWorldMissionSite,
} from "./city/OpenWorldMissions";
import type { HomeStation, StationKind } from "./city/HomeInteriors";
import { characterUrl, loadCharacterId } from "./characters";
import type { SpatialAABBGrid } from "./city/SpatialIndex";
import {
  getMissionCallForMission,
  getMissionCallForSurveillance,
  MISSION_CALLS,
  type MissionCallDef,
} from "./missionCalls";
export { loadSave, SAVE_KEY };

export type CameraPreset = "close" | "chase" | "far" | "drone" | "side" | "hood" | "bumper" | "free";

export interface CameraSettings {
  preset: CameraPreset;
  distance: number;
  height: number;
  fov: number;
  lookAhead: number;
  /** Extra elevation of the look target, in degrees. Positive aims higher. */
  pitch: number;
  /** Lateral camera offset in metres: negative = left shoulder, positive = right shoulder. */
  shoulder: number;
  /** 0 = welded to the car, 1 = heavy positional lag (cinematic float). */
  smoothing: number;
  /** How much extra FOV is added at top speed (0-1 of +14 degrees). */
  speedFov: number;
  /** How much suspension heave/pitch the camera inherits (0-1). */
  bodyMotion: number;
  /** Crash / road-impact shake strength (0-1). */
  shake: number;
  /** Pull the camera in when a wall blocks the view. */
  collision: boolean;
  /** Invert the vertical look direction for the driving camera. */
  invertLook: boolean;
}

export const CAMERA_PRESETS: Record<CameraPreset, Omit<CameraSettings, "preset">> = {
  close: {
    distance: 5.2, height: 2.0, fov: 62, lookAhead: 7,
    pitch: 0, shoulder: 0, smoothing: 0.18, speedFov: 0.45, bodyMotion: 1, shake: 1,
    collision: true, invertLook: false,
  },
  chase: {
    distance: 7.0, height: 2.6, fov: 60, lookAhead: 9,
    pitch: 0, shoulder: 0, smoothing: 0.36, speedFov: 0.6, bodyMotion: 1, shake: 1,
    collision: true, invertLook: false,
  },
  far: {
    distance: 10.0, height: 3.8, fov: 56, lookAhead: 12,
    pitch: 2, shoulder: 0, smoothing: 0.5, speedFov: 0.5, bodyMotion: 0.9, shake: 0.9,
    collision: true, invertLook: false,
  },
  drone: {
    distance: 13.0, height: 9.0, fov: 52, lookAhead: 11,
    pitch: -6, shoulder: 0, smoothing: 0.66, speedFov: 0.3, bodyMotion: 0.25, shake: 0.35,
    collision: true, invertLook: false,
  },
  side: {
    distance: 6.4, height: 1.9, fov: 58, lookAhead: 10,
    pitch: -2, shoulder: 2.6, smoothing: 0.42, speedFov: 0.55, bodyMotion: 0.85, shake: 0.85,
    collision: true, invertLook: false,
  },
  hood: {
    distance: 1.15, height: 1.12, fov: 68, lookAhead: 30,
    pitch: 0, shoulder: 0, smoothing: 0, speedFov: 0.3, bodyMotion: 1, shake: 1,
    collision: false, invertLook: false,
  },
  bumper: {
    distance: 2.25, height: 0.55, fov: 70, lookAhead: 30,
    pitch: 0, shoulder: 0, smoothing: 0, speedFov: 0.38, bodyMotion: 1, shake: 1,
    collision: false, invertLook: false,
  },
  free: {
    distance: 7.0, height: 2.6, fov: 60, lookAhead: 9,
    pitch: 0, shoulder: 0, smoothing: 0.3, speedFov: 0.5, bodyMotion: 1, shake: 1,
    collision: true, invertLook: false,
  },
};

export type CameraNumberKey =
  | "distance"
  | "height"
  | "fov"
  | "lookAhead"
  | "pitch"
  | "shoulder"
  | "smoothing"
  | "speedFov"
  | "bodyMotion"
  | "shake";

export const CAMERA_ORDER: CameraPreset[] = ["close", "chase", "far", "drone", "side", "hood", "bumper", "free"];

export interface ObjectiveState {
  id: string;
  label: string;
  done: boolean;
  progress: number;
  total: number;
  /** this slot is a hold: progress counts seconds inside a zone */
  hold?: boolean;
  /** live countdown copy for a hold (null for every other kind) */
  holdInfo?: HoldHud | null;
  /** 1-based slot in the mission's intended running order */
  stage?: number;
  /** the slot the player should be working on right now */
  active?: boolean;
  /** metres to the nearest live target for this slot (null = nothing left to walk to) */
  dist?: number | null;
  /** authored one-liner that tells the player where to look */
  hint?: string;
}

/** Escalation state for a running mission: how loud Voss has been, and what is coming. */
export interface ThreatHud {
  level: 0 | 1 | 2 | 3;
  label: string;
  detail: string;
  accent: string;
  /** guard comms network is fried — no further reinforcements */
  commsDown: boolean;
  /** seconds until the next reinforcement squad lands (null = none scheduled) */
  waveIn: number | null;
}

export interface MissionHud {
  id: number;
  codename: string;
  name: string;
  location: string;
  timeOfDay: string;
  accent: string;
  /** escalation ladder + inbound reinforcements (combat missions only) */
  threat?: ThreatHud | null;
  /** "3 / 5" — how far through the objective chain the player is */
  stageLabel?: string | null;
}

export interface BossHud {
  name: string;
  hp: number;
  maxHp: number;
  surged?: boolean;
}

export interface HudState {
  loading: boolean;
  progress: number;
  phase: "idle" | "loading" | "ready" | "dead" | "complete";
  mission: MissionHud | null;
  objectives: ObjectiveState[];
  dialogue: DialogueLine | null;
  /** where "Retry" resumes: null on missions that have not secured a checkpoint yet */
  checkpoint: { label: string; objectiveIndex: number } | null;
  /** live site machinery the operative is currently dealing with (searchlight, storm, fog horn) */
  hazard: HazardHud | null;
  boss: BossHud | null;
  paused: boolean;
  kills: number;
  ammo: number;
  reserve: number;
  health: number;
  maxHealth: number;
  armor: number;
  maxArmor: number;
  stamina: number;
  maxStamina: number;
  staminaExhausted: boolean;
  bodyStats: BodyStatsProgress;
  statUpToast: { statId: BodyStatId; label: string; value: number; accent: string; bonus: string } | null;
  status: RigStatus;
  speed: number;
  reloading: boolean;
  reloadProgress: number;
  locked: boolean;
  dead: boolean;
  crouch: boolean;
  ads: boolean;
  sprint: boolean;
  showcase: boolean;
  fps: number;
  spread: number;
  hitMarker: number;
  hitCrit: boolean;
  hitKill: boolean;
  damageFlash: number;
  damageDirRad: number;
  /** battle damage: how bloodied the player is, plus the limb debuffs it causes */
  wounds: {
    blood: number;
    leg: number;
    arm: number;
    bleeding: boolean;
    count: number;
  };
  /** 0..1 incoming-fire suppression */
  suppression: number;
  /** live NPC frag near the player: distance, bearing relative to the camera, seconds left */
  grenade: { dist: number; dirRad: number; fuse: number } | null;
  /** carried kit: what it weighs and what that costs him */
  load: {
    kg: number;
    walkSlow: number;
    sprintSlow: number;
    staminaFatigue: number;
  };
  timeScale: number;
  weaponIndex: number;
  weaponName: string;
  weaponCategory: string;
  zoomFactor: number;
  suppressed: boolean;
  stealthState: "hidden" | "caution" | "compromised";
  suspicion: number;
  stealthIndicators: {
    id: number;
    angle: number;
    suspicion: number;
    state: "idle" | "patrol" | "alert" | "attack";
    seeing: boolean;
  }[];
  stealthKills: number;
  alerts: number;
  takedownReady: boolean;
  takedownLabel: string | null;
  interact: { label: string; kind: string; progress: number; holding: boolean } | null;
  extractReady: boolean;
  extractDist: number | null;
  extractDirAngle: number | null;
  isOpenWorld: boolean;
  district: { id: string; name: string; subtitle: string } | null;
  weatherMode: WeatherMode;
  weatherLabel: string;
  timeOfDay: TimeOfDayMode;
  timeOfDayLabel: string;
  activityToast: { title: string; subtitle: string; accent: string } | null;
  nearbyContract: {
    missionId: number;
    surveillanceId?: string;
    letter: string;
    codename: string;
    name: string;
    location: string;
    unlocked: boolean;
    completed: boolean;
    accent: string;
  } | null;
  nextContractMarker: {
    missionId: number;
    surveillanceId?: string;
    letter: string;
    codename: string;
    name: string;
    district: string;
    dist: number;
    dirAngle: number;
    screenX: number;
    screenY: number;
    onScreen: boolean;
    accent: string;
  } | null;
  hasOpenWorldReturn: boolean;
  cameraPreset: CameraPreset;
  credits: number;
  muted?: boolean;
  sfxVolume?: number;
  engineVolume?: number;
  aimSensitivity?: number;
  invertY?: boolean;
  holstered: boolean;
  melee: {
    active: boolean;
    combo: number;
    blocking: boolean;
    moveLabel: string | null;
    callout: string | null;
    grapple: {
      targetName: string;
      knees: number;
      maxKnees: number;
      timeLeft: number;
    } | null;
  };
  weaponWheelOpen: boolean;
  mapOpen: boolean;
  phoneOpen: boolean;
  phoneInitialTab: "home" | "contracts";
  activeApartment: { id: ApartmentId; name: string; address: string } | null;
  activeGarage: { id: ApartmentId; name: string; address: string } | null;
  homeStation: {
    id: string;
    kind: StationKind;
    label: string;
    sublabel?: string;
    apartmentId?: ApartmentId;
    apartmentName?: string;
    price?: number;
    owned?: boolean;
    carId?: CarId;
  } | null;
  vehicle: {
    active: boolean;
    name: string;
    kind: string;
    speedKmh: number;
    rpm: number;
    gear: number;
    redline: number;
    nearbyName: string | null;
    signal: "left" | "right" | null;
    signalLit: boolean;
    hpPct: number;
    disabled: boolean;
    isPolice: boolean;
    sirenOn: boolean;
  } | null;
  wanted: { stars: number; evading: boolean; evasionPct: number } | null;
  engineTelemetry?: EngineTelemetrySnapshot | null;
  radioStation: { name: string; genre: string } | null;
  activeRace: {
    raceName: string;
    checkpoint: number;
    totalCheckpoints: number;
    place: number;
    totalRacers: number;
    elapsed: number;
  } | null;
  aircraft: {
    active: boolean;
    name: string;
    kind: "helicopter" | "airplane";
    altitude: number;
    speedKmh: number;
    throttlePct: number;
  } | null;
  boat: {
    active: boolean;
    name: string;
    speedKmh: number;
    hasBody: boolean;
  } | null;
  carryingBody: boolean;
  trunkBodiesCount: number;
  parachuting: boolean;
  swimming: boolean;
  binoculars: { open: boolean; zoom: string; rangeM: number };
  stashesFound: number;
  totalStashes: number;
  nearbyPrompt: { key: "F" | "G"; label: string; accent: string } | null;
  fightPit: FightPitHudState | null;
  fightPitBookie: { open: boolean; info: PitHudBookieInfo } | null;
  surveillance: SurveillanceHudState | null;
  incomingCall: {
    id: string;
    callerName: string;
    callerRole: string;
    codename: string;
    transcript: string;
    accent: string;
    status: "ringing" | "active";
  } | null;
  gtaDirective: {
    verb: string;
    text: string;
    subtext?: string;
    accent: string;
    distM?: number | null;
  } | null;
  cinematic: {
    kind: "intro" | "extract";
    codename: string;
    title: string;
    subtitle: string;
    accent: string;
    progress: number;
  } | null;
  weapons: { slot: number; shortName: string; category: string; mag: number; reserve: number }[];
}

export type Trigger = "reload" | "jump" | "hit" | "dieBack" | "dieFront" | "respawn" | "showcase";
export type Held = "fire" | "ads" | "sprint" | "crouch";

export interface GameCallbacks {
  onHud: (s: HudState) => void;
  onMissionEnd: (mission: MissionDef, success: boolean, reward?: MissionReward) => void;
  onOpenHomeStation?: (kind: "garage_mod" | "weapon_bench" | "closet" | "apt_buy" | "intel_board", apartmentId?: ApartmentId, carId?: CarId) => void;
  /** player character GLB URL (defaults to the saved Rocketbox operator) */
  characterUrl?: string;
}

function disposeObject(obj: THREE.Object3D) {
  obj.traverse((o) => {
    const m = o as THREE.Mesh;
    const sharedAsset = !!o.userData?.sharedGltfAsset;
    if (m.geometry && !sharedAsset) m.geometry.dispose();
    const mats = Array.isArray(m.material) ? m.material : m.material ? [m.material] : [];
    for (const mat of mats) {
      if (!sharedAsset) {
        const t = mat as THREE.Material & { map?: THREE.Texture; emissiveMap?: THREE.Texture; bumpMap?: THREE.Texture };
        t.map?.dispose();
        t.emissiveMap?.dispose();
        t.bumpMap?.dispose();
      }
      mat.dispose();
    }
  });
}

interface VehicleBoxCollider {
  pos: { x: number; y: number; z: number };
  yaw: number;
  width: number;
  length: number;
  height?: number;
  speed: number;
  isNpcTraffic?: boolean;
  crashTimer?: number;
  vx?: number;
  vz?: number;
}

function vehicleRoofHeightAt(
  pos: THREE.Vector3,
  vehicles: readonly VehicleBoxCollider[],
): number {
  let best = -Infinity;
  for (let i = 0; i < vehicles.length; i++) {
    const v = vehicles[i];
    const h = v.height ?? 1.42;
    const top = v.pos.y + h * 0.86;
    if (pos.y < top - 0.34 || pos.y > v.pos.y + h + 1.5) continue;
    const dx = pos.x - v.pos.x;
    const dz = pos.z - v.pos.z;
    const maxR = Math.max(v.width, v.length) * 0.6 + 0.35;
    if (Math.abs(dx) > maxR || Math.abs(dz) > maxR) continue;
    const c = Math.cos(v.yaw);
    const s = Math.sin(v.yaw);
    const lx = dx * c - dz * s;
    const lz = dx * s + dz * c;
    if (Math.abs(lx) <= v.width * 0.5 + 0.14 && Math.abs(lz) <= v.length * 0.5 + 0.14) {
      if (top > best) best = top;
    }
  }
  return best;
}

function resolveCircleVehicles(
  pos: THREE.Vector3,
  r: number,
  vehicles: readonly VehicleBoxCollider[],
  vel?: THREE.Vector3,
  onVehicleHit?: (v: VehicleBoxCollider, nx: number, nz: number, impactSpd: number) => void,
) {
  for (let i = 0; i < vehicles.length; i++) {
    const v = vehicles[i];
    const carH = v.height ?? 1.42;
    const carRoof = v.pos.y + carH * 0.86;
    // Allow standing/jumping cleanly on top of car hoods & roofs without sideways shoving
    if (pos.y >= carRoof - 0.24 || pos.y + 1.75 <= v.pos.y + 0.04) continue;
    const dx = pos.x - v.pos.x;
    const dz = pos.z - v.pos.z;
    const maxReach = Math.max(v.width, v.length) * 0.6 + r + 0.5;
    if (Math.abs(dx) > maxReach || Math.abs(dz) > maxReach) continue;

    const c = Math.cos(v.yaw);
    const s = Math.sin(v.yaw);
    // Vehicle forward = (s, c), vehicle right = (c, -s)
    const lx = dx * c - dz * s;
    const lz = dx * s + dz * c;
    const hw = v.width * 0.5;
    const hl = v.length * 0.5;

    const cx = clamp(lx, -hw, hw);
    const cz = clamp(lz, -hl, hl);
    const ox = lx - cx;
    const oz = lz - cz;
    const d2 = ox * ox + oz * oz;

    if (d2 >= r * r) continue;

    let pushLocalX = 0;
    let pushLocalZ = 0;
    let lnx = 0;
    let lnz = 0;
    if (d2 > 1e-6) {
      const d = Math.sqrt(d2);
      const push = r - d;
      lnx = ox / d;
      lnz = oz / d;
      pushLocalX = lnx * push;
      pushLocalZ = lnz * push;
    } else {
      const penX = hw - Math.abs(lx) + r;
      const penZ = hl - Math.abs(lz) + r;
      if (penX < penZ) {
        lnx = lx >= 0 ? 1 : -1;
        pushLocalX = lnx * penX;
      } else {
        lnz = lz >= 0 ? 1 : -1;
        pushLocalZ = lnz * penZ;
      }
    }

    pos.x += pushLocalX * c + pushLocalZ * s;
    pos.z += -pushLocalX * s + pushLocalZ * c;

    // World normal pointing from car out toward player
    const wnx = lnx * c + lnz * s;
    const wnz = -lnx * s + lnz * c;
    const carVx = v.vx ?? Math.sin(v.yaw) * v.speed;
    const carVz = v.vz ?? Math.cos(v.yaw) * v.speed;
    const approach = carVx * wnx + carVz * wnz;

    if (vel) {
      const relVn = (vel.x - carVx) * wnx + (vel.z - carVz) * wnz;
      if (relVn < 0) {
        vel.x -= wnx * relVn;
        vel.z -= wnz * relVn;
      }
    }
    if (approach > 2.2) {
      onVehicleHit?.(v, wnx, wnz, approach);
    }
  }
}

const _blastChest = new THREE.Vector3();
const UP_AXIS = new THREE.Vector3(0, 1, 0);
const swayRightTmp = new THREE.Vector3();
const _vaultScratch: THREE.Box3[] = [];
function tryVaultObstacle(
  rig: SoldierRig,
  aabbs: THREE.Box3[] | SpatialAABBGrid,
  dt: number,
): boolean {
  if (rig.grounded || rig.dead || rig.vy < -3.6) return false;
  if (rig.input.move.lengthSq() < 0.04) return false;
  const pos = rig.root.position;
  const mx = rig.input.move.x;
  const mz = rig.input.move.z;
  const ml = Math.hypot(mx, mz) || 1;
  const fx = mx / ml;
  const fz = mz / ml;
  const probeX = pos.x + fx * 0.56;
  const probeZ = pos.z + fz * 0.56;
  const list = Array.isArray(aabbs) ? aabbs : aabbs.queryPoint(probeX, probeZ, 0.85, _vaultScratch);

  let targetTop = -Infinity;
  for (let i = 0; i < list.length; i++) {
    const b = list[i];
    const rise = b.max.y - pos.y;
    if (rise < 0.35 || rise > 1.52) continue;
    if (pos.y + 1.8 <= b.min.y + 0.02) continue;
    const cx = clamp(probeX, b.min.x, b.max.x);
    const cz = clamp(probeZ, b.min.z, b.max.z);
    const d2 = (probeX - cx) * (probeX - cx) + (probeZ - cz) * (probeZ - cz);
    if (d2 > 0.32) continue;
    if (b.max.y > targetTop) targetTop = b.max.y;
  }
  if (targetTop === -Infinity) return false;

  // Verify headroom above the fence/wall top so we never vault into a low ceiling
  for (let i = 0; i < list.length; i++) {
    const b = list[i];
    if (b.max.y <= targetTop + 0.08) continue;
    if (b.min.y >= targetTop + 1.68) continue;
    if (probeX >= b.min.x - 0.3 && probeX <= b.max.x + 0.3 && probeZ >= b.min.z - 0.3 && probeZ <= b.max.z + 0.3) {
      return false;
    }
  }

  pos.y = Math.min(targetTop + 0.04, pos.y + Math.max(4.5, rig.vy + 5.0) * dt);
  rig.vy = Math.max(rig.vy, 3.2);
  return true;
}

export class Game {
  readonly renderer: THREE.WebGLRenderer;
  readonly scene = new THREE.Scene();
  readonly camera = new THREE.PerspectiveCamera(62, 1, 0.05, 400);
  world!: World;
  level: LevelResult | null = null;
  rig!: SoldierRig;
  /** character GLB URL the current rig was loaded from (reload on change) */
  private rigUrl: string | null = null;
  fx = new CombatFX();
  sfx = new Sfx();
  /** live rounds in the air — player fire is projectile, not hitscan */
  private ballistics = new BallisticsSystem();
  /** NPC frag grenades, owned by the level they are thrown in */
  private grenades: GrenadeField | null = null;
  private whizzed = new WeakSet<BulletRound>();
  private bulletDirTmp = new THREE.Vector3();
  private bulletPointTmp = new THREE.Vector3();

  private keys = new Set<string>();
  private uiHeld: Record<Held, boolean> = { fire: false, ads: false, sprint: false, crouch: false };
  private mouseL = false;
  private mouseR = false;
  private locked = false;
  private yaw = 0;
  private pitch = 0.05;
  private camYaw = 0;
  private camPitch = 0.05;
  private showcase = false;
  private crouchToggle = false;
  private adsBlend = 0;
  private sprintFov = 0;
  private raf = 0;
  private last = performance.now();
  private hudT = 0;
  private fpsAcc = 0;
  private fpsN = 0;
  private fps = 60;
  private showEngineStats = false;
  private camKick = new Spring(150, 14);
  private shakeX = new Spring(300, 20);
  private shakeY = new Spring(300, 20);
  private camTrauma = 0;
  private camTraumaNoise = new OrganicMotionNoise(77.3);
  private contextLost = false;
  private hitMarker = 0;
  private hitCrit = false;
  private hitKill = false;
  private outOfCombatT = 0;
  private damageFlash = 0;
  private damageDirRad = 0;
  /** limb damage 0..1 — decays as he shakes it off; drives limp, spread and bleed */
  private woundPointTmp = new THREE.Vector3();
  private woundCastTmp = new THREE.Vector3();
  private woundCastDirTmp = new THREE.Vector3();
  private woundNormalTmp = new THREE.Vector3();
  private woundLeg = 0;
  private woundArm = 0;
  private woundTorso = 0;
  /** 0..1 incoming-fire suppression from rounds cracking past */
  private suppression = 0;
  private bleedAcc = 0;
  private spread = 0;
  private health = 100;
  private maxHealth = 100;
  private armor = 0;
  private maxArmor = 100;
  private stamina = 112;
  private maxStamina = 112;
  private staminaExhausted = false;
  private staminaRegenDelay = 0;
  private bodyStats: BodyStatsProgress = DEFAULT_BODY_STATS();
  private bodyStatsDirty = false;
  private bodyStatsSaveTimer = 0;
  private statUpToast: { statId: BodyStatId; label: string; value: number; accent: string; bonus: string } | null = null;
  private statUpToastTimer = 0;
  private lastWantedStars = 0;
  private stats: PlayerStats = getPlayerStats();
  private menuHangar = false;
  private menuWeaponFocus = false;
  private menuFocusLerp = 0;
  private menuYaw = 0.25;
  private timeScale = 1;
  private hitstopTimer = 0;
  private meleeCallout: string | null = null;
  private meleeCalloutTimer = 0;
  private takedownCooldown = 0;
  private activeGrapple: {
    enemy: Enemy;
    timer: number;
    knees: number;
    name: string;
  } | null = null;
  private holstered = false;
  private weaponWheelOpen = false;
  private mapOpen = false;
  private phoneOpen = false;
  private phoneInitialTab: "home" | "contracts" = "home";
  private activeApartmentId: ApartmentId | null = null;
  private activeGarageId: ApartmentId | null = null;
  private nearbyHomeStation: (HomeStation & { owned?: boolean }) | null = null;
  private stationAutoCooldown = new Set<string>();
  private vehNoiseCd = 0;
  private lastWheelSwitchMs = 0;
  private weaponConfigs: Partial<Record<WeaponId, WeaponCustomConfig>> = {};
  private pivotY = 1.5;
  /** Small yaw offset the on-foot camera trails with while the body pivots. */
  private camSway = 0;
  private prevRigYaw = 0;
  private bobPhase = 0;
  private raycaster = new THREE.Raycaster();
  private disposed = false;
  private ro?: ResizeObserver;
  private cleanup: (() => void)[] = [];
  private lastLockAttemptMs = 0;
  private mouseEdgeTurn = 0;
  private lastClientX: number | null = null;
  private lastClientY: number | null = null;
  private zoomDist = 2.7;
  private weaponIdx = 0;
  private weaponAmmo = WEAPONS.map((w) => ({ mag: w.magSize, reserve: w.reserveMax, adsFov: w.adsFovDefault }));
  private adsFovSmooth = WEAPONS[0].adsFovDefault;
  private hangarEnv: THREE.Texture | null = null;
  /* vehicle reflection probe state (see vehicles/carEnv.ts) */
  private readonly carProbeAt = new THREE.Vector3(0, -9999, 0);
  private carProbeCooldown = 2.5;
  private carProbeEnvUuid = "";
  private guardFlashlights: THREE.SpotLight[] = [];
  private tmpFlashOrigin = new THREE.Vector3();
  private tmpFlashTarget = new THREE.Vector3();
  private rayScratch: THREE.Object3D[] = [];

  /* mission state */
  private cb: GameCallbacks | null = null;
  private mission: MissionDef | null = null;
  private missionRoot = new THREE.Group();
  private enemies: Enemy[] = [];
  private enemyHits: THREE.Object3D[] = [];
  private ally: Ally | null = null;
  private npc: RescueNPC | null = null;
  private safehouseBrickRig: SoldierRig | null = null;
  private bossMortarActive = false;
  private bossMortarCd = 0;
  private bossMortarStrikes: { x: number; y: number; z: number; t: number; maxT: number; ring: THREE.Mesh }[] = [];
  private bossSmokePos: THREE.Vector3 | null = null;
  private bossSmokeT = 0;
  private bossSmokeEmitCd = 0;
  private objectives: ObjectiveState[] = [];
  /** escalation ladder: 0 calm, 1 contact, 2 sweep, 3 lockdown */
  private threatLevel: 0 | 1 | 2 | 3 = 0;
  /** how many reinforcements this mission will still send */
  private threatBudget = 0;
  /** countdown to the next reinforcement squad (0 = not scheduled) */
  private threatWaveT = 0;
  /** squad size for the queued wave */
  private threatWaveSize = 0;
  /** pre-wave warning already issued for the queued wave */
  private threatWarned = false;
  /** guard comms network destroyed → no more waves */
  private threatCommsDown = false;
  /** reinforcement budget seeded from the authored roster */
  private threatSeeded = false;
  /** the live combat host, kept so late-spawned squads can build */
  private combatHost: CombatHost | null = null;
  private dirScratch = new THREE.Vector3();
  private targetScratch = new THREE.Vector3();
  /** kills of the mission's authored roster (reinforcements excluded) */
  private coreKills = 0;
  /** reinforcement fighters, excluded from elimination/halfway maths */
  private reinforcements = new Set<Fighter>();
  /** throttles the live objective-distance broadcast */
  private directionHudT = 0;
  /** last whole second shown in the reinforcement countdown */
  private threatHudCeil = -1;
  private directionDirty = true;
  private dialogueQueue: DialogueLine[] = [];
  private dialogue: DialogueLine | null = null;
  private dialogueT = 0;
  private dialogueAudio: HTMLAudioElement | null = null;
  private activeCall: {
    def: MissionCallDef;
    status: "ringing" | "active";
    timer: number;
    ringT: number;
    audio: HTMLAudioElement | null;
  } | null = null;
  private cinematicState: {
    kind: "intro" | "extract";
    codename: string;
    title: string;
    subtitle: string;
    accent: string;
    elapsed: number;
    duration: number;
    startPos: THREE.Vector3;
    startLook: THREE.Vector3;
    endPos: THREE.Vector3;
    endLook: THREE.Vector3;
    usePlayerEnd?: boolean;
    orbitFocus?: THREE.Vector3;
    onDone?: () => void;
  } | null = null;
  private firstContact = false;
  private killed = 0;
  private stealthKills = 0;
  private alerts = 0;
  private bossKilled = false;
  private destroyed = 0;
  private rescued = false;
  private bossEntity: Enemy | null = null;
  private objectiveDialoguePlayed = false;
  private halfwayPlayed = false;
  private paused = false;
  private pausedRendered = false;
  private progress = 0;
  private phase: HudState["phase"] = "idle";
  private extractBeacon: GuidanceBeacon | null = null;
  private rescueBeacon: GuidanceBeacon | null = null;
  /** marks the prop the active objective points at (terminals, cases, crates, hostages) */
  private objectiveBeacon: GuidanceBeacon | null = null;
  private interactables: InteractableInstance[] = [];
  private activeInteract: InteractableInstance | null = null;
  private interactHoldT = 0;
  private interactTickCd = 0;
  private destroyableHp = new Map<THREE.Object3D, number>();
  private practiceRespawnT = 0;
  /** last secured checkpoint (in-place respawn, no level rebuild) */
  private checkpoint: MissionCheckpoint | null = null;
  /** hold objectives in flight, keyed by objective id */
  private holds = new Map<string, HoldRuntime>();
  /** frame delta for objective timers (set once per frame) */
  private frameDt = 1 / 60;
  /** a hold objective is running: the compound keeps sending waves */
  private holdPressure = false;
  /** per-mission site machinery: searchlight masts, storm lightning, the harbour fog horn */
  private siteHazards: SiteHazardSystem | null = null;
  private hazardRaycaster = new THREE.Raycaster();
  private hazardEye = new THREE.Vector3();
  private hazardVec = new THREE.Vector3();
  /** seconds of post-respawn damage immunity */
  private spawnGraceT = 0;
  private nearbyVehicleName: string | null = null;
  private vehCam: CameraSettings = { preset: "close", ...CAMERA_PRESETS.close };
  private freeCamera = { sensitivity: 1, autoCenter: false };
  private freeYaw = 0;
  private freePitch = 0;
  private freeIdle = 0;
  private lastSquadCommsAt = -10_000;
  private commsVoice = new NpcVoiceSystem();
  private driveDistAcc = 0;
  private lastSignalKey = "";
  private activityToast: { title: string; subtitle: string; accent: string } | null = null;
  private activityToastTimer = 0;
  private vehAudio = new VehicleAudio();
  private engineHud: EngineHud | null = null;
  private crashAudioCd = 0;
  private hornCd = 0;
  private driveByCd = 0;
  private parachuting = false;
  private swimming = false;
  private binocularsOpen = false;
  private binocularsZoomIdx = 0; // 0: 2.6x, 1: 4.4x, 2: 6.9x
  private binocularsRangeM = 0;
  private navMesh: NavMeshSystem | null = null;
  private joltPhysics: JoltPhysicsWorld | null = null;
  private parachuteMesh: THREE.Group | null = null;
  private lastShownPedVoiceAt = 0;
  private nearbyContractSpot: ContractSpotDef | null = null;
  private autoContractCooldown = 0;
  private nearbyPrompt: { key: "F" | "G"; label: string; accent: string } | null = null;
  private fightPitHud: FightPitHudState | null = null;
  private fightPitHost: CombatHost | null = null;
  private fightPitBookieOpen = false;
  private prePitHolstered = false;
  private openWorldReturnSpot: { x: number; z: number; yawDeg: number } | null = null;
  private activeContract: {
    def: MissionDef;
    site: OpenWorldMissionSite;
    stage: "travel" | "infiltrate" | "escape";
    spawned: boolean;
  } | null = null;
  private contractGroup: THREE.Group | null = null;
  private approachBeacon: GuidanceBeacon | null = null;
  /** ground ring marking the standing zone of the active hold objective */
  private holdZone: THREE.Group | null = null;
  private holdZoneMat: THREE.MeshBasicMaterial | null = null;
  private holdZoneCoreMat: THREE.MeshBasicMaterial | null = null;
  private composer: EffectComposer | null = null;
  private n8aoPass: N8AOPostPass | null = null;
  private bloomEffect: BloomEffect | null = null;
  private smaaEffect: SMAAEffect | null = null;
  private perfTier: 0 | 1 | 2 = 0;
  private frameMsEma = 16.6;
  private perfEvalT = 0;
  private perfUpgradeT = 0;
  private bootStableFrames = 0;
  private readonly audioFwdTmp = new THREE.Vector3();
  private readonly audioUpTmp = new THREE.Vector3();
  private lastCamFov = -1;
  private missionSeq = 0;
  private muted = false;
  private sfxVolume = 0.55;
  private engineVolume = 0.72;
  private aimSensitivity = 1.0;
  private invertY = false;
  private shotsFired = 0;
  private shotsHit = 0;
  private headshots = 0;
  private missionElapsedSec = 0;
  private activeDifficulty: DifficultyMode = "operative";
  private readonly camPivotTmp = new THREE.Vector3();
  private readonly camFwdTmp = new THREE.Vector3();
  private readonly camRightTmp = new THREE.Vector3();
  private readonly camDesiredTmp = new THREE.Vector3();
  private readonly camToTmp = new THREE.Vector3();
  private readonly camDirTmp = new THREE.Vector3();
  private readonly aimDirTmp = new THREE.Vector3();
  private readonly aimRootTmp = new THREE.Vector3();
  private readonly vehCamTargetTmp = new THREE.Vector3();
  private readonly vehCamLookTmp = new THREE.Vector3();
  private vehCamPlaced = false;

  /** player getting in / out of a car — the body is animated, not teleported */
  private mountAnim: MountAnimation | null = null;
  private mountVehicle: DriveableVehicle | null = null;
  private mountAnchors: MountAnchors | null = null;
  /** seat anchors of the car being driven, so the player stays posed at the wheel */
  private seatAnchors: MountAnchors | null = null;
  /** walk-up to the driver's door before the climb-in starts */
  private mountApproach: { target: THREE.Vector3; walk: number } | null = null;
  /** the driven car's door geometry, measured once so seats can be rebuilt every frame for free */
  private seatDoor: DoorLocal | null = null;
  private mountFrame: MountFrame = {
    weight: 0,
    hip: new THREE.Vector3(),
    footL: new THREE.Vector3(),
    footR: new THREE.Vector3(),
    handL: new THREE.Vector3(),
    handR: new THREE.Vector3(),
    yaw: 0,
    torsoPitch: 0,
    headPitch: 0,
    footLock: 0,
  };

  constructor(
    private container: HTMLElement,
    private onHud: (s: HudState) => void,
    opts?: { initialHangar?: boolean },
  ) {
    installBvhPatches();
    (this.raycaster as THREE.Raycaster & { firstHitOnly?: boolean }).firstHitOnly = true;
    const gfx = getLauncherProfile();
    this.renderer = new THREE.WebGLRenderer({ antialias: !gfx.useComposer, powerPreference: "high-performance", preserveDrawingBuffer: false });
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, gfx.maxDpr));
    westgateEngine.onDprChange = () => this.resize();
    this.renderer.outputColorSpace = THREE.SRGBColorSpace;
    this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
    this.renderer.toneMappingExposure = 1.0;
    this.renderer.shadowMap.enabled = gfx.shadowsEnabled;
    this.renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    this.renderer.domElement.style.display = "block";
    this.renderer.domElement.tabIndex = 0;
    container.appendChild(this.renderer.domElement);

    this.camera.position.set(0.6, 1.8, -3);
    this.scene.add(this.missionRoot);
    this.scene.add(this.fx.group);
    this.initPostProcessing();
    this.loadVehicleCameraSettings();
    this.loadAudioSettings();
    this.loadInputSettings();
    this.bind();
    this.resize();
    this.emitHud();
    (window as unknown as { __game: Game }).__game = this;
    if (opts?.initialHangar !== false) {
      void this.enterMenuHangar();
    }
  }

  /** Builds a live 3D studio hangar with the player's soldier for the Main Menu & Armory */
  async enterMenuHangar() {
    this.menuHangar = true;
    this.phase = "idle";
    this.paused = false;
    this.enemies = [];
    this.enemyHits = [];
    this.guardFlashlights = [];
    this.ally = null;
    this.npc = null;

    if (this.rig) this.rig.setVisible(true);
    this.missionSeq++;
    this.nearbyVehicleName = null;
    this.vehAudio.setActive(false);
    this.engineHud = null;
    this.navMesh?.dispose();
    this.navMesh = null;
    this.joltPhysics?.dispose();
    this.joltPhysics = null;
    if (this.level) {
      disposeBvhForObjects(this.level.colliders);
      this.level.disposeExtra?.();
      this.level.vehicles?.dispose();
      this.level.openWorld?.dispose();
      this.level = null;
    }
    this.camera.far = 400;
    this.camera.updateProjectionMatrix();

    if (this.missionRoot.children.length > 0) {
      this.scene.remove(this.missionRoot);
      disposeObject(this.missionRoot);
      this.missionRoot = new THREE.Group();
      this.scene.add(this.missionRoot);
    }

    this.renderer.toneMappingExposure = 1.02;
    this.scene.background = new THREE.Color(0x070a10);
    this.scene.fog = new THREE.FogExp2(0x070a10, 0.045);
    if (!this.hangarEnv) {
      const pmrem = new THREE.PMREMGenerator(this.renderer);
      this.hangarEnv = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
      pmrem.dispose();
    }
    this.scene.environment = this.hangarEnv;
    this.scene.environmentIntensity = 0.48;

    // Tactical studio dais + subtle amber perimeter ring
    const floor = new THREE.Mesh(
      new THREE.CircleGeometry(14, 48),
      new THREE.MeshStandardMaterial({ color: 0x0c1016, roughness: 0.85, metalness: 0.2 }),
    );
    floor.rotation.x = -Math.PI / 2;
    floor.receiveShadow = true;
    this.missionRoot.add(floor);

    const dais = new THREE.Mesh(
      new THREE.CylinderGeometry(1.45, 1.58, 0.1, 48),
      new THREE.MeshStandardMaterial({ color: 0x171c24, roughness: 0.45, metalness: 0.75 }),
    );
    dais.position.y = 0.05;
    dais.receiveShadow = true;
    this.missionRoot.add(dais);

    const ring = new THREE.Mesh(
      new THREE.RingGeometry(1.38, 1.44, 64),
      new THREE.MeshBasicMaterial({ color: 0xf59e0b, transparent: true, opacity: 0.55, side: THREE.DoubleSide }),
    );
    ring.rotation.x = -Math.PI / 2;
    ring.position.y = 0.103;
    this.missionRoot.add(ring);

    // 3-point tactical studio lighting balanced so dark suits & skin tones retain rich contrast
    const hemi = new THREE.HemisphereLight(0xaac8e8, 0x1e2530, 0.85);
    const key = new THREE.DirectionalLight(0xfff1dc, 1.85);
    key.position.set(2.4, 4.2, 4.0);
    key.castShadow = true;
    key.shadow.mapSize.set(2048, 2048);
    key.shadow.camera.left = -2.2;
    key.shadow.camera.right = 2.2;
    key.shadow.camera.top = 2.6;
    key.shadow.camera.bottom = -1.2;
    key.shadow.camera.near = 0.5;
    key.shadow.camera.far = 14;
    key.shadow.bias = -0.00025;
    key.shadow.normalBias = 0.015;
    key.shadow.radius = 1.6;
    const rim = new THREE.DirectionalLight(0xf59e0b, 1.35);
    rim.position.set(-2.8, 3.0, -2.5);
    const fill = new THREE.DirectionalLight(0x93c5fd, 0.95);
    fill.position.set(-1.6, 1.8, 3.6);
    this.missionRoot.add(hemi, key, rim, fill);

    const wantUrl = characterUrl(loadCharacterId());
    await this.ensurePlayerRig(wantUrl);
    if (!this.menuHangar || this.disposed) return;

    const save = loadSave();
    this.stats = getPlayerStats(save);
    this.poseRigForMenuHangar(save);

    this.emitHud();
    this.startLoop();
  }

  private applyStatsToRig(save = loadSave()) {
    this.bodyStats = sanitizeBodyStats(save.bodyStats);
    this.stats = getPlayerStats(save);
    this.maxHealth = this.stats.maxHp;
    this.maxStamina = this.stats.maxStamina;
    this.stamina = Math.min(this.stamina, this.maxStamina);
    if (this.rig) {
      this.rig.crouchSpeedMult = this.stats.crouchSpeedMult;
      this.rig.walkSpeedMult = this.stats.walkSpeedMult;
      this.rig.sprintSpeedMult = this.swimming ? this.stats.swimSpeedMult : this.stats.sprintSpeedMult;
      this.rig.dodgeBurstMult = this.stats.dodgeBurstMult;
      this.rig.reloadSpeedMult = this.stats.reloadSpeedMult;
      this.rig.sprintAllowed = !this.staminaExhausted;
    }
  }

  private trainBodyStat(id: BodyStatId, xpAmount: number) {
    if (xpAmount <= 0 || this.phase !== "ready" || this.rig?.dead) return;
    const res = grantBodyStatXp(this.bodyStats, id, xpAmount);
    this.bodyStatsDirty = true;
    if (res?.leveledUp) {
      this.bodyStatsDirty = false;
      saveBodyStats(this.bodyStats);
      this.applyStatsToRig();
      this.sfx.statUp();
      this.statUpToast = {
        statId: id,
        label: res.def.name,
        value: res.newValue,
        accent: res.def.accent,
        bonus: res.def.bonusLabel(res.newValue),
      };
      this.statUpToastTimer = 3.2;
      this.emitHud();
    }
  }

  private consumeStamina(amount: number, delaySec = 0.55) {
    const scaled = amount * this.stats.staminaDrainMult;
    this.stamina = Math.max(0, this.stamina - scaled);
    this.staminaRegenDelay = Math.max(this.staminaRegenDelay, delaySec);
    if (this.stamina <= 0.5) {
      this.stamina = 0;
      this.staminaExhausted = true;
      if (this.rig) this.rig.sprintAllowed = false;
    }
  }

  private async ensurePlayerRig(wantUrl: string) {
    if (this.rig && this.rigUrl !== wantUrl) {
      this.rig.dispose();
      this.rig = undefined as unknown as SoldierRig;
    }
    if (!this.rig) {
      this.rigUrl = wantUrl;
      this.rig = await SoldierRig.load(
        this.scene,
        (p) => {
          this.progress = Math.round(p * 100);
          this.emitHud();
        },
        wantUrl,
      );
      if (this.disposed) return;
      this.rig.isPlayer = true;
      this.rig.groundSampler = (x, z, y) => (this.level ? this.level.groundHeightAt(x, z, y) : 0);
      this.rig.initArsenal();
      this.rig.rifle.muzzle.add(this.fx.flash);
      this.attachRigEvents();
    }
  }

  private poseRigForMenuHangar(save = loadSave()) {
    if (!this.rig) return;
    this.rig.respawn(new THREE.Vector3(0, 0.1, 0));
    this.rig.root.position.y = 0.1;
    this.rig.groundY = 0.1;
    this.menuYaw = 0.25;
    this.rig.aimYaw = this.menuYaw;
    this.rig.aimPitch = 0.02;
    this.rig.input.move.set(0, 0, 0);
    this.rig.input.crouch = false;
    this.rig.input.sprint = false;
    this.rig.input.ads = true;
    this.rig.input.lean = 0;

    const idx = clamp(save.selectedWeapon, 0, WEAPONS.length - 1);
    const spec = WEAPONS[idx];
    this.weaponIdx = idx;
    this.weaponConfigs = save.weaponConfigs ?? {};
    this.rig.setWeaponConfigs(this.weaponConfigs);
    this.rig.setHolstered(false);
    this.rig.equipWeapon(spec, spec.magSize, spec.reserveMax, this.fx.flash);
    this.rig.setAppearance(save.appearance);
    this.rig.aimPoint.set(Math.sin(this.menuYaw) * 10, 1.32, Math.cos(this.menuYaw) * 10);
    for (let i = 0; i < 20; i++) this.rig.update(0.05, 0.1);
  }

  /** Hot-swap the player's 3D character model (e.g. from the Operator Customizer). */
  async setPlayerCharacter(url: string) {
    if (this.cb) this.cb.characterUrl = url;
    await this.ensurePlayerRig(url);
    if (this.disposed) return;
    if (this.menuHangar) {
      this.poseRigForMenuHangar(loadSave());
      this.emitHud();
    }
  }

  previewWeapon(idx: number) {
    if (!this.rig || !this.menuHangar) return;
    const nextIdx = ((idx % WEAPONS.length) + WEAPONS.length) % WEAPONS.length;
    this.weaponIdx = nextIdx;
    const spec = WEAPONS[nextIdx];
    this.rig.equipWeapon(spec, spec.magSize, spec.reserveMax, this.fx.flash);
    this.sfx.switchWeapon();
    this.emitHud();
  }

  previewWeaponConfigs(configs: Partial<Record<WeaponId, WeaponCustomConfig>>) {
    this.weaponConfigs = { ...configs };
    this.rig?.setWeaponConfigs(this.weaponConfigs);
    this.emitHud();
  }

  setMenuWeaponFocus(focus: boolean) {
    this.menuWeaponFocus = focus;
  }

  previewAppearance(app: SoldierAppearance) {
    if (!this.rig) return;
    this.rig.setAppearance(app);
  }

  /**
   * Everything the character is carrying in his hands and on his rig: the weapon itself, its
   * furniture, the loaded magazine and the spare ammunition. The number feeds the rig's carry
   * speed, shouldering rate, sight wander and stamina drain.
   */
  private weaponLoadKg(): number {
    const w = WEAPONS[this.weaponIdx];
    const cfg = this.weaponConfigs[w.id] ?? getWeaponCustomConfig(loadSave(), w.id);
    const ammo = this.weaponAmmo[this.weaponIdx];
    return weaponCarryKg(w, cfg, ammo?.mag ?? w.magSize, Math.min(ammo?.reserve ?? 0, w.reserveMax));
  }

  /** marching with weight costs more wind */
  private loadStaminaMult(): number {
    return 0.86 + clamp(this.rig?.equipMass ?? 3, 0, 7) * 0.055;
  }

  private getActiveWeaponMods(id: WeaponId) {
    const cfg = this.weaponConfigs[id] ?? getWeaponCustomConfig(loadSave(), id);
    return getWeaponModEffects(cfg);
  }

  setHolstered(holstered: boolean) {
    if (!holstered && this.level?.fightPit?.isBoutInProgress) {
      this.activityToast = {
        title: "IRON PIT RULES",
        subtitle: "Bare-knuckle only — firearms locked until bout ends",
        accent: "#f59e0b",
      };
      this.activityToastTimer = 2.2;
      return;
    }
    if (!holstered && this.level?.bodyCarry?.isCarrying) {
      this.activityToast = {
        title: "HANDS OCCUPIED",
        subtitle: "Drop or stash the body [G] before drawing a weapon",
        accent: "#fbbf24",
      };
      this.activityToastTimer = 2.2;
      return;
    }
    if (this.holstered === holstered) return;
    this.holstered = holstered;
    if (holstered) {
      this.mouseR = false;
      this.uiHeld.ads = false;
      this.uiHeld.fire = false;
    }
    this.rig?.setHolstered(holstered);
    this.sfx.switchWeapon();
    this.emitHud();
  }

  toggleHolster() {
    if (!this.rig || this.rig.dead || this.phase !== "ready") return;
    this.setHolstered(!this.holstered);
  }

  setWeaponWheelOpen(open: boolean) {
    this.weaponWheelOpen = open;
    this.mouseEdgeTurn = 0;
    this.lastClientX = null;
    this.lastClientY = null;
    if (open) {
      this.mouseL = false;
      this.mouseR = false;
    } else if (this.isActiveGameplay()) {
      this.requestLock();
    }
    this.syncCursorStyle();
    this.emitHud();
  }

  setMapOpen(open: boolean) {
    if (this.mapOpen === open) return;
    this.mapOpen = open;
    this.mouseEdgeTurn = 0;
    this.lastClientX = null;
    this.lastClientY = null;
    if (open) {
      this.mouseL = false;
      this.mouseR = false;
      this.weaponWheelOpen = false;
      this.phoneOpen = false;
      if (document.pointerLockElement) document.exitPointerLock();
    } else if (this.isActiveGameplay()) {
      this.requestLock();
    }
    this.syncCursorStyle();
    this.emitHud();
  }

  setPhoneOpen(open: boolean, tab: "home" | "contracts" = "home") {
    this.phoneInitialTab = open ? tab : "home";
    if (this.phoneOpen === open) {
      this.emitHud();
      return;
    }
    this.phoneOpen = open;
    this.mouseEdgeTurn = 0;
    this.lastClientX = null;
    this.lastClientY = null;
    if (open) {
      this.mouseL = false;
      this.mouseR = false;
      this.weaponWheelOpen = false;
      this.mapOpen = false;
      if (document.pointerLockElement) document.exitPointerLock();
    } else {
      if (typeof document !== "undefined" && document.activeElement instanceof HTMLElement) {
        document.activeElement.blur();
      }
      if (this.isActiveGameplay()) this.requestLock();
    }
    this.syncCursorStyle();
    this.emitHud();
  }

  setFightPitBookieOpen(open: boolean) {
    if (this.fightPitBookieOpen === open) return;
    this.fightPitBookieOpen = open;
    this.mouseEdgeTurn = 0;
    this.lastClientX = null;
    this.lastClientY = null;
    if (open) {
      this.mouseL = false;
      this.mouseR = false;
      this.weaponWheelOpen = false;
      this.mapOpen = false;
      this.phoneOpen = false;
      if (document.pointerLockElement) document.exitPointerLock();
    } else {
      if (typeof document !== "undefined" && document.activeElement instanceof HTMLElement) {
        document.activeElement.blur();
      }
      if (this.isActiveGameplay()) this.requestLock();
    }
    this.syncCursorStyle();
    this.emitHud();
  }

  refreshFightPitCard() {
    this.level?.fightPit?.refreshFightCard();
    this.emitHud();
  }

  placeFightPitSpectatorBet(
    matchId: string,
    pickCorner: "red" | "blue",
    wager: number,
    quickKoProp: boolean,
  ): { ok: boolean; error?: string } {
    if (!this.level?.fightPit || !this.rig) return { ok: false, error: "Pit unavailable" };
    const host = this.ensureFightPitHost();
    if (!host) return { ok: false, error: "Host unavailable" };
    this.setFightPitBookieOpen(false);
    void this.level.fightPit
      .startSpectatorBout(matchId, pickCorner, wager, quickKoProp, host, this.rig)
      .then((res) => {
        if (res.ok) {
          this.sfx.interactDone();
          this.activityToast = {
            title: "BET LOCKED · CAGE MATCH",
            subtitle: `Wagered $${Math.floor(wager).toLocaleString()} · Watch the Octagon!`,
            accent: "#22c55e",
          };
        } else {
          this.activityToast = {
            title: "BET REJECTED",
            subtitle: res.error ?? "Unable to start bout",
            accent: "#ef4444",
          };
        }
        this.activityToastTimer = 3.2;
        this.emitHud();
      });
    return { ok: true };
  }

  startFightPitPlayerBout(
    tierIndex: number,
    selfWager: number,
    quickKoProp: boolean,
  ): { ok: boolean; error?: string } {
    if (!this.level?.fightPit || !this.rig) return { ok: false, error: "Pit unavailable" };
    const host = this.ensureFightPitHost();
    if (!host) return { ok: false, error: "Host unavailable" };
    this.setFightPitBookieOpen(false);
    this.prePitHolstered = this.holstered;
    this.setHolstered(true);
    void this.level.fightPit
      .startBout(
        host,
        this.rig,
        tierIndex,
        selfWager > 0 ? { wager: selfWager, quickKoProp } : undefined,
      )
      .then((res) => {
        if (res.ok) {
          this.activityToast = {
            title: `IRON PIT · BOUT ${tierIndex + 1}`,
            subtitle: selfWager > 0 ? `Side-bet $${Math.floor(selfWager).toLocaleString()} active` : "Bare-knuckle bout starting!",
            accent: "#f59e0b",
          };
        } else {
          this.activityToast = {
            title: "IRON PIT",
            subtitle: res.error ?? "Could not start bout",
            accent: "#ef4444",
          };
        }
        this.activityToastTimer = 3.0;
        this.emitHud();
      });
    return { ok: true };
  }

  buyFightPitCutmanHeal(): { ok: boolean; error?: string } {
    if (this.health >= this.maxHealth) return { ok: false, error: "Already at full health" };
    if (!this.spendCredits(50)) return { ok: false, error: "Need $50 for Cutman Patch-Up" };
    this.health = Math.min(this.maxHealth, this.health + 100);
    this.sfx.interactDone();
    this.activityToast = {
      title: "CUTMAN PATCH-UP",
      subtitle: "Restored +100 HP · -$50",
      accent: "#34d399",
    };
    this.activityToastTimer = 2.6;
    this.emitHud();
    return { ok: true };
  }

  captureSnapmaticPhoto(): string | null {
    try {
      this.renderer.render(this.scene, this.camera);
      return this.renderer.domElement.toDataURL("image/jpeg", 0.86);
    } catch {
      return null;
    }
  }

  refreshStats() {
    this.stats = getPlayerStats();
  }

  private emitNoise(pos: THREE.Vector3, baseRadius: number, strength: number, kind: SoundKind) {
    if (this.phase !== "ready" || baseRadius <= 0.1) return;
    // The harbour horn swallows soft sounds but never a gunshot.
    if (this.siteHazards?.noiseMasked && (kind === "footstep" || kind === "land" || kind === "reload")) return;
    if (kind === "gunshot" || kind === "vehicle" || kind === "shatter") {
      this.level?.wildlife?.alertNear(pos.x, pos.z, Math.min(48, baseRadius));
    }
    if (this.enemies.length === 0) return;
    for (const e of this.enemies) {
      if (e.isDead) continue;
      e.hearSound(pos, baseRadius, strength, kind);
    }
  }

  private attachRigEvents() {
    this.rig.events = {
      onShot: (m, kick) => this.onShot(m, kick),
      onEject: (p, d) => this.fx.casing(p, d),
      onDry: () => this.sfx.dry(),
      onFootstep: (_s, i) => {
        const p = this.rig?.root.position;
        let surf: "asphalt" | "wood" | "metal" | "dirt" | "water" = "asphalt";
        if (this.swimming) {
          surf = "water";
          if (p) this.fx.waterSplash(new THREE.Vector3(p.x, -0.02, p.z), 0.32);
        } else if (p) {
          if (p.x < -695 && p.z > 465 && p.z < 500) surf = "wood";
          else if (p.x > 550 && p.z > 420) surf = "metal";
          else if (p.x < -650 && p.y < 2.2) surf = "dirt";
        }
        this.sfx.step(i, surf);
        if (this.phase === "ready" && !this.rig?.dead) {
          const crouching = this.crouchToggle;
          if (!crouching) {
            const sprinting = this.rig.status === "Sprinting";
            const baseR = sprinting ? 13.0 : 4.8;
            const radius = baseR * this.stats.footstepNoiseMult;
            this.emitNoise(this.rig.root.position, radius, sprinting ? 0.54 : 0.36, "footstep");
          }
        }
      },
      onReloadEvent: (k) => {
        if (k === "magout") {
          this.sfx.magOut();
          this.emitNoise(this.rig.root.position, 5.2 * this.stats.footstepNoiseMult, 0.36, "reload");
        } else if (k === "magin") {
          this.sfx.magIn();
        } else if (k === "bolt") {
          this.sfx.bolt();
          this.emitNoise(this.rig.root.position, 5.8 * this.stats.footstepNoiseMult, 0.4, "reload");
        } else if (k === "drop") {
          this.sfx.magDrop();
        }
      },
      onBleed: (pos) => {
        // blood hits the floor: a short spray plus a small stain that stays
        this.fx.bloodBurst(pos, undefined, 0.28);
        const gy = this.level?.groundHeightAt(pos.x, pos.z, pos.y) ?? 0;
        if (Math.random() < 0.45) this.fx.spawnBloodPool(pos.x, gy, pos.z, 0.15 + Math.random() * 0.12);
      },
      onLand: (i, impact = 0) => {
        this.sfx.land(i);
        // A heavy landing knocks the camera about a touch, so weight is felt, not just heard.
        if (impact > 6.6) this.camTrauma = Math.min(1, this.camTrauma + clamp((impact - 6.6) / 12, 0, 0.42));
        if (this.phase === "ready" && !this.rig?.dead) {
          const radius = (4.2 + Math.min(1.5, i) * 6.5) * this.stats.footstepNoiseMult;
          this.emitNoise(this.rig.root.position, radius, 0.48, "land");
        }
      },
      onHit: () => this.sfx.hit(),
      onDeath: () => this.sfx.fall(),
      onMeleeSwing: (move) => {
        this.sfx.meleeWhoosh(move.heavy);
        if (this.phase === "ready" && !this.rig?.dead) {
          this.emitNoise(this.rig.root.position, move.heavy ? 5.5 : 3.2, 0.28, "footstep");
        }
      },
    };
  }

  /* ------------------------------------------------------------ */
  async startMission(id: number, cb: GameCallbacks, opts?: { fromOpenWorld?: boolean; surveillanceId?: string }) {
    // nothing from the previous fight carries over
    this.ballistics.clear();
    this.grenades?.clear();
    this.whizzed = new WeakSet<BulletRound>();
    const isCampaignContract = id >= 1 && id <= 6;
    const pendingSurveillanceId = opts?.surveillanceId ?? null;
    if (
      (isCampaignContract || pendingSurveillanceId) &&
      this.mission?.id === -1 &&
      this.level &&
      this.rig &&
      !this.rig.dead &&
      this.phase === "ready"
    ) {
      this.menuHangar = false;
      this.cb = cb;
      this.paused = false;
      this.pausedRendered = false;
      this.weaponWheelOpen = false;
      this.mapOpen = false;
      this.phoneOpen = false;
      if (pendingSurveillanceId) {
        this.startSurveillanceContract(pendingSurveillanceId, 7.1);
        const ch = getStoryChapterForSurveillance(pendingSurveillanceId);
        if (ch?.introDialogue?.length) this.queueDialogue(ch.introDialogue);
      } else {
        this.activateOpenWorldContract(id);
      }
      return;
    }

    const seq = ++this.missionSeq;
    this.menuHangar = false;
    this.cb = cb;
    if (opts?.fromOpenWorld && this.mission?.id === -1 && this.rig) {
      const av = this.level?.vehicles?.activeVehicle;
      const rx = av ? av.pos.x : this.rig.root.position.x;
      const rz = av ? av.pos.z : this.rig.root.position.z;
      const rYaw = THREE.MathUtils.radToDeg(av ? av.yaw : this.camYaw);
      this.openWorldReturnSpot = { x: rx, z: rz, yawDeg: rYaw };
    } else if (!opts?.fromOpenWorld && id !== -1) {
      this.openWorldReturnSpot = null;
    }
    this.clearActiveContractEntities();
    this.activeContract = null;
    this.nearbyContractSpot = null;
    this.autoContractCooldown = 3.5;
    this.activeApartmentId = null;
    this.activeGarageId = null;
    this.nearbyHomeStation = null;
    this.fightPitHost = null;
    this.fightPitHud = null;
    this.fightPitBookieOpen = false;
    this.stationAutoCooldown.clear();
    this.vehAudio.setActive(false);
    this.engineHud = null;
    this.bootStableFrames = 0;
    westgateEngine.resetSession();
    markBootStarted();
    this.phase = "loading";
    this.applyStatsToRig();
    this.stamina = this.maxStamina;
    this.staminaExhausted = false;
    this.emitHud();
    const pendingContractId = isCampaignContract ? id : null;
    const mission =
      id === -1 || isCampaignContract || pendingSurveillanceId
        ? OPEN_WORLD_MISSION
        : MISSIONS.find((m) => m.id === id) ?? MISSIONS[0];
    this.mission = mission;
    this.camera.rotation.set(0, 0, 0);
    this.camera.fov = 62;
    this.camera.far = mission.id === -1 ? 1800 : 400;
    this.camera.updateProjectionMatrix();

    // reset mission state
    this.firstContact = false;
    this.killed = 0;
    this.stealthKills = 0;
    this.alerts = 0;
    this.shotsFired = 0;
    this.shotsHit = 0;
    this.headshots = 0;
    this.missionElapsedSec = 0;
    this.activeDifficulty = loadSave().difficulty ?? "operative";
    this.bossKilled = false;
    this.destroyed = 0;
    this.rescued = false;
    this.progress = 0;
    this.bossEntity = null;
    this.objectiveDialoguePlayed = false;
    this.halfwayPlayed = false;
    this.threatLevel = 0;
    this.threatBudget = 0;
    this.threatWaveT = 0;
    this.threatWaveSize = 0;
    this.threatWarned = false;
    this.threatCommsDown = false;
    this.threatSeeded = false;
    this.threatHudCeil = -1;
    this.coreKills = 0;
    this.reinforcements.clear();
    this.directionHudT = 0;
    this.directionDirty = true;
    this.checkpoint = null;
    this.spawnGraceT = 0;
    this.paused = false;
    this.enemies = [];
    this.enemyHits = [];
    this.ally = null;
    this.npc = null;
    this.safehouseBrickRig = null;
    this.bossMortarActive = false;
    this.bossMortarCd = 0;
    for (const ms of this.bossMortarStrikes) {
      this.missionRoot.remove(ms.ring);
      ms.ring.geometry.dispose();
      (ms.ring.material as THREE.Material).dispose();
    }
    this.bossMortarStrikes = [];
    this.bossSmokePos = null;
    this.bossSmokeT = 0;
    this.bossSmokeEmitCd = 0;
    this.interactables = [];
    this.activeInteract = null;
    this.interactHoldT = 0;
    this.interactTickCd = 0;
    this.dialogueQueue = [];
    this.dialogue = null;
    this.stopDialogueAudio();
    this.cinematicState = null;
    this.hangUpCall(false);
    this.destroyableHp.clear();
    if (this.extractBeacon) {
      this.missionRoot.remove(this.extractBeacon.group);
      this.extractBeacon.dispose();
      this.extractBeacon = null;
    }
    if (this.rescueBeacon) {
      this.missionRoot.remove(this.rescueBeacon.group);
      this.rescueBeacon.dispose();
      this.rescueBeacon = null;
    }
    if (this.objectiveBeacon) {
      this.missionRoot.remove(this.objectiveBeacon.group);
      this.objectiveBeacon.dispose();
      this.objectiveBeacon = null;
    }
    this.disposeHoldZone();

    // dispose previous mission content
    if (this.rig) this.rig.setVisible(true);
    this.navMesh?.dispose();
    this.navMesh = null;
    this.joltPhysics?.dispose();
    this.joltPhysics = null;
    this.siteHazards?.dispose();
    this.siteHazards = null;
    if (this.level) {
      this.level.vehicles?.dispose();
      this.level.openWorld?.dispose();
      this.level.disposeExtra?.();
      this.level = null;
    }
    if (this.missionRoot.children.length > 0) {
      this.scene.remove(this.missionRoot);
      disposeObject(this.missionRoot);
      this.missionRoot = new THREE.Group();
      this.scene.add(this.missionRoot);
    }

    // build the world
    this.level = await buildLevelAsync(mission.id, this.missionRoot, this.scene, this.renderer);
    if (this.disposed || seq !== this.missionSeq) {
      disposeBvhForObjects(this.level.colliders);
      this.level.disposeExtra?.();
      this.level.vehicles?.dispose();
      this.level.openWorld?.dispose();
      this.level = null;
      return;
    }
    buildBvhForObjects(this.level.colliders);
    this.world = this.level;
    this.wireOpenWorldCallbacks();

    // Per-mission site machinery: searchlight masts, storm lightning, the harbour fog horn.
    // Built with the level so a retry inside the same mission keeps the same lamps.
    const hazardPlan = hazardPlanFor(mission.id);
    if (hazardPlan) {
      this.siteHazards = new SiteHazardSystem(hazardPlan, {
        scene: this.scene,
        parent: this.missionRoot,
        groundAt: (x, z) => (this.level ? this.level.groundHeightAt(x, z, 90) : 0),
        callbacks: {
          onSpotted: (id, at) => this.onSpotlightMade(id, at),
          onThunder: (near) => this.sfx.thunder(near),
          onHornStart: () => {
            this.sfx.fogHorn();
            this.activityToast = {
              title: "FOG HORN",
              subtitle: "Ten seconds of cover — nothing soft carries over that",
              accent: "#22d3ee",
            };
            this.activityToastTimer = 3.6;
          },
        },
      });
    }

    // NPC grenades live in this level: new arc physics, same ground the player walks on
    this.grenades?.dispose();
    this.grenades = new GrenadeField({
      fx: this.fx,
      sfx: this.sfx,
      groundHeightAt: (x, z, y) => (this.level ? this.level.groundHeightAt(x, z, y) : 0),
      blast: (pos, radius, maxDamage) => this.onGrenadeBlast(pos, radius, maxDamage),
    });
    this.missionRoot.add(this.grenades.group);

    // player rig (loaded once, reloaded when the selected character changes)
    const wantUrl = cb.characterUrl ?? characterUrl(loadCharacterId());
    await this.ensurePlayerRig(wantUrl);
    if (this.disposed) return;
    const sp = mission.spawn;
    this.rig.worldBound = mission.id === -1 ? 1185 : 260;
    const spawnY = this.level.groundHeightAt(sp[0], sp[1], 200);
    this.rig.respawn(new THREE.Vector3(sp[0], spawnY, sp[1]));
    this.rig.groundY = spawnY;
    const save = loadSave();
    this.rig.setWeaponConfigs(save.weaponConfigs);
    this.weaponConfigs = save.weaponConfigs ?? {};
    this.rig.setAppearance(save.appearance);
    this.applyStatsToRig(save);
    this.rig.aimYaw = THREE.MathUtils.degToRad(sp[2]);
    this.yaw = this.camYaw = this.rig.aimYaw;
    this.pitch = this.camPitch = 0.05;
    this.maxHealth = this.stats.maxHp;
    this.health = this.maxHealth;
    this.stamina = this.maxStamina;
    this.staminaExhausted = false;
    this.outOfCombatT = 0;
    this.hitKill = false;
    this.showcase = false;
    this.crouchToggle = false;
    this.holstered = mission.id === -1;
    this.weaponWheelOpen = false;
    this.mapOpen = false;
    this.phoneOpen = false;
    this.fightPitBookieOpen = false;
    this.rig.setHolstered(this.holstered);
    this.resetWeapons();
    this.rig.input.move.set(0, 0, 0);
    this.rig.input.ads = false;
    this.rig.input.crouch = false;
    this.rig.input.sprint = false;
    this.rig.update(0.016, spawnY);
    const initialVeh = this.level.vehicles?.findNearestEnterable(this.rig.root.position);
    this.nearbyVehicleName = initialVeh ? initialVeh.spec.name : null;

    // objectives
    this.holds.clear();
    this.holdPressure = false;
    this.objectives = mission.objectives.map((o: ObjectiveDef) => ({
      id: o.id,
      label: o.label,
      done: mission.practice === true,
      progress: mission.practice === true ? o.count ?? 1 : 0,
      total: o.count ?? (o.kind === "reach" || o.kind === "rescue" ? 1 : 0),
      hold: o.kind === "hold",
      holdInfo: null,
    }));
    if (mission.practice) this.objectives.forEach((o) => (o.done = true));

    // combat host (applies Ghost-vs-Loud story consequences from earlier chapters)
    const conseq = getMissionConsequences(save, mission.id);
    const host: CombatHost = {
      colliders: this.level.colliders,
      aabbs: this.level.aabbs,
      spatialAABBs: this.level.spatial,
      rayQuery: this.level.spatialColliders
        ? (origin, dir, maxDist) => this.level!.spatialColliders!.queryRay(origin, dir, maxDist, this.rayScratch)
        : undefined,
      findNavPath: (from, to) => (this.navMesh?.ready ? this.navMesh.findPath(from, to) : null),
      groundHeightAt: (x, z, y) => (this.level ? this.level.groundHeightAt(x, z, y) : 0),
      fx: this.fx,
      sfx: this.sfx,
      playerPos: (out: THREE.Vector3) => {
        const r = this.rig?.root.position;
        return r ? out.set(r.x, r.y + this.rig.eyeHeight, r.z) : out.set(0, 1.6, 0);
      },
      playerAlive: () => !this.rig?.dead,
      playerCrouching: () => this.crouchToggle,
      playerSprinting: () => this.rig?.status === "Sprinting",
      playerDetectMult: () => this.stats.enemyDetectSpeedMult * conseq.detectSpeedMult,
      playerVisionRangeMult: () => this.stats.enemyVisionRangeMult * conseq.visionRangeMult * (this.siteHazards?.visionBoost ?? 1),
      difficultyScale: () => DIFFICULTY_PROFILES[this.activeDifficulty],
      onPlayerHit: (dmg, from, impact) => this.applyPlayerHit(dmg, from, impact),
      onNearMiss: (dir, point) => this.onNearMiss(dir, point),
      onPlayerMeleeHit: (dmg, move, attacker) => this.handleIncomingEnemyMelee(dmg, move, attacker),
      onKilled: (e, stealth) => this.onEnemyKilled(e, stealth),
      onAlert: () => this.onFirstContact(),
      onBossEngage: (boss) => this.handleBossEngage(boss),
      onBossHalfHp: (boss) => this.handleBossHalfHp(boss, host),
      onSquadComms: (kind) => this.handleSquadComms(kind),
      enemies: () => this.enemies,
      throwGrenade: (from, to) => (this.grenades ? this.grenades.throwAt(from, to) : false),
      mission,
    };
    this.combatHost = host;

    // Build Recast NavMesh + JoltPhysics rigid-body debris world asynchronously for compound ops
    if (mission.id >= 0 && typeof window !== "undefined") {
      const nav = new NavMeshSystem();
      this.navMesh = nav;
      void nav.buildFromObjects(this.level.colliders).then((ok) => {
        if (!ok && this.navMesh === nav) {
          nav.dispose();
          this.navMesh = null;
        }
      });

      if (getLauncherProfile().enableJolt) {
        const jolt = new JoltPhysicsWorld(this.missionRoot);
        this.joltPhysics = jolt;
        void jolt.initFromLevel(this.level.aabbs, 0).then((ok) => {
          if (!ok && this.joltPhysics === jolt) {
            jolt.dispose();
            this.joltPhysics = null;
          }
        });
      }
    }

    // spawn enemies (parallel GLB builds after first asset cache warm-up)
    const totalEnemies = mission.enemies.length + (mission.ally ? 1 : 0) + (mission.rescue ? 1 : 0);
    let built = 0;
    const spawnedEnemies = mission.enemies.map((spawn) => new Enemy(host, spawn, mission));
    const batchSize = 4;
    for (let i = 0; i < spawnedEnemies.length; i += batchSize) {
      const slice = spawnedEnemies.slice(i, i + batchSize);
      await Promise.all(slice.map((e) => e.build(this.missionRoot, mission.tint, 0.95 + Math.random() * 0.12)));
      if (this.disposed || seq !== this.missionSeq) return;
      for (const e of slice) {
        this.enemyHits.push(e.hitbox);
        if (e.boss) this.bossEntity = e;
        this.enemies.push(e);
        built++;
      }
      this.progress = Math.round((built / Math.max(1, totalEnemies)) * 100);
      this.emitHud();
    }

    // Pooled SpotLights for closest night guards' tactical flashlights
    this.guardFlashlights = [];
    if (mission.night && this.enemies.length > 0) {
      const count = Math.min(4, this.enemies.length);
      for (let i = 0; i < count; i++) {
        const sl = new THREE.SpotLight(0xd9efff, 24, 28, 0.34, 0.65, 1.5);
        sl.castShadow = false;
        sl.visible = false;
        this.missionRoot.add(sl, sl.target);
        this.guardFlashlights.push(sl);
      }
    }

    // ally (Brick, M5)
    if (mission.ally) {
      this.ally = new Ally(host, mission.ally[0], mission.ally[1]);
      await this.ally.build(this.missionRoot, [0x3f6b3a, 0x88ff88], 1.0);
      built++;
      this.progress = Math.round((built / totalEnemies) * 100);
      this.emitHud();
    }

    // rescue NPC
    if (mission.rescue) {
      this.npc = new RescueNPC(mission.rescue[0], mission.rescue[1]);
      await this.npc.build(this.missionRoot, [0xc9b48a, 0xffe0a0]);
      built++;
      this.progress = 100;
      this.emitHud();
    }

    // destroyables hp
    for (const m of this.level.destroyables) this.destroyableHp.set(m, 100);

    // interactive heist/espionage props (terminals, files, diamonds, bullion)
    for (const idef of mission.interactables ?? []) {
      const inst = createInteractableProp(idef);
      if (conseq.preClearedTerminalId && idef.id === conseq.preClearedTerminalId) {
        inst.done = true;
        inst.group.visible = false;
      }
      this.missionRoot.add(inst.group);
      this.interactables.push(inst);
    }
    if (conseq.preClearedTerminalId) this.updateObjectives();
    if (conseq.enemyHpMult !== 1) {
      for (const e of this.enemies) {
        if (!e.boss) e.hp = Math.round(e.hp * conseq.enemyHpMult);
      }
    }

    // Extraction and rescue markers are volumetric beacons (fx/beacon.ts): a fresnel-shaded
    // column with drifting dust, a climbing energy band, a ground pool and a rotating dash ring.
    if (!mission.practice) {
      const ex = mission.extraction;
      const extract = new GuidanceBeacon({
        color: 0xffc247,
        radius: Math.max(1.5, ex[2] * 1.15),
        height: 34,
        intensity: 0.32,
        visible: false,
      });
      extract.group.position.set(ex[0], 0.02, ex[1]);
      this.extractBeacon = extract;
      this.missionRoot.add(extract.group);
    }
    if (!mission.practice) this.ensureObjectiveBeacon(mission);
    if (mission.rescue) {
      const rescue = new GuidanceBeacon({
        color: 0xffc857,
        radius: 0.95,
        height: 5.5,
        intensity: 0.9,
      });
      rescue.group.position.set(mission.rescue[0], 0.02, mission.rescue[1]);
      this.rescueBeacon = rescue;
      this.missionRoot.add(rescue.group);
    }

    // Safehouse partner presence: Sgt. Brick Horvat stands beside the Evidence Wall after Ch 06
    if (mission.id === -1 && loadSave().records?.[3]?.completed) {
      const brickRoot = this.missionRoot;
      const bp = safehouseLocalToWorld(-1.6, -1.25, 0.16);
      void SoldierRig.load(brickRoot, undefined, characterUrl("military")).then((brickRig) => {
        if (this.disposed || this.missionRoot !== brickRoot) {
          brickRoot.remove(brickRig.root);
          disposeObject(brickRig.root);
          return;
        }
        brickRig.setHeightScale(1.0);
        brickRig.root.position.set(bp.x, bp.y, bp.z);
        brickRig.aimYaw = SAFEHOUSE_YAW - Math.PI * 0.45;
        brickRig.root.rotation.y = brickRig.aimYaw;
        this.safehouseBrickRig = brickRig;
      });
    }

    try {
      const r = this.renderer as THREE.WebGLRenderer & {
        compileAsync?: (scene: THREE.Object3D, camera: THREE.Camera) => Promise<void>;
      };
      if (typeof r.compileAsync === "function") {
        await r.compileAsync(this.scene, this.camera);
      } else {
        this.renderer.compile(this.scene, this.camera);
      }
    } catch {}
    this.phase = "ready";
    this.captureCheckpoint(-1, checkpointLabel(-1, 0, ""));
    if (pendingContractId !== null) {
      const def = MISSIONS.find((m) => m.id === pendingContractId);
      if (def) {
        const tod: TimeOfDayMode =
          def.night ? "night" : def.timeOfDay === "Sunset" ? "sunset" : def.timeOfDay === "Dawn" ? "dawn" : "afternoon";
        this.level?.setTimeOfDay?.(tod);
      }
      this.activateOpenWorldContract(pendingContractId);
    } else if (pendingSurveillanceId) {
      this.startSurveillanceContract(pendingSurveillanceId, 7.1);
      const ch = getStoryChapterForSurveillance(pendingSurveillanceId);
      if (ch?.introDialogue?.length) this.queueDialogue(ch.introDialogue);
    } else {
      this.queueDialogue(mission.intro);
      const mc = getMissionCallForMission(mission.id);
      if (mc) this.startMissionCall(mc);
      if (mission.id >= 1 && !mission.practice) {
        this.startIntroCinematic(mission, this.rig.root.position, this.camYaw, 4.6, conseq.bannerTitle);
      }
    }
    this.emitHud();
    (window as unknown as { __game: Game }).__game = this;
    this.startLoop();
  }

  private startLoop() {
    if (this.raf) return;
    this.last = performance.now();
    const loop = (t: number) => {
      if (this.paused && this.pausedRendered) {
        this.raf = 0;
        return;
      }
      this.raf = requestAnimationFrame(loop);
      const dt = Math.min(0.05, Math.max(0.0001, (t - this.last) / 1000));
      this.last = t;
      this.frame(dt);
    };
    this.raf = requestAnimationFrame(loop);
  }

  /* ------------------------------------------------------------ */
  private bind() {
    const el = this.renderer.domElement;
    const on = <K extends keyof WindowEventMap>(t: Window | HTMLElement | Document, ev: string, fn: (e: never) => void, opt?: AddEventListenerOptions) => {
      (t as EventTarget).addEventListener(ev, fn as EventListener, opt);
      this.cleanup.push(() => (t as EventTarget).removeEventListener(ev, fn as EventListener));
      return null as unknown as K;
    };
    on(window, "keydown", (e: KeyboardEvent) => {
      this.sfx.init();
      if (["Space", "Tab", "ArrowUp", "ArrowDown"].includes(e.code)) e.preventDefault();
      if (e.repeat) return;
      this.keys.add(e.code);
      switch (e.code) {
        case "Space":
          if (this.cinematicState) {
            e.preventDefault();
            this.skipCinematic();
          } else if (this.holstered && (this.mouseR || this.rig?.combat.blocking)) {
            this.tryMeleeDodge();
          } else {
            this.trigger("jump");
          }
          break;
        case "AltLeft":
        case "AltRight":
          if (this.phase === "ready" && !this.paused && !this.mapOpen && !this.phoneOpen && !this.weaponWheelOpen) {
            this.tryMeleeDodge();
          }
          break;
        case "Enter":
          if (this.cinematicState) {
            e.preventDefault();
            this.skipCinematic();
          }
          break;
        case "KeyR":
          this.trigger("reload");
          break;
        case "ControlLeft":
        case "ControlRight":
          if (
            this.phase === "ready" &&
            !this.paused &&
            !this.mapOpen &&
            !this.phoneOpen &&
            !this.weaponWheelOpen &&
            !this.rig?.dead &&
            !this.level?.vehicles?.activeVehicle &&
            !this.level?.aircraft?.activeAircraft &&
            !this.level?.boats?.activeBoat
          ) {
            e.preventDefault();
            this.crouchToggle = !this.crouchToggle;
            this.emitHud();
          }
          break;
        case "KeyC":
          if (this.level?.vehicles?.activeVehicle) this.cycleCamera();
          else {
            this.crouchToggle = !this.crouchToggle;
            this.emitHud();
          }
          break;
        case "KeyQ":
          if (this.level?.vehicles?.activeVehicle && this.phase === "ready" && !this.paused && !this.mapOpen && !this.phoneOpen) {
            this.toggleVehicleSignal("left");
          } else if (this.holstered) {
            this.tryGrappleAction("primary");
          }
          break;
        case "KeyE":
          if (this.level?.vehicles?.activeVehicle && this.phase === "ready" && !this.paused && !this.mapOpen && !this.phoneOpen) {
            this.toggleVehicleSignal("right");
          } else if (this.holstered) {
            this.tryGrappleAction("secondary");
          }
          break;
        case "KeyN":
          if (this.mission?.id === -1 && this.phase === "ready") this.cycleWeatherMode();
          break;
        case "KeyT":
          if (this.mission?.id === -1 && this.phase === "ready") this.cycleTimeOfDay();
          break;
        case "KeyZ":
          if (this.mission?.id === -1 && this.phase === "ready" && this.level?.vehicles?.activeVehicle) {
            void this.vehAudio.unlock();
            const st = this.vehAudio.radio.cycleStation();
            this.activityToast = {
              title: st.name,
              subtitle: st.genre === "Off" ? "Car Radio Muted" : `${st.genre} · [Z] Next Station`,
              accent: "#a855f7",
            };
            this.activityToastTimer = 2.6;
            this.emitHud();
          }
          break;
        case "KeyX":
          if (this.mission?.id === -1 && this.phase === "ready") {
            const siren = this.level?.vehicles?.toggleActiveSiren() ?? false;
            this.vehAudio.updateAmbience(
              0.016,
              this.rig?.root.position.x ?? 0,
              this.rig?.root.position.z ?? 0,
              siren ? 1 : 0,
              this.level?.wanted?.stars ?? 0,
            );
            this.emitHud();
          }
          break;
        case "KeyV":
          if (!this.tryTakedown()) {
            this.tryMeleeStrike(true);
          }
          break;
        case "KeyB":
          if (
            this.phase === "ready" &&
            !this.paused &&
            !this.mapOpen &&
            !this.phoneOpen &&
            !this.weaponWheelOpen &&
            !this.rig?.dead &&
            !this.level?.vehicles?.activeVehicle &&
            !this.level?.aircraft?.activeAircraft &&
            !this.level?.boats?.activeBoat
          ) {
            this.binocularsOpen = !this.binocularsOpen;
            if (this.binocularsOpen) {
              this.mouseL = false;
              this.mouseR = false;
              this.uiHeld.ads = false;
            }
            this.sfx.binocPing();
            this.emitHud();
          }
          break;
        case "KeyY":
          if (this.mission?.id === -1 && this.phase === "ready" && !this.paused && this.level?.contracts?.isActive) {
            this.advanceSurveillanceClock(1.0);
          }
          break;
        case "KeyG":
          if (this.mission?.id === -1 && this.phase === "ready" && !this.paused) {
            this.handleKeyG();
          }
          break;
        case "KeyF":
          this.tryToggleVehicle();
          break;
        case "KeyH":
          if (this.phase === "ready" && !this.paused && !this.mapOpen) {
            if (this.level?.vehicles?.activeVehicle) {
              this.honkVehicleHorn();
            } else {
              this.toggleHolster();
            }
          }
          break;
        case "KeyM":
          if (this.mission?.id === -1 && this.phase === "ready" && !this.paused && !this.weaponWheelOpen) {
            this.setMapOpen(!this.mapOpen);
          }
          break;
        case "F9":
          e.preventDefault();
          this.showEngineStats = !this.showEngineStats;
          this.emitHud();
          break;
        case "KeyP":
        case "ArrowUp":
          if (this.phase === "ready" && !this.paused && !this.mapOpen && !this.weaponWheelOpen && !this.rig?.dead) {
            e.preventDefault();
            if (this.activeCall?.status === "ringing") {
              this.answerCall(true);
            } else {
              this.setPhoneOpen(!this.phoneOpen);
            }
          }
          break;
        case "ArrowDown":
          if (this.phoneOpen) {
            e.preventDefault();
            this.setPhoneOpen(false);
          }
          break;
        case "Tab":
          if (
            this.phase === "ready" &&
            !this.paused &&
            !this.mapOpen &&
            !this.rig?.dead &&
            !this.level?.vehicles?.activeVehicle &&
            !this.level?.bodyCarry?.isCarrying
          ) {
            this.phoneOpen = false;
            this.weaponWheelOpen = true;
            this.mouseL = false;
            this.mouseR = false;
            this.emitHud();
          }
          break;
        case "Backquote":
        case "KeyO":
          this.trigger("showcase");
          break;
        case "Digit0":
          if (this.phase === "ready" && !this.paused && !this.rig?.dead && !this.level?.vehicles?.activeVehicle) {
            this.setHolstered(true);
          }
          break;
        case "Digit1":
          this.selectWeapon(0);
          break;
        case "Digit2":
          this.selectWeapon(1);
          break;
        case "Digit3":
          this.selectWeapon(2);
          break;
        case "Digit4":
          this.selectWeapon(3);
          break;
        case "Digit5":
          this.selectWeapon(4);
          break;
        case "Escape":
          if (this.fightPitBookieOpen) {
            this.setFightPitBookieOpen(false);
            break;
          }
          if (this.mapOpen) {
            this.setMapOpen(false);
            break;
          }
          if (this.phoneOpen) {
            this.setPhoneOpen(false);
            break;
          }
          if (this.weaponWheelOpen) {
            this.weaponWheelOpen = false;
            this.emitHud();
            break;
          }
          if (this.phase === "ready" || this.phase === "dead") {
            this.setPaused(!this.paused);
          }
          break;
      }
    });
    on(window, "keyup", (e: KeyboardEvent) => {
      this.keys.delete(e.code);
      if (e.code === "Tab" && this.weaponWheelOpen) {
        this.weaponWheelOpen = false;
        this.emitHud();
      }
    });
    on(window, "blur", () => {
      this.keys.clear();
      this.mouseL = false;
      this.mouseR = false;
      this.mouseEdgeTurn = 0;
      this.lastClientX = null;
      this.lastClientY = null;
      if (this.weaponWheelOpen) {
        this.weaponWheelOpen = false;
        this.emitHud();
      }
      this.syncCursorStyle();
    });
    on(document, "mouseleave", () => {
      this.mouseEdgeTurn = 0;
      this.lastClientX = null;
      this.lastClientY = null;
    });
    on(el, "contextmenu", (e: Event) => e.preventDefault());
    on(el, "mousedown", (e: MouseEvent) => {
      this.sfx.init();
      if (this.weaponWheelOpen || this.mapOpen) return;
      if (this.phoneOpen) {
        this.setPhoneOpen(false);
        if (!this.locked) this.requestLock();
        return;
      }
      if (this.cinematicState) {
        this.skipCinematic();
        if (!this.locked && this.isActiveGameplay()) this.requestLock();
        return;
      }
      if (!this.locked && (this.isActiveGameplay() || this.showcase)) {
        this.requestLock();
        return;
      }
      if (e.button === 0) {
        this.mouseL = true;
        if (
          this.holstered &&
          this.phase === "ready" &&
          !this.paused &&
          !this.binocularsOpen &&
          !this.rig?.dead &&
          !this.level?.vehicles?.activeVehicle &&
          !this.level?.aircraft?.activeAircraft &&
          !this.level?.boats?.activeBoat &&
          !this.level?.bodyCarry?.isCarrying
        ) {
          this.tryMeleeStrike(this.mouseR);
        }
      }
      if (e.button === 2) {
        this.mouseR = true;
        if (this.activeGrapple) {
          this.releaseActiveGrapple(true);
        }
      }
    });
    on(window, "mouseup", (e: MouseEvent) => {
      if (e.button === 0) this.mouseL = false;
      if (e.button === 2) this.mouseR = false;
    });
    on(window, "mousemove", (e: MouseEvent) => {
      const drag = this.mouseL || this.mouseR;
      if (this.menuHangar) {
        if (drag) this.menuYaw += e.movementX * 0.008;
        return;
      }
      if (this.weaponWheelOpen || this.mapOpen || this.phoneOpen) {
        this.mouseEdgeTurn = 0;
        this.lastClientX = null;
        this.lastClientY = null;
        return;
      }
      const activeLook = this.isActiveGameplay() || this.showcase;
      if (!activeLook) return;
      if (!this.locked && this.showcase && !drag) return;

      let dx = e.movementX || 0;
      let dy = e.movementY || 0;
      if (!this.locked) {
        if (dx === 0 && dy === 0 && this.lastClientX !== null && this.lastClientY !== null) {
          dx = clamp(e.clientX - this.lastClientX, -120, 120);
          dy = clamp(e.clientY - this.lastClientY, -120, 120);
        } else {
          dx = clamp(dx, -220, 220);
          dy = clamp(dy, -220, 220);
        }
        this.lastClientX = e.clientX;
        this.lastClientY = e.clientY;
        const w = Math.max(1, window.innerWidth || this.container.clientWidth || 1);
        const edge = 44;
        if (e.clientX <= edge) {
          this.mouseEdgeTurn = clamp((edge - e.clientX) / edge, 0, 1);
        } else if (e.clientX >= w - edge) {
          this.mouseEdgeTurn = -clamp((e.clientX - (w - edge)) / edge, 0, 1);
        } else {
          this.mouseEdgeTurn = 0;
        }
      } else {
        this.mouseEdgeTurn = 0;
      }

      const tanRef = Math.tan(THREE.MathUtils.degToRad(62) * 0.5);
      const fovScale = clamp(Math.tan(THREE.MathUtils.degToRad(this.camera.fov) * 0.5) / tanRef, 0.14, 1.15);
      const s = 0.0022 * fovScale * this.aimSensitivity;
      const activeVeh = this.level?.vehicles?.activeVehicle ?? null;
      const yDir = this.invertY ? 1 : -1;
      if (activeVeh) {
        const vehSens = this.freeCamera.sensitivity;
        const vDir = yDir * (this.vehCam.invertLook ? -1 : 1);
        if (this.vehCam.preset === "hood" || this.vehCam.preset === "bumper") {
          this.freeYaw = clamp(this.freeYaw - dx * s * 1.15 * vehSens, -1.25, 1.25);
          this.freePitch = clamp(this.freePitch + dy * s * vDir * vehSens, -0.32, 0.45);
        } else {
          // Free 360-degree camera orbit while driving — identical feel to walking
          this.camYaw -= dx * s * vehSens;
          this.camPitch = clamp(this.camPitch + dy * s * vDir * vehSens, -0.35, 1.15);
        }
        this.freeIdle = 0;
      } else {
        this.camYaw -= dx * s;
        this.camPitch = clamp(this.camPitch + dy * s * yDir, -1.2, 1.25);
      }
      if (!this.showcase) {
        this.yaw = this.camYaw;
        this.pitch = this.camPitch;
      }
    });
    on(
      window,
      "wheel",
      (e: WheelEvent) => {
        if (this.showcase) {
          this.zoomDist = clamp(this.zoomDist + e.deltaY * 0.002, 1.0, 6);
          return;
        }
        if (this.phase !== "ready" || this.paused || this.mapOpen || this.weaponWheelOpen || this.phoneOpen) return;
        e.preventDefault();
        if (this.binocularsOpen) {
          const step = e.deltaY < 0 ? 1 : -1;
          this.binocularsZoomIdx = clamp(this.binocularsZoomIdx + step, 0, 2);
          this.sfx.binocPing();
          this.emitHud();
          return;
        }
        if (this.level?.vehicles?.activeVehicle && this.vehCam.preset !== "hood" && this.vehCam.preset !== "bumper") {
          // Scroll wheel zooms exterior chase distance while driving
          this.vehCam.distance = clamp(this.vehCam.distance + Math.sign(e.deltaY) * 0.55, 2.2, 14);
          this.vehCamPlaced = false;
          this.saveVehicleCameraSettings();
          return;
        }
        if (this.mouseR || this.uiHeld.ads) {
          const w = WEAPONS[this.weaponIdx];
          const st = this.weaponAmmo[this.weaponIdx];
          const mods = this.getActiveWeaponMods(w.id);
          const minFov = Math.max(8, w.adsFovMin + mods.adsFovBonus);
          const maxFov = Math.max(minFov + 4, w.adsFovMax);
          // scroll up (deltaY < 0) zooms IN (smaller FOV), scroll down zooms OUT
          const delta = Math.sign(e.deltaY) * Math.max(2.5, Math.min(8, Math.abs(e.deltaY) * 0.04));
          st.adsFov = clamp(st.adsFov + delta, minFov, maxFov);
          this.emitHud();
        } else if (!this.level?.vehicles?.activeVehicle && !this.rig?.dead && Math.abs(e.deltaY) >= 4) {
          const now = performance.now();
          if (now - this.lastWheelSwitchMs < 85) return;
          this.lastWheelSwitchMs = now;
          const step = e.deltaY > 0 ? 1 : -1;
          this.selectWeapon(this.weaponIdx + step);
        }
      },
      { passive: false },
    );
    on(document, "pointerlockchange", () => {
      this.locked = document.pointerLockElement === el;
      this.mouseEdgeTurn = 0;
      this.lastClientX = null;
      this.lastClientY = null;
      this.syncCursorStyle();
      this.emitHud();
    });
    on(document, "pointerlockerror", () => {
      this.syncCursorStyle();
      this.emitHud();
    });
    on(el, "webglcontextlost", (e: Event) => {
      e.preventDefault();
      this.contextLost = true;
      saveLauncherPreset("safe");
      this.renderer.shadowMap.enabled = false;
      this.composer = null;
      this.n8aoPass = null;
    });
    on(el, "webglcontextrestored", () => {
      this.contextLost = false;
      this.initPostProcessing();
      this.resize();
      this.pausedRendered = false;
      this.startLoop();
    });
    this.ro = new ResizeObserver(() => this.resize());
    this.ro.observe(this.container);
  }

  private isActiveGameplay() {
    return (
      !this.menuHangar &&
      this.phase === "ready" &&
      !this.paused &&
      !this.rig?.dead &&
      !this.weaponWheelOpen &&
      !this.mapOpen &&
      !this.phoneOpen &&
      !this.fightPitBookieOpen
    );
  }

  private syncCursorStyle() {
    if (this.disposed) return;
    this.renderer.domElement.style.cursor = this.isActiveGameplay() ? "none" : "";
  }

  requestLock(force = false) {
    if (this.locked) return;
    const now = performance.now();
    if (!force && now - this.lastLockAttemptMs < 500) return;
    this.lastLockAttemptMs = now;
    try {
      const p = this.renderer.domElement.requestPointerLock() as unknown as Promise<void> | undefined;
      p?.catch?.(() => {});
    } catch {
      // Fallback mouselook + CSS cursor hiding remain active if Pointer Lock is disallowed
    }
  }

  private initPostProcessing() {
    const gfx = getLauncherProfile();
    this.renderer.shadowMap.enabled = gfx.shadowsEnabled;
    if (!gfx.useComposer) {
      this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
      this.composer = null;
      this.n8aoPass = null;
      this.bloomEffect = null;
      this.smaaEffect = null;
      return;
    }
    try {
      const w = Math.max(2, this.container.clientWidth || window.innerWidth);
      const h = Math.max(2, this.container.clientHeight || window.innerHeight);
      const composer = new EffectComposer(this.renderer, {
        frameBufferType: THREE.HalfFloatType,
        // True MSAA on the HDR buffer. SMAA alone left hard 1-pixel stair-steps on
        // car silhouettes, thin window mullions and railings; MSAA resolves those
        // geometry edges before SMAA cleans up the remaining shader/alpha edges.
        multisampling: gfx.msaaSamples,
      });
      composer.setSize(w, h, false);
      composer.addPass(new RenderPass(this.scene, this.camera));

      let n8ao: N8AOPostPass | null = null;
      if (gfx.useN8ao) {
        n8ao = new N8AOPostPass(this.scene, this.camera, w, h);
        n8ao.configuration.halfRes = true;
        n8ao.configuration.aoSamples = 8;
        n8ao.configuration.denoiseSamples = 4;
        n8ao.configuration.aoRadius = 2.4;
        n8ao.configuration.distanceFalloff = 1.0;
        n8ao.configuration.intensity = 2.0;
        composer.addPass(n8ao);
      }

      const smaaPreset =
        gfx.smaaPreset === "HIGH"
          ? SMAAPreset.HIGH
          : gfx.smaaPreset === "LOW"
            ? SMAAPreset.LOW
            : SMAAPreset.MEDIUM;
      const smaa = new SMAAEffect({ preset: smaaPreset });
      const bloom = new BloomEffect({
        mipmapBlur: true,
        luminanceThreshold: 1.04,
        luminanceSmoothing: 0.2,
        intensity: 0.24,
      });
      const toneMapping = new ToneMappingEffect({ mode: ToneMappingMode.ACES_FILMIC });
      composer.addPass(new EffectPass(this.camera, bloom, smaa, toneMapping));

      // ToneMappingEffect applies ACES Filmic at the end of the pipeline
      this.renderer.toneMapping = THREE.NoToneMapping;
      this.n8aoPass = n8ao;
      this.bloomEffect = bloom;
      this.smaaEffect = smaa;
      this.composer = composer;
    } catch {
      this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
      this.composer = null;
      this.n8aoPass = null;
      this.bloomEffect = null;
      this.smaaEffect = null;
    }
  }

  private syncCamFov(fov: number) {
    if (Math.abs(fov - this.lastCamFov) > 0.015) {
      this.camera.fov = fov;
      this.camera.updateProjectionMatrix();
      this.lastCamFov = fov;
    }
  }

  private applyPerfTier() {
    const nativeDpr = window.devicePixelRatio || 1;
    const baseCap = getLauncherProfile().maxDpr;
    // Tiers trade effects and streaming distance first; resolution never drops
    // under the native pixel grid, because that is what reads as "pixelated".
    const cap = this.perfTier === 0 ? baseCap : this.perfTier === 1 ? Math.min(baseCap, 1.25) : 1.0;
    const nextDpr = Math.min(nativeDpr, cap);
    if (Math.abs(this.renderer.getPixelRatio() - nextDpr) > 0.02) {
      this.renderer.setPixelRatio(nextDpr);
      this.resize();
    }
  }

  private resize() {
    const w = this.container.clientWidth || window.innerWidth;
    const h = this.container.clientHeight || window.innerHeight;
    this.renderer.setSize(w, h, false);
    this.renderer.domElement.style.width = "100%";
    this.renderer.domElement.style.height = "100%";
    if (this.composer) {
      this.composer.setSize(w, h, false);
      this.n8aoPass?.setSize(w, h);
    }
    this.camera.aspect = w / h;
    this.camera.updateProjectionMatrix();
    this.lastCamFov = this.camera.fov;
    const s = (h * this.renderer.getPixelRatio()) / (2 * Math.tan(THREE.MathUtils.degToRad(this.camera.fov) / 2));
    this.fx.setScale(s);
  }

  /* ------------------------------------------------------------ */
  setHeld(k: Held, v: boolean) {
    this.uiHeld[k] = v;
  }
  toggleHeld(k: Held) {
    if (k === "crouch") this.crouchToggle = !this.crouchToggle;
    else this.uiHeld[k] = !this.uiHeld[k];
    this.emitHud();
  }
  setTimeScale(v: number) {
    this.timeScale = v;
  }
  setPaused(v: boolean) {
    this.paused = v;
    this.pausedRendered = false;
    this.mouseEdgeTurn = 0;
    this.lastClientX = null;
    this.lastClientY = null;
    if (this.level?.vehicles?.activeVehicle) {
      this.vehAudio.setActive(!v);
    }
    if (v) {
      this.mouseL = false;
      this.mouseR = false;
      if (document.pointerLockElement) document.exitPointerLock();
    } else if (this.isActiveGameplay()) {
      this.requestLock();
    }
    this.syncCursorStyle();
    this.startLoop();
    this.emitHud();
  }
  toggleMute() {
    this.muted = !this.muted;
    this.sfx.enabled = !this.muted;
    this.vehAudio.setMuted(this.muted);
    if (this.activeCall?.audio) {
      this.activeCall.audio.muted = this.muted;
    }
    if (this.dialogueAudio) {
      this.dialogueAudio.muted = this.muted;
    }
    this.commsVoice.muted = this.muted;
    if (this.level?.pedestrians?.voices) {
      this.level.pedestrians.voices.muted = this.muted;
      if (this.muted) this.level.pedestrians.voices.stopRadio();
    }
    if (this.muted) this.commsVoice.stopRadio();
    if (this.muted && typeof window !== "undefined" && "speechSynthesis" in window) {
      try {
        window.speechSynthesis.cancel();
      } catch {}
    }
    this.saveAudioSettings();
    this.emitHud();
  }
  setSfxVolume(v: number) {
    this.sfxVolume = clamp(v, 0, 1);
    this.sfx.setVolume(this.sfxVolume);
    this.saveAudioSettings();
    this.emitHud();
  }
  setEngineVolume(v: number) {
    this.engineVolume = clamp(v, 0, 1);
    this.vehAudio.setVolume(this.engineVolume);
    this.saveAudioSettings();
    this.emitHud();
  }
  private loadAudioSettings() {
    try {
      const raw = JSON.parse(localStorage.getItem("voss_audio_prefs") || "{}");
      if (typeof raw.muted === "boolean") {
        this.muted = raw.muted;
        this.sfx.enabled = !this.muted;
        this.vehAudio.setMuted(this.muted);
      }
      if (typeof raw.sfx === "number" && Number.isFinite(raw.sfx)) {
        this.sfxVolume = clamp(raw.sfx, 0, 1);
        this.sfx.setVolume(this.sfxVolume);
      }
      if (typeof raw.engine === "number" && Number.isFinite(raw.engine)) {
        this.engineVolume = clamp(raw.engine, 0, 1);
        this.vehAudio.setVolume(this.engineVolume);
      }
    } catch {}
  }
  private saveAudioSettings() {
    try {
      localStorage.setItem(
        "voss_audio_prefs",
        JSON.stringify({ muted: this.muted, sfx: this.sfxVolume, engine: this.engineVolume }),
      );
    } catch {}
  }
  setAimSensitivity(v: number) {
    this.aimSensitivity = clamp(v, 0.3, 2.5);
    this.saveInputSettings();
    this.emitHud();
  }
  setInvertY(invert: boolean) {
    this.invertY = invert;
    this.saveInputSettings();
    this.emitHud();
  }
  private loadInputSettings() {
    try {
      const raw = JSON.parse(localStorage.getItem("voss_input_prefs") || "{}");
      if (typeof raw.aimSensitivity === "number" && Number.isFinite(raw.aimSensitivity)) {
        this.aimSensitivity = clamp(raw.aimSensitivity, 0.3, 2.5);
      }
      if (typeof raw.invertY === "boolean") {
        this.invertY = raw.invertY;
      }
    } catch {}
  }
  private saveInputSettings() {
    try {
      localStorage.setItem(
        "voss_input_prefs",
        JSON.stringify({ aimSensitivity: this.aimSensitivity, invertY: this.invertY }),
      );
    } catch {}
  }
  getPhase() {
    return this.phase;
  }

  trigger(t: Trigger) {
    if (!this.rig) return;
    this.sfx.init();
    switch (t) {
      case "reload":
        this.rig.reload();
        break;
      case "jump":
        if (this.rig.grounded && !this.rig.dead) {
          this.consumeStamina(9, 0.45);
          this.trainBodyStat("agility", 2.4);
          this.trainBodyStat("stamina", 1.8);
        }
        this.rig.jump();
        break;
      case "hit":
        this.damage(12, (Math.random() - 0.5) * Math.PI * 1.6);
        break;
      case "dieBack":
        this.health = 0;
        this.rig.die("back");
        break;
      case "dieFront":
        this.health = 0;
        this.rig.die("front");
        break;
      case "respawn":
        this.respawn();
        break;
      case "showcase":
        this.showcase = !this.showcase;
        if (!this.showcase) {
          this.camYaw = this.yaw;
          this.camPitch = this.pitch;
        } else {
          this.camPitch = 0.12;
        }
        break;
    }
    this.emitHud();
  }

  /** Enemy fire entry point: derives the world bearing of the shooter so the wound faces them. */
  private applyPlayerHit(dmg: number, from?: THREE.Vector3, impact?: THREE.Vector3) {
    const r = this.rig?.root.position;
    const angle = from && r ? Math.atan2(from.x - r.x, from.z - r.z) : Math.random() * Math.PI * 2;
    this.damage(dmg, angle, impact);
  }

  /**
   * An NPC frag went off: falloff damage through the normal damage path (so armour, wounds and the
   * blast damage type all apply), plus a shove to anything physical nearby.
   */
  private onGrenadeBlast(pos: THREE.Vector3, radius: number, maxDamage: number) {
    const r = this.rig?.root.position;
    this.joltPhysics?.applyExplosionBlast(pos, radius, 18);
    if (r) {
      const chest = _blastChest.set(r.x, r.y + 1.0, r.z);
      const d = chest.distanceTo(pos);
      if (d < radius) {
        // close to the centre hurts a lot, the edge of the blast is survivable
        const falloff = Math.pow(1 - d / radius, 1.35);
        const dmg = Math.max(4, maxDamage * falloff);
        this.damage(dmg, Math.atan2(pos.x - r.x, pos.z - r.z), pos.clone(), "blast");
        this.suppression = Math.min(1, this.suppression + 0.5 + falloff * 0.5);
      } else if (d < radius + 6) {
        this.onNearMiss(_blastChest.copy(pos).sub(chest).setY(0).normalize(), pos);
      }
    }
    this.emitNoise(pos, 26, 0.95, "shatter");
  }

  /**
   * Player takes a hit. `angle` is where it came from, `impact` (optional) the world point of the
   * round so the wound lands on the right limb.
   */
  damage(n: number, angle: number, impact?: THREE.Vector3, kind: "bullet" | "melee" | "blast" = "bullet") {
    if (!this.rig || this.rig.dead || this.phase !== "ready") return;
    // checkpoint respawn grace: enough to break contact, not enough to fight an army from
    if (this.spawnGraceT > 0) return;
    const inPitBout = !!this.level?.fightPit?.isBoutInProgress;
    const scaled = n * this.stats.damageTakenMult;
    const absorbed = !inPitBout && this.armor > 0 ? Math.min(this.armor, scaled * 0.7) : 0;
    this.armor = Math.max(0, this.armor - absorbed);
    this.health = inPitBout
      ? Math.max(1, this.health - (scaled - absorbed))
      : Math.max(0, this.health - (scaled - absorbed));
    this.damageFlash = 1.0;
    this.outOfCombatT = 0;
    this.damageDirRad = angle - this.camYaw;
    this.rig.hit(angle);
    this.applyWoundFromHit(scaled, angle, impact, kind);
    if (this.health > 0) {
      this.trainBodyStat("toughness", 5.5);
    }
    this.camTrauma = Math.min(1, this.camTrauma + 0.42);
    this.shakeX.kick((Math.random() - 0.5) * 8);
    this.shakeY.kick(-5);
    if (this.health <= 0) {
      this.rig.die(Math.abs(angle) < Math.PI / 2 ? "back" : "front");
      this.phase = "dead";
      this.dialogueQueue = [];
      this.dialogue = null;
      this.stopDialogueAudio();
      if (document.pointerLockElement) document.exitPointerLock();
      this.emitHud();
      // practice range (or open-world free-roam without an active contract): free respawn
      if (this.mission?.practice && !this.activeContract) {
        this.practiceRespawnT = 1.2;
      } else {
        const endMission = this.activeContract?.def ?? this.mission!;
        const { reward } = awardMissionReward(endMission.id, this.killed, this.stealthKills, this.alerts, false);
        this.cb?.onMissionEnd(endMission, false, reward);
      }
    }
  }

  /**
   * Wounds are physical, not just a number: the round is placed on the limb it would have hit,
   * and that limb then misbehaves for a while — a leg drags, an arm makes the weapon wander, a
   * torso hit keeps bleeding. This is the "blood on me when I get shot" side of the damage model.
   */
  private applyWoundFromHit(amount: number, angle: number, impact: THREE.Vector3 | undefined, kind: "bullet" | "melee" | "blast") {
    const rig = this.rig;
    if (!rig || rig.dead) return;
    const root = rig.root.position;
    let zone: "head" | "chest" | "arm" | "leg" = "chest";
    if (impact) {
      const rel = impact.y - root.y;
      const dx = impact.x - root.x;
      const dz = impact.z - root.z;
      const lateral = Math.abs(dx * Math.cos(angle) - dz * Math.sin(angle));
      if (rel > 1.52) zone = "head";
      else if (lateral > 0.24 && rel > 0.95) zone = "arm";
      else if (rel < 0.78) zone = "leg";
      else zone = "chest";
    } else {
      const roll = Math.random();
      zone = roll < 0.2 ? "leg" : roll < 0.38 ? "arm" : roll < 0.94 ? "chest" : "head";
    }
    // put the wound on the side of the body the round came from
    const sx = Math.sin(angle);
    const sz = Math.cos(angle);
    const side = Math.random() < 0.5 ? -1 : 1;
    const height = zone === "head" ? 1.63 : zone === "chest" ? 1.18 : zone === "arm" ? 1.02 : 0.55;
    const lateral = zone === "arm" ? 0.3 * side : zone === "leg" ? 0.12 * side : 0.05 * side;
    const point = this.woundPointTmp.set(
      root.x + sx * (zone === "arm" ? 0.16 : 0.1) + Math.cos(angle) * lateral,
      root.y + height,
      root.z + sz * (zone === "arm" ? 0.16 : 0.1) + -Math.sin(angle) * lateral,
    );
    const normal = this.woundNormalTmp.set(sx, 0.12, sz).normalize();
    const sev = clamp(amount / 26, 0.45, 1.6) * (kind === "melee" ? 0.6 : 1);
    // Find the actual skin/armour surface: cast in from the shooter's side at wound height so the
    // decal lies on the plate instead of hovering in front of it.
    let wPoint = point.clone();
    let wNormal = normal.clone();
    const castFrom = this.woundCastTmp.set(root.x + sx * 1.4, root.y + height, root.z + sz * 1.4);
    const toBody = this.woundCastDirTmp.copy(point).sub(castFrom);
    const len = toBody.length();
    if (len > 0.01 && rig.bodyObject) {
      toBody.divideScalar(len);
      this.raycaster.set(castFrom, toBody);
      this.raycaster.far = len + 0.9;
      const surf = this.raycaster.intersectObject(rig.bodyObject, true);
      if (surf.length) {
        const h = surf[0];
        wPoint = h.point.clone();
        const n = h.face ? h.face.normal.clone().transformDirection(h.object.matrixWorld) : normal.clone();
        wNormal = n.normalize();
      }
    }
    rig.addWound(wPoint, wNormal, sev);
    this.sfx.fleshHit(point);
    this.fx.bloodBurst(point, normal, kind === "melee" ? 0.4 : 0.8);
    this.camTrauma = Math.min(1, this.camTrauma + 0.16);
    if (zone === "leg") this.woundLeg = Math.min(1, this.woundLeg + 0.5 + sev * 0.2);
    else if (zone === "arm") this.woundArm = Math.min(1, this.woundArm + 0.45 + sev * 0.2);
    else this.woundTorso = Math.min(1, this.woundTorso + 0.35 + sev * 0.25);
    rig.legWound = this.woundLeg;
    // enough hits in one place leave a pool at his feet
    const gy = this.level?.groundHeightAt(root.x, root.z, root.y + 1) ?? root.y;
    if (this.woundTorso > 0.55 || Math.random() < 0.35) this.fx.spawnBloodPool(root.x, gy, root.z, 0.22 + this.woundTorso * 0.3);
  }

  /** weapon instability from arm wounds and from being under fire */
  private woundSpreadMult() {
    return 1 + this.woundArm * 0.85 + this.suppression * 0.5;
  }

  /** Called from the enemy fire path when a round snaps past the player's head. */
  onNearMiss(dir: THREE.Vector3, point: THREE.Vector3) {
    const rig = this.rig;
    if (!rig || rig.dead) return;
    const d = rig.root.position.distanceTo(point);
    const near = clamp(1 - d / 9, 0.2, 1);
    this.suppression = Math.min(1, this.suppression + 0.32 * near);
    this.camTrauma = Math.min(1, this.camTrauma + 0.09 * near);
    this.shakeX.kick((Math.random() - 0.5) * 2.6 * near);
    this.shakeY.kick((Math.random() - 0.5) * 2.2 * near);
    this.sfx.crack(point, near);
    void dir;
  }

  private updateWounds(dt: number) {
    const rig = this.rig;
    this.woundLeg = Math.max(0, this.woundLeg - dt / 24);
    this.woundArm = Math.max(0, this.woundArm - dt / 21);
    this.woundTorso = Math.max(0, this.woundTorso - dt / 44);
    this.suppression = Math.max(0, this.suppression - dt * 0.62);
    rig.legWound = this.woundLeg;
    rig.woundSlow = 1 - this.woundLeg * 0.26 - this.woundTorso * 0.07;
    rig.bleedLevel = Math.max(rig.bleedLevel, this.woundTorso * 0.9);
    // torso wounds keep seeping until they clot
    if (this.woundTorso > 0.16 && !rig.dead && this.health > 1) {
      this.bleedAcc += dt * this.woundTorso;
      const tick = this.bleedAcc;
      if (tick >= 1) {
        this.bleedAcc = 0;
        const loss = 1.6 * this.woundTorso;
        this.health = Math.max(1, this.health - loss);
        this.damageFlash = Math.max(this.damageFlash, 0.22);
      }
    } else {
      this.bleedAcc = 0;
    }
  }

  /** story missions: full rebuild; practice: quick reset */
  /* ---------------------------------------------------------------- *
   * Checkpoints
   * ---------------------------------------------------------------- */

  /**
   * Remember where the operative stood the moment a slot was secured. The world is *not*
   * snapshotted: dead guards stay dead and wrecked props stay wrecked, so a respawn drops the
   * player back into the compound they already fought through, not into a reset one.
   */
  private captureCheckpoint(objectiveIndex: number, label: string, isExtract = false) {
    const p = this.rig?.root.position;
    const mDef = this.activeContract?.def ?? this.mission;
    if (!p || !mDef || mDef.practice) return;
    if (!shouldReplaceCheckpoint(this.checkpoint, { objectiveIndex, isExtract })) return;
    this.checkpoint = makeCheckpoint({
      x: p.x,
      y: p.y,
      z: p.z,
      yawDeg: THREE.MathUtils.radToDeg(this.rig?.aimYaw ?? 0),
      label,
      objectiveIndex,
      missionSec: this.missionElapsedSec,
    });
    this.emitHud();
  }

  /** True when a death can be answered with an in-place respawn instead of a level rebuild. */
  canRetryFromCheckpoint(): boolean {
    // a compound contract runs on the open-world mission object, so judge the contract's def
    const def = this.activeContract?.def ?? this.mission;
    if (!def || def.practice) return false;
    return Boolean(this.checkpoint && this.rig?.dead && this.phase === "dead");
  }

  /**
   * K.I.A. → back on your feet at the last secured checkpoint: same mission, same world state,
   * full kit, two seconds of grace to break contact. Returns false when there is nothing to
   * resume from (the caller then falls back to a full mission restart).
   */
  retryFromCheckpoint(): boolean {
    const cp = this.checkpoint;
    const rig = this.rig;
    const level = this.level;
    if (!cp || !rig || !level || !this.canRetryFromCheckpoint()) return false;

    // step out of whatever we were sitting in when we died
    this.mountAnim = null;
    this.mountAnchors = null;
    this.mountVehicle = null;
    this.seatAnchors = null;
    this.mountApproach = null;
    this.seatDoor = null;
    if (level.vehicles?.activeVehicle) level.vehicles.exitVehicle();
    if (level.aircraft?.activeAircraft) level.aircraft.exitAircraft();
    if (level.boats?.activeBoat) level.boats.exitBoat();
    rig.setVisible(true);

    // clear transient combat state so the respawn is not inside last frame's explosion
    this.ballistics.clear();
    this.grenades?.clear();
    this.bossMortarActive = false;
    this.bossMortarCd = 0;
    for (const ms of this.bossMortarStrikes) {
      this.missionRoot.remove(ms.ring);
      ms.ring.geometry.dispose();
      (ms.ring.material as THREE.Material).dispose();
    }
    this.bossMortarStrikes = [];
    this.bossSmokeT = 0;
    this.bossSmokePos = null;
    this.damageFlash = 0;
    this.camTrauma = 0;
    this.suppression = 0;
    this.outOfCombatT = 0;
    this.practiceRespawnT = 0;
    this.cinematicState = null;
    this.dialogueQueue = [];
    this.dialogue = null;
    this.stopDialogueAudio();
    this.holstered = false;
    this.crouchToggle = false;
    this.mapOpen = false;
    this.weaponWheelOpen = false;

    // full kit: a checkpoint is a resupply, not a continuation of the bleeding
    this.stats = getPlayerStats();
    this.maxHealth = this.stats.maxHp;
    this.health = this.maxHealth;
    this.armor = this.maxArmor;
    this.stamina = this.maxStamina;
    this.staminaExhausted = false;
    this.woundLeg = this.woundArm = this.woundTorso = 0;
    this.bleedAcc = 0;

    // stand him back up on solid ground at the checkpoint
    const gy = level.groundHeightAt(cp.x, cp.z, cp.y + 2);
    const pos = new THREE.Vector3(cp.x, Number.isFinite(gy) ? gy : cp.y, cp.z);
    rig.respawn(pos);
    const sv = loadSave();
    rig.setWeaponConfigs(sv.weaponConfigs);
    this.weaponConfigs = sv.weaponConfigs ?? {};
    rig.setAppearance(sv.appearance);
    this.applyStatsToRig(sv);
    this.resetWeapons();
    const yaw = THREE.MathUtils.degToRad(cp.yawDeg);
    rig.aimYaw = yaw;
    this.yaw = this.camYaw = yaw;
    this.pitch = this.camPitch = 0.05;

    this.spawnGraceT = CHECKPOINT_GRACE_SEC;
    this.phase = "ready";
    this.paused = false;
    this.pausedRendered = false;
    this.activityToast = { title: "CHECKPOINT", subtitle: cp.label, accent: "#38bdf8" };
    this.activityToastTimer = 2.8;
    this.emitHud();
    this.requestLock(true);
    return true;
  }

  respawn() {
    if (!this.mission) return;
    this.ballistics.clear();
    this.grenades?.clear();
    this.stats = getPlayerStats();
    this.maxHealth = this.stats.maxHp;
    this.woundLeg = this.woundArm = this.woundTorso = 0;
    this.suppression = 0;
    this.bleedAcc = 0;
    if (this.activeContract) {
      const id = this.activeContract.def.id;
      this.activeContract = null;
      this.clearActiveContractEntities();
      void this.startMission(id, this.cb!);
      return;
    }
    if (this.mission.practice) {
      this.health = this.maxHealth;
      const sp = this.mission.spawn;
      this.holstered = false;
      this.weaponWheelOpen = false;
      this.mapOpen = false;
      this.rig.respawn(new THREE.Vector3(sp[0], 0, sp[1]));
      const sv = loadSave();
      this.rig.setWeaponConfigs(sv.weaponConfigs);
      this.weaponConfigs = sv.weaponConfigs ?? {};
      this.rig.setAppearance(sv.appearance);
      this.applyStatsToRig(sv);
      this.stamina = this.maxStamina;
      this.staminaExhausted = false;
      this.resetWeapons();
      this.rig.aimYaw = THREE.MathUtils.degToRad(sp[2]);
      this.yaw = this.camYaw = this.rig.aimYaw;
      this.phase = "ready";
      this.emitHud();
    } else {
      void this.startMission(this.mission.id, this.cb!);
    }
  }

  exitToMenu() {
    if (document.pointerLockElement) document.exitPointerLock();
    this.paused = false;
    this.pausedRendered = false;
    this.holstered = false;
    this.weaponWheelOpen = false;
    this.mapOpen = false;
    this.startLoop();
    void this.enterMenuHangar();
  }

  /* ------------------------------------------------------------ */
  private handleBossEngage(boss: Fighter) {
    const taunt = BOSS_TAUNTS[boss.name];
    if (!taunt) return;
    this.queueDialogue([
      { speaker: taunt.speaker, text: taunt.engageLine, audioUrl: taunt.engageAudio },
    ]);
  }

  private handleBossHalfHp(boss: Fighter, host: CombatHost) {
    const mDef = this.activeContract?.def ?? this.mission;
    const taunt = BOSS_TAUNTS[boss.name];
    if (taunt) {
      this.activityToast = {
        title: taunt.halfHpTitle,
        subtitle: taunt.halfHpDetail,
        accent: "#ef4444",
      };
      this.activityToastTimer = 4.2;
      this.queueDialogue([
        { speaker: taunt.speaker, text: taunt.hazardLine, audioUrl: taunt.hazardAudio },
      ]);
    }

    const playerPos = this.rig?.root.position;
    if (playerPos) {
      for (const e of this.enemies) {
        if (!e.isDead && e !== boss) {
          e.alertFrom(playerPos, 0.05, 1.0);
        }
      }
    }

    // Spawn 2 flanking tactical guards for mid-to-late campaign bosses (M4, M5, M6)
    const missionId = mDef?.id ?? 0;
    const parentGroup = this.contractGroup ?? this.missionRoot;
    const bp = boss.rig.root.position;

    // Signature Phase 2 Arena Hazard per campaign boss
    if (missionId === 4) {
      // Commander Ren: Tactical deck smoke screen across the freighter
      this.bossSmokePos = playerPos ? playerPos.clone().lerp(bp, 0.45) : bp.clone();
      this.bossSmokeT = 10.5;
      this.bossSmokeEmitCd = 0;
    } else if (missionId === 3) {
      // Viktor Kroll: Stun / flashbang burst in courtyard
      const flashCenter = playerPos ? playerPos.clone() : bp.clone();
      this.damageFlash = Math.max(this.damageFlash, 0.92);
      this.camTrauma = Math.min(1, this.camTrauma + 0.55);
      this.shakeX.kick(10);
      this.shakeY.kick(10);
      for (let i = 0; i < 6; i++) {
        const ang = (i / 6) * Math.PI * 2;
        const fp = new THREE.Vector3(flashCenter.x + Math.cos(ang) * 2.4, flashCenter.y + 1.4, flashCenter.z + Math.sin(ang) * 2.4);
        this.fx.flashes.emit(fp, new THREE.Vector3(0, 0.6, 0), 2.4, 0.25, 0.55, new THREE.Color(1, 0.96, 0.85), 3.6);
      }
      this.sfx.hit();
    } else if (missionId === 5) {
      // Chairman Viktor Sorin: Atrium lockdown electric surge
      this.camTrauma = Math.min(1, this.camTrauma + 0.48);
      this.fx.explosion(new THREE.Vector3(bp.x, bp.y + 1.0, bp.z), 1.4);
      this.vehAudio.crash(0.95);
    } else if (missionId === 6) {
      // General Drago Kovač: Telegraphed Ironridge mortar battery strikes
      this.bossMortarActive = true;
      this.bossMortarCd = 0.75;
    }

    if (mDef && parentGroup && (missionId === 4 || missionId === 5 || missionId === 6)) {
      const offsets: [number, number][] = [
        [7.5, -6.5],
        [-7.5, 6.5],
      ];
      for (const [ox, oz] of offsets) {
        const sx = bp.x + ox;
        const sz = bp.z + oz;
        const sy = this.level ? this.level.groundHeightAt(sx, sz, bp.y + 1.5) : bp.y;
        const guard = new Enemy(
          host,
          {
            x: sx,
            y: sy,
            z: sz,
            role: missionId === 6 ? "heavy" : "guard",
            mode: "advance",
            yawDeg: Math.round(Math.random() * 360),
          },
          mDef,
        );
        void guard.build(parentGroup, mDef.tint, 0.98).then(() => {
          if (this.disposed) return;
          this.enemyHits.push(guard.hitbox);
          this.enemies.push(guard);
          if (playerPos) guard.alertFrom(playerPos, 0.05, 1.0);
        });
      }
    }
  }

  /** Per-mission site machinery: masts, storm, horn. */
  private updateSiteHazards(dt: number) {
    const hz = this.siteHazards;
    const rig = this.rig;
    if (!hz || !rig || this.phase !== "ready" || rig.dead) return;
    this.hazardEye.set(rig.root.position.x, rig.root.position.y + rig.eyeHeight, rig.root.position.z);
    hz.update(dt, {
      playerEye: this.hazardEye,
      crouched: this.crouchToggle,
      threatLevel: this.threatLevel,
      darkness:
        Math.max(
          this.level?.getTimeOfDayDarkness?.() ?? 0,
          this.level?.weather ? Math.max(this.level.weather.rain * 0.55, this.level.weather.snow * 0.45) : 0,
        ),
      losClear: (from, to) => this.hazardLosClear(from, to),
    });
  }

  /** Ray between a mast head and the operative, through the level's collider grid. */
  private hazardLosClear(from: THREE.Vector3, to: THREE.Vector3): boolean {
    const dir = this.hazardVec.copy(to).sub(from);
    const dist = dir.length();
    if (dist < 0.6) return true;
    dir.divideScalar(dist);
    const list = this.level?.spatialColliders?.queryRay(from, dir, dist) ?? this.level?.colliders ?? [];
    if (list.length === 0) return true;
    this.hazardRaycaster.set(from, dir);
    this.hazardRaycaster.far = dist - 0.4;
    this.hazardRaycaster.near = 0.1;
    return this.hazardRaycaster.intersectObjects(list as THREE.Object3D[], false).length === 0;
  }

  /** A mast held its beam on the operative long enough to call it in. */
  private onSpotlightMade(_id: string, at: THREE.Vector3) {
    this.sfx.ping();
    this.activityToast = {
      title: "SPOTLIGHT · MADE",
      subtitle: "The lamp found you — break the beam or get under cover",
      accent: "#ef4444",
    };
    this.activityToastTimer = 3.0;
    for (const e of this.enemies) {
      if (e.isDead) continue;
      const p = e.rig.root.position;
      if (Math.hypot(p.x - at.x, p.z - at.z) > 34) continue;
      e.alertFrom(at, 0.05, 1.0);
    }
  }

  private updateBossHazards(dt: number) {
    // 1. Ren's deck smoke screen
    if (this.bossSmokeT > 0 && this.bossSmokePos) {
      this.bossSmokeT = Math.max(0, this.bossSmokeT - dt);
      this.bossSmokeEmitCd -= dt;
      if (this.bossSmokeEmitCd <= 0) {
        this.bossSmokeEmitCd = 0.22;
        const smokeColor = new THREE.Color(0.72, 0.76, 0.8);
        for (let i = 0; i < 4; i++) {
          const ang = Math.random() * Math.PI * 2;
          const r = 1.2 + Math.random() * 6.5;
          const sp = new THREE.Vector3(
            this.bossSmokePos.x + Math.cos(ang) * r,
            this.bossSmokePos.y + 0.35 + Math.random() * 0.8,
            this.bossSmokePos.z + Math.sin(ang) * r,
          );
          this.fx.smoke.emit(
            sp,
            new THREE.Vector3((Math.random() - 0.5) * 0.6, 0.55 + Math.random() * 0.45, (Math.random() - 0.5) * 0.6),
            2.6,
            0.15,
            2.4,
            smokeColor,
            4.2,
          );
        }
      }
    }

    // 2. Kovač's Ironridge mortar barrage while Kovač is alive in Phase 2
    const kovacAlive = Boolean(this.bossEntity && !this.bossEntity.isDead && (this.activeContract?.def.id ?? this.mission?.id) === 6);
    if (!kovacAlive) {
      this.bossMortarActive = false;
    } else if (this.bossMortarActive && this.rig && !this.rig.dead) {
      this.bossMortarCd -= dt;
      if (this.bossMortarCd <= 0 && this.bossMortarStrikes.length < 2) {
        this.bossMortarCd = 4.4;
        const p = this.rig.root.position;
        const tx = p.x + (Math.random() - 0.5) * 3.2;
        const tz = p.z + (Math.random() - 0.5) * 3.2;
        const ty = this.level ? this.level.groundHeightAt(tx, tz, p.y + 1.5) : p.y;
        const ringGeo = new THREE.RingGeometry(0.4, 3.8, 36);
        const ringMat = new THREE.MeshBasicMaterial({
          color: 0xff3b30,
          transparent: true,
          opacity: 0.72,
          side: THREE.DoubleSide,
          depthWrite: false,
        });
        const ring = new THREE.Mesh(ringGeo, ringMat);
        ring.rotation.x = -Math.PI / 2;
        ring.position.set(tx, ty + 0.12, tz);
        const hostGroup = this.contractGroup ?? this.missionRoot;
        hostGroup.add(ring);
        this.bossMortarStrikes.push({ x: tx, y: ty, z: tz, t: 0, maxT: 1.65, ring });
      }
    }

    for (let i = this.bossMortarStrikes.length - 1; i >= 0; i--) {
      const ms = this.bossMortarStrikes[i];
      ms.t += dt;
      const frac = clamp(ms.t / ms.maxT, 0, 1);
      const pulse = 0.45 + 0.55 * Math.sin(ms.t * 20);
      ms.ring.scale.setScalar(0.35 + 0.65 * frac);
      (ms.ring.material as THREE.MeshBasicMaterial).opacity = 0.4 + 0.45 * pulse;
      if (ms.t >= ms.maxT) {
        ms.ring.parent?.remove(ms.ring);
        ms.ring.geometry.dispose();
        (ms.ring.material as THREE.Material).dispose();
        this.bossMortarStrikes.splice(i, 1);
        const blastPos = new THREE.Vector3(ms.x, ms.y + 0.3, ms.z);
        this.detonateAt(blastPos, 7.5);
        if (this.rig && !this.rig.dead) {
          const d = Math.hypot(this.rig.root.position.x - ms.x, this.rig.root.position.z - ms.z);
          if (d < 4.1) {
            const falloff = 1 - d / 4.4;
            this.damage(Math.round(32 * Math.max(0.35, falloff)), Math.atan2(this.rig.root.position.x - ms.x, this.rig.root.position.z - ms.z));
          }
        }
      }
    }
  }

  private handleSquadComms(kind: SquadCommsKind) {
    const now = typeof performance !== "undefined" ? performance.now() : Date.now();
    const minGap = kind === "body" ? 3200 : 6200;
    if (now - this.lastSquadCommsAt < minGap) return;
    this.lastSquadCommsAt = now;

    const lines: Record<SquadCommsKind, string> = {
      body: "Man down! Body found — all units converge and sweep the area!",
      gunfire: "Shots fired! All squads respond to gunfire!",
      contact: "Contact! Hostile spotted, moving to intercept!",
      under_fire: "Taking fire! Need backup on my position!",
      man_down: "Unit down! Keep your eyes sharp!",
    };
    const voiceSys = this.level?.pedestrians?.voices ?? this.commsVoice;
    voiceSys.muted = this.muted;
    voiceSys.speakRadioAudio("Guard Comms", lines[kind], `/audio/comms/comms_${kind}.mp3`, clamp(this.sfxVolume * 1.15, 0.35, 0.85));
    if (kind === "body") {
      this.activityToast = {
        title: "GUARD RADIO · BODY DISCOVERED",
        subtitle: "Squad alerted — guards are converging to search",
        accent: "#f59e0b",
      };
      this.activityToastTimer = 3.0;
    }
  }

  private onFirstContact() {
    this.alerts++;
    const mDef = this.activeContract?.def ?? this.mission;
    if (this.firstContact || !mDef) return;
    this.firstContact = true;
    if (mDef.onFirstContact) this.queueDialogue(mDef.onFirstContact);
  }

  private onEnemyKilled(e: Fighter, stealth = false) {
    this.killed++;
    if (!this.reinforcements.has(e)) this.coreKills++;
    if (stealth) this.stealthKills++;
    this.sfx.thud();
      if (e === this.bossEntity) {
        this.bossKilled = true;
        this.bossEntity = null;
      }
    this.updateObjectives();
    const mDef = this.activeContract?.def ?? this.mission!;
    // halfway line
    const eliminateTotal = mDef.enemies.filter((s) => !s.boss).length;
    if (!this.halfwayPlayed && eliminateTotal > 0 && this.coreKills >= Math.ceil(eliminateTotal / 2)) {
      this.halfwayPlayed = true;
      if (mDef.onHalfway) this.queueDialogue(mDef.onHalfway);
    }
    // objective dialogue once all non-extract objectives are complete
    if (!this.objectiveDialoguePlayed && mDef.onObjective) {
      const allNonExtract = this.objectives.filter((o) => o.id !== "extract" && o.id !== "travel").every((o) => o.done);
      if (allNonExtract) {
        this.objectiveDialoguePlayed = true;
        this.queueDialogue(mDef.onObjective);
      }
    }
    this.emitHud();
  }

  private queueDialogue(lines?: DialogueLine[]) {
    if (!lines || lines.length === 0) return;
    this.dialogueQueue.push(...lines);
    if (!this.dialogue) {
      this.dialogueT = 0;
      this.nextDialogue();
    }
    this.emitHud();
  }

  private stopDialogueAudio() {
    if (this.dialogueAudio) {
      try {
        this.dialogueAudio.pause();
        this.dialogueAudio.src = "";
      } catch {}
      this.dialogueAudio = null;
    }
  }

  private nextDialogue() {
    this.stopDialogueAudio();
    const line = this.dialogueQueue.shift();
    this.dialogue = line ?? null;
    this.dialogueT = line ? line.dur ?? clamp(line.text.length / 38, 2.5, 6.5) : 0;
    if (line?.audioUrl && typeof window !== "undefined") {
      // Do not talk over an actively playing phone call briefing
      const callSpeaking = Boolean(this.activeCall?.audio && !this.activeCall.audio.paused && !this.activeCall.audio.ended);
      if (!callSpeaking) {
        try {
          const audio = new Audio(line.audioUrl);
          audio.volume = clamp(this.sfxVolume * 1.35, 0.35, 1.0);
          audio.muted = this.muted;
          this.dialogueAudio = audio;
          audio.onloadedmetadata = () => {
            if (this.dialogueAudio === audio && Number.isFinite(audio.duration) && audio.duration > 0.5) {
              this.dialogueT = Math.max(this.dialogueT, audio.duration + 0.45);
            }
          };
          audio.onended = () => {
            if (this.dialogueAudio === audio) this.dialogueAudio = null;
          };
          void audio.play().catch(() => {
            if (this.dialogueAudio === audio) this.dialogueAudio = null;
          });
        } catch {}
      }
    }
    this.emitHud();
  }

  /**
   * A hold objective advances only while the operative stands in its zone. The first second trips
   * the alarm and puts the compound on you; leaving pauses the clock for a grace window and then
   * bleeds it, so the beat costs time rather than failing the mission.
   */
  private stepHoldObjective(o: ObjectiveState, def: ObjectiveDef, mDef: MissionDef) {
    const spec = { seconds: Math.max(5, def.count ?? 20), radius: def.radius ?? 7 };
    const at = def.at;
    const p = this.rig?.root.position;
    if (!at || !p) return;
    const site = this.activeContract?.site ?? null;
    const [tx, , tz] = site ? localToWorldMissionPos(site, at[0], 0, at[1]) : [at[0], 0, at[1]];
    const dist = Math.hypot(p.x - tx, p.z - tz);
    const prev = this.holds.get(o.id) ?? newHold();
    const alive = this.health > 0 && !this.rig?.dead;
    const step = stepHold(prev, spec, { dt: this.frameDt, dist, alive });
    this.holds.set(o.id, step.state);

    if (step.started && !mDef.practice) this.onHoldStarted(o, tx, tz);
    if (step.lost) {
      this.activityToast = {
        title: "HOLD LOST",
        subtitle: "You left the zone too long — the clock has to start again",
        accent: "#ef4444",
      };
      this.activityToastTimer = 3.0;
      this.sfx.dry();
    }
    if (step.completed) {
      this.holds.delete(o.id);
      o.done = true;
      o.holdInfo = null;
      o.progress = Math.round(spec.seconds);
      this.holdPressure = this.hasActiveHold();
      this.sfx.interactDone();
      return;
    }
    o.progress = Math.round(step.state.t);
    o.holdInfo = holdHud(step.state, spec, dist);
    this.holdPressure = this.hasActiveHold();
  }

  private hasActiveHold(): boolean {
    for (const o of this.objectives) {
      if (!o.hold || o.done) continue;
      const rt = this.holds.get(o.id);
      if (rt && rt.alerted && !rt.done) return true;
    }
    return false;
  }

  private onHoldStarted(o: ObjectiveState, tx: number, tz: number) {
    this.activityToast = { title: "HOLD THE LINE", subtitle: o.label, accent: "#f59e0b" };
    this.activityToastTimer = 3.4;
    this.queueDialogue([
      { speaker: "Mara", text: "They can hear that thing running. Whatever you are doing in there, do it faster." },
    ]);
    // The compound notices: ALERT 2 floor, then waves on the shorter hold cadence.
    if (this.threatLevel < 2 && !this.mission?.practice) {
      this.threatLevel = 2;
      this.onThreatRaised(2);
    } else {
      this.scheduleReinforcementWave();
    }
    this.sfx.interactTick();
    this.emitHud();
    void tx;
    void tz;
  }

  private updateObjectives() {
    const mDef = this.activeContract?.def ?? this.mission;
    if (!mDef) return;
    const eliminateTotal = mDef.enemies.filter((e) => !e.boss).length;
    const wasDone = this.objectives.map((o) => o.done);
    let newlyCompletedMilestone = false;
    for (const o of this.objectives) {
      if (o.done) continue;
      const def = mDef.objectives.find((x) => x.id === o.id);
      const kind = def?.kind;
      if (kind === "eliminate") {
        o.progress = Math.min(eliminateTotal, this.coreKills);
        if (o.total > 0 && o.progress >= o.total) o.done = true;
      } else if (kind === "boss") {
        o.progress = this.bossKilled ? 1 : 0;
        if (o.total > 0 && o.progress >= o.total) {
          o.done = true;
          newlyCompletedMilestone = true;
        }
      } else if (kind === "destroy") {
        o.progress = this.destroyed;
        if (o.total > 0 && o.progress >= o.total) {
          o.done = true;
          newlyCompletedMilestone = true;
        }
      } else if (kind === "rescue") {
        o.progress = this.rescued ? 1 : 0;
        if (o.progress >= o.total) {
          o.done = true;
          newlyCompletedMilestone = true;
        }
      } else if (kind === "interact") {
        o.progress = this.interactables.filter((x) => x.def.objId === o.id && x.done).length;
        if (o.total > 0 && o.progress >= o.total) {
          o.done = true;
          newlyCompletedMilestone = true;
        }
      } else if (kind === "hold" && def) {
        this.stepHoldObjective(o, def, mDef);
        if (o.done) newlyCompletedMilestone = true;
      }
      // kind "reach" handled by proximity checks in frame
    }
    if (newlyCompletedMilestone && (!mDef.practice || !!this.activeContract) && this.health > 0) {
      this.health = Math.min(this.maxHealth, this.health + 25);
    }
    this.announceObjectiveFlips(wasDone);
    const nonExtract = this.objectives.filter((o) => o.id !== "extract" && o.id !== "travel");
    const doneNonExtract = nonExtract.filter((o) => o.done).length;
    if (!this.halfwayPlayed && nonExtract.length >= 2 && doneNonExtract >= Math.floor(nonExtract.length / 2)) {
      this.halfwayPlayed = true;
      if (mDef.onHalfway) this.queueDialogue(mDef.onHalfway);
    }
  }

  /* ---------------------------------------------------------------- *
   * Mission direction: which objective the player is on, how far it is
   * ---------------------------------------------------------------- */

  /** Fired once per objective the moment it flips to done (toast + chirp). */
  private announceObjectiveFlips(wasDone: boolean[]) {
    let flipped: ObjectiveState | null = null;
    for (let i = 0; i < this.objectives.length; i++) {
      if (!wasDone[i] && this.objectives[i].done) flipped = this.objectives[i];
    }
    if (!flipped) return;
    this.onObjectiveStageSecured(flipped);
  }

  private onObjectiveStageSecured(o: ObjectiveState) {
    if (o.id === "extract" || o.id === "travel") return;
    const mDef = this.activeContract?.def ?? this.mission;
    const tally = objectiveTally(this.objectives);
    this.activityToast = {
      title: tally.allDone ? "OBJECTIVES COMPLETE" : `OBJECTIVE SECURED · ${tally.done}/${tally.total}`,
      subtitle: tally.allDone ? "Exfiltrate — the extraction beacon is live" : o.label,
      accent: tally.allDone ? "#34d399" : mDef?.accent ?? "#34d399",
    };
    this.activityToastTimer = tally.allDone ? 4.6 : 3.2;
    this.sfx.interactDone();
    this.directionDirty = true;
    const slot = this.objectives.indexOf(o);
    this.captureCheckpoint(slot, checkpointLabel(slot, tally.total, o.label), o.id === "extract");
  }

  /** Keeps `stage` / `active` / `dist` / `hint` fresh so the HUD can point the player. */
  private updateMissionDirection(dt: number) {
    const mDef = this.activeContract?.def ?? this.mission;
    if (!mDef) return;
    const view = stageView(this.objectives.map((o) => o.done));
    let changed = this.directionDirty;
    this.directionDirty = false;
    for (let i = 0; i < this.objectives.length; i++) {
      const o = this.objectives[i];
      o.stage = view[i].stage;
      const def = mDef.objectives.find((x) => x.id === o.id);
      o.hint = def && mDef.hints ? mDef.hints[def.id] : undefined;
      const active = view[i].active;
      if (o.active !== active) {
        o.active = active;
        changed = true;
      }
      const d = this.objectiveDistanceTo(o, mDef);
      const prev = o.dist ?? null;
      if (d === null ? prev !== null : prev === null || Math.abs(d - prev) >= 1) {
        o.dist = d;
        changed = true;
      }
    }
    this.updateObjectiveBeacon(dt, mDef);
    this.updateHoldZone(dt, mDef);
    this.directionHudT += dt;
    if (changed && this.directionHudT >= 0.35) {
      this.directionHudT = 0;
      this.emitHud();
    }
  }

  /**
   * Nearest live target for an objective, written into `out` (+Z north frame, level space).
   * Returns false when the slot has nothing left to walk to.
   */
  private objectiveTargetInto(o: ObjectiveState, mDef: MissionDef, out: THREE.Vector3): boolean {
    const def = mDef.objectives.find((x) => x.id === o.id);
    if (!def) return false;
    const p = this.rig?.root.position;
    const site = this.activeContract?.site ?? null;
    let best = Infinity;
    const consider = (x: number, y: number, z: number) => {
      const d = p ? (p.x - x) * (p.x - x) + (p.z - z) * (p.z - z) : 0;
      if (d < best) {
        best = d;
        out.set(x, y, z);
      }
    };
    if (def.kind === "interact") {
      for (const inst of this.interactables) {
        if (!inst.done && inst.def.objId === o.id) consider(inst.pos.x, inst.pos.y, inst.pos.z);
      }
    } else if (def.kind === "destroy") {
      for (const mesh of this.level?.destroyables ?? []) {
        if (!mesh.visible) continue;
        mesh.getWorldPosition(this.dirScratch);
        consider(this.dirScratch.x, this.dirScratch.y, this.dirScratch.z);
      }
    } else if (def.kind === "boss") {
      const b = this.bossEntity;
      if (b && !b.isDead) consider(b.rig.root.position.x, b.rig.root.position.y, b.rig.root.position.z);
    } else if (def.kind === "eliminate") {
      for (const e of this.enemies) {
        if (e.isDead || this.reinforcements.has(e)) continue;
        consider(e.rig.root.position.x, e.rig.root.position.y, e.rig.root.position.z);
      }
    } else if (def.kind === "rescue") {
      if (this.npc) consider(this.npc.x, this.npc.y ?? 0, this.npc.z);
    } else if ((def.kind === "reach" || def.kind === "hold") && def.at) {
      const [tx, , tz] = site ? localToWorldMissionPos(site, def.at[0], 0, def.at[1]) : [def.at[0], 0, def.at[1]];
      const ty = this.level ? this.level.groundHeightAt(tx, tz, (p?.y ?? 0) + 4) : 0;
      consider(tx, ty, tz);
    }
    return best !== Infinity;
  }

  private objectiveDistanceTo(o: ObjectiveState, mDef: MissionDef): number | null {
    const p = this.rig?.root.position;
    if (!p) return null;
    if (!this.objectiveTargetInto(o, mDef, this.targetScratch)) return null;
    return Math.round(Math.hypot(p.x - this.targetScratch.x, p.z - this.targetScratch.z));
  }

  /**
   * Short column over whatever the active slot points at. Static props only (a boss or a body is
   * not a waypoint), hidden on another storey and once the player is standing on it.
   */
  /**
   * The standing zone of a hold objective, drawn on the ground: without it the player is asked to
   * guess where the clock runs. Ring colour follows the hold state (cyan holding, amber paused,
   * red lost) so the zone itself tells you what is happening.
   */
  private ensureHoldZone() {
    if (this.holdZone) return;
    const group = new THREE.Group();
    const ringMat = new THREE.MeshBasicMaterial({
      color: 0x38bdf8,
      transparent: true,
      opacity: 0.5,
      side: THREE.DoubleSide,
      depthWrite: false,
      blending: THREE.AdditiveBlending,
    });
    const coreMat = new THREE.MeshBasicMaterial({
      color: 0x38bdf8,
      transparent: true,
      opacity: 0.16,
      side: THREE.DoubleSide,
      depthWrite: false,
      blending: THREE.AdditiveBlending,
    });
    const ring = new THREE.Mesh(new THREE.RingGeometry(0.93, 1, 72), ringMat);
    ring.rotation.x = -Math.PI / 2;
    const core = new THREE.Mesh(new THREE.CircleGeometry(1, 64), coreMat);
    core.rotation.x = -Math.PI / 2;
    core.position.y = -0.01;
    group.add(ring, core);
    group.visible = false;
    this.holdZone = group;
    this.holdZoneMat = ringMat;
    this.holdZoneCoreMat = coreMat;
    this.missionRoot.add(group);
  }

  private disposeHoldZone() {
    if (!this.holdZone) return;
    this.holdZone.traverse((o) => {
      const m = o as THREE.Mesh;
      if (m.geometry) m.geometry.dispose();
    });
    this.holdZoneMat?.dispose();
    this.holdZoneCoreMat?.dispose();
    this.holdZoneMat = null;
    this.holdZoneCoreMat = null;
    this.missionRoot.remove(this.holdZone);
    this.holdZone = null;
  }

  private updateHoldZone(dt: number, mDef: MissionDef) {
    const active = this.objectives.find((o) => o.hold && !o.done);
    const def = active ? mDef.objectives.find((x) => x.id === active.id) : undefined;
    if (!active || !def?.at || !active.holdInfo || active.holdInfo.remaining === "0:00") {
      if (this.holdZone) this.holdZone.visible = false;
      return;
    }
    this.ensureHoldZone();
    const zone = this.holdZone;
    const ringMat = this.holdZoneMat;
    if (!zone || !ringMat) return;
    const site = this.activeContract?.site ?? null;
    const [tx, , tz] = site ? localToWorldMissionPos(site, def.at[0], 0, def.at[1]) : [def.at[0], 0, def.at[1]];
    const ty = this.level ? this.level.groundHeightAt(tx, tz, 40) : 0;
    const radius = def.radius ?? 7;
    const accent = active.holdInfo.accent;
    zone.visible = true;
    zone.position.set(tx, ty + 0.06, tz);
    const pulse = 1 + Math.sin(this.missionElapsedSec * (active.holdInfo.urgent ? 8 : 3.4)) * (active.holdInfo.urgent ? 0.05 : 0.02);
    zone.scale.set(radius * pulse, 1, radius * pulse);
    ringMat.color.set(accent);
    ringMat.opacity = 0.32 + 0.2 * Math.abs(Math.sin(this.missionElapsedSec * 2.2));
    if (this.holdZoneCoreMat) {
      this.holdZoneCoreMat.color.set(accent);
      this.holdZoneCoreMat.opacity = active.holdInfo.fraction * 0.2 + 0.05;
    }
    void dt;
  }

  /** Short column over whatever the active objective points at (created once per mission/contract). */
  private ensureObjectiveBeacon(def: MissionDef) {
    if (this.objectiveBeacon) return;
    const beacon = new GuidanceBeacon({
      color: def.accent,
      radius: 0.8,
      height: 7.5,
      intensity: 0.5,
      visible: false,
    });
    this.objectiveBeacon = beacon;
    this.missionRoot.add(beacon.group);
  }

  private updateObjectiveBeacon(dt: number, mDef: MissionDef) {
    const beacon = this.objectiveBeacon;
    if (!beacon) return;
    const p = this.rig?.root.position;
    const active = this.objectives.find((o) => o.active);
    const def = active ? mDef.objectives.find((x) => x.id === active.id) : undefined;
    if (!p || !active || !def || (def.kind !== "interact" && def.kind !== "destroy" && def.kind !== "rescue")) {
      beacon.visible = false;
      return;
    }
    if (!this.objectiveTargetInto(active, mDef, this.targetScratch)) {
      beacon.visible = false;
      return;
    }
    const t = this.targetScratch;
    const d = Math.hypot(p.x - t.x, p.z - t.z);
    const sameStorey = Math.abs(p.y - t.y) < 6;
    if (d < 3.2 || !sameStorey) {
      beacon.visible = false;
      return;
    }
    beacon.visible = d < 90;
    if (!beacon.visible) return;
    beacon.group.position.set(t.x, t.y + 0.02, t.z);
    beacon.setColor(mDef.accent);
    beacon.setIntensity(clamp(0.95 - d / 130, 0.25, 0.8));
    beacon.update(dt);
  }

  /* ---------------------------------------------------------------- *
   * Escalation ladder + reinforcement waves
   * ---------------------------------------------------------------- */

  private buildThreatHud(): ThreatHud | null {
    const mDef = this.activeContract?.def ?? this.mission;
    if (!mDef || mDef.practice || this.threatLevel === 0) return null;
    return {
      level: this.threatLevel,
      label: THREAT_LABELS[this.threatLevel],
      detail: threatDetail({
        commsDown: this.threatCommsDown,
        waveIn: this.threatWaveT > 0 ? this.threatWaveT : null,
        budget: this.threatBudget,
      }),
      accent: THREAT_ACCENTS[this.threatLevel],
      commsDown: this.threatCommsDown,
      waveIn: this.threatWaveT > 0 ? Math.ceil(this.threatWaveT) : null,
    };
  }

  /**
   * Refresh the vehicle reflection probe. Paint, glass, chrome and rims take an explicit envMap
   * captured from the live level (road + facades + sky) because the scene IBL is sky-only, which is
   * what made every car read as flat plastic. Recaptured when the player has moved far enough or the
   * sky/time-of-day IBL was rebuilt, throttled so it costs at most one cube render every few seconds.
   */
  private updateCarReflection(dt: number) {
    const level = this.level;
    if (!level || this.menuHangar || this.showcase) return;
    this.carProbeCooldown = Math.max(0, this.carProbeCooldown - dt);
    if (this.carProbeCooldown > 0) return;
    const p = this.rig?.root.position ?? this.camera.position;
    const envUuid = this.scene.environment?.uuid ?? "";
    const moved = Math.hypot(p.x - this.carProbeAt.x, p.z - this.carProbeAt.z);
    if (moved < 240 && envUuid === this.carProbeEnvUuid) return;
    this.carProbeCooldown = 4;
    const hide = [level.vehicles?.root].filter(Boolean) as THREE.Object3D[];
    const tex = captureCarEnvironment(this.renderer, this.scene, new THREE.Vector3(p.x, (p.y || 0) + 1.35, p.z), {
      size: 128,
      near: 0.7,
      far: 320,
      hide,
    });
    if (!tex) return;
    setCarEnvironment(tex);
    this.carProbeAt.copy(p);
    this.carProbeEnvUuid = envUuid;
  }

  private updateThreatLadder(dt: number) {
    const mDef = this.activeContract?.def ?? this.mission;
    if (!mDef || mDef.practice || !this.rig || this.rig.dead) return;
    if (this.activeContract && this.activeContract.stage === "travel") return;
    const roster = mDef.enemies.filter((e) => !e.boss).length;
    if (roster === 0 || this.enemies.length === 0) return;
    if (!this.threatSeeded) {
      this.threatSeeded = true;
      this.threatBudget = reinforcementBudget(roster);
    }

    // A live comms network (jammers / relays) runs the reinforcements hotter; killing it ends them.
    const hasCommsTargets = mDef.objectives.some((o) => o.kind === "destroy");
    const destroyObj = this.objectives.find((o) => o.id === "destroy");
    if (hasCommsTargets && destroyObj?.done && !this.threatCommsDown) {
      this.threatCommsDown = true;
      this.threatWaveT = 0;
      this.threatWaveSize = 0;
      this.activityToast = {
        title: "COMMS NETWORK DOWN",
        subtitle: "Guard radios are dead — no further reinforcements will be dispatched",
        accent: "#34d399",
      };
      this.activityToastTimer = 4.0;
      this.queueDialogue([
        { speaker: "Mara", text: "Their radio net just went flat. Nobody else is coming — finish this." },
      ]);
      this.emitHud();
    }

    const bossHurt = Boolean(this.bossEntity && !this.bossEntity.isDead && this.bossEntity.hp < this.bossEntity.maxHp);
    const want = threatTargetLevel({
      firstContact: this.firstContact,
      coreKills: this.coreKills,
      roster,
      alerts: this.alerts,
      bossHurt,
      bossKilled: this.bossKilled,
    });
    if (want > this.threatLevel && want !== 0) {
      this.threatLevel = want;
      this.onThreatRaised(want);
    }

    const waveCeil = this.threatWaveT > 0 ? Math.ceil(this.threatWaveT) : -1;
    if (waveCeil !== this.threatHudCeil) {
      this.threatHudCeil = waveCeil;
      this.directionDirty = true;
    }

    if (this.threatWaveT > 0 && !this.threatCommsDown && this.threatBudget > 0) {
      this.threatWaveT = Math.max(0, this.threatWaveT - dt);
      if (!this.threatWarned && this.threatWaveT <= 3.5) {
        this.threatWarned = true;
        this.warnReinforcements();
      }
      if (this.threatWaveT === 0) this.deployReinforcementWave();
    } else if (this.threatWaveT > 0) {
      this.threatWaveT = 0;
      this.threatWaveSize = 0;
    }
  }

  private onThreatRaised(level: 1 | 2 | 3) {
    const labels = { 1: "CONTACT", 2: "SWEEP", 3: "LOCKDOWN" } as const;
    const accents = { 1: "#fbbf24", 2: "#f59e0b", 3: "#ef4444" } as const;
    const details = {
      1: "Guards know something is wrong",
      2: "Squads are sweeping the compound",
      3: "Every unit is hunting you — expect reinforcements",
    } as const;
    this.activityToast = {
      title: `ALERT LEVEL ${level} · ${labels[level]}`,
      subtitle: details[level],
      accent: accents[level],
    };
    this.activityToastTimer = 3.6;
    if (level >= 2) this.scheduleReinforcementWave();
    this.emitHud();
  }

  private scheduleReinforcementWave() {
    if (this.threatCommsDown || this.threatBudget <= 0 || this.threatWaveT > 0) return;
    const mDef = this.activeContract?.def ?? this.mission;
    if (!mDef) return;
    const jamming = mDef.objectives.some((o) => o.kind === "destroy") && !this.threatCommsDown;
    this.threatWaveT = waveInterval(this.threatLevel, jamming) * (this.holdPressure ? 0.6 : 1);
    this.threatWaveSize = waveSize(this.threatLevel, this.threatBudget);
    this.threatWarned = false;
    this.emitHud();
  }

  private warnReinforcements() {
    const n = this.threatWaveSize;
    this.activityToast = {
      title: "REINFORCEMENTS INBOUND",
      subtitle: `${n} hostiles closing on your position`,
      accent: "#ef4444",
    };
    this.activityToastTimer = 3.0;
    this.queueDialogue([{ speaker: "Guard Comms", text: `Backup rolling in — ${n} shooters, four mikes out.` }]);
    this.emitHud();
  }

  private deployReinforcementWave() {
    const host = this.combatHost;
    const mDef = this.activeContract?.def ?? this.mission;
    const p = this.rig?.root.position;
    const parentGroup = this.contractGroup ?? this.missionRoot;
    if (!host || !mDef || !p || !parentGroup) return;
    this.threatWaveT = 0;
    const live = this.enemies.filter((e) => !e.isDead).length;
    if (live > 26) {
      // compound is already saturated — try again in a few seconds
      this.threatWaveT = 6;
      this.threatWarned = false;
      return;
    }
    const point = this.findReinforcementPoint(p);
    if (!point) {
      this.threatWaveT = 5;
      this.threatWarned = false;
      return;
    }
    const n = Math.max(1, this.threatWaveSize);
    this.threatWaveSize = 0;
    this.threatBudget = Math.max(0, this.threatBudget - n);
    const heavyAllowed = this.threatLevel >= 3 && mDef.id >= 4;
    const seq = this.missionSeq;
    for (let i = 0; i < n; i++) {
      const ang = (i / n) * Math.PI * 2 + Math.random() * 0.6;
      const r = 1.5 + i * 0.8;
      const sx = point.x + Math.cos(ang) * r;
      const sz = point.z + Math.sin(ang) * r;
      const sy = this.level ? this.level.groundHeightAt(sx, sz, point.y + 2) : point.y;
      const yawDeg = Math.round(THREE.MathUtils.radToDeg(Math.atan2(p.x - sx, p.z - sz)));
      const role: "guard" | "heavy" = heavyAllowed && i === 0 ? "heavy" : "guard";
      const guard = new Enemy(host, { x: sx, y: sy, z: sz, mode: "advance", role, yawDeg }, mDef);
      this.reinforcements.add(guard);
      void guard.build(parentGroup, mDef.tint, 0.95 + Math.random() * 0.1).then(() => {
        if (this.disposed || seq !== this.missionSeq) return;
        this.enemyHits.push(guard.hitbox);
        this.enemies.push(guard);
        if (this.rig && !this.rig.dead) guard.alertFrom(this.rig.root.position, 0.05, 1.0);
      });
    }
    const dir = compassFromDelta(point.x - p.x, point.z - p.z);
    this.activityToast = {
      title: "REINFORCEMENTS ON SITE",
      subtitle: `${n} hostiles pushing in from the ${dir}`,
      accent: "#ef4444",
    };
    this.activityToastTimer = 3.2;
    this.queueDialogue([{ speaker: "Guard Comms", text: `Squad on site, ${dir} side. Close the net on the intruder.` }]);
    this.emitHud();
  }

  /** Picks open ground 24–38 m out, on the player's level, so a squad can walk in from the edge. */
  private findReinforcementPoint(p: THREE.Vector3): THREE.Vector3 | null {
    const level = this.level;
    if (!level) return null;
    let best: THREE.Vector3 | null = null;
    let bestScore = -Infinity;
    for (let i = 0; i < 22; i++) {
      const ang = Math.random() * Math.PI * 2;
      const r = 24 + Math.random() * 14;
      const x = p.x + Math.cos(ang) * r;
      const z = p.z + Math.sin(ang) * r;
      const y = level.groundHeightAt(x, z, p.y + 6);
      if (Math.abs(y - p.y) > 5) continue;
      if (this.pointBlocked(x, y, z, 0.6)) continue;
      const score = 32 - Math.abs(r - 30) - Math.abs(y - p.y) * 1.5;
      if (score > bestScore) {
        bestScore = score;
        best = new THREE.Vector3(x, y, z);
      }
    }
    return best;
  }

  private pointBlocked(x: number, y: number, z: number, pad: number): boolean {
    const aabbs = this.level?.aabbs ?? [];
    for (const b of aabbs) {
      if (x < b.min.x - pad || x > b.max.x + pad) continue;
      if (z < b.min.z - pad || z > b.max.z + pad) continue;
      if (y + 0.4 < b.min.y || y + 1.7 > b.max.y) continue;
      return true;
    }
    return false;
  }

  private checkAllNonExtractDone() {
    const mDef = this.activeContract?.def ?? this.mission;
    if (!this.objectiveDialoguePlayed && mDef?.onObjective) {
      const allNonExtract = this.objectives.filter((o) => o.id !== "extract" && o.id !== "travel").every((o) => o.done);
      if (allNonExtract) {
        this.objectiveDialoguePlayed = true;
        this.queueDialogue(mDef.onObjective);
      }
    }
  }

  private updateInteractables(dt: number) {
    if (!this.mission || !this.rig || this.rig.dead) {
      this.activeInteract = null;
      this.interactHoldT = 0;
      return;
    }
    const p = this.rig.root.position;
    let nearest: InteractableInstance | null = null;
    let bestD = 2.65;
    for (const inst of this.interactables) {
      inst.update(dt);
      if (inst.done) continue;
      if (Math.abs(p.y - inst.pos.y) > 2.2) continue;
      const d = Math.hypot(p.x - inst.pos.x, p.z - inst.pos.z);
      if (d < bestD) {
        bestD = d;
        nearest = inst;
      }
    }
    if (nearest !== this.activeInteract) {
      if (this.activeInteract && !this.activeInteract.done) this.activeInteract.setProgress(0);
      this.activeInteract = nearest;
      this.interactHoldT = 0;
      this.interactTickCd = 0;
    }
    if (nearest && this.keys.has("KeyF")) {
      this.interactHoldT += dt;
      nearest.setProgress(this.interactHoldT / Math.max(0.1, nearest.def.duration));
      this.interactTickCd -= dt;
      if (this.interactTickCd <= 0) {
        if (nearest.def.kind === "terminal") this.sfx.interactTick();
        this.interactTickCd = 0.22;
      }
      if (this.interactHoldT >= nearest.def.duration) {
        nearest.setDone();
        this.sfx.interactDone();
        this.interactHoldT = 0;
        this.activeInteract = null;
        this.updateObjectives();
        this.checkAllNonExtractDone();
        this.emitHud();
      }
    } else {
      this.interactHoldT = Math.max(0, this.interactHoldT - dt * 2.5);
      if (nearest && !nearest.done) {
        nearest.setProgress(this.interactHoldT / Math.max(0.1, nearest.def.duration));
      }
    }
  }

  private checkProximityObjectives(dt: number) {
    if (!this.mission || !this.level) return;
    const mDef = this.activeContract?.def ?? this.mission;
    const site = this.activeContract?.site ?? null;
    const p = this.rig.root.position;
    for (const o of this.objectives) {
      if (o.done || o.id === "travel") continue;
      if (this.activeContract && o.id === "extract") continue; // open-world exfil requires physically leaving the area
      const def = mDef.objectives.find((x) => x.id === o.id);
      if (!def || def.kind !== "reach" || !def.at) continue;
      const [tx, , tz] = site ? localToWorldMissionPos(site, def.at[0], 0, def.at[1]) : [def.at[0], 0, def.at[1]];
      const d = Math.hypot(p.x - tx, p.z - tz);
      if (d < 4.5) {
        if (def.id === "extract") {
          // extraction only counts once every other objective is complete
          const allDone = this.objectives.filter((x) => x.id !== "extract").every((x) => x.done);
          if (!allDone) continue;
        }
        o.done = true;
        o.progress = o.total;
        if (def.id === "extract") {
          this.completeMission();
          return;
        }
        if (def.id === "rescue" && !this.objectiveDialoguePlayed) {
          this.objectiveDialoguePlayed = true;
          if (mDef.onObjective) this.queueDialogue(mDef.onObjective);
        }
        this.onObjectiveStageSecured(o);
        this.emitHud();
      }
    }
    // rescue proximity
    if (this.npc && !this.rescued) {
      const d = Math.hypot(p.x - this.npc.x, p.z - this.npc.z);
      if (d < 3.5) {
        this.rescued = true;
        this.updateObjectives();
        if (!this.objectiveDialoguePlayed && mDef.onObjective) {
          const allNonExtract = this.objectives.filter((o) => o.id !== "extract" && o.id !== "travel").every((o) => o.done);
          if (allNonExtract || mDef.id === 1) {
            this.objectiveDialoguePlayed = true;
            this.queueDialogue(mDef.onObjective);
          } else {
            this.queueDialogue([
              { speaker: "Voss", text: "I'm here. Let's move.", audioUrl: "/audio/story/voss_m4_rescue.mp3" },
            ]);
          }
        }
        this.emitHud();
      }
    }
    // Extraction beacon: dormant amber halo while objectives remain, then a green column that
    // swells as the player closes on it.
    const allObjectivesDone = this.objectives
      .filter((o) => o.id !== "extract" && o.id !== "travel")
      .every((o) => o.done);
    if (this.extractBeacon) {
      const ex = mDef.extraction;
      const [exX, , exZ] = site ? localToWorldMissionPos(site, ex[0], 0, ex[1]) : [ex[0], 0, ex[1]];
      const d = Math.hypot(p.x - exX, p.z - exZ);
      const near = Math.max(0, 0.35 - d / 45);
      this.extractBeacon.setColor(allObjectivesDone ? 0x4ade80 : 0xffc247);
      this.extractBeacon.setIntensity((allObjectivesDone ? 0.85 : 0.3) + near);
      this.extractBeacon.visible = allObjectivesDone || d < 60;
      this.extractBeacon.update(dt);
    }
    if (this.rescueBeacon) {
      this.rescueBeacon.visible = !this.rescued;
      this.rescueBeacon.update(dt);
    }
  }

  private clearActiveContractEntities() {
    this.reinforcements.clear();
    for (const [mesh] of this.destroyableHp) {
      if (!mesh.visible) {
        mesh.visible = true;
        if (this.level?.spatialColliders) {
          mesh.updateWorldMatrix(true, false);
          this.level.spatialColliders.insert(mesh, new THREE.Box3().setFromObject(mesh));
        }
      }
    }
    this.destroyableHp.clear();
    if (this.approachBeacon) {
      this.missionRoot.remove(this.approachBeacon.group);
      this.approachBeacon.dispose();
      this.approachBeacon = null;
    }
    if (this.extractBeacon) {
      this.missionRoot.remove(this.extractBeacon.group);
      this.extractBeacon.dispose();
      this.extractBeacon = null;
    }
    if (this.rescueBeacon) {
      this.missionRoot.remove(this.rescueBeacon.group);
      this.rescueBeacon.dispose();
      this.rescueBeacon = null;
    }
    if (this.objectiveBeacon) {
      this.missionRoot.remove(this.objectiveBeacon.group);
      this.objectiveBeacon.dispose();
      this.objectiveBeacon = null;
    }
    if (this.contractGroup) {
      this.missionRoot.remove(this.contractGroup);
      disposeObject(this.contractGroup);
      this.contractGroup = null;
    }
    this.enemies = [];
    this.enemyHits = [];
    this.ally = null;
    this.npc = null;
    this.bossEntity = null;
    this.bossMortarActive = false;
    this.bossMortarCd = 0;
    for (const ms of this.bossMortarStrikes) {
      ms.ring.parent?.remove(ms.ring);
      ms.ring.geometry.dispose();
      (ms.ring.material as THREE.Material).dispose();
    }
    this.bossMortarStrikes = [];
    this.bossSmokePos = null;
    this.bossSmokeT = 0;
    this.bossSmokeEmitCd = 0;
    this.interactables = [];
    this.activeInteract = null;
    this.interactHoldT = 0;
    this.interactTickCd = 0;
    this.guardFlashlights = [];
  }

  private activateOpenWorldContract(missionId: number) {
    const def = MISSIONS.find((m) => m.id === missionId);
    const site = getOpenWorldMissionSite(missionId);
    if (!def || !site || !this.level || !this.rig) return;

    this.clearActiveContractEntities();
    this.firstContact = false;
    this.killed = 0;
    this.stealthKills = 0;
    this.alerts = 0;
    this.shotsFired = 0;
    this.shotsHit = 0;
    this.headshots = 0;
    this.missionElapsedSec = 0;
    this.activeDifficulty = loadSave().difficulty ?? "operative";
    this.bossKilled = false;
    this.destroyed = 0;
    this.rescued = false;
    this.objectiveDialoguePlayed = false;
    this.halfwayPlayed = false;
    this.threatLevel = 0;
    this.threatBudget = 0;
    this.threatWaveT = 0;
    this.threatWaveSize = 0;
    this.threatWarned = false;
    this.threatCommsDown = false;
    this.threatSeeded = false;
    this.threatHudCeil = -1;
    this.coreKills = 0;
    this.reinforcements.clear();
    this.directionHudT = 0;
    this.directionDirty = true;
    this.checkpoint = null;
    this.spawnGraceT = 0;
    this.dialogueQueue = [];
    this.dialogue = null;

    this.activeContract = { def, site, stage: "travel", spawned: false };
    this.objectives = [
      {
        id: "travel",
        label: `Drive to ${def.name} · ${site.districtLabel}`,
        done: false,
        progress: 0,
        total: 1,
      },
      ...def.objectives.map((o: ObjectiveDef) => ({
        id: o.id,
        label: o.id === "extract" ? `Leave the area (${site.escapeRadius}m clear of site)` : o.label,
        done: false,
        progress: 0,
        total: o.count ?? (o.kind === "reach" || o.kind === "rescue" ? 1 : 0),
      })),
    ];

    const p = this.level.vehicles?.activeVehicle?.pos ?? this.rig.root.position;
    const distSite = Math.hypot(p.x - site.x, p.z - site.z);
    const distApp = Math.hypot(p.x - site.approachX, p.z - site.approachZ);
    if (distSite <= site.enterRadius || distApp <= 22) {
      this.objectives[0].done = true;
      this.objectives[0].progress = 1;
      this.activeContract.stage = "infiltrate";
      this.checkpoint = null;
      this.captureCheckpoint(-1, "Checkpoint · compound entry");
      void this.spawnContractEncounter();
      this.activityToast = {
        title: `${def.codename} · ${def.name}`,
        subtitle: `Infiltrate ${site.districtLabel}`,
        accent: def.accent,
      };
      this.activityToastTimer = 4.0;
    } else {
      const gy = this.level.groundHeightAt(site.approachX, site.approachZ, 20);
      const approach = new GuidanceBeacon({
        color: 0xffb020,
        radius: 4.6,
        height: 40,
        intensity: 0.8,
      });
      approach.group.position.set(site.approachX, gy + 0.02, site.approachZ);
      this.approachBeacon = approach;
      this.missionRoot.add(approach.group);

      this.activityToast = {
        title: `CONTRACT ACTIVE · ${def.codename}`,
        subtitle: `Drive to ${def.name} (${site.districtLabel} · ${Math.round(distApp)}m)`,
        accent: def.accent,
      };
      this.activityToastTimer = 4.6;
    }
    const mc = getMissionCallForMission(missionId);
    if (mc) this.startMissionCall(mc);
    this.emitHud();
  }

  private async spawnContractEncounter() {
    const ac = this.activeContract;
    if (!ac || !this.level || ac.spawned) return;
    ac.spawned = true;
    const { def, site } = ac;
    const seq = this.missionSeq;
    const group = new THREE.Group();
    group.name = `ContractEncounter_M${def.id}`;
    this.contractGroup = group;
    this.missionRoot.add(group);

    const conseq = getMissionConsequences(loadSave(), def.id);
    const host: CombatHost = {
      colliders: this.level.colliders,
      aabbs: this.level.aabbs,
      spatialAABBs: this.level.spatial,
      rayQuery: this.level.spatialColliders
        ? (origin, dir, maxDist) => this.level!.spatialColliders!.queryRay(origin, dir, maxDist, this.rayScratch)
        : undefined,
      findNavPath: (from, to) => (this.navMesh?.ready ? this.navMesh.findPath(from, to) : null),
      groundHeightAt: (x, z, y) => (this.level ? this.level.groundHeightAt(x, z, y) : 0),
      fx: this.fx,
      sfx: this.sfx,
      playerPos: (out: THREE.Vector3) => {
        const r = this.rig?.root.position;
        return r ? out.set(r.x, r.y + this.rig.eyeHeight, r.z) : out.set(0, 1.6, 0);
      },
      playerAlive: () => !this.rig?.dead,
      playerCrouching: () => this.crouchToggle,
      playerSprinting: () => this.rig?.status === "Sprinting",
      playerDetectMult: () => this.stats.enemyDetectSpeedMult * conseq.detectSpeedMult,
      playerVisionRangeMult: () => this.stats.enemyVisionRangeMult * conseq.visionRangeMult * (this.siteHazards?.visionBoost ?? 1),
      difficultyScale: () => DIFFICULTY_PROFILES[this.activeDifficulty],
      onPlayerHit: (dmg, from, impact) => this.applyPlayerHit(dmg, from, impact),
      onNearMiss: (dir, point) => this.onNearMiss(dir, point),
      onPlayerMeleeHit: (dmg, move, attacker) => this.handleIncomingEnemyMelee(dmg, move, attacker),
      onKilled: (e, stealth) => this.onEnemyKilled(e, stealth),
      onAlert: () => this.onFirstContact(),
      onBossEngage: (boss) => this.handleBossEngage(boss),
      onBossHalfHp: (boss) => this.handleBossHalfHp(boss, host),
      onSquadComms: (kind) => this.handleSquadComms(kind),
      enemies: () => this.enemies,
      throwGrenade: (from, to) => (this.grenades ? this.grenades.throwAt(from, to) : false),
      mission: def,
    };
    this.combatHost = host;
    this.ensureObjectiveBeacon(def);

    // Build localized Recast NavMesh + JoltPhysics around the active open-world compound
    if (typeof window !== "undefined") {
      this.navMesh?.dispose();
      const nav = new NavMeshSystem();
      this.navMesh = nav;
      const nearbyMeshes = this.level.spatialColliders
        ? this.level.spatialColliders.queryRadius(site.x, site.z, 85, [])
        : [];
      if (nearbyMeshes.length > 0) {
        void nav.buildFromObjects(nearbyMeshes).then((ok) => {
          if (!ok && this.navMesh === nav) {
            nav.dispose();
            this.navMesh = null;
          }
        });
      }

      this.joltPhysics?.dispose();
      const jolt = new JoltPhysicsWorld(this.missionRoot);
      this.joltPhysics = jolt;
      const nearbyAabbs = this.level.spatial
        ? this.level.spatial.queryPoint(site.x, site.z, 85, [])
        : [];
      void jolt.initFromLevel(nearbyAabbs, site.y).then((ok) => {
        if (!ok && this.joltPhysics === jolt) {
          jolt.dispose();
          this.joltPhysics = null;
        }
      });
    }

    const spawnedEnemies = def.enemies.map((sp) => {
      const [wx, , wz] = localToWorldMissionPos(site, sp.x, 0, sp.z);
      const wy = (sp.y ?? 0) + site.y;
      const yawDeg =
        sp.yawDeg !== undefined
          ? sp.yawDeg + THREE.MathUtils.radToDeg(site.yaw)
          : THREE.MathUtils.radToDeg(Math.atan2(-sp.x, -sp.z) + site.yaw);
      const patrol = sp.patrol?.map(([px, pz]) => {
        const [wpx, , wpz] = localToWorldMissionPos(site, px, 0, pz);
        return [wpx, wpz] as [number, number];
      });
      return new Enemy(host, { ...sp, x: wx, y: wy, z: wz, yawDeg, patrol }, def);
    });

    const batchSize = 4;
    for (let i = 0; i < spawnedEnemies.length; i += batchSize) {
      const slice = spawnedEnemies.slice(i, i + batchSize);
      await Promise.all(slice.map((e) => e.build(group, def.tint, 0.95 + Math.random() * 0.12)));
      if (this.disposed || seq !== this.missionSeq || this.activeContract !== ac) return;
      for (const e of slice) {
        this.enemyHits.push(e.hitbox);
        if (e.boss) this.bossEntity = e;
        this.enemies.push(e);
      }
    }

    if (def.ally) {
      const [ax, ay, az] = localToWorldMissionPos(site, def.ally[0], 0, def.ally[1]);
      this.ally = new Ally(host, ax, az, ay);
      await this.ally.build(group, [0x3f6b3a, 0x88ff88], 1.0);
      if (this.disposed || seq !== this.missionSeq || this.activeContract !== ac) return;
    }

    if (def.rescue) {
      const [rx, ry, rz] = localToWorldMissionPos(site, def.rescue[0], 0, def.rescue[1]);
      this.npc = new RescueNPC(rx, rz, ry);
      await this.npc.build(group, [0xc9b48a, 0xffe0a0]);
      if (this.disposed || seq !== this.missionSeq || this.activeContract !== ac) return;

      const rescue = new GuidanceBeacon({
        color: 0xffc857,
        radius: 0.95,
        height: 5.5,
        intensity: 0.9,
      });
      rescue.group.position.set(rx, ry, rz);
      this.rescueBeacon = rescue;
      this.missionRoot.add(rescue.group);
    }

    const compDestroyables = this.level.compoundDestroyables?.get(def.id) ?? [];
    for (const m of compDestroyables) {
      m.visible = true;
      this.destroyableHp.set(m, 100);
      if (this.level.spatialColliders) {
        m.updateWorldMatrix(true, false);
        this.level.spatialColliders.insert(m, new THREE.Box3().setFromObject(m));
      }
    }

    for (const idef of def.interactables ?? []) {
      const [ix, iy, iz] = localToWorldMissionPos(site, idef.x, idef.y ?? 0, idef.z);
      const inst = createInteractableProp({
        ...idef,
        x: ix,
        y: iy,
        z: iz,
        ry: idef.ry !== undefined ? localToWorldMissionYaw(site, idef.ry) : site.yaw,
      });
      if (conseq.preClearedTerminalId && idef.id === conseq.preClearedTerminalId) {
        inst.done = true;
        inst.group.visible = false;
      }
      group.add(inst.group);
      this.interactables.push(inst);
    }
    if (conseq.preClearedTerminalId) this.updateObjectives();
    if (conseq.enemyHpMult !== 1) {
      for (const e of this.enemies) {
        if (!e.boss) e.hp = Math.round(e.hp * conseq.enemyHpMult);
      }
    }

    this.queueDialogue(def.intro);
    this.startIntroCinematic(def, new THREE.Vector3(site.x, this.level.groundHeightAt(site.x, site.z, 2), site.z), site.yaw, 3.6, conseq.bannerTitle);
    this.emitHud();
  }

  private updateOpenWorldContract(_dt: number, playerPos: THREE.Vector3) {
    const ac = this.activeContract;
    if (!ac || this.phase !== "ready") return;
    const { def, site } = ac;
    const dSite = Math.hypot(playerPos.x - site.x, playerPos.z - site.z);
    const dApp = Math.hypot(playerPos.x - site.approachX, playerPos.z - site.approachZ);

    if (ac.stage === "travel") {
      if (this.approachBeacon) {
        // Swell as the player closes: the column is a distance cue, not just decoration.
        this.approachBeacon.setIntensity(0.55 + Math.max(0, 0.5 - dApp / 400));
        this.approachBeacon.update(_dt);
      }
      const tr = this.objectives.find((o) => o.id === "travel");
      if (tr) {
        tr.label = `Drive to ${def.name} · ${site.districtLabel} (${Math.round(dApp)}m)`;
      }
      if (dSite <= site.enterRadius || dApp <= 22) {
        if (tr) {
          tr.done = true;
          tr.progress = 1;
          tr.label = `Arrived at ${def.name}`;
        }
        if (this.approachBeacon) {
          this.missionRoot.remove(this.approachBeacon.group);
          this.approachBeacon.dispose();
          this.approachBeacon = null;
        }
        ac.stage = "infiltrate";
        this.checkpoint = null;
        this.captureCheckpoint(-1, "Checkpoint · compound entry");
        void this.spawnContractEncounter();
        this.activityToast = {
          title: `${def.codename} · ON SITE`,
          subtitle: `Complete objectives inside ${def.name}`,
          accent: def.accent,
        };
        this.activityToastTimer = 3.8;
        this.emitHud();
      }
      return;
    }

    if (ac.stage === "infiltrate") {
      if (!ac.spawned) return;
      const nonExtractDone = this.objectives
        .filter((o) => o.id !== "extract" && o.id !== "travel")
        .every((o) => o.done);
      if (nonExtractDone) {
        ac.stage = "escape";
        if (!this.objectiveDialoguePlayed && def.onObjective) {
          this.objectiveDialoguePlayed = true;
          this.queueDialogue(def.onObjective);
        }
        this.activityToast = {
          title: "EXFILTRATE THE AREA",
          subtitle: `Leave ${def.name} (${site.escapeRadius}m away)`,
          accent: "#34d399",
        };
        this.activityToastTimer = 4.4;
        this.emitHud();
      }
      return;
    }

    if (ac.stage === "escape") {
      const exObj = this.objectives.find((o) => o.id === "extract");
      const rem = Math.max(0, Math.round(site.escapeRadius - dSite));
      if (exObj) {
        exObj.label = `Leave the area (${rem}m to clear)`;
      }
      if (dSite >= site.escapeRadius) {
        if (exObj) {
          exObj.done = true;
          exObj.progress = 1;
          exObj.label = "Area cleared";
        }
        this.completeOpenWorldContract();
      }
    }
  }

  private completeOpenWorldContract() {
    const ac = this.activeContract;
    if (!ac) return;
    const completedMission = ac.def;
    const seq = this.missionSeq;
    const { reward } = awardMissionReward(
      completedMission.id,
      this.killed,
      this.stealthKills,
      this.alerts,
      true,
      {
        shotsFired: this.shotsFired,
        shotsHit: this.shotsHit,
        headshots: this.headshots,
        durationSec: this.missionElapsedSec,
      },
    );
    this.activeContract = null;
    this.clearActiveContractEntities();
    this.objectives = [];
    this.phase = "complete";
    if (document.pointerLockElement) document.exitPointerLock();
    if (completedMission.onExtraction) this.queueDialogue(completedMission.onExtraction);
    this.activityToast = {
      title: `CONTRACT COMPLETE · ${completedMission.codename}`,
      subtitle: `+$${reward.credits.toLocaleString()} · Continue exploring Westgate Bay`,
      accent: "#34d399",
    };
    this.activityToastTimer = 4.8;
    const focusPos = (this.rig?.root.position ?? new THREE.Vector3()).clone();
    this.startExtractCinematic(completedMission, focusPos, () => {
      if (this.disposed || seq !== this.missionSeq) return;
      this.cb?.onMissionEnd(completedMission, true, reward);
    });
    this.emitHud();
  }

  private completeMission() {
    if (!this.mission || this.phase === "complete") return;
    this.phase = "complete";
    if (document.pointerLockElement) document.exitPointerLock();
    const seq = this.missionSeq;
    const completedMission = this.mission;
    const { reward } = awardMissionReward(this.mission.id, this.killed, this.stealthKills, this.alerts, true, {
      shotsFired: this.shotsFired,
      shotsHit: this.shotsHit,
      headshots: this.headshots,
      durationSec: this.missionElapsedSec,
    });
    if (this.mission.onExtraction) this.queueDialogue(this.mission.onExtraction);
    const focusPos = (this.rig?.root.position ?? new THREE.Vector3()).clone();
    this.startExtractCinematic(completedMission, focusPos, () => {
      if (this.disposed || seq !== this.missionSeq) return;
      this.cb?.onMissionEnd(completedMission, true, reward);
    });
    this.emitHud();
  }

  private resetWeapons() {
    const mm = this.stats.magMult;
    this.weaponAmmo = WEAPONS.map((w) => {
      const mods = this.getActiveWeaponMods(w.id);
      const totalMagMult = mm * mods.magMult;
      return {
        mag: Math.round(w.magSize * totalMagMult),
        reserve: Math.round(w.reserveMax * totalMagMult),
        adsFov: Math.max(10, w.adsFovDefault + mods.adsFovBonus),
      };
    });
    const startIdx = clamp(loadSave().selectedWeapon, 0, WEAPONS.length - 1);
    this.weaponIdx = startIdx;
    this.adsFovSmooth = this.weaponAmmo[startIdx].adsFov;
    if (this.rig) {
      const spec = WEAPONS[startIdx];
      const st = this.weaponAmmo[startIdx];
      const mods = this.getActiveWeaponMods(spec.id);
      this.rig.equipWeapon(spec, st.mag, st.reserve, this.fx.flash, {
        magSize: Math.round(spec.magSize * mm * mods.magMult),
        rpmMult: this.stats.rpmMult,
        recoilMult: this.stats.recoilMult * mods.recoilMult,
      });
    }
  }

  selectWeapon(idx: number) {
    if (!this.rig || this.rig.dead || this.phase !== "ready") return;
    if (this.level?.bodyCarry?.isCarrying) {
      this.activityToast = {
        title: "HANDS OCCUPIED",
        subtitle: "Drop or stash the body [G] before drawing a weapon",
        accent: "#fbbf24",
      };
      this.activityToastTimer = 2.0;
      this.emitHud();
      return;
    }
    const nextIdx = ((idx % WEAPONS.length) + WEAPONS.length) % WEAPONS.length;
    if (this.holstered) {
      this.setHolstered(false);
    }
    if (nextIdx === this.weaponIdx) return;
    // Save current weapon mag & reserve before swapping
    this.weaponAmmo[this.weaponIdx].mag = this.rig.mag;
    this.weaponAmmo[this.weaponIdx].reserve = this.rig.reserve;
    this.weaponIdx = nextIdx;
    const spec = WEAPONS[nextIdx];
    const st = this.weaponAmmo[nextIdx];
    const mods = this.getActiveWeaponMods(spec.id);
    this.rig.equipWeapon(spec, st.mag, st.reserve, this.fx.flash, {
      magSize: Math.round(spec.magSize * this.stats.magMult * mods.magMult),
      rpmMult: this.stats.rpmMult,
      recoilMult: this.stats.recoilMult * mods.recoilMult,
    });
    this.sfx.switchWeapon();
    this.emitHud();
  }

  private canPerformTakedown(): boolean {
    return (
      !!this.rig &&
      !this.rig.dead &&
      this.phase === "ready" &&
      !this.paused &&
      !this.cinematicState &&
      !this.binocularsOpen &&
      !this.weaponWheelOpen &&
      !this.mapOpen &&
      !this.phoneOpen &&
      !this.level?.vehicles?.activeVehicle &&
      !this.level?.aircraft?.activeAircraft &&
      !this.level?.boats?.activeBoat &&
      !this.level?.bodyCarry?.isCarrying
    );
  }

  private hasClearTakedownLos(from: THREE.Vector3, tx: number, ty: number, tz: number): boolean {
    if (!this.level) return true;
    const dist = Math.hypot(tx - from.x, tz - from.z);
    if (dist <= 0.4) return true;
    this.camPivotTmp.set(from.x, from.y + 1.15, from.z);
    this.camDesiredTmp.set(tx, ty + 1.15, tz).sub(this.camPivotTmp);
    const segLen = this.camDesiredTmp.length();
    if (segLen <= 0.25) return true;
    const dir = this.camDirTmp.copy(this.camDesiredTmp).divideScalar(segLen);
    this.raycaster.set(this.camPivotTmp, dir);
    this.raycaster.far = segLen - 0.2;
    const losTargets = this.level.spatialColliders
      ? this.level.spatialColliders.queryRay(this.camPivotTmp, dir, segLen, this.rayScratch)
      : this.level.colliders;
    const wallHits = this.raycaster.intersectObjects(losTargets, false);
    return !wallHits.some((h) => h.object.visible && !h.object.userData.fighter);
  }

  private findTakedownCandidate(): {
    kind: "enemy" | "contract" | "police" | "pedestrian";
    enemy?: Enemy;
    pos: THREE.Vector3;
    label: string;
  } | null {
    if (!this.canPerformTakedown() || !this.rig) return null;
    const p = this.rig.root.position;
    const crouching = !!(this.keys.has("KeyC") || this.keys.has("ControlLeft") || this.uiHeld.crouch);

    // 1. Contract surveillance target / isolated colleagues
    const contractCand = this.level?.contracts?.getStealthTakedownCandidate(p);
    if (contractCand && this.hasClearTakedownLos(p, contractCand.x, contractCand.y, contractCand.z)) {
      return {
        kind: "contract",
        pos: new THREE.Vector3(contractCand.x, contractCand.y, contractCand.z),
        label: contractCand.name,
      };
    }

    // 2. Mission / contract guards & syndicate enemies
    let bestEnemy: Enemy | null = null;
    let bestD = 2.45;
    for (const e of this.enemies) {
      if (e.isDead || e.state === "attack") continue;
      const ep = e.rig.root.position;
      if (Math.abs(p.y - ep.y) > 1.35) continue;
      const d = p.distanceTo(ep);
      if (d >= bestD) continue;

      if (e.state === "alert") {
        const toPlayerX = (p.x - ep.x) / Math.max(0.01, d);
        const toPlayerZ = (p.z - ep.z) / Math.max(0.01, d);
        const eFwdX = Math.sin(e.rig.aimYaw);
        const eFwdZ = Math.cos(e.rig.aimYaw);
        if (eFwdX * toPlayerX + eFwdZ * toPlayerZ > (crouching ? 0.45 : 0.35)) continue;
      }

      if (!this.hasClearTakedownLos(p, ep.x, ep.y, ep.z)) continue;
      bestD = d;
      bestEnemy = e;
    }
    if (bestEnemy) {
      const label = bestEnemy.boss ? `${bestEnemy.name || "Boss"} (Stealth Strike)` : "Hostile Guard";
      return {
        kind: "enemy",
        enemy: bestEnemy,
        pos: bestEnemy.rig.root.position.clone(),
        label,
      };
    }

    // 3. Flanked / unaware police officers in open world
    const copCand = this.level?.wanted?.getStealthTakedownCandidate(p);
    if (copCand && this.hasClearTakedownLos(p, copCand.x, copCand.y, copCand.z)) {
      return {
        kind: "police",
        pos: new THREE.Vector3(copCand.x, copCand.y, copCand.z),
        label: "Police Officer",
      };
    }

    // 4. Open-world pedestrians approached from behind/flank
    const pedCand = this.level?.pedestrians?.getStealthTakedownCandidate(p, crouching);
    if (pedCand && this.hasClearTakedownLos(p, pedCand.x, pedCand.y, pedCand.z)) {
      return {
        kind: "pedestrian",
        pos: new THREE.Vector3(pedCand.x, pedCand.y, pedCand.z),
        label: "Civilian",
      };
    }

    return null;
  }

  tryTakedown(): boolean {
    if (this.takedownCooldown > 0 || !this.rig) return false;
    const cand = this.findTakedownCandidate();
    if (!cand) return false;

    const p = this.rig.root.position;
    const dx = cand.pos.x - p.x;
    const dz = cand.pos.z - p.z;
    const dist = Math.hypot(dx, dz);
    if (dist > 0.05) {
      const targetYaw = Math.atan2(dx, dz);
      this.yaw = targetYaw;
      this.rig.aimYaw = targetYaw;
      // Subtle close-in step so the grab visibly connects without clipping through walls
      if (dist > 1.05) {
        const step = Math.min(0.42, dist - 0.92);
        const nx = p.x + (dx / dist) * step;
        const nz = p.z + (dz / dist) * step;
        if (this.hasClearTakedownLos(p, nx, p.y, nz)) {
          p.x = nx;
          p.z = nz;
        }
      }
    }

    this.takedownCooldown = 0.55;
    this.rig.triggerTakedown();
    this.sfx.takedown();
    this.hitstopTimer = 0.06;
    this.hitMarker = 0.28;
    this.hitKill = true;
    this.camKick.kick(0.75);

    const crouching = !!(this.keys.has("KeyC") || this.keys.has("ControlLeft") || this.uiHeld.crouch);
    if (cand.kind === "contract") {
      if (!this.level?.contracts?.tryStealthTakedown(p)) return false;
      this.stealthKills++;
      this.meleeCallout = "SILENT TAKEDOWN";
      this.meleeCalloutTimer = 1.05;
      this.trainBodyStat("stealth", 18);
      this.trainBodyStat("strength", 8);
    } else if (cand.kind === "enemy" && cand.enemy) {
      const res = cand.enemy.takeSilentTakedown(p);
      this.meleeCallout = res.killed ? "SILENT TAKEDOWN" : "STEALTH AMBUSH";
      this.meleeCalloutTimer = 1.05;
      this.trainBodyStat("stealth", res.killed ? 16 : 10);
      this.trainBodyStat("strength", 8);
    } else if (cand.kind === "police") {
      const res = this.level?.wanted?.tryStealthTakedown(p);
      if (!res) return false;
      this.stealthKills++;
      this.meleeCallout = res.witnessed ? "TAKEDOWN · SPOTTED" : "SILENT TAKEDOWN";
      this.meleeCalloutTimer = 1.05;
      this.trainBodyStat("stealth", 15);
      this.trainBodyStat("strength", 8);
    } else if (cand.kind === "pedestrian") {
      const res = this.level?.pedestrians?.tryStealthTakedown(p, crouching);
      if (!res) return false;
      this.stealthKills++;
      if (res.witnessed) {
        this.level?.wanted?.reportCrime("assault", { x: res.pos.x, z: res.pos.z });
      }
      this.meleeCallout = res.witnessed ? "TAKEDOWN · WITNESSED" : "SILENT TAKEDOWN";
      this.meleeCalloutTimer = 1.05;
      this.trainBodyStat("stealth", 12);
      this.trainBodyStat("strength", 6);
    }

    this.emitHud();
    return true;
  }

  tryMeleeStrike(heavy = false): boolean {
    if (
      !this.rig ||
      this.rig.dead ||
      this.phase !== "ready" ||
      this.paused ||
      this.cinematicState ||
      this.binocularsOpen ||
      this.weaponWheelOpen ||
      this.mapOpen ||
      this.phoneOpen ||
      this.level?.vehicles?.activeVehicle ||
      this.level?.aircraft?.activeAircraft ||
      this.level?.boats?.activeBoat ||
      this.level?.bodyCarry?.isCarrying
    ) {
      return false;
    }
    if (this.activeGrapple) {
      const m = this.rig.triggerGrappleMove("clinch_knee");
      if (m) {
        this.consumeStamina(7, 0.35);
        this.sfx.meleeWhoosh(false);
        return true;
      }
      return false;
    }
    const started = this.rig.triggerMelee(heavy);
    if (started) {
      this.consumeStamina(heavy ? 12 : 5, 0.4);
    }
    return true;
  }

  tryGrappleAction(kind: "primary" | "secondary"): boolean {
    if (
      !this.rig ||
      this.rig.dead ||
      this.phase !== "ready" ||
      this.paused ||
      this.cinematicState ||
      this.binocularsOpen ||
      this.weaponWheelOpen ||
      this.mapOpen ||
      this.phoneOpen ||
      this.level?.vehicles?.activeVehicle ||
      this.level?.aircraft?.activeAircraft ||
      this.level?.boats?.activeBoat ||
      this.level?.bodyCarry?.isCarrying ||
      !this.holstered
    ) {
      return false;
    }

    if (this.activeGrapple) {
      const moveId = kind === "primary" ? "suplex_slam" : "submission_choke";
      const cost = kind === "primary" ? 18 : 15;
      if (this.staminaExhausted || this.stamina < cost) return false;
      const started = this.rig.triggerGrappleMove(moveId);
      if (started) {
        this.consumeStamina(cost, 0.55);
        if (kind === "secondary") this.sfx.submissionLock();
        else this.sfx.meleeWhoosh(true);
        return true;
      }
      return false;
    }

    const moveId = kind === "primary" ? "grapple_grab" : "takedown_double_leg";
    const cost = kind === "primary" ? 10 : 16;
    if (this.staminaExhausted || this.stamina < cost) return false;
    const started = this.rig.triggerGrappleMove(moveId);
    if (started) {
      this.consumeStamina(cost, 0.45);
      if (kind === "primary") this.sfx.grappleGrab();
      else this.sfx.meleeWhoosh(true);
      return true;
    }
    return false;
  }

  private releaseActiveGrapple(sprawlBreak = false) {
    if (!this.activeGrapple) return;
    const g = this.activeGrapple;
    this.activeGrapple = null;
    this.rig?.combat.exitClinch();
    g.enemy.rig?.combat.exitClinch();
    if (sprawlBreak && this.rig && !g.enemy.isDead) {
      const p = this.rig.root.position;
      const ep = g.enemy.rig.root.position;
      const dx = ep.x - p.x;
      const dz = ep.z - p.z;
      const d = Math.hypot(dx, dz) || 1;
      g.enemy.rig.applyKnockback((dx / d) * 3.8, (dz / d) * 3.8);
      this.rig.applyKnockback(-(dx / d) * 2.2, -(dz / d) * 2.2);
      this.sfx.meleeWhoosh(false);
      this.meleeCallout = "SPRAWL · BREAK";
      this.meleeCalloutTimer = 0.7;
    }
    this.emitHud();
  }

  private updateActiveGrapple(dt: number) {
    const g = this.activeGrapple;
    if (!g) return;
    if (
      !this.rig ||
      this.rig.dead ||
      !this.holstered ||
      this.phase !== "ready" ||
      g.enemy.isDead ||
      !g.enemy.rig ||
      g.enemy.rig.dead
    ) {
      this.releaseActiveGrapple(false);
      return;
    }
    g.timer -= dt;
    if (g.timer <= 0) {
      this.releaseActiveGrapple(true);
      return;
    }
    // Keep player and clinched opponent facing each other at 1.08m clinch distance unless executing a throw
    const executingThrow =
      this.rig.combat.state === "attack" &&
      (this.rig.combat.currentMove?.id === "suplex_slam" || this.rig.combat.currentMove?.id === "submission_choke");
    if (!executingThrow) {
      const p = this.rig.root.position;
      const ep = g.enemy.rig.root.position;
      const dx = ep.x - p.x;
      const dz = ep.z - p.z;
      const d = Math.hypot(dx, dz);
      if (d > 2.8) {
        this.releaseActiveGrapple(false);
        return;
      }
      if (d > 0.05) {
        const yawToEnemy = Math.atan2(dx, dz);
        this.yaw = yawToEnemy;
        this.rig.aimYaw = yawToEnemy;
        g.enemy.rig.aimYaw = Math.atan2(-dx, -dz);
        const targetDist = 1.08;
        if (Math.abs(d - targetDist) > 0.06) {
          const nx = dx / d;
          const nz = dz / d;
          const lerpAlpha = Math.min(1, dt * 14);
          const desiredEx = p.x + nx * targetDist;
          const desiredEz = p.z + nz * targetDist;
          ep.x += (desiredEx - ep.x) * lerpAlpha;
          ep.z += (desiredEz - ep.z) * lerpAlpha;
        }
      }
    }
  }

  tryMeleeDodge(): boolean {
    if (
      !this.rig ||
      this.rig.dead ||
      this.phase !== "ready" ||
      this.paused ||
      this.level?.vehicles?.activeVehicle ||
      this.level?.aircraft?.activeAircraft ||
      this.level?.boats?.activeBoat ||
      this.level?.bodyCarry?.isCarrying
    ) {
      return false;
    }
    if (this.staminaExhausted || this.stamina < 10 * this.stats.dodgeCostMult) {
      return false;
    }
    const ay = this.camYaw;
    const f = (this.keys.has("KeyW") ? 1 : 0) - (this.keys.has("KeyS") ? 1 : 0);
    const s = (this.keys.has("KeyD") ? 1 : 0) - (this.keys.has("KeyA") ? 1 : 0);
    let dx = 0;
    let dz = 0;
    if (f !== 0 || s !== 0) {
      dx = Math.sin(ay) * f - Math.cos(ay) * s;
      dz = Math.cos(ay) * f + Math.sin(ay) * s;
    } else {
      // Default quick slip left/back relative to camera yaw
      dx = -Math.cos(ay) * 0.85 - Math.sin(ay) * 0.52;
      dz = Math.sin(ay) * 0.85 - Math.cos(ay) * 0.52;
    }
    const ok = this.rig.triggerDodge(dx, dz);
    if (ok) {
      this.consumeStamina(16 * this.stats.dodgeCostMult, 0.5);
      this.trainBodyStat("agility", 7.5);
      this.trainBodyStat("stamina", 3.5);
      this.sfx.meleeWhoosh(false);
      this.meleeCallout = "SLIP";
      this.meleeCalloutTimer = 0.45;
    }
    return ok;
  }

  private handleIncomingEnemyMelee(dmg: number, move: MeleeMoveDef, attacker: Fighter) {
    if (!this.rig || this.rig.dead) return;
    const p = this.rig.root.position;
    const ap = attacker.rig.root.position;
    const dx = p.x - ap.x;
    const dz = p.z - ap.z;
    const d = Math.hypot(dx, dz) || 1;
    const nx = dx / d;
    const nz = dz / d;
    const contactPt = new THREE.Vector3((p.x + ap.x) * 0.5, p.y + 1.28, (p.z + ap.z) * 0.5);

    const res = this.rig.combat.applyIncomingHit(dmg, move.hitstun, move.guardBreak, false);
    if (res.parried) {
      this.sfx.meleeParry();
      this.fx.meleeImpact(contactPt, true, true);
      this.hitstopTimer = 0.085;
      this.camKick.kick(0.75);
      attacker.rig.combat.inflictStagger(1.05, false);
      attacker.rig.applyKnockback(-nx * 4.5, -nz * 4.5);
      this.trainBodyStat("agility", 14);
      this.trainBodyStat("strength", 6);
      this.meleeCallout = "PERFECT PARRY!";
      this.meleeCalloutTimer = 0.95;
      this.emitHud();
      return;
    }

    if (res.blocked) {
      this.sfx.meleeHit(move.heavy, true);
      this.fx.meleeImpact(contactPt, false, false);
      this.rig.applyKnockback(nx * move.knockback * 0.3, nz * move.knockback * 0.3);
      this.damage(res.damageTaken, Math.atan2(ap.x - p.x, ap.z - p.z));
      this.trainBodyStat("toughness", 6.5);
      this.meleeCallout = "BLOCKED";
      this.meleeCalloutTimer = 0.5;
      return;
    }

    if (res.damageTaken <= 0) {
      this.meleeCallout = "EVADED";
      this.meleeCalloutTimer = 0.45;
      return;
    }

    this.sfx.meleeHit(move.heavy, false);
    this.fx.meleeImpact(contactPt, false, move.heavy);
    const isWrestlingAttack = move.id === "takedown_double_leg" || move.id === "suplex_slam";
    if (isWrestlingAttack) {
      this.sfx.bodySlam();
      this.fx.slamDust(p, 1.25);
      this.rig.combat.inflictStagger(0.95, true);
      this.meleeCallout = "TAKEN DOWN!";
      this.meleeCalloutTimer = 0.9;
    }
    this.rig.applyKnockback(nx * move.knockback * 0.55, nz * move.knockback * 0.55);
    this.damage(res.damageTaken, Math.atan2(ap.x - p.x, ap.z - p.z));
    if (res.guardBroken && !isWrestlingAttack) {
      this.meleeCallout = "GUARD BROKEN!";
      this.meleeCalloutTimer = 0.85;
    }
  }

  private resolvePlayerMeleeHits() {
    const rig = this.rig;
    if (!rig || rig.dead || this.phase !== "ready") return;
    const move = rig.combat.activeHitWindow;
    if (!move) return;

    const p = rig.root.position;
    const fwdX = Math.sin(this.yaw);
    const fwdZ = Math.cos(this.yaw);
    const dmg = Math.round(move.damage * this.stats.damageMult * this.stats.meleeDamageMult);
    const scaledMove =
      this.stats.meleeKnockbackMult !== 1
        ? { ...move, knockback: move.knockback * this.stats.meleeKnockbackMult }
        : move;

    // 1. Check mission, contract-compound, and Underground Fight Pit enemies
    const meleeTargets: Enemy[] = [...this.enemies];
    const pitEnemy = this.level?.fightPit?.getActiveEnemy();
    if (pitEnemy) meleeTargets.push(pitEnemy);
    let bestEnemy: Enemy | null = null;
    let bestScore = Infinity;
    for (const e of meleeTargets) {
      if (e.isDead || !e.rig) continue;
      const ep = e.rig.root.position;
      if (Math.abs(p.y - ep.y) > 1.45) continue;
      const dx = ep.x - p.x;
      const dz = ep.z - p.z;
      const d = Math.hypot(dx, dz);
      if (d > move.range + 0.38) continue;
      const dot = d > 0.05 ? (dx / d) * fwdX + (dz / d) * fwdZ : 1;
      if (dot < move.arcDot && d > 0.95) continue;
      if (d < bestScore) {
        bestScore = d;
        bestEnemy = e;
      }
    }

    if (bestEnemy) {
      const ep = bestEnemy.rig.root.position;
      const dx = ep.x - p.x;
      const dz = ep.z - p.z;
      const d = Math.hypot(dx, dz) || 1;
      const nx = dx / d;
      const nz = dz / d;
      const eFwdX = Math.sin(bestEnemy.rig.aimYaw);
      const eFwdZ = Math.cos(bestEnemy.rig.aimYaw);
      const stealthRear = bestEnemy.isUnaware && eFwdX * nx + eFwdZ * nz > 0.25;
      const hitPt = new THREE.Vector3((p.x + ep.x) * 0.5, ep.y + 1.28, (p.z + ep.z) * 0.5);

      // Collar-tie clinch grab locks both fighters face-to-face into active grappling
      if (move.id === "grapple_grab") {
        rig.combat.markHitConnected();
        rig.combat.enterClinch("attacker", 4.4);
        bestEnemy.rig.combat.enterClinch("defender", 4.4);
        this.activeGrapple = {
          enemy: bestEnemy,
          timer: 4.4,
          knees: 0,
          name: bestEnemy.name || "Opponent",
        };
        this.sfx.grappleGrab();
        this.fx.meleeImpact(hitPt, false, false);
        this.hitstopTimer = 0.045;
        this.camKick.kick(0.32);
        this.trainBodyStat("strength", 6);
        this.trainBodyStat("agility", 4);
        this.meleeCallout = "CLINCH LOCKED!";
        this.meleeCalloutTimer = 0.85;
        this.emitHud();
        return;
      }

      // Inside clinch: knee strikes keep the lock; suplex_slam or submission_choke finish the grapple!
      if (move.id === "clinch_knee" && this.activeGrapple?.enemy === bestEnemy) {
        const res = bestEnemy.takeMeleeHit(dmg, scaledMove, nx * 0.25, nz * 0.25, false, hitPt);
        rig.combat.markHitConnected();
        this.sfx.meleeHit(false, res.blocked);
        this.hitstopTimer = move.hitstopSec;
        this.hitMarker = 0.22;
        this.hitKill = res.killed;
        this.camKick.kick(0.45);
        this.trainBodyStat("strength", 8);
        if (res.killed) {
          this.releaseActiveGrapple(false);
          this.meleeCallout = "CLINCH KO!";
          this.meleeCalloutTimer = 0.95;
        } else {
          this.activeGrapple.knees++;
          this.activeGrapple.timer = Math.max(this.activeGrapple.timer, 2.2);
          rig.combat.enterClinch("attacker", this.activeGrapple.timer);
          bestEnemy.rig.combat.enterClinch("defender", this.activeGrapple.timer);
          this.meleeCallout = `CLINCH KNEE ×${this.activeGrapple.knees}`;
          this.meleeCalloutTimer = 0.75;
          if (this.activeGrapple.knees >= 3) {
            this.releaseActiveGrapple(true);
          }
        }
        this.emitHud();
        return;
      }

      if (
        move.id === "takedown_double_leg" ||
        move.id === "suplex_slam" ||
        move.id === "submission_choke"
      ) {
        const isChoke = move.id === "submission_choke";
        const slamDmg = stealthRear ? Math.round(dmg * 1.45) : dmg;
        this.activeGrapple = null;
        const res = bestEnemy.takeGrappleSlam(slamDmg, nx, nz, !isChoke, isChoke || stealthRear, hitPt);
        rig.combat.markHitConnected();
        if (isChoke) {
          this.sfx.submissionLock();
        } else {
          this.sfx.bodySlam();
          this.fx.slamDust(ep, move.id === "suplex_slam" ? 1.55 : 1.25);
        }
        this.hitstopTimer = move.hitstopSec;
        this.hitMarker = 0.28;
        this.hitKill = res.killed;
        this.camKick.kick(move.id === "suplex_slam" ? 1.05 : 0.85);
        this.trainBodyStat("strength", res.killed ? 20 : 14);
        this.trainBodyStat("toughness", 6);
        this.trainBodyStat("stamina", 4);
        if (res.killed) {
          this.meleeCallout = isChoke ? "TAP OUT!" : move.id === "suplex_slam" ? "SLAM KO!" : "TAKEDOWN KO!";
        } else {
          this.meleeCallout = move.label;
        }
        this.meleeCalloutTimer = 1.05;
        this.emitHud();
        return;
      }

      const res = bestEnemy.takeMeleeHit(dmg, scaledMove, nx, nz, stealthRear, hitPt);
      rig.combat.markHitConnected();
      this.sfx.meleeHit(move.heavy, res.blocked);
      this.hitstopTimer = res.blocked ? 0.025 : move.hitstopSec;
      this.hitMarker = 0.22;
      this.hitKill = res.killed;
      this.camKick.kick(move.heavy ? 0.72 : 0.38);
      this.trainBodyStat("strength", res.killed ? 15 : move.heavy ? 10 : 6.5);
      this.trainBodyStat("stamina", 2.0);
      if (res.killed && stealthRear) {
        this.trainBodyStat("stealth", 14);
      }
      if (res.blocked) {
        this.meleeCallout = "GUARDED";
        this.meleeCalloutTimer = 0.45;
      } else if (res.killed && stealthRear) {
        this.meleeCallout = "STEALTH KO";
        this.meleeCalloutTimer = 0.85;
      } else if (rig.combat.comboCount >= 2) {
        this.meleeCallout = `${rig.combat.comboCount}× ${move.label}`;
        this.meleeCalloutTimer = 0.85;
      }
      this.emitHud();
      return;
    }

    // 2. Open-world targets: Surveillance contract target/colleagues, Police Officers, and Pedestrians
    const probeX = p.x + fwdX * (move.range * 0.62);
    const probeY = p.y + 1.18;
    const probeZ = p.z + fwdZ * (move.range * 0.62);
    const hitPt = new THREE.Vector3(probeX, probeY, probeZ);

    if (this.mission?.id === -1) {
      const isWrestling =
        move.id === "takedown_double_leg" ||
        move.id === "suplex_slam" ||
        move.id === "submission_choke" ||
        move.id === "grapple_grab";
      const playOpenWorldFeedback = (groundPt: THREE.Vector3) => {
        if (move.id === "takedown_double_leg" || move.id === "suplex_slam") {
          this.sfx.bodySlam();
          this.fx.slamDust(new THREE.Vector3(groundPt.x, p.y, groundPt.z), 1.3);
          this.meleeCallout = move.label;
          this.meleeCalloutTimer = 0.9;
        } else if (move.id === "submission_choke") {
          this.sfx.submissionLock();
          this.meleeCallout = move.label;
          this.meleeCalloutTimer = 0.9;
        } else {
          this.sfx.meleeHit(move.heavy, false);
          this.fx.meleeImpact(hitPt, false, move.heavy);
        }
      };
      if (this.level?.contracts?.hitAtPoint(probeX, probeY, probeZ, isWrestling ? Math.round(dmg * 1.25) : dmg, true, p)) {
        rig.combat.markHitConnected();
        playOpenWorldFeedback(hitPt);
        this.hitstopTimer = move.hitstopSec;
        this.hitMarker = 0.24;
        this.camKick.kick(move.heavy ? 0.65 : 0.35);
        this.trainBodyStat("strength", move.heavy ? 11 : 7);
        this.emitHud();
        return;
      }
      if (this.level?.wanted?.hitAtPoint(probeX, probeY, probeZ, isWrestling ? Math.round(dmg * 1.25) : dmg)) {
        rig.combat.markHitConnected();
        playOpenWorldFeedback(hitPt);
        this.hitstopTimer = move.hitstopSec;
        this.hitMarker = 0.22;
        this.camKick.kick(move.heavy ? 0.65 : 0.35);
        this.trainBodyStat("strength", move.heavy ? 11 : 7);
        this.emitHud();
        return;
      }
      const ped = this.level?.pedestrians?.hitAtPoint(probeX, probeY, probeZ, isWrestling ? 1.15 : 0.95, dmg);
      if (ped) {
        rig.combat.markHitConnected();
        playOpenWorldFeedback(hitPt);
        this.hitstopTimer = move.hitstopSec;
        this.hitMarker = 0.22;
        this.hitKill = ped.dead;
        this.camKick.kick(move.heavy ? 0.65 : 0.35);
        this.trainBodyStat("strength", ped.dead ? 11 : 6);
        this.level?.wanted?.reportCrime("assault", p);
        this.emitHud();
        return;
      }
    }
  }

  /* ------------------------------------------------------------ */
  private onShot(muzzle: THREE.Vector3, kick: number) {
    const rig = this.rig;
    const w = WEAPONS[this.weaponIdx];
    const mods = this.getActiveWeaponMods(w.id);
    const isSuppressed = w.suppressed && mods.suppressed;
    const baseDir = rig.aimPoint.clone().sub(muzzle).normalize();
    // Sight wander is a real angular error, not just a cosmetic one: a heavy rifle held too long
    // at the shoulder, or held by a man with no wind left, genuinely misses.
    if (rig.aimSwayYaw !== 0 || rig.aimSwayPitch !== 0) {
      baseDir.applyAxisAngle(UP_AXIS, rig.aimSwayYaw);
      swayRightTmp.crossVectors(baseDir, UP_AXIS).normalize();
      baseDir.applyAxisAngle(swayRightTmp, rig.aimSwayPitch);
      baseDir.normalize();
    }
    const moving = clamp(rig.speed / 4, 0, 1.2);
    const rawSpread = lerp(w.baseSpread, w.adsSpread, this.adsBlend) + moving * 0.012 + (rig.grounded ? 0 : 0.02) + (this.crouchToggle ? -0.0015 : 0);
    const spread = Math.max(0.0003, rawSpread * this.stats.spreadMult * mods.spreadMult * this.woundSpreadMult());
    this.spread = spread;
    const r = () => (Math.random() - 0.5) * 2;
    const shotDamage = w.damage * this.stats.damageMult;
    const gunPos = rig.root.position;
    if (!isSuppressed && this.level?.pedestrians) {
      this.level.pedestrians.alertPanic(muzzle, 48);
    }
    if (!isSuppressed && this.mission?.id === -1 && this.level?.wanted) {
      this.level.wanted.reportCrime("gunfire", gunPos);
    }
    this.shotsFired++;

    const shotRight = new THREE.Vector3().crossVectors(baseDir, Math.abs(baseDir.y) > 0.98 ? new THREE.Vector3(1, 0, 0) : new THREE.Vector3(0, 1, 0)).normalize();
    const shotUp = new THREE.Vector3().crossVectors(shotRight, baseDir).normalize();

    // Every pellet becomes a real round: it flies at the weapon's muzzle velocity, drops under
    // gravity and only resolves its hit when it arrives, so distant targets need lead and hold-over.
    for (let p = 0; p < w.pellets; p++) {
      const rad = Math.sqrt(Math.random()) * spread;
      const theta = Math.random() * Math.PI * 2;
      const dir = baseDir
        .clone()
        .addScaledVector(shotRight, Math.cos(theta) * rad)
        .addScaledVector(shotUp, Math.sin(theta) * rad)
        .normalize();
      this.ballistics.fire({
        from: muzzle,
        dir,
        speed: w.muzzleVelocity,
        damage: shotDamage,
        drag: w.ballisticDrag,
        pierce: w.pierce,
        tracer: p === 0 && this.ballistics.active < 10,
        meta: { suppressed: isSuppressed },
        onHit: (hit) => this.onBulletImpact(hit, isSuppressed),
        onExit: (hit) => this.onBulletExit(hit),
        onRicochet: (hit, nd) => this.onBulletRicochet(hit, nd),
        onSegment: (from, to, round) => this.onBulletFlight(from, to, round),
      });
    }

    this.fx.muzzleFlash(this.camera, isSuppressed ? 0.24 : 1.0);
    this.sfx.shot(w.soundPitch, isSuppressed);
    // Weapon gunshot sound with wall occlusion & suppressed/unsuppressed attenuation
    const noiseR = (isSuppressed ? w.noiseRadius : w.noiseRadius * 3.4) * this.stats.shotNoiseMult;
    this.emitNoise(gunPos, noiseR, isSuppressed ? 0.62 : 1.22, "gunshot");
    // camera recoil
    const k = kick;
    this.camKick.kick(1.3 * k);
    const dp = (0.0032 + Math.random() * 0.0022) * k;
    this.camPitch += dp;
    this.camYaw += (Math.random() - 0.5) * 0.0035 * k;
    if (!this.showcase) {
      this.pitch = this.camPitch;
      this.yaw = this.camYaw;
    }
    this.shakeX.kick(r() * 0.9 * k);
    this.shakeY.kick(r() * 0.9 * k);
    this.camTrauma = Math.min(1, this.camTrauma + 0.11 * k);
  }

  /* ------------------------------------------------------------ */
  /*  Ballistics plumbing                                          */
  /* ------------------------------------------------------------ */

  private static surfaceOf(obj: THREE.Object3D | null | undefined): BulletSurface {
    if (!obj) return "dirt";
    if (obj.userData.fighter) return "flesh";
    if (obj.userData.glass || obj.userData.isGlass) return "glass";
    if (obj.userData.water) return "water";
    const kind = obj.userData.kind as string | undefined;
    if (kind === "metal" || kind === "wood" || kind === "concrete" || kind === "dirt") return kind;
    if (kind === "glass") return "glass";
    return "concrete";
  }

  /** Ray-cast one slice of a round's flight against world geometry and living targets. */
  private castBullet = (from: THREE.Vector3, to: THREE.Vector3, ignore: Set<THREE.Object3D>): BulletCastHit | null => {
    const dir = this.bulletDirTmp.copy(to).sub(from);
    const far = dir.length();
    if (far < 1e-5) return null;
    dir.divideScalar(far);
    this.raycaster.set(from, dir);
    this.raycaster.far = far;
    let targets: THREE.Object3D[];
    if (this.level?.spatialColliders) {
      const list = this.level.spatialColliders.queryRay(from, dir, far, this.rayScratch);
      for (let ei = 0; ei < this.enemyHits.length; ei++) list.push(this.enemyHits[ei]);
      targets = list;
    } else {
      targets = this.enemyHits.length ? [...this.enemyHits, ...(this.level?.colliders ?? [])] : (this.level?.colliders ?? []);
    }
    const hits = this.raycaster.intersectObjects(targets, false);
    for (let i = 0; i < hits.length; i++) {
      const h = hits[i];
      const obj = h.object;
      if (!obj.visible && !obj.userData.fighter) continue;
      if (ignore.has(obj)) continue;
      const n = h.face?.normal ? h.face.normal.clone().transformDirection(obj.matrixWorld) : new THREE.Vector3(0, 1, 0);
      return { point: h.point.clone(), normal: n, object: obj, surface: Game.surfaceOf(obj), distance: h.distance };
    }
    return null;
  };

  /** Free flight between frames: tracer trail, near-miss cracks, open-world entity tests. */
  private onBulletFlight(from: THREE.Vector3, to: THREE.Vector3, round: BulletRound): boolean {
    if (round.opts.tracer) this.fx.tracer(from, to, round.speed, round.speed > 600 ? 9 : 4.5);
    const seg = this.bulletDirTmp.copy(to).sub(from);
    const segLen = seg.length();
    if (segLen > 1e-4) {
      seg.divideScalar(segLen);
      // Supersonic crack: a round snapping past a hostile's head puts him on alert.
      if (!this.whizzed.has(round)) {
        for (const e of this.enemies) {
          if (e.isDead) continue;
          const ep = e.rig.root.position;
          const vx = ep.x - from.x;
          const vy = ep.y + 1.4 - from.y;
          const vz = ep.z - from.z;
          const proj = vx * seg.x + vy * seg.y + vz * seg.z;
          if (proj < 0 || proj > segLen) continue;
          const cx = from.x + seg.x * proj - ep.x;
          const cy = from.y + seg.y * proj - (ep.y + 1.4);
          const cz = from.z + seg.z * proj - ep.z;
          if (cx * cx + cy * cy + cz * cz <= 3.2 * 3.2) {
            this.whizzed.add(round);
            e.hearSound(this.rig.root.position, 120, 0.86, "impact");
            // pin him: rounds snapping past widen his cone and slow his cadence for a few seconds
            e.suppressed = Math.min(1, e.suppressed + 0.55);
            break;
          }
        }
      }
    }
    if (this.mission?.id === -1) return this.openWorldBulletSlice(from, to, round);
    return false;
  }

  /** Open-world only: point-sampled tests for police, peds, vehicles, props along the flight slice. */
  private openWorldBulletSlice(from: THREE.Vector3, to: THREE.Vector3, round: BulletRound): boolean {
    const dir = this.bulletDirTmp.copy(to).sub(from);
    const segLen = dir.length();
    if (segLen < 1e-4) return false;
    dir.divideScalar(segLen);
    const dmg = round.damage * Math.pow(round.energy, 1.55);
    const steps = Math.min(26, Math.max(3, Math.ceil(segLen / 1.1)));
    for (let si = 1; si <= steps; si++) {
      const d = (segLen * si) / steps;
      const px = from.x + dir.x * d;
      const py = from.y + dir.y * d;
      const pz = from.z + dir.z * d;
      const groundRef = this.level?.groundHeightAt(px, pz, py) ?? 0;
      const isHead = py >= groundRef + 1.42;
      const effDmg = isHead ? dmg * 1.85 : dmg;
      const point = this.bulletPointTmp.set(px, py, pz);
      if (this.level?.wanted?.hitAtPoint(px, py, pz, effDmg)) {
        this.impactFeedback(isHead ? 0.28 : 0.2, isHead, false);
        if (isHead) this.sfx.headshotPing();
        this.fx.bloodBurst(point, dir, 1.1);
        this.shotsHit++;
        if (isHead) this.headshots++;
        this.sfx.hit();
        round.alive = false;
        return true;
      }
      const quiet = round.opts.meta?.suppressed === true;
      if (this.level?.contracts?.hitAtPoint(px, py, pz, effDmg, quiet, this.rig.root.position)) {
        this.impactFeedback(isHead ? 0.28 : 0.22, isHead, false);
        if (isHead) this.sfx.headshotPing();
        this.shotsHit++;
        this.fx.bloodBurst(point, dir, 1.0);
        if (isHead) this.headshots++;
        round.alive = false;
        return true;
      }
      if (this.level?.pedestrians?.hitAtPoint(px, py, pz, 0.72, effDmg)) {
        this.impactFeedback(isHead ? 0.25 : 0.18, isHead, false);
        if (isHead) this.sfx.headshotPing();
        this.fx.bloodBurst(point, dir, 0.9);
        this.level.wanted?.reportCrime("assault", { x: px, z: pz });
        this.shotsHit++;
        round.alive = false;
        return true;
      }
      const evOut = this.level?.randomEvents?.hitAtPoint(px, py, pz, dmg);
      if (evOut) {
        awardDrivingCredits(evOut.reward);
        this.activityToast = {
          title: evOut.title,
          subtitle: `${evOut.detail} · +${evOut.reward} Cr`,
          accent: "#38bdf8",
        };
        this.activityToastTimer = 4.0;
        this.impactFeedback(0.22, false, false);
        round.alive = false;
        return true;
      }
      const hyd = this.level?.openWorld?.props.hitHydrantAtPoint(px, py, pz, performance.now() * 0.001);
      if (hyd) {
        this.sfx.splash();
        this.fx.hydrantSpray(new THREE.Vector3(hyd.x, hyd.y, hyd.z));
        round.alive = false;
        return true;
      }
    }
    // exact ray-cylinder test for the open-world red explosive barrels
    if (this.level?.collectibles) {
      const barrelHit = this.level.collectibles.hitExplosiveAlongRay(from, dir, segLen, dmg);
      if (barrelHit) {
        if (barrelHit.exploded) this.detonateAt(barrelHit.point, 9.5);
        else {
          this.fx.impact(barrelHit.point, dir.clone().negate(), "metal");
          this.sfx.ping();
          this.impactFeedback(0.18, false, false);
        }
        round.alive = false;
        return true;
      }
    }
    const vehBulletDmg = Math.max(1.2, dmg * 0.11);
    const vehHit = this.level?.vehicles?.hitVehicleAlongRay(from, dir, segLen, vehBulletDmg, null);
    if (vehHit) {
      if (vehHit.hitGlass) {
        this.fx.glassBurst(vehHit.point);
        this.sfx.glassShatter();
      } else {
        this.fx.impact(vehHit.point, vehHit.normal, "metal");
        this.sfx.ping();
      }
      round.alive = false;
      return true;
    }
    return false;
  }

  /** A round arrived: resolve damage, wounds and surface effects at the impact point. */
  private onBulletImpact(hit: BulletHit, suppressed: boolean) {
    const obj = hit.object;
    const point = hit.point;
    const n = hit.normal;
    const dmg = hit.damage;
    this.emitNoise(point, 6.5, 0.78, "impact");
    if (!obj) {
      this.fx.impact(point, n, "dirt");
      return;
    }
    const fighter = obj.userData.fighter as Fighter | undefined;
    if (fighter instanceof Enemy && !fighter.isDead) {
      const ep = fighter.rig.root.position;
      const hdx = point.x - ep.x;
      const hdz = point.z - ep.z;
      const isHeadshot = point.y >= ep.y + 1.44 && hdx * hdx + hdz * hdz <= 0.24 * 0.24;
      const isLimb = !isHeadshot && point.y < ep.y + 0.78;
      const zoneMult = isHeadshot ? 2.0 : isLimb ? 0.72 : 1.0;
      fighter.takeDamage(dmg * zoneMult, suppressed, point);
      const sev = clamp((isHeadshot ? 1.5 : 0.7) + hit.energy * 0.5, 0.4, 1.6);
      fighter.rig.addWound(point, n, sev);
      // leg hits make him hobble; arm hits ruin his aim for a while
      if (isLimb && point.y < ep.y + 0.62) {
        fighter.rig.legWound = Math.min(1, fighter.rig.legWound + 0.55);
        fighter.rig.woundSlow = Math.min(fighter.rig.woundSlow, 0.74);
        fighter.rig.bleedLevel = Math.min(1, fighter.rig.bleedLevel + 0.25);
      }
      this.fx.bloodBurst(point, hit.dir, isHeadshot ? 1.5 : hit.energy > 0.6 ? 1.0 : 0.7);
      const killedNow = fighter.isDead;
      this.impactFeedback(killedNow ? 0.34 : isHeadshot ? 0.28 : 0.2, isHeadshot, killedNow);
      if (isHeadshot) this.sfx.headshotPing();
      this.shotsHit++;
      if (isHeadshot) this.headshots++;
      this.trainBodyStat("marksmanship", isHeadshot ? 8.5 : 3.2);
      this.sfx.hit();
      return;
    }
    if (obj.userData.explosiveBarrel) {
      const eb = obj.userData.explosiveBarrel as { hp: number; exploded: boolean; vis: THREE.Object3D; col: THREE.Object3D };
      if (!eb.exploded) {
        eb.hp -= dmg;
        this.fx.impact(point, n, "metal");
        this.sfx.ping();
        this.impactFeedback(0.2, false, false);
        if (eb.hp <= 0) {
          eb.exploded = true;
          eb.vis.visible = false;
          eb.col.visible = false;
          this.level?.spatialColliders?.remove(eb.col);
          const blastPos = new THREE.Vector3();
          eb.col.getWorldPosition(blastPos);
          this.detonateAt(blastPos, 9.5);
        }
      }
      return;
    }
    if (obj.userData.destroyable) {
      this.damageDestroyable(obj, point, n, dmg);
      return;
    }
    const kind = (obj.userData.kind as SurfaceKind) ?? "dirt";
    this.fx.impact(point, n, kind);
    if (kind === "metal" && hit.speed > 120) this.sfx.ping();
    if (obj.userData.target) {
      this.world.hitTarget(obj, 7);
      this.impactFeedback(0.18, false, false);
    }
  }

  /** Round punched through something: exit-side dust/fragments. */
  private onBulletExit(hit: BulletHit) {
    if (hit.surface === "flesh") {
      this.fx.bloodBurst(hit.point, hit.dir, 0.8);
      return;
    }
    if (hit.surface === "glass") {
      this.fx.glassBurst(hit.point);
      this.sfx.glassShatter();
      return;
    }
    const kind = hit.surface === "wood" ? "wood" : hit.surface === "metal" ? "metal" : "concrete";
    this.fx.impact(hit.point, hit.dir.clone().negate(), kind);
  }

  private onBulletRicochet(hit: BulletHit, nd: THREE.Vector3) {
    this.fx.impact(hit.point, hit.normal, "metal");
    this.sfx.ricochet(hit.point);
    this.emitNoise(hit.point, 9, 0.5, "impact");
    void nd;
  }

  private impactFeedback(marker: number, crit: boolean, kill: boolean) {
    this.hitMarker = Math.max(this.hitMarker, marker);
    this.hitCrit = crit;
    this.hitKill = this.hitKill || kill;
  }

  private damageDestroyable(mesh: THREE.Object3D, point: THREE.Vector3, n: THREE.Vector3, dmg = 34) {
    if (this.mission?.id === -1 && !this.destroyableHp.has(mesh)) {
      this.fx.impact(point, n, "metal");
      return;
    }
    let hp = this.destroyableHp.get(mesh) ?? 100;
    if (!mesh.visible || hp <= 0) return;
    hp -= dmg;
    if (hp <= 0) {
      this.destroyableHp.set(mesh, 0);
      (mesh as THREE.Mesh).visible = false;
      this.level?.spatialColliders?.remove(mesh);
      this.destroyed++;
      this.sfx.thud(point);
      this.emitNoise(point, 18, 0.84, "shatter");
      this.fx.explosion(point, 0.72);
      this.joltPhysics?.spawnDebrisBurst(point, 14, 0x6b5c49, 1.0, 1.25);
      this.joltPhysics?.applyExplosionBlast(point, 8, 12);
      this.fx.tracer(point.clone().addScaledVector(n, -1.5), point.clone().add(new THREE.Vector3(0, 2, 0)));
      this.updateObjectives();
      const mDef = this.activeContract?.def ?? this.mission;
      if (!this.objectiveDialoguePlayed && mDef?.onObjective) {
        const allNonExtract = this.objectives.filter((o) => o.id !== "extract" && o.id !== "travel").every((o) => o.done);
        if (allNonExtract) {
          this.objectiveDialoguePlayed = true;
          this.queueDialogue(mDef.onObjective);
        }
      }
      this.emitHud();
    } else {
      this.destroyableHp.set(mesh, hp);
      this.fx.impact(point, n, "metal");
      this.hitMarker = 0.15;
    }
  }

  private renderFrame(_rawDt: number) {
    if (this.contextLost) return;
    if (this.composer && this.perfTier < 2) {
      this.composer.render();
    } else {
      if (this.renderer.toneMapping !== THREE.ACESFilmicToneMapping) {
        this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
      }
      this.renderer.render(this.scene, this.camera);
    }
    westgateEngine.endFrame(this.renderer);
  }

  private updateGuardFlashlights() {
    if (this.guardFlashlights.length === 0 || !this.rig) return;
    const p = this.rig.root.position;
    const active = this.enemies
      .filter((e) => !e.isDead)
      .map((e) => ({ e, d2: e.rig.root.position.distanceToSquared(p) }))
      .sort((a, b) => a.d2 - b.d2);
    for (let i = 0; i < this.guardFlashlights.length; i++) {
      const sl = this.guardFlashlights[i];
      const pick = active[i];
      if (pick && pick.d2 < 2400 && pick.e.getFlashlightWorld(this.tmpFlashOrigin, this.tmpFlashTarget)) {
        sl.visible = true;
        sl.position.copy(this.tmpFlashOrigin);
        sl.target.position.copy(this.tmpFlashTarget);
        sl.target.updateMatrixWorld();
      } else {
        sl.visible = false;
      }
    }
  }

  /* ------------------------------------------------------------ */
  private frame(rawDt: number) {
    if (this.phase === "loading") return;
    westgateEngine.beginFrame(rawDt, this.renderer);
    const rig = this.rig;
    if (this.hitstopTimer > 0) {
      this.hitstopTimer = Math.max(0, this.hitstopTimer - rawDt);
    }
    if (this.meleeCalloutTimer > 0) {
      this.meleeCalloutTimer = Math.max(0, this.meleeCalloutTimer - rawDt);
      if (this.meleeCalloutTimer <= 0) this.meleeCallout = null;
    }
    if (this.takedownCooldown > 0) {
      this.takedownCooldown = Math.max(0, this.takedownCooldown - rawDt);
    }
    const dt = rawDt * this.timeScale * (this.hitstopTimer > 0 ? 0.08 : 1);

    // ---- HUD
    this.fpsAcc += rawDt;
    this.fpsN++;
    this.hudT += rawDt;
    if (this.hudT > 0.1) {
      this.fps = this.fpsN / this.fpsAcc;
      this.fpsAcc = 0;
      this.fpsN = 0;
      this.hudT = 0;
      this.emitHud();
    }

    // ---- dialogue timing + nearby pedestrian voice captions
    if (this.hornCd > 0) this.hornCd = Math.max(0, this.hornCd - rawDt);
    if (this.dialogue) {
      this.dialogueT -= rawDt;
      if (this.dialogueT <= 0) this.nextDialogue();
    } else {
      const spoken = this.level?.pedestrians?.voices.lastSpoken;
      if (spoken && spoken.at > this.lastShownPedVoiceAt) {
        this.lastShownPedVoiceAt = spoken.at;
        this.dialogue = { speaker: spoken.speaker, text: spoken.text, dur: 3.2 };
        this.dialogueT = 3.2;
        this.emitHud();
      }
    }

    // ---- practice auto-respawn
    if (this.practiceRespawnT > 0) {
      this.practiceRespawnT -= rawDt;
      if (this.practiceRespawnT <= 0) this.respawn();
    }

    // ---- menu hangar: showcase soldier standing on tactical dais
    if (this.menuHangar && rig) {
      if (!this.mouseL && !this.mouseR) this.menuYaw += rawDt * (this.menuWeaponFocus ? 0.06 : 0.12);
      this.menuFocusLerp = damp(this.menuFocusLerp, this.menuWeaponFocus ? 1 : 0, 8, rawDt);
      rig.input.ads = true;
      rig.aimYaw = this.menuYaw;
      rig.aimPitch = 0.02;
      rig.aimPoint.set(Math.sin(this.menuYaw) * 10, 1.32, Math.cos(this.menuYaw) * 10);
      rig.update(dt, 0.1);
      // Offset lookAt left so the soldier stands crisply in the right half of the viewport
      this.camera.fov = lerp(38, 30, this.menuFocusLerp);
      this.camera.updateProjectionMatrix();
      this.camera.position.set(
        lerp(-0.72, -0.45, this.menuFocusLerp),
        lerp(1.34, 1.38, this.menuFocusLerp),
        lerp(3.15, 1.72, this.menuFocusLerp),
      );
      this.camera.lookAt(
        lerp(-0.54, -0.24, this.menuFocusLerp),
        lerp(1.04, 1.24, this.menuFocusLerp),
        lerp(0, 0.18, this.menuFocusLerp),
      );
      this.fx.update(dt);
      this.renderFrame(rawDt);
      return;
    }

    // ---- showcase: orbit camera only
    if (this.showcase) {
      this.updateCamera(rawDt, dt);
      this.world.update(dt, rig.root.position);
      this.fx.update(dt);
      this.renderFrame(rawDt);
      return;
    }

    // ---- paused / dead / complete: render once per state change so pause menu stays snappy
    if (this.paused) {
      if (!this.pausedRendered) {
        this.pausedRendered = true;
        this.renderFrame(rawDt);
      }
      return;
    }
    this.pausedRendered = false;

    if (!rig) {
      this.renderFrame(rawDt);
      return;
    }
    const dead = rig.dead;

    // Continuous 360-degree edge-turn fallback when pointer lock is unavailable
    if (!this.locked && this.isActiveGameplay() && Math.abs(this.mouseEdgeTurn) > 0.01) {
      if (this.level?.vehicles?.activeVehicle) {
        const vehSens = this.freeCamera.sensitivity;
        if (this.vehCam.preset === "hood" || this.vehCam.preset === "bumper") {
          this.freeYaw = clamp(this.freeYaw + this.mouseEdgeTurn * 1.8 * vehSens * rawDt, -1.25, 1.25);
        } else {
          this.camYaw += this.mouseEdgeTurn * 2.4 * this.aimSensitivity * vehSens * rawDt;
          if (!this.showcase) this.yaw = this.camYaw;
        }
        this.freeIdle = 0;
      } else {
        this.camYaw += this.mouseEdgeTurn * 2.4 * this.aimSensitivity * rawDt;
        if (!this.showcase) this.yaw = this.camYaw;
      }
    }
    this.updateCarReflection(rawDt);
    const vehicles = this.level?.vehicles;
    const gripScale = this.level?.getWeatherGrip?.() ?? 1.0;
    const weatherDarkness = this.level?.weather
      ? Math.max(this.level.weather.rain * 0.55, this.level.weather.snow * 0.45)
      : 0;
    const todDarkness = this.level?.getTimeOfDayDarkness?.() ?? 0;
    const darkness = Math.min(1, Math.max(weatherDarkness, todDarkness));
    if (this.activityToastTimer > 0) {
      this.activityToastTimer = Math.max(0, this.activityToastTimer - rawDt);
      if (this.activityToastTimer === 0) this.activityToast = null;
    }
    if (this.statUpToastTimer > 0) {
      this.statUpToastTimer = Math.max(0, this.statUpToastTimer - rawDt);
      if (this.statUpToastTimer === 0) this.statUpToast = null;
    }
    if (this.bodyStatsDirty) {
      this.bodyStatsSaveTimer += rawDt;
      if (this.bodyStatsSaveTimer >= 5.0) {
        this.bodyStatsSaveTimer = 0;
        this.bodyStatsDirty = false;
        saveBodyStats(this.bodyStats);
      }
    }
    this.updateMissionCall(rawDt);
    this.updateCinematic(rawDt);
    if (this.crashAudioCd > 0) this.crashAudioCd = Math.max(0, this.crashAudioCd - rawDt);
    if (this.driveByCd > 0) this.driveByCd = Math.max(0, this.driveByCd - rawDt);
    if (this.phase === "ready") {
      this.missionElapsedSec += rawDt;
      if (this.spawnGraceT > 0) this.spawnGraceT = Math.max(0, this.spawnGraceT - rawDt);
      const k = this.keys;
      const activeVeh = vehicles?.activeVehicle ?? null;
      const activeAir = this.level?.aircraft?.activeAircraft ?? null;
      const activeBoat = this.level?.boats?.activeBoat ?? null;

      if (this.mountAnim) {
        /* ---- getting in / out: the body animation owns the player, controls are locked ---- */
        this.updateVehicleMount(dt, gripScale, darkness);
        this.updateCamera(rawDt, dt);
      } else if (activeAir && !dead) {
        /* ---- flying helicopter or fixed-wing airplane ---- */
        this.level!.aircraft!.update(dt, {
          throttle: (k.has("KeyW") ? 1 : 0) - (k.has("KeyS") ? 1 : 0),
          roll: (k.has("KeyD") ? 1 : 0) - (k.has("KeyA") ? 1 : 0),
          yaw: (k.has("KeyQ") ? 1 : 0) - (k.has("KeyE") ? 1 : 0),
          climb: (k.has("Space") ? 1 : 0) - (k.has("ShiftLeft") ? 1 : 0),
        });
        this.vehAudio.updateAircraft(true, activeAir.kind, activeAir.rotorPower, activeAir.speed);
        this.vehAudio.updateTireSlip(0, false, false);
        vehicles?.update(dt, { throttle: 0, steer: 0, handbrake: false }, activeAir.pos, gripScale, this.camera, darkness);
        this.level?.boats?.update(dt, { throttle: 0, steer: 0 });
        this.vehAudio.updateBoat(false, 0, 0);
        rig.setVisible(false);
        rig.root.position.copy(activeAir.pos);
        rig.groundY = activeAir.pos.y;
        this.nearbyVehicleName = null;
        this.nearbyHomeStation = null;
        if (this.mission?.id === -1) {
          this.updateOpenWorldInteractions(dt, activeAir.pos, activeAir.speed, true);
        }
        this.updateCamera(rawDt, dt);
        this.level?.updateWeatherFx?.(dt, this.camera.position, this.camera, activeAir.speed);
      } else if (activeBoat && !dead) {
        /* ---- piloting speedboat ---- */
        const throttle = (k.has("KeyW") ? 1 : 0) - (k.has("KeyS") ? 1 : 0);
        const steer = (k.has("KeyA") ? 1 : 0) - (k.has("KeyD") ? 1 : 0);
        this.level!.boats!.update(dt, { throttle, steer });
        this.vehAudio.updateBoat(true, activeBoat.speed, throttle);
        this.vehAudio.updateAircraft(false, "helicopter", 0, 0);
        this.vehAudio.updateTireSlip(0, false, false);
        if (Math.abs(activeBoat.speed) > 2.2) {
          this.fx.boatWake(activeBoat.pos, activeBoat.yaw, activeBoat.speed);
        }
        vehicles?.update(dt, { throttle: 0, steer: 0, handbrake: false }, activeBoat.pos, gripScale, this.camera, darkness);
        this.level?.aircraft?.update(dt, { throttle: 0, roll: 0, yaw: 0, climb: 0 });
        rig.setVisible(false);
        rig.root.position.copy(activeBoat.pos);
        rig.groundY = activeBoat.pos.y;
        this.nearbyVehicleName = null;
        this.nearbyHomeStation = null;
        if (this.mission?.id === -1) {
          this.updateOpenWorldInteractions(dt, activeBoat.pos, activeBoat.speed, true);
        }
        if ((this.mouseL || this.uiHeld.fire) && !this.mapOpen && !this.phoneOpen && !this.weaponWheelOpen) {
          this.fireDriveByShot(activeBoat.pos);
        }
        this.updateCamera(rawDt, dt);
        this.level?.updateWeatherFx?.(dt, this.camera.position, this.camera, activeBoat.speed);
      } else if (activeVeh && !dead) {
        /* ---- driving vehicle ---- */
        const throttle = (k.has("KeyW") ? 1 : 0) - (k.has("KeyS") ? 1 : 0);
        const steer = (k.has("KeyA") ? 1 : 0) - (k.has("KeyD") ? 1 : 0);
        const handbrake = k.has("Space");
        vehicles!.update(dt, { throttle, steer, handbrake }, activeVeh.pos, gripScale, this.camera, darkness);
        const w = this.level?.weather;
        this.vehAudio.updateTireSlip(vehicles!.activeDriftSlip, (w?.snowCover ?? 0) > 0.25, (w?.wet ?? 0) > 0.25);
        this.level?.aircraft?.update(dt, { throttle: 0, roll: 0, yaw: 0, climb: 0 });
        this.vehAudio.updateAircraft(false, "helicopter", 0, 0);
        this.level?.boats?.update(dt, { throttle: 0, steer: 0 });
        this.vehAudio.updateBoat(false, 0, 0);
        const ramExp = this.level?.collectibles?.checkVehicleRamExplosives(activeVeh.pos, activeVeh.speed);
        if (ramExp) this.detonateAt(ramExp, 9.5);
        if ((this.mouseL || this.uiHeld.fire) && !this.mapOpen && !this.phoneOpen && !this.weaponWheelOpen) {
          this.fireDriveByShot(activeVeh.pos);
        }
        if (vehicles!.lastImpact > 0.15) {
          if (this.crashAudioCd <= 0) {
            this.vehAudio.crash(vehicles!.lastImpact);
            this.crashAudioCd = 0.24;
          }
          const shake = vehicles!.lastImpact * 0.55;
          this.shakeX.kick((Math.random() - 0.5) * shake);
          this.shakeY.kick((Math.random() - 0.5) * shake);
          this.fx.impact(vehicles!.lastCrashPos, vehicles!.lastCrashNormal, vehicles!.lastCrashKind);
        }
        if (vehicles!.lastLanding > 0.1) {
          this.sfx.thud();
          if (vehicles!.lastLandingBottomOut) {
            this.vehAudio.crash(vehicles!.lastLanding * 0.52);
            this.fx.impact(
              vehicles!.lastLandingPos.clone().add(new THREE.Vector3(0, 0.12, 0)),
              new THREE.Vector3(0, 1, 0),
              "metal",
            );
          }
          this.shakeY.kick(-vehicles!.lastLanding * 0.45);
        }
        const pst = activeVeh.physState;
        const rTire = pst.spec.tireRadius;
        const drivenSpeed =
          pst.spec.drivetrain === "FWD"
            ? 0.5 * (pst.wheelOmega[0] + pst.wheelOmega[1]) * rTire
            : pst.spec.drivetrain === "RWD"
              ? 0.5 * (pst.wheelOmega[2] + pst.wheelOmega[3]) * rTire
              : 0.25 * (pst.wheelOmega[0] + pst.wheelOmega[1] + pst.wheelOmega[2] + pst.wheelOmega[3]) * rTire;
        const engThrottle = throttle > 0 ? throttle : activeVeh.speed < -0.5 && throttle < 0 ? 0.55 : 0;
        const engBrake = handbrake ? 1 : throttle < 0 && activeVeh.speed > 0.5 ? -throttle : 0;
        this.engineHud = this.vehAudio.engine(
          Math.abs(drivenSpeed) > Math.abs(activeVeh.speed) ? drivenSpeed : activeVeh.speed,
          engThrottle,
          engBrake,
        );
        const signalLit = vehicles!.isSignalLit();
        this.vehAudio.setSignal(vehicles!.signal, signalLit);
        const signalKey = `${vehicles!.signal ?? "none"}:${signalLit ? 1 : 0}`;
        if (signalKey !== this.lastSignalKey) {
          this.lastSignalKey = signalKey;
          this.emitHud();
        }
        if (this.seatAnchors) {
          // the player stays in the driver's seat instead of vanishing — hands on the wheel
          this.posePlayerSeated(dt, activeVeh.steerAngle, throttle);
        } else {
          rig.setVisible(false);
          rig.root.position.copy(activeVeh.pos);
          rig.groundY = activeVeh.pos.y;
        }
        this.nearbyVehicleName = null;
        this.nearbyHomeStation = null;

        // Earn driving credits every 500 m explored in Westgate Bay
        if (this.mission?.id === -1 && Math.abs(activeVeh.speed) > 2) {
          this.driveDistAcc += Math.abs(activeVeh.speed) * dt;
          if (this.driveDistAcc >= 500) {
            this.driveDistAcc -= 500;
            awardDrivingCredits(35);
          }
        }

        // Westgate Bay Speed Traps, Stunt Jumps, Street Races, Mod Garages, Wanted & Random Events
        if (this.mission?.id === -1 && this.level?.activities) {
          const hit = this.level.activities.update(dt, activeVeh.pos, activeVeh.speed, true);
          if (hit) {
            awardDrivingCredits(hit.reward);
            this.vehAudio.radarChime(hit.beatTarget);
            this.activityToast = {
              title: `${hit.trap.name} · ${hit.kmh} km/h`,
              subtitle: hit.beatTarget
                ? `TARGET ${hit.trap.targetKmh} KM/H CLEARED${hit.isRecord ? " · NEW RECORD" : ""} · +${hit.reward} Cr`
                : `Target ${hit.trap.targetKmh} km/h · +${hit.reward} Cr`,
              accent: hit.beatTarget ? "#fbbf24" : "#22d3ee",
            };
            this.activityToastTimer = 4.0;
          }
          const stunt = this.level.activities.updateStunts(dt, activeVeh.pos, !!activeVeh.airborne, true);
          if (stunt) {
            awardDrivingCredits(stunt.reward);
            this.vehAudio.radarChime(true);
            this.activityToast = {
              title: `STUNT JUMP · ${stunt.def.name}`,
              subtitle: `${stunt.distMeters}m Air Distance · ${stunt.peakHeight}m Peak · +${stunt.reward} Cr`,
              accent: "#38bdf8",
            };
            this.activityToastTimer = 4.2;
          }
          const raceFin = this.level.activities.updateRace(dt, activeVeh.pos);
          if (raceFin) {
            awardDrivingCredits(raceFin.reward);
            this.vehAudio.radarChime(raceFin.place === 1);
            this.activityToast = {
              title: `RACE FINISHED · P${raceFin.place}`,
              subtitle: `${raceFin.raceName} (${raceFin.elapsed}s) · +${raceFin.reward} Cr`,
              accent: raceFin.place === 1 ? "#fbbf24" : "#34d399",
            };
            this.activityToastTimer = 5.0;
          }
          this.checkDistrictDiscovery(activeVeh.pos);
          this.handleContractSpotProximity(activeVeh.pos, dt);
          this.updateOpenWorldInteractions(dt, activeVeh.pos, activeVeh.speed, true);
        }

        this.freeIdle += rawDt;
        if (this.freeCamera.autoCenter && this.vehCam.preset !== "free" && this.freeIdle > 2.5 && Math.abs(activeVeh.speed) > 2.5) {
          const ease = 1 - Math.exp(-2.2 * rawDt);
          const yawDiff = Math.atan2(Math.sin(activeVeh.yaw - this.camYaw), Math.cos(activeVeh.yaw - this.camYaw));
          this.camYaw += yawDiff * ease;
          this.camPitch = lerp(this.camPitch, 0.16, ease);
          if (!this.showcase) this.yaw = this.camYaw;
        }

        this.updateCamera(rawDt, dt);
        this.level?.updateWeatherFx?.(
          dt,
          this.camera.position,
          this.camera,
          activeVeh.speed,
          activeVeh.pos,
          activeVeh.yaw,
          activeVeh.width,
          activeVeh.length,
          vehicles?.activeWheelSlip ?? 0,
          vehicles?.activeSurfaceKind ?? "asphalt",
        );
        this.vehNoiseCd -= dt;
        const speedKmh = Math.abs(activeVeh.speed) * 3.6;
        if (speedKmh > 25 && this.vehNoiseCd <= 0) {
          this.vehNoiseCd = 0.45;
          this.emitNoise(activeVeh.pos, 18 + speedKmh * 0.25, 0.66, "vehicle");
        }
      } else {
        /* ---- on-foot input -> rig ---- */
        rig.setVisible(true);
        const inIntroCine = this.cinematicState?.kind === "intro";
        const f = inIntroCine ? 0 : (k.has("KeyW") ? 1 : 0) - (k.has("KeyS") ? 1 : 0);
        const s = inIntroCine ? 0 : (k.has("KeyD") ? 1 : 0) - (k.has("KeyA") ? 1 : 0);
        const ay = this.camYaw;
        const fwd = new THREE.Vector3(Math.sin(ay), 0, Math.cos(ay));
        const rgt = new THREE.Vector3(-Math.cos(ay), 0, Math.sin(ay));
        const mv = fwd.multiplyScalar(f).addScaledVector(rgt, s);
        if (mv.lengthSq() > 1) mv.normalize();
        rig.input.move.copy(mv);
        rig.input.sprint = !inIntroCine && (k.has("ShiftLeft") || k.has("ShiftRight") || this.uiHeld.sprint);
        rig.input.crouch = this.crouchToggle;
        const canCombatInput = !inIntroCine && !this.binocularsOpen && !this.weaponWheelOpen && !this.mapOpen && !this.phoneOpen && !this.fightPitBookieOpen;
        rig.input.ads = canCombatInput && !this.holstered && (this.mouseR || this.uiHeld.ads);
        rig.setCombatBlock(canCombatInput && this.holstered && (this.mouseR || this.uiHeld.ads));
        rig.input.lean =
          inIntroCine || this.holstered ? 0 : (k.has("KeyQ") ? 1 : 0) - (k.has("KeyE") ? 1 : 0);
        rig.aimYaw = this.yaw;
        rig.aimPitch = this.pitch;
        // carry weight: heavy guns and heavy ammo load actually slow him down and steady/shaky his hold
        const loadKg = this.weaponLoadKg();
        rig.equipMass = loadKg;
        rig.staminaFatigue = clamp(1 - this.stamina / Math.max(1, this.maxStamina), 0, 1) ** 1.4;

        /* ---- character ---- */
        const garageCols = this.level?.apartments?.getGarageCarColliders(this.activeGarageId) ?? [];
        const allVehCols: VehicleBoxCollider[] = vehicles
          ? [...vehicles.vehicles, ...garageCols]
          : [...garageCols];

        let gy = this.level!.groundHeightAt(rig.root.position.x, rig.root.position.z, rig.root.position.y);
        const roofY = vehicleRoofHeightAt(rig.root.position, allVehCols);
        if (roofY > gy) gy = roofY;

        // Ocean swimming buoyancy when wading past -0.35m water depth
        const wasSwimming = this.swimming;
        if (this.mission?.id === -1 && gy < -0.35) {
          this.swimming = true;
          gy = -0.35;
          if (!wasSwimming) {
            this.fx.waterSplash(new THREE.Vector3(rig.root.position.x, 0.0, rig.root.position.z), 0.72);
            this.sfx.step(0, "water");
          }
          if (this.binocularsOpen) this.binocularsOpen = false;
        } else {
          this.swimming = false;
        }
        rig.sprintAllowed = !this.staminaExhausted;
        rig.sprintSpeedMult = this.swimming ? this.stats.swimSpeedMult : this.stats.sprintSpeedMult;

        const preMoveX = rig.root.position.x;
        const preMoveZ = rig.root.position.z;
        rig.update(dt, gy);
        const vaulted = tryVaultObstacle(rig, this.level!.spatial ?? this.level!.aabbs, dt);
        if (vaulted) {
          this.consumeStamina(10 * dt * 6, 0.35);
          this.trainBodyStat("agility", 12 * dt);
        }

        // Stamina drain / recovery & organic physical conditioning XP
        if (!rig.dead && this.phase === "ready") {
          const moving = rig.input.move.lengthSq() > 0.04;
          if (this.swimming && moving) {
            const swimRate = rig.isSprinting ? 14.5 : 6.2;
            this.consumeStamina(swimRate * this.stats.swimDrainMult * dt, 0.55);
            this.trainBodyStat("lung", (rig.isSprinting ? 4.4 : 2.8) * dt);
            this.trainBodyStat("stamina", 2.0 * dt);
          } else if (rig.isSprinting && moving) {
            this.consumeStamina(13.5 * this.loadStaminaMult() * dt, 0.65);
            this.trainBodyStat("speed", 2.4 * dt);
            this.trainBodyStat("stamina", 2.6 * dt);
          } else {
            if (this.staminaRegenDelay > 0) {
              this.staminaRegenDelay = Math.max(0, this.staminaRegenDelay - dt);
            } else {
              const regenRate = (moving ? 14.5 : 23.0) * this.stats.staminaRegenMult;
              this.stamina = Math.min(this.maxStamina, this.stamina + regenRate * dt);
              if (this.staminaExhausted && this.stamina >= this.maxStamina * 0.25) {
                this.staminaExhausted = false;
                rig.sprintAllowed = true;
              }
            }
          }
          if (rig.input.crouch && moving) {
            let nearHostile = false;
            const px = rig.root.position.x;
            const pz = rig.root.position.z;
            for (let i = 0; i < this.enemies.length; i++) {
              const e = this.enemies[i];
              if (e.isDead) continue;
              const dx = e.rig.root.position.x - px;
              const dz = e.rig.root.position.z - pz;
              if (dx * dx + dz * dz < 28 * 28) {
                nearHostile = true;
                break;
              }
            }
            this.trainBodyStat("stealth", (nearHostile ? 3.4 : 1.0) * dt);
          }
        }

        const onHitByCar = (v: VehicleBoxCollider, nx: number, nz: number, impactSpd: number) => {
          const knock = Math.min(11, impactSpd * 0.72);
          rig.vel.x = nx * knock;
          rig.vel.z = nz * knock;
          rig.vy = Math.max(rig.vy, 2.5);
          rig.grounded = false;
          if ("speed" in v && typeof v.speed === "number") v.speed *= 0.25;
          if ("vx" in v && typeof v.vx === "number") v.vx *= 0.25;
          if ("vz" in v && typeof v.vz === "number") v.vz *= 0.25;
          if (this.crashAudioCd <= 0) {
            this.vehAudio.crash(clamp(impactSpd / 14, 0.2, 0.9));
            this.crashAudioCd = 0.35;
          }
          if (impactSpd > 6.5) {
            this.damage(Math.round(clamp(impactSpd * 1.4, 5, 22)), 0);
          }
        };

        let collided = false;
        for (let pass = 0; pass < 2; pass++) {
          if (allVehCols.length > 0) resolveCircleVehicles(rig.root.position, 0.44, allVehCols, rig.vel, onHitByCar);
          this.level?.pedestrians?.resolvePlayerFootCollision(rig.root.position, 0.42);
          const preX = rig.root.position.x;
          const preZ = rig.root.position.z;
          resolveCircleAABBs(rig.root.position, 0.42, this.level!.spatial ?? this.level!.aabbs, rig.stepHeight);
          const dxA = rig.root.position.x - preX;
          const dzA = rig.root.position.z - preZ;
          const dLen = Math.hypot(dxA, dzA);
          if (dLen > 1e-4) {
            collided = true;
            const nxA = dxA / dLen;
            const nzA = dzA / dLen;
            const vnA = rig.vel.x * nxA + rig.vel.z * nzA;
            if (vnA < 0) {
              rig.vel.x -= nxA * vnA;
              rig.vel.z -= nzA * vnA;
            }
          }
        }
        if (rig.grounded && (collided || Math.hypot(rig.root.position.x - preMoveX, rig.root.position.z - preMoveZ) > 0.001)) {
          let gyAfter = this.level!.groundHeightAt(rig.root.position.x, rig.root.position.z, rig.root.position.y);
          const roofAfter = vehicleRoofHeightAt(rig.root.position, allVehCols);
          if (roofAfter > gyAfter) gyAfter = roofAfter;
          if (this.swimming && gyAfter < -0.35) gyAfter = -0.35;
          if (Math.abs(gyAfter - gy) > 0.002 && Math.abs(gyAfter - rig.root.position.y) <= rig.stepHeight + 0.05) {
            rig.root.position.y = Math.abs(gyAfter - rig.root.position.y) <= 0.14
              ? gyAfter
              : damp(rig.root.position.y, gyAfter, 30, dt);
            rig.groundY = rig.root.position.y;
          }
        }

        if (this.parachuting) {
          if (rig.grounded || rig.root.position.y <= gy + 0.35) {
            this.setParachuteActive(false);
          } else {
            rig.vy = Math.max(rig.vy, -4.4);
            rig.vel.x = mv.x * 11.5;
            rig.vel.z = mv.z * 11.5;
          }
        }

        /* ---- ambient NPC traffic & nearby driveable check ---- */
        if (vehicles) {
          vehicles.update(dt, { throttle: 0, steer: 0, handbrake: false }, rig.root.position, gripScale, this.camera, darkness);
          resolveCircleVehicles(rig.root.position, 0.44, allVehCols, rig.vel, onHitByCar);
          const nearV = vehicles.findNearestEnterable(rig.root.position);
          const nearA = !nearV ? this.level?.aircraft?.findNearestEnterable(rig.root.position) : null;
          const nearB = !nearV && !nearA ? this.level?.boats?.findNearestEnterable(rig.root.position) : null;
          this.nearbyVehicleName = nearV?.spec.name ?? nearA?.name ?? nearB?.name ?? null;
        } else {
          this.nearbyVehicleName = null;
        }
        this.level?.aircraft?.update(dt, { throttle: 0, roll: 0, yaw: 0, climb: 0 });
        this.vehAudio.updateAircraft(false, "helicopter", 0, 0);
        this.level?.boats?.update(dt, { throttle: 0, steer: 0 });
        this.vehAudio.updateBoat(false, 0, 0);
        this.vehAudio.updateTireSlip(0, false, false);

        /* ---- camera + aim (locked to post-collision player position, zero frame lag) ---- */
        this.updateCamera(rawDt, dt);
        this.updateAimPoint();
        if (this.mission?.id === -1 && this.level?.activities) {
          this.level.activities.update(dt, rig.root.position, rig.speed, false);
          this.level.activities.updateStunts(dt, rig.root.position, false, false);
          this.level.activities.updateRace(dt, rig.root.position);
          this.checkDistrictDiscovery(rig.root.position);
          this.handleContractSpotProximity(rig.root.position, dt);
          this.updateHomeStations();
          this.updateOpenWorldInteractions(dt, rig.root.position, rig.speed, false);
        } else {
          this.nearbyContractSpot = null;
          this.nearbyHomeStation = null;
          this.nearbyPrompt = null;
        }
        this.level?.updateWeatherFx?.(dt, this.camera.position, this.camera, rig.speed);

        /* ---- firing & melee hit resolution ---- */
        this.updateActiveGrapple(dt);
        this.resolvePlayerMeleeHits();
        const wantFire = !this.cinematicState && !this.holstered && !this.binocularsOpen && !this.weaponWheelOpen && !this.mapOpen && !this.phoneOpen && (this.mouseL || this.uiHeld.fire);
        if (wantFire && !dead) {
          if (rig.mag <= 0 && rig.reserve > 0 && !rig.isReloading) {
            rig.fire(); // dry click
            if (rig.mag <= 0) {
              const seq = this.missionSeq;
              setTimeout(() => {
                if (!this.disposed && seq === this.missionSeq && this.phase === "ready") this.rig?.reload();
              }, 250);
            }
          } else rig.fire();
        }
      }
    } else {
      /* dead / complete: keep the character animating */
      rig.setVisible(true);
      const gy = this.level
        ? this.level.groundHeightAt(rig.root.position.x, rig.root.position.z, rig.root.position.y)
        : rig.groundY;
      rig.update(dt, gy);
      this.updateCamera(rawDt, dt);
    }

    /* ---- AI & Objectives ---- */
    if (this.phase === "ready") {
      if (this.activeContract) {
        const cPos =
          this.level?.aircraft?.activeAircraft?.pos ??
          this.level?.boats?.activeBoat?.pos ??
          this.level?.vehicles?.activeVehicle?.pos ??
          rig.root.position;
        this.updateOpenWorldContract(dt, cPos);
      }
      for (const e of this.enemies) {
        if (e.suppressed > 0) e.suppressed = Math.max(0, e.suppressed - dt / 2.4);
        e.update(dt);
      }
      this.ally?.update(dt);
      this.npc?.update(dt);
      this.updateGuardFlashlights();
      this.updateInteractables(dt);
      this.checkProximityObjectives(dt);
      // objective clocks run on wall time: hitstop and slow-mo must not stretch a hold
      this.frameDt = Math.min(0.25, rawDt);
      this.updateObjectives();
      this.updateMissionDirection(dt);
      this.updateThreatLadder(dt);
      // Out-of-combat triage regeneration up to 45% max HP after 6.5s clean break
      const inActiveFight = this.enemies.some(
        (e) => !e.isDead && e.state === "attack" && e.rig.root.position.distanceToSquared(rig.root.position) < 24 * 24,
      );
      if (inActiveFight) {
        this.outOfCombatT = 0;
      } else {
        this.outOfCombatT += dt;
        const triageCap = this.maxHealth * 0.45;
        if (this.outOfCombatT >= 6.5 && !rig.dead && this.health > 0 && this.health < triageCap) {
          this.health = Math.min(triageCap, this.health + 5 * dt);
        }
      }
    }

    /* ---- spread marker ---- */
    this.spread = damp(this.spread, (this.adsBlend > 0.5 ? 0.002 : 0.01) + clamp(rig.speed / 4, 0, 1.2) * 0.012 + (rig.grounded ? 0 : 0.02), 8, rawDt);
    this.hitMarker = Math.max(0, this.hitMarker - rawDt);
    if (this.hitMarker <= 0) {
      this.hitCrit = false;
      this.hitKill = false;
    }
    this.damageFlash = Math.max(0, this.damageFlash - rawDt * 2.2);
    if (this.phase === "ready" && !this.paused) {
      if (this.bootStableFrames < 6) {
        this.bootStableFrames++;
        if (this.bootStableFrames === 6) markBootSucceeded();
      }
      const frameMs = clamp(rawDt * 1000, 4, 80);
      this.frameMsEma = lerp(this.frameMsEma, frameMs, 0.08);
      this.perfEvalT += rawDt;
      if (this.perfEvalT >= 1.2) {
        this.perfEvalT = 0;
        if (this.frameMsEma > 21.5 && this.perfTier < 2) {
          this.perfTier = (this.perfTier + 1) as 0 | 1 | 2;
          this.perfUpgradeT = 0;
          this.applyPerfTier();
        } else if (this.frameMsEma < 12.5 && this.perfTier > 0) {
          this.perfUpgradeT += 1.2;
          if (this.perfUpgradeT >= 3.5) {
            this.perfTier = (this.perfTier - 1) as 0 | 1 | 2;
            this.perfUpgradeT = 0;
            this.applyPerfTier();
          }
        } else {
          this.perfUpgradeT = 0;
        }
      }
    }
    if (this.n8aoPass) {
      this.n8aoPass.enabled = this.perfTier === 0 || (this.perfTier === 1 && !this.menuHangar);
      this.n8aoPass.configuration.aoSamples = this.perfTier === 0 ? 16 : 8;
      this.n8aoPass.configuration.denoiseSamples = this.perfTier === 0 ? 8 : 4;
    }
    if (this.bloomEffect) {
      const tod = this.level?.timeOfDay;
      const showBloom =
        this.perfTier === 0 || (this.perfTier === 1 && (tod === "night" || tod === "sunset"));
      this.bloomEffect.blendMode.opacity.value = showBloom ? 1 : 0;
      this.bloomEffect.intensity = tod === "night" ? 0.38 : tod === "sunset" ? 0.3 : tod === "dawn" ? 0.24 : 0.2;
    }
    if (this.composer && this.perfTier < 2 && this.renderer.toneMapping !== THREE.NoToneMapping) {
      this.renderer.toneMapping = THREE.NoToneMapping;
    }

    /* ---- 3D HRTF audio listener synced to camera ---- */
    this.camera.getWorldDirection(this.audioFwdTmp);
    this.audioUpTmp.set(0, 1, 0).applyQuaternion(this.camera.quaternion).normalize();
    this.sfx.setListener(this.camera.position, this.audioFwdTmp, this.audioUpTmp);

    /* ---- world / fx / physics ---- */
    this.updateBossHazards(dt);
    this.updateSiteHazards(dt);
    if (this.safehouseBrickRig) {
      this.safehouseBrickRig.update(dt, this.safehouseBrickRig.root.position.y);
    }
    this.world.update(dt, rig.root.position);
    this.joltPhysics?.step(dt);
    this.ballistics.update(dt, this.castBullet);
    this.grenades?.update(dt);
    this.updateWounds(dt);
    this.fx.update(dt);
    this.renderFrame(rawDt);
  }

  private updateCamera(rawDt: number, dt: number) {
    const rig = this.rig;
    const cam = this.camera;
    if (this.cinematicState) {
      const cine = this.cinematicState;
      const u = clamp(cine.elapsed / Math.max(0.1, cine.duration), 0, 1);
      const ease = u < 0.5 ? 4 * u * u * u : 1 - Math.pow(-2 * u + 2, 3) / 2;
      if (cine.usePlayerEnd && rig) {
        const root = rig.root.position;
        const pivot = new THREE.Vector3(root.x, root.y + rig.eyeHeight, root.z);
        const fwd = new THREE.Vector3(
          Math.sin(this.camYaw) * Math.cos(this.camPitch),
          Math.sin(this.camPitch),
          Math.cos(this.camYaw) * Math.cos(this.camPitch),
        );
        const right = new THREE.Vector3(-Math.cos(this.camYaw), 0, Math.sin(this.camYaw));
        cine.endPos.copy(pivot).addScaledVector(fwd, -this.zoomDist).addScaledVector(right, 0.55);
        cine.endPos.y += 0.12;
        cine.endLook.copy(pivot).addScaledVector(fwd, 10);
      }
      this.syncCamFov(lerp(52, 62, ease));
      if (cine.kind === "extract" && cine.orbitFocus) {
        const angle = this.camYaw + Math.PI + ease * 0.72;
        const radius = lerp(3.4, 8.2, ease);
        const h = lerp(1.5, 4.4, ease);
        cam.position.set(
          cine.orbitFocus.x + Math.sin(angle) * radius,
          cine.orbitFocus.y + h,
          cine.orbitFocus.z + Math.cos(angle) * radius,
        );
        const minY = (this.level ? this.level.groundHeightAt(cam.position.x, cam.position.z, cine.orbitFocus.y + 2) : 0) + 0.5;
        if (cam.position.y < minY) cam.position.y = minY;
        cam.lookAt(cine.orbitFocus.x, cine.orbitFocus.y + 1.25, cine.orbitFocus.z);
      } else {
        cam.position.lerpVectors(cine.startPos, cine.endPos, ease);
        const look = this.camToTmp.lerpVectors(cine.startLook, cine.endLook, ease);
        cam.lookAt(look);
      }
      cam.updateMatrixWorld(false);
      return;
    }
    const activeAir = this.level?.aircraft?.activeAircraft ?? null;
    if (activeAir) {
      const fx = Math.sin(activeAir.yaw);
      const fz = Math.cos(activeAir.yaw);
      const dist = activeAir.kind === "airplane" ? 16.5 : 12.5;
      const height = activeAir.kind === "airplane" ? 4.8 : 4.2;
      const airSpdNorm = clamp(Math.abs(activeAir.speed) / (activeAir.kind === "airplane" ? 65 : 34), 0, 1);
      this.syncCamFov(lerp(65, activeAir.kind === "airplane" ? 76 : 71, airSpdNorm));
      cam.position.set(activeAir.pos.x - fx * dist, activeAir.pos.y + height, activeAir.pos.z - fz * dist);
      const minAirCamY = (this.level ? this.level.groundHeightAt(cam.position.x, cam.position.z, activeAir.pos.y + 4) : 0) + 0.65;
      if (cam.position.y < minAirCamY) cam.position.y = minAirCamY;
      cam.lookAt(activeAir.pos.x + fx * 12, activeAir.pos.y + 0.8, activeAir.pos.z + fz * 12);
      cam.updateMatrixWorld(false);
      return;
    }
    const activeBoat = this.level?.boats?.activeBoat ?? null;
    if (activeBoat) {
      const fx = Math.sin(activeBoat.yaw);
      const fz = Math.cos(activeBoat.yaw);
      const boatSpdNorm = clamp(Math.abs(activeBoat.speed) / 28, 0, 1);
      this.syncCamFov(lerp(64, 71, boatSpdNorm));
      cam.position.set(activeBoat.pos.x - fx * 8.2, activeBoat.pos.y + 3.0, activeBoat.pos.z - fz * 8.2);
      cam.lookAt(activeBoat.pos.x + fx * 10, activeBoat.pos.y + 0.9, activeBoat.pos.z + fz * 10);
      cam.updateMatrixWorld(false);
      return;
    }
    const activeVeh = this.level?.vehicles?.activeVehicle ?? null;
    if (activeVeh) {
      // Driving camera. Every value below is exposed in the pause menu's VEHICLE CAMERA TUNING
      // panel: distance / height / fov / look-ahead / pitch / shoulder / smoothing / speed fov /
      // body motion / shake / collision pull-in / inverted look.
      const cfg = this.vehCam;
      const { preset, distance, height, lookAhead } = cfg;
      const speedNorm = clamp(Math.abs(activeVeh.speed) / 34, 0, 1);
      this.syncCamFov(clamp(cfg.fov + cfg.speedFov * speedNorm * 14, 40, 110));

      // Impact / road shake is shared with the on-foot camera, but the driving branch returns
      // before the on-foot decay, so tick it down here as well.
      this.camTrauma = Math.max(0, this.camTrauma - rawDt * 1.45);
      const shakeAmp = this.camTrauma * this.camTrauma * clamp(cfg.shake, 0, 1);
      const tShake = performance.now() * 0.001;
      const shakeY = shakeAmp * this.camTraumaNoise.fbm(tShake, 5.3, 1) * 0.16;
      const shakeX = shakeAmp * this.camTraumaNoise.fbm(tShake, 6.7, 2) * 0.16;
      const shakePitch = shakeAmp * this.camTraumaNoise.fbm(tShake, 9.1, 3) * 0.02;

      const motion = clamp(cfg.bodyMotion, 0, 1);
      const bodyY = activeVeh.pos.y + activeVeh.suspension.heave * 0.65 * motion;
      const fx = Math.sin(activeVeh.yaw);
      const fz = Math.cos(activeVeh.yaw);
      // Vehicle right-hand vector (forward is sin/cos of yaw).
      const rx = fz;
      const rz = -fx;
      const pitchRad = THREE.MathUtils.degToRad(cfg.pitch);

      if (preset === "hood" || preset === "bumper") {
        const lookYaw = activeVeh.yaw + this.freeYaw;
        const lx = Math.sin(lookYaw);
        const lz = Math.cos(lookYaw);
        const pitchTilt = activeVeh.airborne
          ? activeVeh.suspension.airPitch
          : activeVeh.suspension.groundPitch + activeVeh.suspension.pitch * 0.6;
        const tilt = pitchTilt * motion + this.freePitch;
        this.vehCamTargetTmp.set(
          activeVeh.pos.x + fx * distance + rx * cfg.shoulder,
          bodyY + height,
          activeVeh.pos.z + fz * distance + rz * cfg.shoulder,
        );
        this.vehCamLookTmp.set(
          activeVeh.pos.x + lx * lookAhead,
          bodyY + (preset === "bumper" ? 0.5 : 0.9) - Math.sin(tilt) * lookAhead * 0.45 + Math.tan(pitchRad) * lookAhead * 0.45,
          activeVeh.pos.z + lz * lookAhead,
        );
        this.vehCamTargetTmp.x += shakeX;
        this.vehCamTargetTmp.y += shakeY;
        cam.position.copy(this.vehCamTargetTmp);
        this.vehCamLookTmp.y -= Math.sin(shakePitch) * lookAhead * 0.4;
        cam.lookAt(this.vehCamLookTmp);
        this.vehCamPlaced = true;
        cam.updateMatrixWorld(false);
        return;
      }

      // World-space free-orbit camera around the vehicle (identical feel to walking camera).
      const orbitYaw = this.camYaw;
      const basePitch = Math.atan2(Math.max(0.4, height - 0.95), Math.max(2.5, distance));
      const orbitPitch = clamp(basePitch + this.camPitch, -0.18, 1.32);
      const radius = Math.hypot(distance, Math.max(0.4, height - 0.95));
      const horizontal = Math.cos(orbitPitch) * radius;
      // Camera right vector for the over-the-shoulder offset.
      const crx = Math.cos(orbitYaw);
      const crz = -Math.sin(orbitYaw);
      this.vehCamTargetTmp.set(
        activeVeh.pos.x - Math.sin(orbitYaw) * horizontal + crx * cfg.shoulder,
        bodyY + 0.95 + Math.sin(orbitPitch) * radius,
        activeVeh.pos.z - Math.cos(orbitYaw) * horizontal + crz * cfg.shoulder,
      );

      // Positional smoothing: 0 = welded to the car, 1 = heavy cinematic lag. Snap instead of
      // gliding whenever the rig jumps (entering a car, respawn, teleport).
      const jump = !this.vehCamPlaced || cam.position.distanceToSquared(this.vehCamTargetTmp) > 1600;
      if (jump) {
        cam.position.copy(this.vehCamTargetTmp);
      } else {
        const rate = lerp(30, 3.6, clamp(cfg.smoothing, 0, 1));
        cam.position.lerp(this.vehCamTargetTmp, 1 - Math.exp(-rate * rawDt));
      }
      this.vehCamPlaced = true;
      cam.position.x += shakeX;
      cam.position.y += shakeY;

      // Raycast the camera against buildings & terrain walls so reversing/orbiting never clips
      // inside geometry. The pull-in is optional (Turn off COLLISION for a locked cinematic rig).
      const vehPivot = this.camPivotTmp.set(activeVeh.pos.x, bodyY + 1.15, activeVeh.pos.z);
      const toCam = this.camToTmp.copy(cam.position).sub(vehPivot);
      const camLen = toCam.length();
      if (cfg.collision && camLen > 0.5 && this.level?.spatialColliders) {
        const camDir = this.camDirTmp.copy(toCam).divideScalar(camLen);
        this.raycaster.set(vehPivot, camDir);
        this.raycaster.far = camLen;
        const wallHits = this.raycaster.intersectObjects(
          this.level.spatialColliders.queryRay(vehPivot, camDir, camLen, this.rayScratch),
          false,
        );
        if (wallHits.length && wallHits[0].distance < camLen) {
          cam.position.copy(vehPivot).addScaledVector(camDir, Math.max(1.35, wallHits[0].distance - 0.35));
        }
      }
      const minCamY = (this.level ? this.level.groundHeightAt(cam.position.x, cam.position.z, activeVeh.pos.y + 1.4) : 0) + 0.35;
      if (cam.position.y < minCamY) cam.position.y = minCamY;

      // Look target: aim at the body, then raise/lower it by the pitch setting (degrees) measured
      // off the orbit radius so the tilt feels the same at every distance.
      this.vehCamLookTmp.set(
        activeVeh.pos.x + crx * cfg.shoulder * 0.55,
        bodyY + 1.0 + Math.tan(pitchRad) * Math.max(3, radius),
        activeVeh.pos.z + crz * cfg.shoulder * 0.55,
      );
      this.vehCamLookTmp.y -= Math.sin(shakePitch) * Math.max(3, radius) * 0.5;
      cam.lookAt(this.vehCamLookTmp);
      cam.updateMatrixWorld(false);
      return;
    }

    const ads = rig.input.ads && !rig.dead;
    this.adsBlend = damp(this.adsBlend, ads ? 1 : 0, 18, rawDt);
    const sprinting = rig.status === "Sprinting";
    this.sprintFov = damp(this.sprintFov, sprinting ? 7 : 0, 10, rawDt);
    const targetAdsFov = this.weaponAmmo[this.weaponIdx]?.adsFov ?? 44;
    this.adsFovSmooth = damp(this.adsFovSmooth, targetAdsFov, 16, rawDt);
    const binocFov = [24, 14, 9][this.binocularsZoomIdx] ?? 24;
    const targetCamFov = this.binocularsOpen
      ? damp(cam.fov, binocFov, 14, rawDt)
      : lerp(62, this.adsFovSmooth, this.adsBlend) + this.sprintFov;
    this.syncCamFov(targetCamFov);

    const kick = this.camKick.update(0, dt);
    const sx = this.shakeX.update(0, dt);
    const sy = this.shakeY.update(0, dt);
    this.camTrauma = Math.max(0, this.camTrauma - rawDt * 1.45);
    const shakeSq = this.camTrauma * this.camTrauma;
    const tNow = performance.now() * 0.001;
    const traumaYaw = shakeSq * this.camTraumaNoise.fbm(tNow, 11.0, 1) * 0.022;
    const traumaPitch = shakeSq * this.camTraumaNoise.fbm(tNow, 11.0, 2) * 0.018;
    const traumaRoll = shakeSq * this.camTraumaNoise.fbm(tNow, 9.5, 3) * 0.016;

    const targetPivot = rig.dead ? 0.7 : rig.eyeHeight;
    this.pivotY = damp(this.pivotY, targetPivot, 18, rawDt);
    const root = rig.root.position;
    // Footstep bob: two dips per stride cycle. Kept to 2 cm — weight without motion sickness.
    this.bobPhase = rig.stridePhase * Math.PI * 4;
    const bob = this.binocularsOpen || this.showcase ? 0 : Math.sin(this.bobPhase) * 0.02 * clamp(rig.speed / 3.4, 0, 1);
    const pivot = this.camPivotTmp.set(root.x, root.y + this.pivotY + bob, root.z);

    let yaw = this.camYaw;
    let pitch = this.camPitch;
    let dist = this.zoomDist;
    let shoulder = 0.55;
    if (this.binocularsOpen) {
      dist = -0.35;
      shoulder = 0;
    } else if (this.showcase) {
      if (!this.mouseL && !this.mouseR) this.camYaw += rawDt * 0.35;
      yaw = this.camYaw;
      pitch = this.camPitch;
      dist = this.zoomDist;
      shoulder = 0;
      pivot.y = root.y + 1.05;
    } else {
      dist = lerp(this.zoomDist, 1.45, this.adsBlend);
      shoulder = lerp(0.55, 0.36, this.adsBlend);
    }
    if (!this.binocularsOpen && !this.showcase) {
      const spdN = clamp(rig.speed / 8.2, 0, 1);
      // The camera eases out a little as he builds speed, so the run has a sense of travel.
      dist += spdN * 0.34 * (1 - this.adsBlend);
      shoulder += spdN * 0.05 * (1 - this.adsBlend);
      // Turn sway: while the body pivots the camera trails a degree or two behind, so the
      // turn is visible in frame instead of the world sliding underneath a locked lens.
      const rigYaw = rig.root.rotation.y;
      const yawVel = Math.atan2(Math.sin(rigYaw - this.prevRigYaw), Math.cos(rigYaw - this.prevRigYaw)) / Math.max(rawDt, 1e-4);
      this.prevRigYaw = rigYaw;
      const swayTarget = clamp(-yawVel * 0.014, -0.032, 0.032) * (1 - this.adsBlend);
      this.camSway = damp(this.camSway, swayTarget, 9, rawDt);
      yaw += this.camSway;
    } else {
      this.camSway = damp(this.camSway, 0, 9, rawDt);
    }

    const p = pitch + kick * 0.01;
    const fwd = this.camFwdTmp.set(Math.sin(yaw) * Math.cos(p), Math.sin(p), Math.cos(yaw) * Math.cos(p));
    const right = this.camRightTmp.set(-Math.cos(yaw), 0, Math.sin(yaw));
    const desired = this.camDesiredTmp.copy(pivot).addScaledVector(fwd, -dist).addScaledVector(right, shoulder);
    desired.y += this.showcase ? 0 : 0.12;

    // camera collision
    const toCam = this.camToTmp.copy(desired).sub(pivot);
    const len = toCam.length();
    const camDir = this.camDirTmp.copy(toCam).normalize();
    this.raycaster.set(pivot, camDir);
    this.raycaster.far = len;
    const camTargets = this.level?.spatialColliders
      ? this.level.spatialColliders.queryRay(pivot, camDir, len, this.rayScratch)
      : this.world.colliders;
    const hits = this.raycaster.intersectObjects(camTargets, false);
    if (hits.length && hits[0].distance < len) desired.copy(pivot).addScaledVector(camDir, Math.max(0.35, hits[0].distance - 0.2));
    const minCamY = (this.level ? this.level.groundHeightAt(desired.x, desired.z, root.y + 1.0) : 0) + 0.18;
    if (desired.y < minCamY) desired.y = minCamY;

    cam.position.copy(desired);
    cam.rotation.order = "YXZ";
    cam.rotation.y = yaw + Math.PI + sx * 0.0008 + traumaYaw;
    cam.rotation.x = p + sy * 0.0008 + traumaPitch;
    cam.rotation.z = rig.input.lean * -0.04 + traumaRoll;
    cam.updateMatrixWorld(false);
  }

  private updateAimPoint() {
    const rig = this.rig;
    if (this.showcase) {
      rig.aimPoint.set(rig.root.position.x + Math.sin(this.yaw) * 40, rig.root.position.y + 1.4 + Math.tan(this.pitch) * 40, rig.root.position.z + Math.cos(this.yaw) * 40);
      return;
    }
    const origin = this.camera.position;
    const dir = this.aimDirTmp.set(0, 0, -1).applyQuaternion(this.camera.quaternion);
    this.raycaster.set(origin, dir);
    this.raycaster.far = 200;
    let aimTargets: THREE.Object3D[];
    if (this.level?.spatialColliders) {
      const list = this.level.spatialColliders.queryRay(origin, dir, 200, this.rayScratch);
      for (let i = 0; i < this.enemyHits.length; i++) list.push(this.enemyHits[i]);
      aimTargets = list;
    } else {
      aimTargets = [...this.enemyHits, ...this.world.colliders];
    }
    const hits = this.raycaster.intersectObjects(aimTargets, false);
    const minD =
      origin.distanceTo(
        this.aimRootTmp.set(rig.root.position.x, rig.root.position.y + 1.2, rig.root.position.z),
      ) + 0.6;
    const h = hits.find((x) => {
      if (x.distance <= minD) return false;
      const f = x.object.userData.fighter as Fighter | undefined;
      if (f) return !f.isDead;
      return x.object.visible;
    });
    if (h) rig.aimPoint.copy(h.point);
    else rig.aimPoint.copy(origin).addScaledVector(dir, 120);
  }

  private loadVehicleCameraSettings() {
    try {
      const raw = localStorage.getItem("overtake-camera");
      if (raw) {
        const s = JSON.parse(raw) as CameraSettings;
        if (s.preset && CAMERA_PRESETS[s.preset]) {
          this.vehCam = { ...CAMERA_PRESETS[s.preset], ...s };
        }
      }
      const free = JSON.parse(localStorage.getItem("overtake-free-camera") || "{}");
      if (typeof free.sensitivity === "number" && Number.isFinite(free.sensitivity)) {
        this.freeCamera.sensitivity = clamp(free.sensitivity, 0.25, 3);
      }
      if (typeof free.autoCenter === "boolean") {
        this.freeCamera.autoCenter = free.autoCenter;
      }
    } catch {}
  }

  private saveVehicleCameraSettings() {
    try {
      localStorage.setItem("overtake-camera", JSON.stringify(this.vehCam));
    } catch {}
  }

  getCameraSettings(): CameraSettings {
    return { ...this.vehCam };
  }

  setCameraPreset(preset: CameraPreset) {
    this.vehCam = { preset, ...CAMERA_PRESETS[preset] };
    const activeVeh = this.level?.vehicles?.activeVehicle;
    if (activeVeh) {
      this.camYaw = activeVeh.yaw;
      this.camPitch = 0.08;
      if (!this.showcase) this.yaw = this.camYaw;
    }
    this.freeYaw = 0;
    this.freePitch = 0;
    this.freeIdle = 0;
    this.vehCamPlaced = false;
    this.vehAudio.setPerspective(this.vehCam.preset === "hood" || this.vehCam.preset === "bumper" ? "cabin" : "exterior");
    this.saveVehicleCameraSettings();
    this.pausedRendered = false;
    this.startLoop();
    this.emitHud();
  }

  setCameraValue(key: CameraNumberKey, value: number) {
    const limits: Record<CameraNumberKey, readonly [number, number]> = {
      distance: [1.0, 14],
      height: [0.4, 10],
      fov: [45, 100],
      lookAhead: [3, 40],
      pitch: [-30, 40],
      shoulder: [-4, 4],
      smoothing: [0, 1],
      speedFov: [0, 1],
      bodyMotion: [0, 1],
      shake: [0, 1],
    };
    const [lo, hi] = limits[key];
    this.vehCam[key] = clamp(value, lo, hi);
    this.vehCamPlaced = false;
    this.saveVehicleCameraSettings();
    this.pausedRendered = false;
    this.startLoop();
  }

  setCameraToggle(key: "collision" | "invertLook", value: boolean) {
    this.vehCam[key] = value;
    this.saveVehicleCameraSettings();
    this.pausedRendered = false;
    this.startLoop();
  }

  cycleCamera() {
    const i = CAMERA_ORDER.indexOf(this.vehCam.preset);
    this.setCameraPreset(CAMERA_ORDER[(i + 1) % CAMERA_ORDER.length]);
  }

  toggleVehicleSignal(side: "left" | "right") {
    const vehicles = this.level?.vehicles;
    if (!vehicles?.activeVehicle || this.phase !== "ready" || this.paused) return;
    void this.vehAudio.unlock();
    vehicles.toggleSignal(side);
    const lit = vehicles.isSignalLit();
    this.vehAudio.setSignal(vehicles.signal, lit);
    this.lastSignalKey = `${vehicles.signal ?? "none"}:${lit ? 1 : 0}`;
    this.emitHud();
  }

  getIndicatorSounds(): boolean {
    return this.vehAudio.indicatorSounds;
  }

  setIndicatorSounds(enabled: boolean) {
    this.vehAudio.setIndicatorSounds(enabled);
    this.pausedRendered = false;
    this.emitHud();
  }

  getFreeCameraSettings() {
    return { ...this.freeCamera };
  }

  setFreeCameraSettings(value: Partial<{ sensitivity: number; autoCenter: boolean }>) {
    if (typeof value.sensitivity === "number" && Number.isFinite(value.sensitivity)) {
      this.freeCamera.sensitivity = clamp(value.sensitivity, 0.25, 3);
    }
    if (typeof value.autoCenter === "boolean") {
      this.freeCamera.autoCenter = value.autoCenter;
    }
    try {
      localStorage.setItem("overtake-free-camera", JSON.stringify(this.freeCamera));
    } catch {}
  }

  setWeatherMode(mode: WeatherMode) {
    this.level?.setWeatherMode?.(mode);
    this.pausedRendered = false;
    this.startLoop();
    this.emitHud();
  }

  cycleWeatherMode() {
    const cur = this.level?.weather?.mode ?? "auto";
    const idx = WEATHER_MODES.indexOf(cur);
    this.setWeatherMode(WEATHER_MODES[(idx + 1) % WEATHER_MODES.length]);
  }

  setTimeOfDay(mode: TimeOfDayMode) {
    this.level?.setTimeOfDay?.(mode);
    this.pausedRendered = false;
    this.emitHud();
  }

  cycleTimeOfDay() {
    const cur = this.level?.timeOfDay ?? "afternoon";
    const idx = TIME_OF_DAY_MODES.indexOf(cur);
    this.setTimeOfDay(TIME_OF_DAY_MODES[(idx + 1) % TIME_OF_DAY_MODES.length]);
  }

  summonSelectedCar(carId: CarId, paintHex?: string | null) {
    if (!this.level?.vehicles || !this.rig) return;
    this.level.vehicles.summonPlayerCar(carId, paintHex, this.rig.root.position, this.camYaw);
    this.pausedRendered = false;
    this.startLoop();
    this.emitHud();
  }

  refreshSavedLoadoutAndCar() {
    const save = loadSave();
    this.applyStatsToRig(save);
    this.health = Math.min(this.health, this.maxHealth);
    if (this.rig) {
      this.rig.setAppearance(save.appearance);
      this.rig.setWeaponConfigs(save.weaponConfigs);
    }
    this.weaponConfigs = save.weaponConfigs ?? {};
    this.level?.apartments?.syncOwnership(save.ownedApartments ?? []);
    if (this.level?.vehicles) {
      this.level.vehicles.reapplyPersonalCarCustom(save.selectedCar);
      this.level.apartments?.syncGarageCars(save, this.level.vehicles.getModelLibrary());
    }
    this.pausedRendered = false;
    this.emitHud();
  }

  private getHomeStations(): (HomeStation & { owned?: boolean })[] {
    const save = loadSave();
    const owned = save.ownedApartments ?? [];
    const aptStations =
      this.level?.apartments?.getStations(owned, this.activeApartmentId, this.activeGarageId) ?? [];
    const list: (HomeStation & { owned?: boolean })[] = [];
    if (!this.activeApartmentId && !this.activeGarageId) {
      for (const st of SAFEHOUSE_STATIONS) list.push({ ...st, owned: true });
      if (save.records?.[3]?.completed) {
        list.push({
          id: "safehouse_brick_talk",
          kind: "brick_talk",
          label: "Sgt. Brick Horvat",
          sublabel: "Breacher Partner · Tactical Check-In",
          pos: safehouseLocalToWorld(-1.6, -1.25, 0.16),
          radius: 2.4,
          owned: true,
        });
      }
    }
    for (const st of aptStations) {
      list.push({
        ...st,
        owned: st.apartmentId ? owned.includes(st.apartmentId) : true,
      });
    }
    return list;
  }

  private updateHomeStations() {
    if (!this.rig || this.mission?.id !== -1 || this.paused || this.rig.dead) {
      this.nearbyHomeStation = null;
      return;
    }
    const p = this.rig.root.position;
    const stations = this.getHomeStations();

    // Clear auto-open cooldown once player steps > 3.2m away from a station
    for (const id of Array.from(this.stationAutoCooldown)) {
      const st = stations.find((s) => s.id === id);
      if (!st || Math.hypot(p.x - st.pos.x, p.z - st.pos.z) > 3.2 || Math.abs(p.y - st.pos.y) > 4.0) {
        this.stationAutoCooldown.delete(id);
      }
    }

    let best: (HomeStation & { owned?: boolean }) | null = null;
    let bestD2 = Infinity;
    for (const st of stations) {
      if (Math.abs(p.y - st.pos.y) > 3.2) continue;
      const dx = p.x - st.pos.x;
      const dz = p.z - st.pos.z;
      const d2 = dx * dx + dz * dz;
      if (d2 <= st.radius * st.radius && d2 < bestD2) {
        bestD2 = d2;
        best = st;
      }
    }
    const prevId = this.nearbyHomeStation?.id ?? null;
    this.nearbyHomeStation = best;
    if ((best?.id ?? null) !== prevId) {
      this.emitHud();
    }

    // Auto-open Weapon Workbench and Wardrobe Closet when walking close up to them
    if (best?.autoOpen && !this.stationAutoCooldown.has(best.id) && !this.phoneOpen && !this.mapOpen && !this.weaponWheelOpen) {
      const d = Math.sqrt(bestD2);
      if (d <= 1.85) {
        this.stationAutoCooldown.add(best.id);
        this.triggerHomeStation(best.kind);
      }
    }
  }

  triggerHomeStation(overrideKind?: StationKind) {
    if (this.phase !== "ready" || !this.rig || this.rig.dead) return;
    const st = this.nearbyHomeStation;
    const kind = overrideKind ?? st?.kind;
    if (!kind) return;

    if (kind === "bed") {
      this.sleepInBed();
      return;
    }
    if (kind === "garage_door") {
      this.openHomeModal("garage_mod");
      return;
    }
    if ((kind === "apt_door_ext" || kind === "apt_garage_ext") && st?.apartmentId) {
      const owned = (loadSave().ownedApartments ?? []).includes(st.apartmentId);
      if (!owned) {
        this.openHomeModal("apt_buy", st.apartmentId);
        return;
      }
      if (kind === "apt_garage_ext") {
        this.enterApartmentGarage(st.apartmentId);
      } else {
        this.enterApartment(st.apartmentId);
      }
      return;
    }
    if (kind === "apt_door_int") {
      this.exitApartment();
      return;
    }
    if (kind === "apt_garage_elev" && this.activeApartmentId) {
      this.enterApartmentGarage(this.activeApartmentId);
      return;
    }
    if (kind === "apt_garage_to_apt" && this.activeGarageId) {
      this.enterApartment(this.activeGarageId);
      return;
    }
    if (kind === "apt_garage_to_street") {
      this.exitApartmentGarage();
      return;
    }
    if (kind === "apt_garage_car" && st?.carId) {
      const save = loadSave();
      save.selectedCar = st.carId;
      writeSave(save);
      this.refreshSavedLoadoutAndCar();
      this.openHomeModal("garage_mod", st.apartmentId, st.carId);
      return;
    }
    if (kind === "intel_board") {
      this.openHomeModal("intel_board", st?.apartmentId, st?.carId);
      return;
    }
    if (kind === "brick_talk") {
      const save = loadSave();
      const line = save.records?.[6]?.completed
        ? {
            speaker: "Brick",
            text: "Sovereign Ledger is finished, Julian. Quietest rooftop in Westgate Bay, until the next ghost calls.",
            audioUrl: "/audio/story/brick_safehouse_3.mp3",
          }
        : save.records?.[5]?.completed
          ? {
              speaker: "Brick",
              text: "Apex Tower's blackmail vault is still smoking. Tell Mara to plot the Mount Ironridge approach whenever you are loaded up.",
              audioUrl: "/audio/story/brick_safehouse_2.mp3",
            }
          : {
              speaker: "Brick",
              text: "Still shaking the Highland frost off my boots, Voss. Say the word and I will have breaching charges packed before you clear the driveway.",
              audioUrl: "/audio/story/brick_safehouse_1.mp3",
            };
      this.queueDialogue([line]);
      return;
    }
    if (kind === "weapon_bench" || kind === "closet" || kind === "garage_mod") {
      this.openHomeModal(kind, st?.apartmentId, st?.carId);
    }
  }

  private openHomeModal(
    kind: "garage_mod" | "weapon_bench" | "closet" | "apt_buy" | "intel_board",
    apartmentId?: ApartmentId,
    carId?: CarId,
  ) {
    this.mouseL = false;
    this.mouseR = false;
    this.phoneOpen = false;
    this.mapOpen = false;
    this.weaponWheelOpen = false;
    this.setPaused(true);
    this.cb?.onOpenHomeStation?.(kind, apartmentId, carId);
  }

  enterApartment(id: ApartmentId) {
    if (!this.rig || !this.level?.apartments) return;
    this.level.wanted?.clearWanted(false);
    if (this.level.vehicles?.activeVehicle) {
      this.level.vehicles.exitVehicle();
      this.rig.setVisible(true);
    }
    this.activeGarageId = null;
    this.level.apartments.setActiveGarage(null);
    this.activeApartmentId = id;
    this.level.apartments.setActiveApartment(id);
    const sp = this.level.apartments.getInteriorSpawn(id);
    this.rig.root.position.set(sp.x, sp.y, sp.z);
    this.rig.groundY = sp.y;
    const r = THREE.MathUtils.degToRad(sp.yawDeg);
    this.rig.aimYaw = r;
    this.yaw = this.camYaw = r;
    this.camPitch = 0.08;
    const apt = APARTMENTS.find((a) => a.id === id);
    this.activityToast = {
      title: apt ? apt.name : "Apartment",
      subtitle: apt ? `${apt.address} · ${apt.district}` : "Interior",
      accent: apt?.accentHex ?? "#34d399",
    };
    this.activityToastTimer = 3.2;
    this.sfx.switchWeapon();
    this.updateHomeStations();
    this.emitHud();
  }

  exitApartment() {
    if (!this.rig || !this.level?.apartments || !this.activeApartmentId) return;
    const aptId = this.activeApartmentId;
    const ex = this.level.apartments.getExitPosition(aptId);
    this.activeApartmentId = null;
    this.level.apartments.setActiveApartment(null);
    this.rig.root.position.set(ex.x, ex.y, ex.z);
    this.rig.groundY = ex.y;
    const r = THREE.MathUtils.degToRad(ex.yawDeg);
    this.rig.aimYaw = r;
    this.yaw = this.camYaw = r;
    this.sfx.switchWeapon();
    this.updateHomeStations();
    this.emitHud();
  }

  enterApartmentGarage(id: ApartmentId) {
    if (!this.rig || !this.level?.apartments) return;
    if (this.level.vehicles?.activeVehicle) {
      this.level.vehicles.exitVehicle();
      this.rig.setVisible(true);
    }
    this.activeApartmentId = null;
    this.level.apartments.setActiveApartment(null);
    this.activeGarageId = id;
    if (this.level.vehicles) {
      this.level.apartments.syncGarageCars(loadSave(), this.level.vehicles.getModelLibrary());
    }
    this.level.apartments.setActiveGarage(id);
    const sp = this.level.apartments.getGarageSpawn(id);
    this.rig.root.position.set(sp.x, sp.y, sp.z);
    this.rig.groundY = sp.y;
    const r = THREE.MathUtils.degToRad(sp.yawDeg);
    this.rig.aimYaw = r;
    this.yaw = this.camYaw = r;
    this.camPitch = 0.08;
    const apt = APARTMENTS.find((a) => a.id === id);
    this.activityToast = {
      title: `${apt ? apt.name : "Building"} · Multi-Car Garage`,
      subtitle: "Walk up to any vehicle to Customize [F] or Drive Out [G]",
      accent: "#22d3ee",
    };
    this.activityToastTimer = 3.8;
    this.sfx.switchWeapon();
    this.updateHomeStations();
    this.emitHud();
  }

  exitApartmentGarage() {
    if (!this.rig || !this.level?.apartments || !this.activeGarageId) return;
    const aptId = this.activeGarageId;
    const ex = this.level.apartments.getGarageStreetExit(aptId);
    this.activeGarageId = null;
    this.level.apartments.setActiveGarage(null);
    this.rig.root.position.set(ex.x, ex.y, ex.z);
    this.rig.groundY = ex.y;
    const r = THREE.MathUtils.degToRad(ex.yawDeg);
    this.rig.aimYaw = r;
    this.yaw = this.camYaw = r;
    this.sfx.switchWeapon();
    this.updateHomeStations();
    this.emitHud();
  }

  driveSafehouseCarOut() {
    if (!this.rig || !this.level?.vehicles || this.rig.dead) return;
    const save = loadSave();
    const carId = save.selectedCar;
    const spot = new THREE.Vector3(SAFEHOUSE_CAR_SPOT.x, 5.5, SAFEHOUSE_CAR_SPOT.z);
    const yawRad = THREE.MathUtils.degToRad(SAFEHOUSE_CAR_SPOT.yawDeg);
    const v = this.level.vehicles.spawnAndEnterCarAt(carId, spot, yawRad);
    updateSafehouseGarageDoor(1.0, v.pos, v.pos, true);
    const audioCar: CarId = v.spec.id;
    this.vehAudio.setCar(audioCar);
    this.vehAudio.setPerspective(this.vehCam.preset === "hood" || this.vehCam.preset === "bumper" ? "cabin" : "exterior");
    this.vehAudio.setActive(true);
    this.rig.setVisible(false);
    this.rig.root.position.copy(v.pos);
    this.rig.groundY = v.pos.y;
    this.crouchToggle = false;
    this.camYaw = v.yaw;
    this.camPitch = 0.14;
    this.emitHud();
  }

  driveCarFromBuildingGarage(carId: CarId) {
    if (!this.rig || !this.level?.apartments || !this.level?.vehicles) return;
    const aptId = this.activeGarageId;
    if (!aptId) return;
    const save = loadSave();
    save.selectedCar = carId;
    writeSave(save);

    const ex = this.level.apartments.getGarageStreetExit(aptId);
    this.activeGarageId = null;
    this.level.apartments.setActiveGarage(null);
    this.level.openWorld?.chunks.prewarm(ex.x, ex.z);

    const spawnPos = new THREE.Vector3(ex.x, ex.y, ex.z);
    const yawRad = THREE.MathUtils.degToRad(ex.yawDeg);
    const v = this.level.vehicles.spawnAndEnterCarAt(carId, spawnPos, yawRad);
    const audioCar: CarId = v.spec.id;
    this.vehAudio.setCar(audioCar);
    this.vehAudio.setPerspective(this.vehCam.preset === "hood" || this.vehCam.preset === "bumper" ? "cabin" : "exterior");
    this.vehAudio.setActive(true);
    this.rig.setVisible(false);
    this.rig.root.position.copy(v.pos);
    this.rig.groundY = v.pos.y;
    this.crouchToggle = false;
    this.camYaw = v.yaw;
    this.camPitch = 0.14;
    this.activityToast = {
      title: `Drove Out · ${v.spec.maker} ${v.spec.name}`,
      subtitle: "Westgate Bay Streets",
      accent: "#22d3ee",
    };
    this.activityToastTimer = 3.0;
    this.sfx.switchWeapon();
    this.emitHud();
  }

  sleepInBed() {
    const save = loadSave();
    writeSave(save);
    this.health = this.maxHealth;
    for (let i = 0; i < this.weaponAmmo.length; i++) {
      const spec = WEAPONS[i];
      this.weaponAmmo[i].mag = spec.magSize;
      this.weaponAmmo[i].reserve = spec.reserveMax;
    }
    if (this.rig) {
      const curSpec = WEAPONS[this.weaponIdx];
      this.rig.mag = curSpec.magSize;
      this.rig.reserve = curSpec.reserveMax;
    }
    this.cycleTimeOfDay();
    const nextTod = this.level?.timeOfDay ?? "sunset";
    this.activityToast = {
      title: `Rested & Saved · ${TIME_OF_DAY_LABELS[nextTod]}`,
      subtitle: "Progress saved to localStorage · Health & Ammo restored",
      accent: "#60a5fa",
    };
    this.activityToastTimer = 4.2;
    this.emitHud();
  }

  startSurveillanceContract(contractId: string, startHour = 7.1) {
    if (!this.level?.contracts) return false;
    const def = this.level.contracts.startContract(contractId, startHour);
    if (!def) return false;
    this.sfx.interactDone();
    const mc = getMissionCallForSurveillance(contractId);
    if (mc) this.startMissionCall(mc);
    if (this.rig) {
      const rx = def.residence.x;
      const rz = def.residence.z;
      const ry = this.level.groundHeightAt(rx, rz, 8);
      this.cinematicState = {
        kind: "intro",
        codename: `SURVEILLANCE · ${def.code}`,
        title: def.title,
        subtitle: `Target: ${def.targetName} · ${def.residence.district}`,
        accent: "#f59e0b",
        elapsed: 0,
        duration: 4.0,
        startPos: new THREE.Vector3(rx + 28, ry + 18, rz + 28),
        startLook: new THREE.Vector3(rx, ry + 2.2, rz),
        endPos: this.rig.root.position.clone(),
        endLook: this.rig.root.position.clone(),
        usePlayerEnd: true,
      };
    }
    this.emitHud();
    return true;
  }

  abortSurveillanceContract() {
    this.level?.contracts?.abortContract();
    this.emitHud();
  }

  advanceSurveillanceClock(deltaHours = 1.0) {
    if (!this.level?.contracts?.isActive) return;
    this.level.contracts.advanceDayHour(deltaHours);
    this.sfx.ping();
    this.emitHud();
  }

  summonStarterBoat() {
    if (!this.level?.boats || !this.rig) return null;
    const boat = this.level.boats.summonStarterBoatNear(this.rig.root.position);
    if (boat) {
      this.sfx.interactDone();
      this.activityToast = {
        title: "STARTER BOAT DELIVERED",
        subtitle: `${boat.name} moored at nearest coastal water`,
        accent: "#22d3ee",
      };
      this.activityToastTimer = 3.8;
      this.emitHud();
    }
    return boat;
  }

  private spendCredits(cost: number): boolean {
    const save = loadSave();
    if (save.currencies.credits < cost) return false;
    save.currencies.credits -= cost;
    writeSave(save);
    return true;
  }

  private wireOpenWorldCallbacks() {
    if (!this.level || this.mission?.id !== -1) return;
    const { vehicles, pedestrians, wanted, bodyCarry, aircraft } = this.level;
    if (aircraft) {
      aircraft.onRotorDownwash = (pos, overWater, power) => {
        if (overWater) {
          this.fx.waterSplash(pos, 0.38 * power);
        } else {
          const ang = Math.random() * Math.PI * 2;
          const r = 1.2 + Math.random() * 2.4;
          this.fx.vehicleSmoke(new THREE.Vector3(pos.x + Math.cos(ang) * r, pos.y + 0.15, pos.z + Math.sin(ang) * r), false);
        }
      };
    }
    if (vehicles) {
      vehicles.onCarjack = (v) => {
        pedestrians?.spawnEjectedDriver(v.pos.x, v.pos.y, v.pos.z, v.yaw, v);
        wanted?.reportCrime("carjack", v.pos);
        this.activityToast = {
          title: `Carjacked ${v.spec.name}`,
          subtitle: "Driver ejected · Police notified",
          accent: "#f87171",
        };
        this.activityToastTimer = 3.2;
      };
      vehicles.onSmoke = (pos, burning) => {
        this.fx.vehicleSmoke(pos, burning);
      };
      vehicles.onWaterSplash = (pos, intensity) => {
        this.fx.waterSplash(pos, intensity);
      };
      vehicles.onShatter = (pos, kind) => {
        this.fx.impact(pos, new THREE.Vector3(0, 1, 0), kind === "glass" ? "metal" : "concrete");
        this.sfx.ping();
      };
      vehicles.onVehicleExplode = (v) => {
        this.fx.explosion(v.pos, 1.45);
        this.vehAudio.crash(1.0);
        this.camTrauma = Math.min(1, this.camTrauma + 0.55);
        this.shakeX.kick(12);
        this.shakeY.kick(12);
        this.emitNoise(v.pos, 75, 1.6, "gunshot");
        if (vehicles.activeVehicle === v) {
          this.damage(45, Math.random() * Math.PI * 2);
          const exitPos = vehicles.exitVehicle();
          this.vehAudio.setActive(false);
          this.engineHud = null;
          this.rig.setVisible(true);
          if (exitPos) {
            this.rig.root.position.copy(exitPos);
            this.rig.groundY = exitPos.y;
          }
        }
        this.activityToast = {
          title: `${v.spec.name} Wrecked!`,
          subtitle: "Vehicle destroyed",
          accent: "#ef4444",
        };
        this.activityToastTimer = 3.5;
      };
    }
    if (pedestrians) {
      pedestrians.onPedestrianHitByPlayer = () => {
        wanted?.reportCrime("vehicular", this.rig?.root.position ?? { x: 0, z: 0 });
      };
      pedestrians.onPedestrianWounded = (ped, hitPt) => {
        this.fx.bloodBurst(hitPt, undefined, 1.05);
        if (ped.model) {
          this.fx.attachWoundToCharacter(ped.model, Math.max(0.55, Math.min(1.55, hitPt.y - ped.y)));
        }
      };
      pedestrians.onPedestrianKilled = (ped, hitPt, detachedModel, silent) => {
        if (!silent) {
          this.fx.bloodBurst(hitPt, undefined, 1.35);
        }
        if (detachedModel && bodyCarry) {
          bodyCarry.registerDeadBody({
            roleId: ped.roleId,
            x: ped.x,
            y: ped.y,
            z: ped.z,
            yaw: ped.yaw,
            model: detachedModel,
          });
        } else if (!silent) {
          this.fx.spawnBloodPool(ped.x, ped.y, ped.z, 0.92);
        }
      };
      pedestrians.onWeaponBrandishedAtCop = (ped) => {
        wanted?.reportCrime("assault", { x: ped.x, z: ped.z });
        this.activityToast = {
          title: "OFFICER SPOTTED WEAPON",
          subtitle: "Holster [H] · Brandishing firearm in public",
          accent: "#f59e0b",
        };
        this.activityToastTimer = 3.0;
      };
      pedestrians.onBodyWitnessed = (ped) => {
        wanted?.reportCrime("assault", { x: ped.x, z: ped.z });
        this.activityToast = {
          title: "WITNESS SPOTTED BODY!",
          subtitle: "Civilian called 911 — Hide body in trunk or ocean",
          accent: "#ef4444",
        };
        this.activityToastTimer = 3.8;
      };
    }
    if (bodyCarry) {
      bodyCarry.onOceanDisposed = (body, deepSea) => {
        if (this.level?.contracts?.handleOceanDisposed(body, deepSea)) {
          return;
        }
        this.activityToast = {
          title: deepSea ? "BODY DISPOSED AT SEA" : "BODY SUNK IN WATER",
          subtitle: deepSea
            ? "Evidence lost to the deep Pacific · Heat reduced"
            : "Evidence submerged offshore",
          accent: "#0ea5e9",
        };
        this.activityToastTimer = 3.6;
        if (deepSea && wanted && wanted.stars === 1 && wanted.evading) {
          wanted.clearWanted(true);
        }
        this.emitHud();
      };
    }
    if (this.level.contracts) {
      this.level.contracts.onContractStarted = (def) => {
        this.activityToast = {
          title: `SURVEILLANCE · ${def.code} ${def.title.toUpperCase()}`,
          subtitle: `Target: ${def.targetName} · Watch his routine & strike unseen`,
          accent: "#f59e0b",
        };
        this.activityToastTimer = 4.8;
      };
      this.level.contracts.onTargetEliminated = (def, unseen, accident) => {
        this.sfx.interactDone();
        const isVale = def.id === "hit_syndicate_architect";
        this.queueDialogue([
          isVale
            ? { speaker: "Voss", text: "Vale is down. Keys are secure. Dumping the body.", audioUrl: "/audio/story/voss_surv_vale.mp3" }
            : { speaker: "Voss", text: "Target is down. Moving the body offshore.", audioUrl: "/audio/story/voss_surv_down.mp3" },
        ]);
        this.activityToast = {
          title: accident
            ? `ACCIDENT KILL · ${def.targetName} DOWN`
            : unseen
              ? `UNSEEN STRIKE · ${def.targetName} DOWN`
              : `TARGET DOWN · ${def.targetName}`,
          subtitle: "Pick up body [G] -> Car Trunk or Starter Boat [F] -> Dump in Ocean [G]",
          accent: unseen || accident ? "#22c55e" : "#f59e0b",
        };
        this.activityToastTimer = 5.5;
        this.emitHud();
      };
      this.level.contracts.onContractCompleted = ({ def, totalReward, unseen, deepSea, accident }) => {
        this.sfx.interactDone();
        const storyCh = getStoryChapterForSurveillance(def.id);
        const nextCh = getNextChapterAfterSurveillance(def.id);
        if (storyCh?.debriefDialogue?.length) {
          this.queueDialogue(storyCh.debriefDialogue);
        }
        this.activityToast = {
          title: storyCh
            ? `CH ${storyCh.code} CLEARED · ${def.targetName}`
            : `CONTRACT CLEARED · ${def.targetName}`,
          subtitle: `+${totalReward} Cr${accident ? " · Accident Bonus" : ""}${unseen ? " · Unseen Bonus" : ""}${deepSea ? " · Deep Sea" : ""}${nextCh ? ` · Next: Ch ${nextCh.code} ${nextCh.codename}` : ""}`,
          accent: "#22c55e",
        };
        this.activityToastTimer = 6.2;
        this.emitHud();
      };
      this.level.contracts.onSabotageTriggered = (title, subtitle) => {
        this.sfx.interactDone();
        this.activityToast = { title, subtitle, accent: "#fbbf24" };
        this.activityToastTimer = 4.2;
        this.emitHud();
      };
      this.level.contracts.onAccidentExplosion = (epos) => {
        this.fx.explosion(epos, 1.35);
        this.vehAudio.crash(1.0);
        this.shakeX.kick(0.45);
        this.shakeY.kick(0.45);
      };
    }
    if (wanted) {
      wanted.events = {
        onOfficerShot: (from, to, hitPlayer, dmg) => {
          this.fx.tracer(from, to);
          this.sfx.shot(1.05, false);
          if (hitPlayer) this.damage(dmg, Math.random() * Math.PI * 2);
        },
        onOfficerHit: (hitPos, model) => {
          this.fx.bloodBurst(hitPos, undefined, 1.0);
          if (model) this.fx.attachWoundToCharacter(model, 1.18);
        },
        onOfficerDown: (pos, reward, model, yaw, silent) => {
          awardDrivingCredits(reward);
          if (!silent) {
            this.fx.bloodBurst(pos.clone().add(new THREE.Vector3(0, 0.95, 0)), undefined, 1.25);
          }
          if (model && bodyCarry) {
            bodyCarry.registerDeadBody({
              roleId: "police",
              x: pos.x,
              y: pos.y,
              z: pos.z,
              yaw,
              model,
            });
          } else if (!silent) {
            this.fx.spawnBloodPool(pos.x, pos.y, pos.z, 0.92);
          }
          this.level?.collectibles?.spawnDrop(
            Math.random() < 0.35 ? "medkit" : "cash",
            pos.x,
            pos.y,
            pos.z,
            Math.random() < 0.35 ? 25 : 75,
          );
        },
        onChopperDown: (pos, reward) => {
          awardDrivingCredits(reward);
          this.fx.explosion(pos, 2.2);
          this.vehAudio.crash(1.1);
          this.activityToast = {
            title: "POLICE CHOPPER DOWN!",
            subtitle: `Pursuit Helicopter Destroyed · +${reward} Cr`,
            accent: "#fbbf24",
          };
          this.activityToastTimer = 4.2;
        },
        onWantedCleared: (starsCleared, bonus) => {
          awardDrivingCredits(bonus);
          this.activityToast = {
            title: "WANTED LEVEL EVADED",
            subtitle: `${starsCleared}★ Cleared · +${bonus} Cr Evasion Bonus`,
            accent: "#38bdf8",
          };
          this.activityToastTimer = 4.2;
        },
        onStarsChanged: (stars) => {
          if (stars > this.lastWantedStars && this.rig && this.level?.getDistrictAt) {
            const dist = this.level.getDistrictAt(this.rig.root.position.x, this.rig.root.position.z);
            this.level.pedestrians?.voices.speakDispatch(stars, dist?.name ?? "Westgate Bay");
          }
          this.lastWantedStars = stars;
          this.emitHud();
        },
      };
    }
  }

  private handleKeyG() {
    if (!this.rig || !this.level) return;
    const pos = this.level.vehicles?.activeVehicle?.pos ?? this.rig.root.position;
    const activeVeh = this.level.vehicles?.activeVehicle ?? null;
    const activeBoat = this.level.boats?.activeBoat ?? null;
    const activeAir = this.level.aircraft?.activeAircraft ?? null;
    const bodyCarry = this.level.bodyCarry ?? null;
    const terrainAt = (x: number, z: number) =>
      this.level?.heightSystem?.terrainHeightAt(x, z) ?? this.level?.groundHeightAt(x, z, 20) ?? 0;

    // 0a. Dump body overboard from piloted boat
    if (activeBoat && bodyCarry && activeBoat.stowedBody) {
      bodyCarry.dumpBodyIntoWater(activeBoat, activeBoat.pos, activeBoat.yaw, this.fx, this.sfx);
      this.emitHud();
      return;
    }

    // 0a2. Sabotage target vehicle or workplace hazard [G]
    if (!activeVeh && !activeBoat && !activeAir && !bodyCarry?.isCarrying && this.level.contracts?.trySabotage(this.rig.root.position)) {
      this.emitHud();
      return;
    }

    // 0b. On-foot body carry / trunk stash / trunk retrieve / shoreline dump
    if (!activeVeh && !activeBoat && !activeAir && bodyCarry && !this.rig.dead) {
      if (bodyCarry.isCarrying) {
        const trunkVeh = this.level.vehicles
          ? bodyCarry.findNearestTrunkVehicle(this.rig.root.position, this.level.vehicles.vehicles)
          : null;
        if (trunkVeh && bodyCarry.stashInTrunk(trunkVeh, this.fx, this.sfx)) {
          this.rig.carryingBody = false;
          this.activityToast = {
            title: "BODY STASHED IN TRUNK",
            subtitle: `${trunkVeh.spec.name} · Hidden from witnesses`,
            accent: "#f59e0b",
          };
          this.activityToastTimer = 2.8;
          this.emitHud();
          return;
        }
        const dropX = this.rig.root.position.x + Math.sin(this.camYaw) * 1.4;
        const dropZ = this.rig.root.position.z + Math.cos(this.camYaw) * 1.4;
        if (terrainAt(dropX, dropZ) < 0.25) {
          bodyCarry.dumpBodyIntoWater(null, this.rig.root.position, this.camYaw, this.fx, this.sfx);
          this.rig.carryingBody = false;
          this.emitHud();
          return;
        }
        bodyCarry.dropCarriedBody(
          this.rig.root.position,
          this.camYaw,
          (x, z, y) => this.level!.groundHeightAt(x, z, y),
        );
        this.rig.carryingBody = false;
        this.sfx.thud();
        this.emitHud();
        return;
      }

      const groundBody = bodyCarry.findNearestGroundBody(this.rig.root.position);
      if (groundBody && bodyCarry.pickUpBody(groundBody)) {
        this.setHolstered(true);
        this.rig.carryingBody = true;
        this.sfx.thud();
        this.activityToast = {
          title: "CARRYING BODY",
          subtitle: "Hide in car trunk [G], load onto boat [F], or dump in ocean [G]",
          accent: "#f59e0b",
        };
        this.activityToastTimer = 3.6;
        this.emitHud();
        return;
      }

      const trunkVeh = this.level.vehicles
        ? bodyCarry.findNearestTrunkVehicle(this.rig.root.position, this.level.vehicles.vehicles)
        : null;
      if (trunkVeh && (trunkVeh.trunkBodies?.length ?? 0) > 0 && bodyCarry.takeFromTrunk(trunkVeh, this.sfx)) {
        this.setHolstered(true);
        this.rig.carryingBody = true;
        this.activityToast = {
          title: "RETRIEVED BODY FROM TRUNK",
          subtitle: `From ${trunkVeh.spec.name}`,
          accent: "#f59e0b",
        };
        this.activityToastTimer = 2.8;
        this.emitHud();
        return;
      }
    }

    if (this.nearbyHomeStation?.kind === "garage_mod") {
      this.triggerHomeStation("garage_mod");
      return;
    }
    if (this.nearbyHomeStation?.kind === "garage_door") {
      this.driveSafehouseCarOut();
      return;
    }
    if (this.nearbyHomeStation?.kind === "apt_garage_car" && this.nearbyHomeStation.carId) {
      this.driveCarFromBuildingGarage(this.nearbyHomeStation.carId);
      return;
    }

    // 1. Westgate Customs Drive-In Mod Garage
    if (activeVeh && this.level.shops) {
      const garage = this.level.shops.findNearbyGarage(activeVeh.pos);
      if (garage) {
        const needsRepair = activeVeh.hp < activeVeh.maxHp;
        const cost = needsRepair ? 150 : 120;
        if (!this.spendCredits(cost)) {
          this.activityToast = {
            title: garage.name,
            subtitle: `Need ${cost} Cr for Repair & Respray`,
            accent: "#f87171",
          };
          this.activityToastTimer = 3.0;
          this.emitHud();
          return;
        }
        const nextPaint = this.level.shops.nextPaintOption();
        this.level.vehicles?.repairVehicle(activeVeh, nextPaint.hex);
        this.sfx.interactDone();
        this.activityToast = {
          title: `${garage.name}`,
          subtitle: `100% Repaired & Painted ${nextPaint.name} · -${cost} Cr`,
          accent: "#a855f7",
        };
        this.activityToastTimer = 3.6;
        this.emitHud();
        return;
      }
    }

    // 2. 24/7 Westgate Mart Holdup
    if (!activeVeh && this.level.shops) {
      const store = this.level.shops.findNearbyStore(pos);
      if (store && store.robbable) {
        const loot = this.level.shops.triggerRobbery(store.def.id);
        if (loot > 0) {
          awardDrivingCredits(loot);
          this.level.pedestrians?.voices.speak("clerk", "robbery", Math.floor(Math.random() * 100), 3, true);
          this.level.wanted?.reportCrime("robbery", pos);
          const dist = this.level.getDistrictAt?.(pos.x, pos.z);
          this.level.pedestrians?.voices.speakDispatch(Math.max(1, this.level.wanted?.stars ?? 1), dist?.name ?? "Westgate Bay", `Armed robbery at ${store.def.name}`);
          this.sfx.interactDone();
          this.activityToast = {
            title: `ROBBERY · ${store.def.name}`,
            subtitle: `Grabbed +${loot} Cr from register — Police Alerted!`,
            accent: "#ef4444",
          };
          this.activityToastTimer = 4.2;
          this.emitHud();
          return;
        }
      }
    }

    // 3. Street Race Start
    if (activeVeh && this.level.activities) {
      const race = this.level.activities.findNearbyRace(activeVeh.pos);
      if (race) {
        this.level.activities.startRace(race);
        this.vehAudio.radarChime(true);
        this.activityToast = {
          title: `RACE STARTED · ${race.name}`,
          subtitle: `Follow the gold checkpoints · 3 Rivals`,
          accent: "#fbbf24",
        };
        this.activityToastTimer = 4.0;
        this.emitHud();
        return;
      }
    }

    if (this.nearbyContractSpot) {
      this.launchNearbyContract();
      return;
    }

    if (!activeVeh && !activeBoat && !activeAir && this.level.fightPit && !this.level.fightPit.isActive && !this.rig.dead) {
      const pitPrompt = this.level.fightPit.getPromptInfo(pos);
      if (pitPrompt.near) {
        this.setFightPitBookieOpen(!this.fightPitBookieOpen);
        return;
      }
    }
  }

  private ensureFightPitHost(): CombatHost | null {
    if (!this.level) return null;
    if (this.fightPitHost) return this.fightPitHost;
    const host: CombatHost = {
      colliders: this.level.colliders,
      aabbs: this.level.aabbs,
      spatialAABBs: this.level.spatial,
      rayQuery: this.level.spatialColliders
        ? (origin, dir, maxDist) => this.level!.spatialColliders!.queryRay(origin, dir, maxDist, this.rayScratch)
        : undefined,
      groundHeightAt: (x, z, y) => (this.level ? this.level.groundHeightAt(x, z, y) : 0),
      fx: this.fx,
      sfx: this.sfx,
      playerPos: (out: THREE.Vector3) => {
        const r = this.rig?.root.position;
        return r ? out.set(r.x, r.y + this.rig.eyeHeight, r.z) : out.set(0, 1.6, 0);
      },
      playerAlive: () => !this.rig?.dead,
      playerCrouching: () => this.crouchToggle,
      playerSprinting: () => this.rig?.isSprinting ?? false,
      difficultyScale: () => DIFFICULTY_PROFILES[this.activeDifficulty],
      onPlayerHit: (dmg, from, impact) => this.applyPlayerHit(dmg, from, impact),
      onNearMiss: (dir, point) => this.onNearMiss(dir, point),
      onPlayerMeleeHit: (dmg, move, attacker) => this.handleIncomingEnemyMelee(dmg, move, attacker),
      onKilled: () => {},
      onAlert: () => {},
      enemies: () => {
        const active = this.level?.fightPit?.getActiveEnemy();
        return active ? [active] : [];
      },
      mission: OPEN_WORLD_MISSION,
    };
    this.fightPitHost = host;
    return host;
  }

  private checkDistrictDiscovery(pos: THREE.Vector3) {
    if (!this.level?.activities) return;
    const distInfo = this.level.getDistrictAt?.(pos.x, pos.z);
    if (!distInfo || this.level.activities.discoveredDistricts.has(distInfo.id)) return;
    this.level.activities.discoveredDistricts.add(distInfo.id);
    const isNew = recordDiscoveredDistrict(distInfo.id);
    if (isNew && this.level.activities.discoveredDistricts.size > 1) {
      awardDrivingCredits(75);
      this.activityToast = {
        title: `Discovered ${distInfo.name}`,
        subtitle: `${distInfo.subtitle} · +75 Cr`,
        accent: "#34d399",
      };
      this.activityToastTimer = 4.0;
    }
  }

  private updateOpenWorldInteractions(dt: number, pos: THREE.Vector3, speed: number, driving: boolean) {
    if (!this.level || this.mission?.id !== -1) return;
    this.level.shops?.update(dt);

    const terrainAt = (x: number, z: number) =>
      this.level?.heightSystem?.terrainHeightAt(x, z) ?? this.level?.groundHeightAt(x, z, 20) ?? 0;

    if (this.level.bodyCarry && this.rig) {
      this.rig.carryingBody = this.level.bodyCarry.isCarrying;
      this.level.bodyCarry.update(
        dt,
        this.rig.root.position,
        this.rig.bodyYaw,
        this.crouchToggle,
        driving,
        this.level.vehicles?.vehicles ?? [],
        this.level.boats?.boats ?? [],
        (x, z, y) => this.level!.groundHeightAt(x, z, y),
        terrainAt,
        this.fx,
        this.sfx,
      );
    }

    if (this.level.pedestrians && this.rig) {
      this.level.pedestrians.updatePlayerAwareness(dt, {
        x: pos.x,
        y: pos.y,
        z: pos.z,
        yaw: this.camYaw,
        weaponDrawn: !driving && !this.holstered && !this.rig.dead,
        ads: !driving && (this.mouseR || this.uiHeld.ads),
        carryingBody: !driving && !!this.level.bodyCarry?.isCarrying,
        crouching: !driving && this.crouchToggle,
      });
    }

    if (this.binocularsOpen) {
      const bDir = new THREE.Vector3();
      this.camera.getWorldDirection(bDir);
      this.raycaster.set(this.camera.position, bDir);
      this.raycaster.far = 360;
      const bTargets = this.level?.spatialColliders
        ? this.level.spatialColliders.queryRay(this.camera.position, bDir, 360, this.rayScratch)
        : this.world.colliders;
      const bHits = this.raycaster.intersectObjects(bTargets, false);
      this.binocularsRangeM = bHits.length > 0 ? Math.round(bHits[0].distance) : 360;
      this.level.contracts?.tagTargetFromAim(this.camera.position, bDir);
    }

    if (this.level.contracts) {
      this.level.contracts.update(dt, pos, !driving && (this.mouseR || this.uiHeld.ads), this.binocularsOpen);
    }
    if (this.level.fightPit && this.rig) {
      const pitHost = this.ensureFightPitHost();
      if (pitHost) {
        const wasActive = this.fightPitHud?.active ?? false;
        this.fightPitHud = this.level.fightPit.update(
          dt,
          performance.now() * 0.001,
          this.rig,
          this.health,
          pitHost,
          {
            onPurseWon: (def, totalCreditsWon, streakPct) => {
              this.health = Math.min(this.maxHealth, this.health + 45);
              for (const [stat, xp] of Object.entries(def.xpRewards)) {
                if (xp && xp > 0) this.trainBodyStat(stat as BodyStatId, xp);
              }
              this.sfx.statUp();
              this.activityToast = {
                title: `IRON PIT KNOCKOUT · +$${totalCreditsWon.toLocaleString()}`,
                subtitle: streakPct > 0 ? `Defeated ${def.alias} · +${streakPct}% Streak Bonus` : `Defeated ${def.alias} · Strength, Toughness & Agility XP`,
                accent: "#f59e0b",
              };
              this.activityToastTimer = 4.6;
              this.emitHud();
            },
            onPlayerTko: () => {
              this.health = Math.min(this.maxHealth, 40);
              this.rig?.root.position.set(
                FIGHT_PIT_CENTER.exitX,
                this.level?.fightPit?.groundY ?? pos.y,
                FIGHT_PIT_CENTER.exitZ,
              );
              this.activityToast = {
                title: "TKO — REFEREE STOPPED BOUT",
                subtitle: "Train Strength & Toughness, then step back into the Iron Pit",
                accent: "#ef4444",
              };
              this.activityToastTimer = 4.0;
              this.emitHud();
            },
            onBetSettled: (won, title, detail) => {
              this.activityToast = {
                title,
                subtitle: detail,
                accent: won ? "#22c55e" : "#ef4444",
              };
              this.activityToastTimer = 4.4;
              this.emitHud();
            },
          },
        );
        if (wasActive && !this.fightPitHud.active && !this.prePitHolstered) {
          this.holstered = false;
          this.rig.setHolstered(false);
        }
      }
    }
    const activeHydrants = this.level.openWorld?.props.getActiveHydrants(performance.now() * 0.001, pos.x, pos.z) ?? [];
    for (let i = 0; i < activeHydrants.length; i++) {
      const h = activeHydrants[i];
      this.fx.hydrantSpray(new THREE.Vector3(h.x, h.y, h.z));
    }

    const weatherDarkness = this.level.weather
      ? Math.max(this.level.weather.rain * 0.55, this.level.weather.snow * 0.45)
      : 0;
    const todDarkness = this.level.getTimeOfDayDarkness?.() ?? 0;
    const darkness = Math.min(1, Math.max(weatherDarkness, todDarkness));
    const wantedSiren = this.level.wanted?.update(dt, pos, speed, driving, this.camera, darkness) ?? 0;
    const playerSiren = this.level.vehicles?.activeVehicle?.sirenOn ? 1 : 0;
    this.vehAudio.updateAmbience(dt, pos.x, pos.z, Math.max(wantedSiren, playerSiren), this.level.wanted?.stars ?? 0, pos.y, speed);

    const pickup = this.level.collectibles?.update(dt, pos);
    if (pickup) {
      if (pickup.kind === "medkit") {
        this.health = Math.min(this.maxHealth, this.health + pickup.value);
        this.activityToast = {
          title: "MEDKIT PICKUP",
          subtitle: `+${pickup.value} Health Restored`,
          accent: "#38bdf8",
        };
      } else if (pickup.kind === "stash") {
        const allDone = pickup.stashesFound >= pickup.totalStashes;
        const reward = pickup.value + (allDone ? 2500 : 0);
        awardDrivingCredits(reward);
        this.activityToast = {
          title: allDone ? "ALL 15 STASHES FOUND!" : `HIDDEN STASH ${pickup.stashesFound}/${pickup.totalStashes}`,
          subtitle: `+${reward} Cr`,
          accent: "#fbbf24",
        };
      } else {
        awardDrivingCredits(pickup.value);
        this.activityToast = {
          title: "CASH PICKUP",
          subtitle: `+${pickup.value} Cr`,
          accent: "#22c55e",
        };
      }
      this.sfx.interactDone();
      this.activityToastTimer = 3.2;
      this.emitHud();
    }

    if (this.level.randomEvents) {
      const ev = this.level.randomEvents.update(dt, pos, driving);
      if (ev.spawned) {
        this.activityToast = {
          title: `RANDOM EVENT · ${ev.spawned.title}`,
          subtitle: "Check the flashing icon on your minimap!",
          accent: "#38bdf8",
        };
        this.activityToastTimer = 4.5;
      } else if (ev.outcome) {
        awardDrivingCredits(ev.outcome.reward);
        if (ev.outcome.crime) {
          this.level.wanted?.reportCrime(ev.outcome.crime, pos);
        }
        this.sfx.interactDone();
        this.activityToast = {
          title: ev.outcome.title,
          subtitle: `${ev.outcome.detail} · +${ev.outcome.reward} Cr`,
          accent: ev.outcome.crime ? "#f59e0b" : "#34d399",
        };
        this.activityToastTimer = 4.5;
      }
    }

    // Update contextual prompt pill
    const bodyCarry = this.level.bodyCarry ?? null;
    const activeBoat = this.level.boats?.activeBoat ?? null;

    let nextPrompt: { key: "F" | "G"; label: string; accent: string } | null = null;
    if (activeBoat && activeBoat.stowedBody) {
      const deepSea = terrainAt(activeBoat.pos.x, activeBoat.pos.z) < -1.2;
      nextPrompt = {
        key: "G",
        label: deepSea
          ? "Dump Body into Deep Ocean"
          : "Dump Body Overboard (Go farther offshore for Deep Sea)",
        accent: "#0ea5e9",
      };
    }
    if (!nextPrompt && !driving && !bodyCarry?.isCarrying && this.level.contracts) {
      const sabLabel = this.level.contracts.getNearbySabotagePrompt(pos);
      if (sabLabel) {
        nextPrompt = { key: "G", label: sabLabel, accent: "#fbbf24" };
      }
    }
    if (!nextPrompt && !driving && bodyCarry) {
      if (bodyCarry.isCarrying) {
        const trunkVeh = this.level.vehicles
          ? bodyCarry.findNearestTrunkVehicle(pos, this.level.vehicles.vehicles)
          : null;
        const nearBoat = this.level.boats?.findNearestEnterable(pos) ?? null;
        const dropX = pos.x + Math.sin(this.camYaw) * 1.4;
        const dropZ = pos.z + Math.cos(this.camYaw) * 1.4;
        if (trunkVeh && (trunkVeh.trunkBodies?.length ?? 0) < 2) {
          nextPrompt = {
            key: "G",
            label: `Stash Body in ${trunkVeh.spec.name} Trunk`,
            accent: "#f59e0b",
          };
        } else if (nearBoat && !nearBoat.stowedBody) {
          nextPrompt = {
            key: "F",
            label: `Board ${nearBoat.name} with Body`,
            accent: "#0ea5e9",
          };
        } else if (terrainAt(dropX, dropZ) < 0.25) {
          nextPrompt = {
            key: "G",
            label: "Dump Body into Water",
            accent: "#0ea5e9",
          };
        } else {
          nextPrompt = {
            key: "G",
            label: "Drop Body",
            accent: "#f59e0b",
          };
        }
      } else {
        const groundBody = bodyCarry.findNearestGroundBody(pos);
        if (groundBody) {
          nextPrompt = {
            key: "G",
            label: "Pick Up Body",
            accent: "#f59e0b",
          };
        } else {
          const trunkVeh = this.level.vehicles
            ? bodyCarry.findNearestTrunkVehicle(pos, this.level.vehicles.vehicles)
            : null;
          if (trunkVeh && (trunkVeh.trunkBodies?.length ?? 0) > 0) {
            nextPrompt = {
              key: "G",
              label: `Take Body from ${trunkVeh.spec.name} Trunk (${trunkVeh.trunkBodies!.length})`,
              accent: "#f59e0b",
            };
          }
        }
      }
    }
    if (!nextPrompt && driving && this.level.shops) {
      const garage = this.level.shops.findNearbyGarage(pos);
      if (garage) {
        nextPrompt = { key: "G", label: `${garage.name} · Repair & Paint ($150)`, accent: "#a855f7" };
      }
    }
    if (!nextPrompt && driving && this.level.activities) {
      const race = this.level.activities.findNearbyRace(pos);
      if (race) {
        nextPrompt = { key: "G", label: `Start ${race.name} ($${race.reward1st} 1st)`, accent: "#fbbf24" };
      }
    }
    if (!nextPrompt && !driving && this.level.shops) {
      const store = this.level.shops.findNearbyStore(pos);
      if (store) {
        const fLabel =
          this.health < this.maxHealth
            ? "[F] Snack +35 HP ($25)"
            : this.armor < this.maxArmor
              ? "[F] Kevlar Vest +50 ($150)"
              : "[F] Store";
        nextPrompt = store.robbable
          ? { key: "G", label: `${store.def.name} · ${fLabel} / [G] Hold Up`, accent: "#22c55e" }
          : { key: "F", label: `${store.def.name} · ${fLabel}`, accent: "#22c55e" };
      }
    }
    if (!nextPrompt && !driving && this.level.fightPit && !this.level.fightPit.isActive) {
      const pitPrompt = this.level.fightPit.getPromptInfo(pos);
      if (pitPrompt.near) {
        nextPrompt = {
          key: "F",
          label: pitPrompt.text.replace(/^\[[EF]\]\s*/, ""),
          accent: "#f59e0b",
        };
      }
    }
    if ((nextPrompt?.label ?? null) !== (this.nearbyPrompt?.label ?? null)) {
      this.nearbyPrompt = nextPrompt;
      this.emitHud();
    } else {
      this.nearbyPrompt = nextPrompt;
    }
  }

  private setParachuteActive(active: boolean) {
    this.parachuting = active;
    if (!this.rig) return;
    if (active) {
      if (!this.parachuteMesh) {
        const g = new THREE.Group();
        const canopy = new THREE.Mesh(
          new THREE.SphereGeometry(2.1, 14, 8, 0, Math.PI * 2, 0, Math.PI * 0.48),
          new THREE.MeshStandardMaterial({
            color: 0xf97316,
            roughness: 0.55,
            side: THREE.DoubleSide,
          }),
        );
        canopy.position.y = 3.25;
        const lineMat = new THREE.MeshBasicMaterial({ color: 0xe2e8f0 });
        const lineGeo = new THREE.CylinderGeometry(0.014, 0.014, 2.2, 4);
        for (const [lx, lz] of [[-1.3, 0], [1.3, 0], [0, -1.3], [0, 1.3]]) {
          const line = new THREE.Mesh(lineGeo, lineMat);
          line.position.set(lx * 0.55, 2.25, lz * 0.55);
          line.rotation.z = -lx * 0.35;
          line.rotation.x = lz * 0.35;
          g.add(line);
        }
        g.add(canopy);
        this.parachuteMesh = g;
      }
      this.rig.root.add(this.parachuteMesh);
      this.parachuteMesh.visible = true;
    } else if (this.parachuteMesh) {
      this.parachuteMesh.visible = false;
      this.parachuteMesh.removeFromParent();
    }
  }

  private detonateAt(pos: THREE.Vector3, radius = 9.5, depth = 0) {
    this.fx.explosion(pos, 1.9);
    this.vehAudio.crash(1.3);
    this.camTrauma = Math.min(1, this.camTrauma + 0.65);
    this.shakeX.kick(14);
    this.shakeY.kick(14);
    this.emitNoise(pos, 85, 1.7, "gunshot");
    this.level?.wanted?.reportCrime("gunfire", pos);

    // Chain-reaction nearby vehicles & explosives
    if (this.level?.vehicles) {
      for (const v of this.level.vehicles.vehicles) {
        const d = v.pos.distanceTo(pos);
        if (d < radius) {
          this.level.vehicles.hitVehicleAtPoint(v.pos.x, v.pos.y + 0.6, v.pos.z, Math.round(120 * (1 - d / radius)), true);
        }
      }
    }
    if (depth < 3 && this.level?.collectibles) {
      const chained = this.level.collectibles.detonateExplosivesNear(pos, radius * 0.85);
      for (const cp of chained) {
        this.detonateAt(cp, radius, depth + 1);
      }
    }
    if (depth < 3 && this.world?.colliders) {
      for (const col of this.world.colliders) {
        const eb = col.userData?.explosiveBarrel as { hp: number; exploded: boolean; vis: THREE.Object3D; col: THREE.Object3D } | undefined;
        if (!eb || eb.exploded) continue;
        const wp = new THREE.Vector3();
        col.getWorldPosition(wp);
        if (wp.distanceTo(pos) < radius * 0.85) {
          eb.hp = 0;
          eb.exploded = true;
          eb.vis.visible = false;
          eb.col.visible = false;
          this.level?.spatialColliders?.remove(eb.col);
          this.detonateAt(wp, radius, depth + 1);
        }
      }
    }
    if (this.level?.wanted) {
      for (const o of this.level.wanted.officers) {
        if (!o.dead && Math.hypot(o.x - pos.x, o.z - pos.z) < radius) {
          this.level.wanted.hitAtPoint(o.x, o.y + 1.0, o.z, 120);
        }
      }
    }
    if (this.level?.pedestrians) {
      this.level.pedestrians.alertPanic(pos, 55);
    }
  }

  private fireDriveByShot(originPos: THREE.Vector3) {
    if (this.driveByCd > 0 || !this.rig) return;
    const w = WEAPONS[this.weaponIdx];
    const st = this.weaponAmmo[this.weaponIdx];
    if (!st || st.mag <= 0) return;
    st.mag--;
    this.rig.mag = st.mag;
    this.driveByCd = Math.max(0.11, 60 / Math.max(120, w.rpm));
    const muzzle = new THREE.Vector3(originPos.x, originPos.y + 1.18, originPos.z);
    const dir = new THREE.Vector3(0, 0, -1).applyQuaternion(this.camera.quaternion).normalize();
    const end = muzzle.clone().addScaledVector(dir, 120);
    const steps = 48;
    for (let si = 1; si <= steps; si++) {
      const d = (120 * si) / steps;
      const px = muzzle.x + dir.x * d;
      const py = muzzle.y + dir.y * d;
      const pz = muzzle.z + dir.z * d;
      if (this.level?.wanted?.hitAtPoint(px, py, pz, w.damage)) {
        this.hitMarker = 0.2;
        this.sfx.hit();
        end.set(px, py, pz);
        break;
      }
      if (this.level?.contracts?.hitAtPoint(px, py, pz, w.damage, false, originPos)) {
        this.hitMarker = 0.22;
        this.sfx.hit();
        this.fx.bloodBurst(new THREE.Vector3(px, py, pz), undefined, 1.0);
        end.set(px, py, pz);
        break;
      }
      if (this.level?.pedestrians?.hitAtPoint(px, py, pz, 0.72, w.damage)) {
        this.hitMarker = 0.18;
        this.level.wanted?.reportCrime("assault", { x: px, z: pz });
        end.set(px, py, pz);
        break;
      }
    }
    if (this.level?.collectibles) {
      const driveBarrel = this.level.collectibles.hitExplosiveAlongRay(muzzle, dir, muzzle.distanceTo(end), w.damage);
      if (driveBarrel) {
        if (driveBarrel.exploded) this.detonateAt(driveBarrel.point, 9.5);
        else this.fx.impact(driveBarrel.point, dir.clone().negate(), "metal");
        end.copy(driveBarrel.point);
      }
    }
    const driveByVehDmg = Math.max(1.2, w.damage * (w.pellets > 1 ? 0.095 : 0.11));
    const driveVehHit = this.level?.vehicles?.hitVehicleAlongRay(
      muzzle,
      dir,
      muzzle.distanceTo(end),
      driveByVehDmg,
      this.level?.vehicles?.activeVehicle ?? null,
    );
    if (driveVehHit) {
      if (driveVehHit.hitGlass) {
        this.fx.glassBurst(driveVehHit.point);
        this.sfx.glassShatter();
      } else {
        this.fx.impact(driveVehHit.point, driveVehHit.normal, "metal");
      }
      end.copy(driveVehHit.point);
    }
    this.fx.tracer(muzzle, end);
    this.sfx.shot(w.soundPitch, false);
    this.level?.wanted?.reportCrime("gunfire", originPos);
  }

  /* ---- vehicle mounting ------------------------------------------------
     Getting in and out is a real, IK-driven body animation: walk to the door, open it,
     knee up on the sill, duck under the roof, lower onto the seat, door shut. Exiting runs
     the same beats backwards. The player, the police and pedestrians all use this path.
  --------------------------------------------------------------------- */

  /** standing hip height of the player's body — keeps the "stood beside the car" poses right */
  private playerHipHeight(): number {
    const bones = this.rig?.vehicleBones;
    if (!bones) return 0.97;
    const hip = bones.hips.getWorldPosition(new THREE.Vector3());
    return clamp(hip.y - this.rig.root.position.y, 0.72, 1.3);
  }

  private beginVehicleMount(v: DriveableVehicle): void {
    const vehicles = this.level?.vehicles;
    if (!vehicles || !this.rig) return;
    const car = seatCarOf(v);
    const doorLocal = doorLocalFor(car);
    const anchors = driverAnchors(car, undefined, doorLocal);
    const hipH = this.playerHipHeight();
    vehicles.claimForPlayer(v);
    vehicles.setDoorAmount(v, 0);
    this.mountAnchors = anchors;
    this.mountVehicle = v;
    this.seatDoor = doorLocal;
    this.mountAnim = new MountAnimation(anchors, "enter", hipH);
    this.mountApproach = null;
    // if he is not already at the door, let him walk the last couple of metres
    const flat = new THREE.Vector3(anchors.doorOut.x - this.rig.root.position.x, 0, anchors.doorOut.z - this.rig.root.position.z);
    if (flat.length() > 0.45) this.mountApproach = { target: anchors.doorOut.clone(), walk: 0 };
    else this.plantAtDoor(anchors);
    this.rig.setVisible(true);
    this.rig.input.move.set(0, 0, 0);
    this.rig.input.sprint = false;
    this.crouchToggle = false;
    this.nearbyVehicleName = null;
  }

  private plantAtDoor(anchors: MountAnchors): void {
    const rig = this.rig;
    rig.root.position.set(anchors.doorOut.x, anchors.doorOut.y, anchors.doorOut.z);
    rig.root.rotation.y = anchors.yaw;
    rig.groundY = anchors.doorOut.y;
    rig.aimYaw = anchors.yaw;
    rig.vel.set(0, 0, 0);
    rig.vy = 0;
    rig.root.updateMatrixWorld(true);
  }

  /** advance a get-in / get-out animation; returns true while the player is locked in it */
  private updateVehicleMount(dt: number, gripScale: number, darkness: number): boolean {
    const anim = this.mountAnim;
    const rig = this.rig;
    if (!anim || !rig) return false;
    const vehicles = this.level?.vehicles ?? null;
    const v = this.mountVehicle;
    // keep the rest of the street alive while the player is busy with a door
    if (vehicles) vehicles.update(dt, { throttle: 0, steer: 0, handbrake: false }, rig.root.position, gripScale, this.camera, darkness);

    // phase 0 — walk the last stretch to the driver's door
    if (this.mountApproach) {
      const to = this.mountApproach.target.clone().sub(rig.root.position);
      to.y = 0;
      const d = to.length();
      if (d < 0.28) {
        this.mountApproach = null;
        this.plantAtDoor(anim.anchors);
      } else {
        to.normalize();
        rig.input.move.copy(to);
        rig.input.sprint = d > 1.6;
        rig.input.ads = false;
        rig.setCombatBlock(false);
        rig.aimYaw = Math.atan2(to.x, to.z);
        this.mountApproach.walk += dt;
        rig.update(dt, this.level?.groundHeightAt(rig.root.position.x, rig.root.position.z, rig.root.position.y) ?? rig.groundY);
        return true;
      }
    }

    const running = anim.update(dt);
    // no rifle in your hands while you climb through a door
    if (rig.rifle.group.visible) rig.rifle.group.visible = false;
    rig.root.rotation.y = anim.frame.yaw;
    rig.input.move.set(0, 0, 0);
    rig.input.sprint = false;
    rig.input.ads = false;
    rig.setCombatBlock(false);
    rig.update(dt, rig.root.position.y);
    rig.root.position.copy(anim.root);
    rig.root.updateMatrixWorld(true);
    rig.applyVehiclePose(anim.frame);
    if (v && vehicles) vehicles.setDoorAmount(v, doorAmountFor(anim.mode, anim.t / anim.duration));
    if (running) return true;

    // finished
    this.mountAnim = null;
    if (v && vehicles) vehicles.releaseDoor(v);
    if (anim.mode === "enter" && v) {
      this.seatAnchors = this.mountAnchors;
      this.mountAnchors = null;
      this.completeVehicleEntry(v);
    } else {
      this.mountAnchors = null;
      this.mountVehicle = null;
      this.seatAnchors = null;
      this.seatDoor = null;
      rig.setVisible(true);
      rig.vel.set(0, 0, 0);
      rig.vy = 0;
      rig.groundY = rig.root.position.y;
      this.emitHud();
    }
    return false;
  }

  private beginVehicleDismount(vehicles: WestgateVehicleManager): void {
    const v = vehicles.activeVehicle;
    const rig = this.rig;
    if (!v || !rig) return;
    if (!this.seatDoor) this.seatDoor = doorLocalFor(seatCarOf(v));
    const anchors = this.seatAnchors ?? driverAnchors(seatCarOf(v), undefined, this.seatDoor);
    const hipH = this.playerHipHeight();
    // freeze the driving pose so the first frame of the exit blends from the wheel, not from a stand
    rig.setVisible(true);
    rig.root.position.copy(anchors.seatRoot);
    rig.root.rotation.y = anchors.yaw;
    rig.root.updateMatrixWorld(true);
    sampleSeated(anchors, this.mountFrame, v.steerAngle, 0);
    rig.applyVehiclePose(this.mountFrame);
    this.mountAnchors = anchors;
    this.mountVehicle = v;
    this.mountAnim = new MountAnimation(anchors, "exit", hipH);
    this.mountApproach = null;
    this.seatAnchors = null;
    vehicles.setDoorAmount(v, 0);
    vehicles.exitVehicle();
    this.vehAudio.setActive(false);
    this.engineHud = null;
    this.crouchToggle = false;
    this.nearbyVehicleName = null;
    this.emitHud();
  }

  /** the player is seated at the wheel: keep the body posed on the seat while the car moves */
  private posePlayerSeated(dt: number, steer: number, throttle: number): void {
    const rig = this.rig;
    const vehicles = this.level?.vehicles;
    const v = vehicles?.activeVehicle;
    const anchorStore = this.seatAnchors;
    if (!rig || !v || !anchorStore) return;
    // anchors follow the car, so the body stays locked to the seat as it drives
    driverAnchors(seatCarOf(v), anchorStore, this.seatDoor);
    rig.setVisible(true);
    if (rig.rifle.group.visible) rig.rifle.group.visible = false;
    rig.root.position.copy(anchorStore.seatRoot);
    rig.root.rotation.y = v.yaw;
    rig.input.move.set(0, 0, 0);
    rig.input.sprint = false;
    rig.input.ads = false;
    rig.update(dt, anchorStore.seatRoot.y);
    rig.root.updateMatrixWorld(true);
    sampleSeated(anchorStore, this.mountFrame, steer, throttle);
    rig.applyVehiclePose(this.mountFrame);
  }

  private completeVehicleEntry(nearV: DriveableVehicle): void {
    const vehicles = this.level?.vehicles;
    if (!vehicles || !this.rig) return;
    vehicles.enterVehicle(nearV);
    // the climb-in animation already opened and shut the door; do not pulse it again
    nearV.doorTimer = 0;
    const audioCar: CarId = nearV.spec.id;
    this.vehAudio.setCar(audioCar);
    this.vehAudio.setPerspective(this.vehCam.preset === "hood" || this.vehCam.preset === "bumper" ? "cabin" : "exterior");
    this.vehAudio.setActive(true);
    this.rig.setVisible(true);
    this.crouchToggle = false;
    this.camYaw = nearV.yaw;
    this.yaw = nearV.yaw;
    this.camPitch = 0.08;
    this.freeYaw = 0;
    this.freePitch = 0;
    this.freeIdle = 0;
    this.emitHud();
  }

  private tryToggleVehicle() {
    if (this.phase !== "ready" || this.paused || !this.rig || this.rig.dead) return;
    // mid-animation: the body is busy climbing in or out
    if (this.mountAnim) return;
    const vehicles = this.level?.vehicles;
    if (!vehicles) return;
    // Don't hijack [F] when holding/standing over a mission interactable
    if (this.activeInteract && !this.activeInteract.done) return;

    const airMgr = this.level?.aircraft;
    if (airMgr?.activeAircraft) {
      const res = airMgr.exitAircraft();
      this.rig.setVisible(true);
      if (res) {
        this.rig.root.position.copy(res.pos);
        this.rig.groundY = res.pos.y;
        if (res.altitudeAboveGround > 12) {
          this.setParachuteActive(true);
          this.activityToast = {
            title: "PARACHUTE DEPLOYED",
            subtitle: "Steer with WASD while gliding down",
            accent: "#f97316",
          };
          this.activityToastTimer = 3.5;
        }
      }
      this.emitHud();
      return;
    }

    const boatMgr = this.level?.boats;
    const bodyCarry = this.level?.bodyCarry ?? null;
    if (boatMgr?.activeBoat) {
      const boatRef = boatMgr.activeBoat;
      const tookBody = bodyCarry?.disembarkBoatWithBody(boatRef) ?? false;
      const exitPos = boatMgr.exitBoat();
      this.rig.setVisible(true);
      if (tookBody) {
        this.setHolstered(true);
        this.rig.carryingBody = true;
      }
      if (exitPos) {
        this.rig.root.position.copy(exitPos);
        this.rig.groundY = exitPos.y;
      }
      this.emitHud();
      return;
    }

    if (vehicles.activeVehicle) {
      this.beginVehicleDismount(vehicles);
      return;
    }

    // Check 24/7 Westgate Mart snack or Kevlar armor vest purchase on [F]
    if (this.mission?.id === -1 && this.level?.shops) {
      const store = this.level.shops.findNearbyStore(this.rig.root.position);
      if (store) {
        if (this.health < this.maxHealth) {
          if (this.spendCredits(25)) {
            this.health = Math.min(this.maxHealth, this.health + 35);
            this.sfx.interactDone();
            this.activityToast = {
              title: store.def.name,
              subtitle: "Bought Sprunk & Snack · +35 HP (-25 Cr)",
              accent: "#22c55e",
            };
            this.activityToastTimer = 2.8;
            this.emitHud();
            return;
          }
        } else if (this.armor < this.maxArmor) {
          if (this.spendCredits(150)) {
            this.armor = Math.min(this.maxArmor, this.armor + 50);
            this.sfx.interactDone();
            this.activityToast = {
              title: store.def.name,
              subtitle: "Equipped Kevlar Body Armor · +50 Armor (-150 Cr)",
              accent: "#38bdf8",
            };
            this.activityToastTimer = 2.8;
            this.emitHud();
            return;
          }
        } else {
          this.activityToast = {
            title: store.def.name,
            subtitle: "Vitals & Armor full · Press [G] to hold up register",
            accent: "#22c55e",
          };
          this.activityToastTimer = 2.6;
          this.emitHud();
          return;
        }
      }
    }

    // Prioritize building doors, beds, closets, and workbenches on [F]
    const nearStation = this.nearbyHomeStation;
    const nearV = vehicles.findNearestEnterable(this.rig.root.position);
    if (nearStation && (nearStation.kind !== "garage_mod" || !nearV)) {
      this.triggerHomeStation();
      return;
    }

    // Iron Pit enter/forfeit on [F]
    if (this.level?.fightPit && !vehicles.activeVehicle && !this.level.boats?.activeBoat && !this.level.aircraft?.activeAircraft) {
      if (this.level.fightPit.isBoutInProgress) {
        const wasSpec = this.fightPitHud?.mode === "spectator";
        this.level.fightPit.forfeit(this.rig);
        if (!wasSpec) {
          this.holstered = this.prePitHolstered;
          this.rig.setHolstered(this.holstered);
        }
        this.activityToast = {
          title: wasSpec ? "LEFT RINGSIDE" : "BOUT FORFEITED",
          subtitle: wasSpec ? "Spectator bout closed" : "You stepped out of the Iron Pit",
          accent: "#94a3b8",
        };
        this.activityToastTimer = 2.6;
        this.emitHud();
        return;
      }
      const prompt = this.level.fightPit.getPromptInfo(this.rig.root.position);
      if (prompt.near && !this.level.fightPit.isActive && !nearV) {
        this.setFightPitBookieOpen(false);
        this.prePitHolstered = this.holstered;
        this.setHolstered(true);
        const host = this.ensureFightPitHost();
        if (host) {
          void this.level.fightPit.startBout(host, this.rig);
          this.activityToast = {
            title: `IRON PIT · BOUT ${prompt.tier.tier}`,
            subtitle: `vs ${prompt.tier.alias} · Purse $${prompt.tier.purse.toLocaleString()}`,
            accent: "#f59e0b",
          };
          this.activityToastTimer = 2.8;
          this.emitHud();
        }
        return;
      }
    }

    if (nearV) {
      if (bodyCarry?.isCarrying) {
        if (bodyCarry.stashInTrunk(nearV, this.fx, this.sfx)) {
          this.rig.carryingBody = false;
          this.activityToast = {
            title: "STASHED BODY IN TRUNK",
            subtitle: `${nearV.spec.name} · Press [G] near trunk later to retrieve`,
            accent: "#f59e0b",
          };
          this.activityToastTimer = 3.2;
        } else {
          this.activityToast = {
            title: "TRUNK FULL",
            subtitle: "Drop body [G] before driving this vehicle",
            accent: "#ef4444",
          };
          this.activityToastTimer = 2.6;
          this.emitHud();
          return;
        }
      }
      this.beginVehicleMount(nearV);
      return;
    }

    const nearAir = airMgr?.findNearestEnterable(this.rig.root.position) ?? null;
    if (nearAir && airMgr) {
      airMgr.enterAircraft(nearAir);
      this.rig.setVisible(false);
      this.crouchToggle = false;
      this.camYaw = nearAir.yaw;
      this.activityToast = {
        title: `Piloting ${nearAir.name}`,
        subtitle: nearAir.kind === "helicopter"
          ? "Space/Shift: Lift · W/S/A/D: Pitch/Roll · Q/E: Yaw · F: Bail Out"
          : "Space: Throttle · W/S/A/D: Pitch/Roll · Q/E: Rudder · F: Bail Out",
        accent: "#38bdf8",
      };
      this.activityToastTimer = 4.5;
      this.emitHud();
      return;
    }

    const nearBoat = boatMgr?.findNearestEnterable(this.rig.root.position) ?? null;
    if (nearBoat && boatMgr) {
      let loadedBody = false;
      if (bodyCarry?.isCarrying) {
        loadedBody = bodyCarry.boardBoatWithCarriedBody(nearBoat);
        if (loadedBody) this.rig.carryingBody = false;
      }
      boatMgr.enterBoat(nearBoat);
      this.rig.setVisible(false);
      this.crouchToggle = false;
      this.camYaw = nearBoat.yaw;
      this.activityToast = {
        title: loadedBody ? `Loaded Body · ${nearBoat.name}` : `Piloting ${nearBoat.name}`,
        subtitle: loadedBody || nearBoat.stowedBody
          ? "Sail out to deep water & press [G] to dump body overboard"
          : "W/S: Throttle · A/D: Steer · F: Disembark",
        accent: "#0ea5e9",
      };
      this.activityToastTimer = 4.2;
      this.emitHud();
      return;
    }

    if (this.mission?.id === -1 && this.nearbyContractSpot) {
      this.launchNearbyContract();
      return;
    }

    // Talk to nearby pedestrian with [F] when on foot
    this.level?.pedestrians?.interactNearest(this.rig.root.position.x, this.rig.root.position.z);
  }

  honkVehicleHorn() {
    const av = this.level?.vehicles?.activeVehicle;
    if (!av || this.hornCd > 0) return;
    this.hornCd = 0.35;
    this.vehAudio.horn(0.28);
    this.level?.pedestrians?.onVehicleHorn(av.pos.x, av.pos.z);
  }

  private handleContractSpotProximity(pos: THREE.Vector3, dt: number) {
    if (this.autoContractCooldown > 0) this.autoContractCooldown = Math.max(0, this.autoContractCooldown - dt);
    if (
      !this.level?.activities ||
      this.activeContract ||
      this.phase !== "ready" ||
      this.paused ||
      this.level.activities.getActiveRaceState() ||
      (this.level.contracts && this.level.contracts.getHudState(pos) !== null)
    ) {
      this.nearbyContractSpot = null;
      return;
    }

    const nearC = this.level.activities.findNearbyContract(pos, 11.5);
    this.nearbyContractSpot = nearC ?? null;
    if (!nearC || this.autoContractCooldown > 0) return;

    const d = Math.hypot(pos.x - nearC.x, pos.z - nearC.z);
    if (d > 6.8) return;

    const save = loadSave();
    const ch = nearC.surveillanceId
      ? getStoryChapterForSurveillance(nearC.surveillanceId)
      : getStoryChapterForMission(nearC.missionId);
    const unlocked = ch ? isStoryChapterUnlocked(ch, save) : nearC.missionId === 0;
    const completed = ch ? isStoryChapterCompleted(ch, save) : !!save.records[nearC.missionId]?.completed;

    // Auto-start immediately upon entering the marked area for any unlocked, uncompleted chapter!
    if (unlocked && !completed) {
      this.autoContractCooldown = 5.0;
      this.launchContractSpot(nearC);
    }
  }

  private launchContractSpot(spot: ContractSpotDef) {
    if (spot.surveillanceId) {
      this.startSurveillanceContract(spot.surveillanceId, 7.1);
      const ch = getStoryChapterForSurveillance(spot.surveillanceId);
      if (ch?.introDialogue?.length) this.queueDialogue(ch.introDialogue);
      return;
    }
    this.launchContractFromOpenWorld(spot.missionId);
  }

  launchNearbyContract() {
    if (!this.nearbyContractSpot) return;
    const spot = this.nearbyContractSpot;
    const save = loadSave();
    const ch = spot.surveillanceId
      ? getStoryChapterForSurveillance(spot.surveillanceId)
      : getStoryChapterForMission(spot.missionId);
    const unlocked = ch ? isStoryChapterUnlocked(ch, save) : spot.missionId === 0;
    if (!unlocked) {
      this.activityToast = {
        title: `[${spot.letter}] ${spot.codename} Locked`,
        subtitle: ch && ch.chapter > 1 ? `Clear Chapter 0${ch.chapter - 1} first` : "Clear prior chapter first",
        accent: "#f87171",
      };
      this.activityToastTimer = 3.0;
      this.emitHud();
      return;
    }
    this.launchContractSpot(spot);
  }

  launchContractFromOpenWorld(missionId: number) {
    if (!this.cb) return;
    if (document.pointerLockElement) document.exitPointerLock();
    this.paused = false;
    this.pausedRendered = false;
    void this.startMission(missionId, this.cb, { fromOpenWorld: true });
  }

  continueInOpenWorld() {
    if (this.mission?.id !== -1) return;
    this.phase = "ready";
    this.paused = false;
    this.pausedRendered = false;
    this.emitHud();
    this.requestLock(true);
  }

  async returnToOpenWorld() {
    if (!this.cb) return;
    if (this.mission?.id === -1) {
      this.continueInOpenWorld();
      return;
    }
    if (document.pointerLockElement) document.exitPointerLock();
    const ret = this.openWorldReturnSpot;
    this.openWorldReturnSpot = null;
    this.paused = false;
    this.pausedRendered = false;
    await this.startMission(-1, this.cb);
    if (ret && !this.disposed) {
      this.teleportTo(ret.x, ret.z, ret.yawDeg);
    }
  }

  teleportTo(x: number, z: number, yawDeg?: number, maxY = 250) {
    if (!this.rig || !this.level) return;
    if (this.activeApartmentId) {
      this.activeApartmentId = null;
      this.level.apartments?.setActiveApartment(null);
    }
    if (this.activeGarageId) {
      this.activeGarageId = null;
      this.level.apartments?.setActiveGarage(null);
    }
    if (this.level.vehicles?.activeVehicle) {
      this.level.vehicles.exitVehicle();
      this.rig.setVisible(true);
    }
    if (this.level.openWorld) this.level.openWorld.chunks.prewarm(x, z);
    const gy = this.level.groundHeightAt(x, z, maxY);
    this.rig.root.position.set(x, gy, z);
    this.rig.groundY = gy;
    if (yawDeg !== undefined) {
      const r = THREE.MathUtils.degToRad(yawDeg);
      this.rig.aimYaw = r;
      this.yaw = this.camYaw = r;
    }
    this.level.update(0.016, this.rig.root.position);
    this.autoContractCooldown = 3.5;
    if (this.mission?.id === -1 && this.level.activities) {
      const nearC = this.level.activities.findNearbyContract(this.rig.root.position, 11.5);
      this.nearbyContractSpot = nearC ?? null;
    } else {
      this.nearbyContractSpot = null;
    }
    this.updateHomeStations();
    this.emitHud();
  }

  getMinimapData(): MinimapData | null {
    return this.level?.minimapData ?? null;
  }

  getMinimapSample(maxRadius = 420): {
    x: number;
    z: number;
    heading: number;
    driving: boolean;
    speedKmh: number;
    vehicles: { x: number; z: number; isNpc: boolean; active: boolean; name?: string }[];
    traps: { id: string; x: number; z: number; beaten: boolean; bestKmh?: number }[];
    contracts: { missionId: number; x: number; z: number; unlocked: boolean; completed: boolean }[];
    police: { x: number; z: number; isSwat: boolean }[];
    garages: { id: string; name: string; x: number; z: number }[];
    stores: { id: string; name: string; x: number; z: number }[];
    races: { id: string; name: string; x: number; z: number }[];
    stunts: { id: string; name: string; x: number; z: number; completed: boolean }[];
    aircraft: { id: string; name: string; kind: "helicopter" | "airplane"; x: number; z: number }[];
    boats: { id: string; name: string; x: number; z: number; isStarter?: boolean }[];
    stashes: { x: number; z: number; collected: boolean }[];
    raceCheckpoint: { x: number; z: number } | null;
    randomEvent: { x: number; z: number; kind: string; title: string } | null;
    surveillanceTarget: { x: number; z: number; name: string; isolated: boolean; stage: string } | null;
  } | null {
    if (!this.rig || this.mission?.id !== -1) return null;
    const vehiclesMgr = this.level?.vehicles;
    const activeVeh = vehiclesMgr?.activeVehicle ?? null;
    const activeAir = this.level?.aircraft?.activeAircraft ?? null;
    const activeBoat = this.level?.boats?.activeBoat ?? null;
    const x = activeAir ? activeAir.pos.x : activeBoat ? activeBoat.pos.x : activeVeh ? activeVeh.pos.x : this.rig.root.position.x;
    const z = activeAir ? activeAir.pos.z : activeBoat ? activeBoat.pos.z : activeVeh ? activeVeh.pos.z : this.rig.root.position.z;
    const rawYaw = activeAir ? activeAir.yaw : activeBoat ? activeBoat.yaw : activeVeh ? activeVeh.yaw : this.camYaw;
    const heading = Math.atan2(Math.sin(rawYaw), -Math.cos(rawYaw));

    const nearbyVehicles: { x: number; z: number; isNpc: boolean; active: boolean; name?: string }[] = [];
    if (vehiclesMgr) {
      const r2 = maxRadius * maxRadius;
      for (const v of vehiclesMgr.vehicles) {
        if (v === activeVeh) continue;
        const dx = v.pos.x - x;
        const dz = v.pos.z - z;
        if (dx * dx + dz * dz < r2) {
          nearbyVehicles.push({
            x: v.pos.x,
            z: v.pos.z,
            isNpc: v.isNpcTraffic,
            active: false,
            name: v.spec.name,
          });
        }
      }
    }
    const traps = this.level?.activities ? this.level.activities.getTrapSummaries() : [];
    const contracts = this.level?.activities ? this.level.activities.getContractSummaries() : [];
    const police = this.level?.wanted ? this.level.wanted.getCruiserBlips() : [];
    const garages = this.level?.shops ? this.level.shops.getGarageSummaries() : [];
    const stores = this.level?.shops ? this.level.shops.getStoreSummaries() : [];
    const races = this.level?.activities ? this.level.activities.getRaceSummaries() : [];
    const stunts = this.level?.activities ? this.level.activities.getStuntSummaries() : [];
    const aircraft = this.level?.aircraft ? this.level.aircraft.getBlips() : [];
    const boats = this.level?.boats ? this.level.boats.getBlips() : [];
    const stashes = this.level?.collectibles ? this.level.collectibles.getStashBlips() : [];
    const ar = this.level?.activities?.getActiveRaceState() ?? null;
    const raceCheckpoint = ar
      ? ar.nextCheckpoint
      : this.activeContract?.stage === "travel"
        ? { x: this.activeContract.site.approachX, z: this.activeContract.site.approachZ }
        : null;
    const randomEvent = this.level?.randomEvents ? this.level.randomEvents.getActiveBlip() : null;
    const surv = this.rig ? this.level?.contracts?.getHudState(this.rig.root.position) ?? null : null;
    const surveillanceTarget = surv
      ? {
          x: surv.stage === "dispose" ? -860 : surv.targetX,
          z: surv.stage === "dispose" ? 280 : surv.targetZ,
          name: surv.stage === "dispose" ? "Deep Sea Disposal" : surv.targetName,
          isolated: surv.isolatedWindow,
          stage: surv.stage,
        }
      : null;
    return {
      x,
      z,
      heading,
      driving: !!(activeVeh || activeAir || activeBoat),
      speedKmh: activeAir
        ? Math.round(activeAir.speed * 3.6)
        : activeBoat
          ? Math.round(Math.abs(activeBoat.speed) * 3.6)
          : activeVeh
            ? Math.round(Math.abs(activeVeh.speed) * 3.6)
            : 0,
      vehicles: nearbyVehicles,
      traps,
      contracts,
      police,
      garages,
      stores,
      races,
      stunts,
      aircraft,
      boats,
      stashes,
      raceCheckpoint,
      randomEvent,
      surveillanceTarget,
    };
  }

  /* ------------------------------------------------------------ */
  private emitHud() {
    this.syncCursorStyle();
    const r = this.rig;
    const mission = this.mission;
    if (r && this.weaponAmmo[this.weaponIdx]) {
      this.weaponAmmo[this.weaponIdx].mag = r.mag;
      this.weaponAmmo[this.weaponIdx].reserve = r.reserve;
    }
    const w = WEAPONS[this.weaponIdx];
    const zoomFactor = 62 / Math.max(10, this.camera.fov);
    let maxSusp = 0;
    let compromised = false;
    let caution = false;
    const stealthIndicators: HudState["stealthIndicators"] = [];
    for (let ei = 0; ei < this.enemies.length; ei++) {
      const e = this.enemies[ei];
      if (e.isDead) continue;
      if (e.state === "attack") compromised = true;
      else if (e.state === "alert") caution = true;
      if (e.suspicion > maxSusp) maxSusp = e.suspicion;
      if (r && (e.suspicion > 0.03 || e.state === "alert" || e.state === "attack")) {
        const dx = e.rig.root.position.x - r.root.position.x;
        const dz = e.rig.root.position.z - r.root.position.z;
        const dotFwd = dx * Math.sin(this.camYaw) + dz * Math.cos(this.camYaw);
        const dotRgt = dx * -Math.cos(this.camYaw) + dz * Math.sin(this.camYaw);
        stealthIndicators.push({
          id: ei,
          angle: Math.atan2(dotRgt, dotFwd),
          suspicion: e.state === "attack" ? 1 : clamp(e.suspicion, 0, 1),
          state: e.state === "dead" ? "idle" : e.state,
          seeing: e.isSeeingPlayer,
        });
      }
    }
    if (mission?.id === -1 && this.level?.pedestrians) {
      for (const bw of this.level.pedestrians.bodyWitnessIndicators) {
        if (bw.state === "attack") compromised = true;
        else if (bw.state === "alert" || bw.suspicion >= 0.12) caution = true;
        if (bw.suspicion > maxSusp) maxSusp = bw.suspicion;
        stealthIndicators.push(bw);
      }
    }
    stealthIndicators.sort((a, b) => b.suspicion - a.suspicion);
    if (stealthIndicators.length > 5) stealthIndicators.length = 5;
    const stealthState: HudState["stealthState"] = compromised ? "compromised" : caution || maxSusp >= 0.12 ? "caution" : "hidden";
    const takedownCand = this.takedownCooldown <= 0 ? this.findTakedownCandidate() : null;
    const takedownReady = takedownCand !== null;
    const takedownLabel = takedownCand?.label ?? null;
    const interact = this.activeInteract && !this.activeInteract.done
      ? {
          label: this.activeInteract.def.label,
          kind: this.activeInteract.def.kind,
          progress: clamp(this.interactHoldT / Math.max(0.1, this.activeInteract.def.duration), 0, 1),
          holding: this.keys.has("KeyF") && this.interactHoldT > 0.01,
        }
      : null;
    const extractReady = this.activeContract
      ? this.activeContract.stage === "escape"
      : !!mission &&
        !mission.practice &&
        this.objectives.some((o) => o.id === "extract") &&
        this.objectives.filter((o) => o.id !== "extract").every((o) => o.done) &&
        !this.objectives.find((o) => o.id === "extract")?.done;
    let extractDist: number | null = null;
    let extractDirAngle: number | null = null;
    if (extractReady && mission && r) {
      if (this.activeContract) {
        const site = this.activeContract.site;
        const dxAway = r.root.position.x - site.x;
        const dzAway = r.root.position.z - site.z;
        const dSite = Math.hypot(dxAway, dzAway);
        extractDist = Math.max(0, Math.round(site.escapeRadius - dSite));
        const dotFwd = dxAway * Math.sin(this.camYaw) + dzAway * Math.cos(this.camYaw);
        const dotRgt = dxAway * -Math.cos(this.camYaw) + dzAway * Math.sin(this.camYaw);
        extractDirAngle = Math.atan2(dotRgt, dotFwd);
      } else {
        const dx = mission.extraction[0] - r.root.position.x;
        const dz = mission.extraction[1] - r.root.position.z;
        extractDist = Math.round(Math.hypot(dx, dz));
        const dotFwd = dx * Math.sin(this.camYaw) + dz * Math.cos(this.camYaw);
        const dotRgt = dx * -Math.cos(this.camYaw) + dz * Math.sin(this.camYaw);
        extractDirAngle = Math.atan2(dotRgt, dotFwd);
      }
    }
    const boss = this.bossEntity && !this.bossEntity.isDead && this.bossEntity.alerted
      ? {
          name: this.bossEntity.name || "Boss",
          hp: Math.max(1, this.bossEntity.hp),
          maxHp: this.bossEntity.maxHp,
          surged: this.bossEntity.hp <= this.bossEntity.maxHp * 0.5,
        }
      : null;
    const isOpenWorld = mission?.id === -1;
    const district = isOpenWorld && r && this.level?.getDistrictAt
      ? this.level.getDistrictAt(r.root.position.x, r.root.position.z)
      : null;
    const av = this.level?.vehicles?.activeVehicle ?? null;
    const vehMgr = this.level?.vehicles;
    const vehicle: HudState["vehicle"] = av
      ? {
          active: true,
          name: av.spec.name,
          kind: av.spec.klass,
          speedKmh: Math.round(Math.abs(av.speed) * 3.6),
          rpm: Math.round(av.physState?.rpm ?? this.engineHud?.rpm ?? 850),
          gear: av.physState?.gear ?? this.engineHud?.gear ?? 1,
          redline: av.physState?.redline ?? this.engineHud?.redline ?? 7000,
          nearbyName: null,
          signal: vehMgr?.signal ?? null,
          signalLit: vehMgr?.isSignalLit() ?? false,
          hpPct: Math.max(0, Math.round((av.hp / Math.max(1, av.maxHp)) * 100)),
          disabled: !!av.disabled,
          isPolice: !!av.isPolice,
          sirenOn: !!av.sirenOn,
        }
      : this.nearbyVehicleName
        ? {
            active: false,
            name: this.nearbyVehicleName,
            kind: "",
            speedKmh: 0,
            rpm: 0,
            gear: 0,
            redline: 7000,
            nearbyName: this.nearbyVehicleName,
            signal: null,
            signalLit: false,
            hpPct: 100,
            disabled: false,
            isPolice: false,
            sirenOn: false,
          }
        : null;
    const wSys = this.level?.wanted;
    const wanted: HudState["wanted"] = wSys && wSys.stars > 0
      ? {
          stars: wSys.stars,
          evading: wSys.evading,
          evasionPct: Math.round((1 - wSys.evasionTimer / Math.max(1, wSys.evasionMax)) * 100),
        }
      : null;
    const rSt = this.vehAudio.radio.currentStation;
    const radioStation = av ? { name: rSt.name, genre: rSt.genre } : null;
    const ar = this.level?.activities?.getActiveRaceState() ?? null;
    const activeRace: HudState["activeRace"] = ar
      ? {
          raceName: ar.race.name,
          checkpoint: ar.checkpointIdx + 1,
          totalCheckpoints: ar.race.checkpoints.length,
          place: ar.place,
          totalRacers: ar.totalRacers,
          elapsed: ar.elapsed,
        }
      : null;
    const weatherMode = this.level?.weather?.mode ?? "auto";
    const weatherLabel = this.level?.getWeatherLabel?.() ?? "Clear";
    const timeOfDay = this.level?.timeOfDay ?? "afternoon";
    const timeOfDayLabel = TIME_OF_DAY_LABELS[timeOfDay];
    const save = loadSave();
    const credits = save.currencies.credits;
    let nearbyContract: HudState["nearbyContract"] = null;
    if (isOpenWorld && this.nearbyContractSpot) {
      const sp = this.nearbyContractSpot;
      const ch = sp.surveillanceId
        ? getStoryChapterForSurveillance(sp.surveillanceId)
        : getStoryChapterForMission(sp.missionId);
      const unlocked = ch ? isStoryChapterUnlocked(ch, save) : sp.missionId === 0;
      const completed = ch ? isStoryChapterCompleted(ch, save) : !!save.records[sp.missionId]?.completed;
      nearbyContract = {
        missionId: sp.missionId,
        surveillanceId: sp.surveillanceId,
        letter: sp.letter,
        codename: sp.codename,
        name: sp.title,
        location: sp.districtLabel,
        unlocked,
        completed,
        accent: sp.accent,
      };
    }
    let nextContractMarker: HudState["nextContractMarker"] = null;
    if (this.activeContract && r && this.level) {
      if (this.activeContract.stage === "travel") {
        const { def, site } = this.activeContract;
        const dx = site.approachX - r.root.position.x;
        const dz = site.approachZ - r.root.position.z;
        const dist = Math.round(Math.hypot(dx, dz));
        const dotFwd = dx * Math.sin(this.camYaw) + dz * Math.cos(this.camYaw);
        const dotRgt = dx * -Math.cos(this.camYaw) + dz * Math.sin(this.camYaw);
        const dirAngle = Math.atan2(dotRgt, dotFwd);
        const groundY = this.level.groundHeightAt(site.approachX, site.approachZ, 20);
        const proj = new THREE.Vector3(site.approachX, groundY + 4.8, site.approachZ).project(this.camera);
        const onScreen = proj.z >= -1 && proj.z <= 1 && Math.abs(proj.x) <= 0.94 && Math.abs(proj.y) <= 0.9;
        nextContractMarker = {
          missionId: def.id,
          letter: getMissionLetter(def.id),
          codename: def.codename,
          name: def.name,
          district: site.districtLabel,
          dist,
          dirAngle,
          screenX: proj.x * 0.5 + 0.5,
          screenY: -proj.y * 0.5 + 0.5,
          onScreen,
          accent: def.accent,
        };
      }
    } else if (isOpenWorld && r && this.level?.activities) {
      const contracts = this.level.activities.getContractSummaries();
      const targetC =
        contracts.find((c) => c.isNextActive) ??
        contracts.find((c) => (c.missionId >= 1 || c.surveillanceId) && c.unlocked && !c.completed);
      if (targetC) {
        const dx = targetC.x - r.root.position.x;
        const dz = targetC.z - r.root.position.z;
        const dist = Math.round(Math.hypot(dx, dz));
        const dotFwd = dx * Math.sin(this.camYaw) + dz * Math.cos(this.camYaw);
        const dotRgt = dx * -Math.cos(this.camYaw) + dz * Math.sin(this.camYaw);
        const dirAngle = Math.atan2(dotRgt, dotFwd);
        const groundY = this.level.groundHeightAt(targetC.x, targetC.z, 20);
        const proj = new THREE.Vector3(targetC.x, groundY + 4.8, targetC.z).project(this.camera);
        const onScreen = proj.z >= -1 && proj.z <= 1 && Math.abs(proj.x) <= 0.94 && Math.abs(proj.y) <= 0.9;
        nextContractMarker = {
          missionId: targetC.missionId,
          surveillanceId: targetC.surveillanceId,
          letter: targetC.letter,
          codename: targetC.codename,
          name: targetC.codename,
          district: targetC.codename,
          dist,
          dirAngle,
          screenX: (proj.x * 0.5 + 0.5),
          screenY: (-proj.y * 0.5 + 0.5),
          onScreen,
          accent: targetC.accent,
        };
      }
    }
    const hasOpenWorldReturn = (!isOpenWorld && this.openWorldReturnSpot !== null) || (isOpenWorld && this.phase === "complete");
    const threatHud = this.buildThreatHud();
    const stageTally = objectiveTally(this.objectives);
    const stageLabel = stageTally.total > 1 ? `${stageTally.done} / ${stageTally.total}` : null;
    const hudMission = this.activeContract
      ? {
          id: this.activeContract.def.id,
          codename: this.activeContract.def.codename,
          name: this.activeContract.def.name,
          location: this.activeContract.site.districtLabel,
          timeOfDay: timeOfDayLabel,
          accent: this.activeContract.def.accent,
          threat: threatHud,
          stageLabel,
        }
      : mission
        ? {
            id: mission.id,
            codename: mission.codename,
            name: mission.name,
            location: mission.location,
            timeOfDay: mission.timeOfDay,
            accent: mission.accent,
            threat: threatHud,
            stageLabel,
          }
        : null;
    this.onHud({
      loading: this.phase === "loading",
      progress: this.progress,
      phase: this.phase,
      mission: hudMission,
      objectives: this.objectives,
      dialogue: this.dialogue,
      checkpoint: this.checkpoint
        ? { label: checkpointResumeHint(this.checkpoint) ?? this.checkpoint.label, objectiveIndex: this.checkpoint.objectiveIndex }
        : null,
      hazard: this.siteHazards?.hud() ?? null,
      boss,
      paused: this.paused,
      kills: this.killed,
      ammo: r?.mag ?? MAG_SIZE,
      reserve: r?.reserve ?? 120,
      health: this.health,
      maxHealth: this.maxHealth,
      armor: this.armor,
      maxArmor: this.maxArmor,
      stamina: this.stamina,
      maxStamina: this.maxStamina,
      staminaExhausted: this.staminaExhausted,
      bodyStats: {
        values: { ...this.bodyStats.values },
        xp: { ...this.bodyStats.xp },
      },
      statUpToast: this.statUpToast,
      status: r?.status ?? "Idle",
      speed: r?.speed ?? 0,
      reloading: r?.isReloading ?? false,
      reloadProgress: r?.reloadProgress ?? 0,
      locked: this.locked,
      dead: r?.dead ?? false,
      crouch: this.crouchToggle,
      ads: this.uiHeld.ads || this.mouseR,
      sprint: this.uiHeld.sprint,
      showcase: this.showcase,
      fps: this.fps,
      spread: this.spread,
      hitMarker: this.hitMarker,
      hitCrit: this.hitCrit,
      hitKill: this.hitKill,
      damageFlash: this.damageFlash,
      damageDirRad: this.damageDirRad,
      wounds: {
        blood: clamp((1 - this.health / Math.max(1, this.maxHealth)) * 0.85 + this.woundTorso * 0.5 + (this.rig?.woundCount ?? 0) * 0.035, 0, 1),
        leg: this.woundLeg,
        arm: this.woundArm,
        bleeding: this.woundTorso > 0.16,
        count: this.rig?.woundCount ?? 0,
      },
      suppression: this.suppression,
      grenade: (() => {
        const g = this.grenades?.nearest(this.rig?.root.position ?? _blastChest);
        if (!g || !this.rig) return null;
        const r = this.rig.root.position;
        return {
          dist: g.dist,
          dirRad: Math.atan2(g.x - r.x, g.z - r.z) - this.camYaw,
          fuse: g.fuse,
        };
      })(),
      load: {
        kg: this.rig?.equipMass ?? 0,
        walkSlow: this.rig ? 1 - this.rig.getLoadSlow(false) : 0,
        sprintSlow: this.rig ? 1 - this.rig.getLoadSlow(true) : 0,
        staminaFatigue: this.rig?.staminaFatigue ?? 0,
      },
      timeScale: this.timeScale,
      weaponIndex: this.weaponIdx,
      weaponName: w.name,
      weaponCategory: w.category,
      zoomFactor,
      suppressed: w.suppressed && this.getActiveWeaponMods(w.id).suppressed,
      stealthState,
      suspicion: Math.round(maxSusp * 100),
      stealthIndicators,
      stealthKills: this.stealthKills,
      alerts: this.alerts,
      takedownReady,
      takedownLabel,
      interact,
      extractReady,
      extractDist,
      extractDirAngle,
      isOpenWorld,
      district,
      weatherMode,
      weatherLabel,
      timeOfDay,
      timeOfDayLabel,
      activityToast: this.activityToast,
      nearbyContract,
      nextContractMarker,
      hasOpenWorldReturn,
      cameraPreset: this.vehCam.preset,
      credits,
      muted: this.muted,
      sfxVolume: this.sfxVolume,
      engineVolume: this.engineVolume,
      aimSensitivity: this.aimSensitivity,
      invertY: this.invertY,
      holstered: this.holstered,
      melee: {
        active: this.holstered && !this.level?.vehicles?.activeVehicle && !this.level?.aircraft?.activeAircraft && !this.level?.boats?.activeBoat,
        combo: this.rig?.combat.comboCount ?? 0,
        blocking: this.rig?.combat.blocking ?? false,
        moveLabel: this.rig?.combat.currentMove?.label ?? (this.activeGrapple ? "CLINCH LOCK" : null),
        callout: this.meleeCallout,
        grapple: this.activeGrapple
          ? {
              targetName: this.activeGrapple.name,
              knees: this.activeGrapple.knees,
              maxKnees: 3,
              timeLeft: Number(this.activeGrapple.timer.toFixed(1)),
            }
          : null,
      },
      weaponWheelOpen: this.weaponWheelOpen,
      mapOpen: this.mapOpen,
      phoneOpen: this.phoneOpen,
      phoneInitialTab: this.phoneInitialTab,
      activeApartment: this.activeApartmentId
        ? (() => {
            const a = APARTMENTS.find((ap) => ap.id === this.activeApartmentId);
            return a ? { id: a.id, name: a.name, address: a.address } : null;
          })()
        : null,
      activeGarage: this.activeGarageId
        ? (() => {
            const a = APARTMENTS.find((ap) => ap.id === this.activeGarageId);
            return a ? { id: a.id, name: a.name, address: a.address } : null;
          })()
        : null,
      homeStation: this.nearbyHomeStation
        ? {
            id: this.nearbyHomeStation.id,
            kind: this.nearbyHomeStation.kind,
            label: this.nearbyHomeStation.label,
            sublabel: this.nearbyHomeStation.sublabel,
            apartmentId: this.nearbyHomeStation.apartmentId,
            apartmentName: this.nearbyHomeStation.apartmentName,
            price: this.nearbyHomeStation.price,
            owned: this.nearbyHomeStation.owned,
            carId: this.nearbyHomeStation.carId,
          }
        : null,
      vehicle,
      wanted,
      engineTelemetry: this.showEngineStats ? westgateEngine.getTelemetry() : null,
      radioStation,
      activeRace,
      aircraft: this.level?.aircraft?.activeAircraft
        ? {
            active: true,
            name: this.level.aircraft.activeAircraft.name,
            kind: this.level.aircraft.activeAircraft.kind,
            altitude: Math.max(0, Math.round(this.level.aircraft.activeAircraft.pos.y)),
            speedKmh: Math.round(this.level.aircraft.activeAircraft.speed * 3.6),
            throttlePct: Math.round(this.level.aircraft.activeAircraft.throttle * 100),
          }
        : null,
      boat: this.level?.boats?.activeBoat
        ? {
            active: true,
            name: this.level.boats.activeBoat.name,
            speedKmh: Math.round(Math.abs(this.level.boats.activeBoat.speed) * 3.6),
            hasBody: !!this.level.boats.activeBoat.stowedBody,
          }
        : null,
      carryingBody: !!this.level?.bodyCarry?.isCarrying,
      trunkBodiesCount: this.level?.vehicles?.activeVehicle?.trunkBodies?.length ?? 0,
      parachuting: this.parachuting,
      swimming: this.swimming,
      binoculars: {
        open: this.binocularsOpen,
        zoom: (["2.6x", "4.4x", "6.9x"][this.binocularsZoomIdx] ?? "2.6x"),
        rangeM: this.binocularsRangeM,
      },
      stashesFound: this.level?.collectibles?.stashesFound ?? 0,
      totalStashes: this.level?.collectibles?.totalStashes ?? 15,
      nearbyPrompt: this.nearbyPrompt,
      fightPit: this.fightPitHud,
      fightPitBookie:
        this.fightPitBookieOpen && this.level?.fightPit
          ? { open: true, info: this.level.fightPit.getBookieInfo() }
          : null,
      surveillance: this.rig ? this.level?.contracts?.getHudState(this.rig.root.position) ?? null : null,
      incomingCall: this.activeCall
        ? {
            id: this.activeCall.def.id,
            callerName: this.activeCall.def.callerName,
            callerRole: this.activeCall.def.callerRole,
            codename: this.activeCall.def.codename,
            transcript: this.activeCall.def.transcript,
            accent: this.activeCall.def.accent,
            status: this.activeCall.status,
          }
        : null,
      gtaDirective: this.computeGtaDirective(extractReady, extractDist, nextContractMarker),
      cinematic: this.cinematicState
        ? {
            kind: this.cinematicState.kind,
            codename: this.cinematicState.codename,
            title: this.cinematicState.title,
            subtitle: this.cinematicState.subtitle,
            accent: this.cinematicState.accent,
            progress: clamp(this.cinematicState.elapsed / Math.max(0.1, this.cinematicState.duration), 0, 1),
          }
        : null,
      weapons: WEAPONS.map((spec, i) => ({
        slot: spec.slot,
        shortName: spec.shortName,
        category: spec.category,
        mag: this.weaponAmmo[i]?.mag ?? spec.magSize,
        reserve: this.weaponAmmo[i]?.reserve ?? spec.reserveMax,
      })),
    });
  }

  private playPhoneRingTone() {
    if (this.muted) return;
    try {
      const ctx = this.sfx.ctx;
      if (!ctx) return;
      const now = ctx.currentTime;
      for (const offset of [0, 0.24]) {
        const osc = ctx.createOscillator();
        const gain = ctx.createGain();
        osc.type = "sine";
        osc.frequency.setValueAtTime(offset === 0 ? 784 : 988, now + offset);
        gain.gain.setValueAtTime(0.0001, now + offset);
        gain.gain.exponentialRampToValueAtTime(0.09, now + offset + 0.02);
        gain.gain.exponentialRampToValueAtTime(0.0001, now + offset + 0.19);
        osc.connect(gain).connect(ctx.destination);
        osc.start(now + offset);
        osc.stop(now + offset + 0.2);
      }
    } catch {}
  }

  startMissionCall(def: MissionCallDef, autoAnswerImmediately = false) {
    this.hangUpCall(false);
    this.activeCall = {
      def,
      status: autoAnswerImmediately ? "active" : "ringing",
      timer: autoAnswerImmediately ? Math.max(10, def.transcript.length * 0.068) : 1.15,
      ringT: 0,
      audio: null,
    };
    if (autoAnswerImmediately) {
      this.playCallAudio(this.activeCall);
    } else {
      this.playPhoneRingTone();
    }
    this.emitHud();
  }

  private playCallAudio(call: NonNullable<Game["activeCall"]>) {
    if (typeof window === "undefined") return;
    const speakFallback = () => {
      if (this.muted || typeof window === "undefined" || !("speechSynthesis" in window)) return;
      try {
        window.speechSynthesis.cancel();
        const utter = new SpeechSynthesisUtterance(call.def.transcript);
        utter.rate = 0.98;
        utter.pitch = call.def.gender === "female" ? 1.08 : 0.92;
        const voices = window.speechSynthesis.getVoices();
        const en = voices.filter((v) => v.lang.toLowerCase().startsWith("en"));
        const picked =
          en.find((v) =>
            call.def.gender === "female"
              ? /female|samantha|victoria|karen|zira|aria|jenny/i.test(v.name)
              : /male|daniel|alex|david|guy|ryan|mark/i.test(v.name),
          ) ?? en[0];
        if (picked) utter.voice = picked;
        utter.onend = () => {
          if (this.activeCall === call) this.hangUpCall(true);
        };
        window.speechSynthesis.speak(utter);
      } catch {}
    };

    try {
      const audio = new Audio(call.def.audioUrl);
      audio.volume = clamp(this.sfxVolume * 1.35, 0.35, 1.0);
      audio.muted = this.muted;
      call.audio = audio;
      audio.onloadedmetadata = () => {
        if (this.activeCall === call && Number.isFinite(audio.duration) && audio.duration > 1) {
          call.timer = audio.duration + 0.8;
        }
      };
      audio.onended = () => {
        if (this.activeCall === call) {
          this.hangUpCall(true);
        }
      };
      audio.onerror = () => {
        if (this.activeCall === call) {
          call.audio = null;
          speakFallback();
        }
      };
      void audio.play().catch(() => {
        if (this.activeCall === call) {
          call.audio = null;
          speakFallback();
        }
      });
    } catch {
      speakFallback();
    }
  }

  answerCall(openPhone = false) {
    if (!this.activeCall) return;
    if (this.activeCall.status === "ringing") {
      this.activeCall.status = "active";
      this.activeCall.timer = Math.max(12, this.activeCall.def.transcript.length * 0.068);
      this.playCallAudio(this.activeCall);
    }
    if (openPhone) {
      this.setPhoneOpen(true);
    } else {
      this.emitHud();
    }
  }

  hangUpCall(emit = true) {
    if (this.activeCall?.audio) {
      try {
        this.activeCall.audio.pause();
        this.activeCall.audio.src = "";
      } catch {}
    }
    if (typeof window !== "undefined" && "speechSynthesis" in window) {
      try {
        window.speechSynthesis.cancel();
      } catch {}
    }
    this.activeCall = null;
    if (emit) this.emitHud();
  }

  replayMissionCall(callId?: string) {
    const def =
      (callId ? MISSION_CALLS.find((c) => c.id === callId) : undefined) ??
      (this.activeContract ? getMissionCallForSurveillance(String(this.activeContract.def.id)) : undefined) ??
      (this.mission && this.mission.id >= 0 ? getMissionCallForMission(this.mission.id) : undefined) ??
      MISSION_CALLS[0];
    if (def) this.startMissionCall(def, true);
  }

  private updateMissionCall(dt: number) {
    const call = this.activeCall;
    if (!call) return;
    if (call.status === "ringing") {
      call.timer -= dt;
      call.ringT += dt;
      if (call.timer <= 0) {
        this.answerCall(false);
      }
    } else {
      call.timer -= dt;
      if (call.timer <= 0 && (!call.audio || call.audio.paused || call.audio.ended)) {
        this.hangUpCall(true);
      }
    }
  }

  private startIntroCinematic(def: MissionDef, focusPos: THREE.Vector3, yawRad: number, duration = 4.6, conseqTag?: string) {
    const fwdX = Math.sin(yawRad);
    const fwdZ = Math.cos(yawRad);
    const rightX = -fwdZ;
    const rightZ = fwdX;
    const startPos = new THREE.Vector3(
      focusPos.x + fwdX * 26 + rightX * 16,
      focusPos.y + 13.5,
      focusPos.z + fwdZ * 26 + rightZ * 16,
    );
    const startLook = new THREE.Vector3(
      focusPos.x + fwdX * 14,
      focusPos.y + 2.4,
      focusPos.z + fwdZ * 14,
    );
    this.cinematicState = {
      kind: "intro",
      codename: def.codename,
      title: def.name,
      subtitle: conseqTag ? `${def.location} · ${conseqTag}` : `${def.location} · ${def.timeOfDay}`,
      accent: def.accent,
      elapsed: 0,
      duration,
      startPos,
      startLook,
      endPos: focusPos.clone(),
      endLook: focusPos.clone(),
      usePlayerEnd: true,
    };
    this.emitHud();
  }

  private startExtractCinematic(def: MissionDef, focusPos: THREE.Vector3, onDone: () => void) {
    this.cinematicState = {
      kind: "extract",
      codename: def.codename,
      title: def.id === 6 ? "THE SOVEREIGN LEDGER CLOSED" : "EXTRACTION CONFIRMED",
      subtitle: `${def.name} · Wire Settled`,
      accent: def.accent,
      elapsed: 0,
      duration: 3.0,
      startPos: focusPos.clone(),
      startLook: focusPos.clone(),
      endPos: focusPos.clone(),
      endLook: focusPos.clone(),
      orbitFocus: focusPos.clone(),
      onDone,
    };
    this.emitHud();
  }

  skipCinematic() {
    if (!this.cinematicState) return;
    const cb = this.cinematicState.onDone;
    this.cinematicState = null;
    this.emitHud();
    cb?.();
  }

  private updateCinematic(dt: number) {
    const cine = this.cinematicState;
    if (!cine) return;
    cine.elapsed += dt;
    if (cine.elapsed >= cine.duration) {
      const cb = cine.onDone;
      this.cinematicState = null;
      this.emitHud();
      cb?.();
    }
  }

  private computeGtaDirective(
    extractReady: boolean,
    extractDist: number | null,
    nextContractMarker: HudState["nextContractMarker"],
  ): HudState["gtaDirective"] {
    if (this.phase !== "ready" || !this.rig || this.rig.dead) return null;
    const p = this.rig.root.position;
    const m = this.activeContract?.def ?? this.mission;
    if (!m) return null;

    if (m.id === 0) {
      return {
        verb: "CALIBRATE",
        text: "Shoot the steel range targets · Press [CTRL] to toggle stealth or [V] behind a target · Press [↑] for SkyPhone",
        accent: m.accent,
      };
    }

    // Open-world surveillance contract directive
    const surv = this.level?.contracts?.getHudState(p) ?? null;
    if (m.id === -1 && surv) {
      if (this.level?.bodyCarry?.isCarrying) {
        return {
          verb: "DISPOSE",
          text: "Carry the body to your Car Trunk [G] or Starter Boat [F], then dump it in deep ocean water [G]",
          subtext: `${surv.code} · Keep out of civilian sight`,
          accent: "#22d3ee",
        };
      }
      if (surv.strikeStatus === "DEAD") {
        return {
          verb: "HIDE BODY",
          text: `Pick up ${surv.targetName}'s body [G] and sink it in deep ocean water`,
          subtext: "Or press [↑] -> Harbor Master to summon your Starter Boat",
          accent: "#f59e0b",
          distM: surv.distanceMeters,
        };
      }
      if (surv.strikeStatus === "ISOLATED") {
        return {
          verb: "STRIKE NOW",
          text: `${surv.targetName} is ISOLATED — Sneak behind [CTRL] + [V] Takedown or use a suppressed shot`,
          subtext: `${surv.phaseLabel} · Zero witnesses nearby`,
          accent: "#34d399",
          distM: surv.distanceMeters,
        };
      }
      return {
        verb: "TAIL",
        text: `Follow ${surv.targetName} (${surv.phaseLabel}) and wait for an ISOLATED window`,
        subtext: `${surv.windowNote} · Press [Y] to advance clock 1 hour`,
        accent: "#fbbf24",
        distM: surv.distanceMeters,
      };
    }

    // Open-world travel phase before entering mission compound
    if (this.activeContract?.stage === "travel") {
      const site = this.activeContract.site;
      const distM = Math.round(Math.hypot(p.x - site.approachX, p.z - site.approachZ));
      return {
        verb: "GO TO",
        text: `Drive to ${m.name} in ${site.districtLabel}`,
        subtext: "Follow the gold beacon or check [M] Map",
        accent: m.accent,
        distM,
      };
    }

    // Extraction stage (Mission or Open-World Compound)
    if (extractReady) {
      return {
        verb: "ESCAPE",
        text: this.activeContract
          ? `Leave ${m.name} — move ${this.activeContract.site.escapeRadius}m clear of the compound`
          : `Go to the Extraction Point to complete ${m.codename}`,
        subtext: "Follow the green ▲ extraction marker",
        accent: "#2dd4bf",
        distM: extractDist,
      };
    }

    // Active step inside mission / compound — the same slot the HUD spotlights
    const nextObj = this.objectives.find((o) => o.active && o.id !== "extract" && o.id !== "travel");
    if (nextObj) {
      if (nextObj.id === "boss" && this.bossEntity && !this.bossEntity.isDead) {
        const distM = Math.round(p.distanceTo(this.bossEntity.rig.root.position));
        return {
          verb: "ELIMINATE",
          text: `Neutralize ${this.bossEntity.name || "the Target"}`,
          subtext: "Watch heavy armor & flanking guards",
          accent: "#ff3b30",
          distM,
        };
      }
      if (nextObj.id === "destroy") {
        return {
          verb: "DESTROY",
          text: `${nextObj.label} (${nextObj.progress}/${nextObj.total})`,
          subtext: "Shoot the marked red equipment crates / signal relays",
          accent: "#fb923c",
        };
      }
      if (nextObj.id === "rescue" && m.rescue) {
        const distM = Math.round(Math.hypot(p.x - m.rescue[0], p.z - m.rescue[1]));
        return {
          verb: "RESCUE",
          text: nextObj.label,
          subtext: "Follow the gold beacon to secure the VIP",
          accent: "#facc15",
          distM,
        };
      }
      // Nearest incomplete interactable matching this objective
      let nearestProp: InteractableInstance | null = null;
      let bestD = Infinity;
      const wp = new THREE.Vector3();
      for (const inst of this.interactables) {
        if (inst.done || inst.def.objId !== nextObj.id) continue;
        inst.group.getWorldPosition(wp);
        const d = p.distanceTo(wp);
        if (d < bestD) {
          bestD = d;
          nearestProp = inst;
        }
      }
      if (nearestProp) {
        const actionWord =
          nearestProp.def.kind === "terminal"
            ? "SCRUB"
            : nearestProp.def.kind === "diamond" || nearestProp.def.kind === "relic"
              ? "RECOVER"
              : "STEAL";
        const countTxt = nextObj.total > 1 ? ` (${nextObj.progress}/${nextObj.total})` : "";
        return {
          verb: actionWord,
          text: `${nearestProp.def.label}${countTxt} — Approach & hold [F]`,
          subtext: "Press [CTRL] to toggle stealth · [V] behind unaware guards",
          accent: m.accent,
          distM: Math.round(bestD),
        };
      }
      if (nextObj.hold && nextObj.holdInfo) {
        const hold = nextObj.holdInfo;
        return {
          verb: "HOLD",
          text: `${nextObj.label} — ${hold.remaining} ${hold.detail.includes("lost") ? "lost" : "on the clock"}`,
          subtext: hold.detail,
          accent: hold.accent,
          distM: nextObj.dist ?? undefined,
        };
      }
      return {
        verb: "OBJECTIVE",
        text: nextObj.total > 1 ? `${nextObj.label} (${nextObj.progress}/${nextObj.total})` : nextObj.label,
        accent: m.accent,
        distM: nextObj.hold ? nextObj.dist ?? undefined : undefined,
      };
    }

    // Open-world free roam next mission prompt
    if (m.id === -1 && nextContractMarker) {
      return {
        verb: "NEXT CONTRACT",
        text: `Go to ${nextContractMarker.codename} (${nextContractMarker.name}) or press [↑] to open SkyPhone`,
        subtext: `${nextContractMarker.district} · Press [M] for full map`,
        accent: nextContractMarker.accent,
        distM: nextContractMarker.dist,
      };
    }
    return null;
  }

  dispose() {
    this.disposed = true;
    this.hangUpCall(false);
    this.stopDialogueAudio();
    this.navMesh?.dispose();
    this.navMesh = null;
    this.joltPhysics?.dispose();
    this.joltPhysics = null;
    cancelAnimationFrame(this.raf);
    this.cleanup.forEach((c) => c());
    this.ro?.disconnect();
    if (this.level) {
      disposeBvhForObjects(this.level.colliders);
      this.level.disposeExtra?.();
      this.level.vehicles?.dispose();
      this.level.openWorld?.dispose();
    }
    this.vehAudio.dispose();
    if (document.pointerLockElement) document.exitPointerLock();
    this.n8aoPass?.dispose();
    this.bloomEffect?.dispose();
    this.smaaEffect?.dispose();
    this.composer?.dispose();
    this.hangarEnv?.dispose();
    this.renderer.dispose();
    this.renderer.domElement.remove();
  }
}
