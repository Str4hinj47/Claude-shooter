/**
 * Per-mission site hazards.
 *
 * Every compound already looked different; none of them *behaved* differently. This module gives
 * each mission one piece of site machinery that changes how you move through it:
 *
 *   M1 village      — two curfew searchlights panning the square at dawn
 *   M2 construction — a crane work-light that only powers up once the site is alerted
 *   M3 downtown     — three floodlights panning the avenue on a night op
 *   M4 port         — the harbour fog horn: ten seconds where footfalls are masked
 *   M5 Apex         — storm lightning: a pre-flash warning, then a flash that lets snipers see
 *   M6 citadel      — lightning *and* two tower searchlights on the alpine approach
 *
 * The maths (sweep geometry, cone test, exposure ramp, storm schedule, horn window) is pure and
 * probed in `test/mission-hazard-probe.html`; the three.js side lives in `fx/siteHazards.ts`.
 */

export type HazardKind = "searchlight" | "lightning" | "foghorn";

export interface SearchlightSpec {
  id: string;
  /** mast foot */
  x: number;
  z: number;
  /** ground aim point the beam pans around */
  aimX: number;
  aimZ: number;
  /** mounting height above local ground, metres */
  mast?: number;
  /** half-arc of the pan, degrees */
  arcDeg?: number;
  /** pan speed, radians/second */
  rate?: number;
  /** phase offset, radians */
  phase?: number;
  /** beam length, metres */
  range?: number;
  /** cone half-angle, degrees */
  halfAngleDeg?: number;
  /** mast stays dark until the compound reaches this threat level */
  requiresThreat?: 1 | 2 | 3;
  /** beam tint (hex) */
  color?: number;
}

export interface LightningSpec {
  minGap: number;
  maxGap: number;
  /** how long the pre-flash warning runs before the strike, seconds */
  warn: number;
  /** flash duration, seconds */
  flash: number;
  /** enemy vision multiplier during the flash */
  visionBoost: number;
  /** how long the boost lasts, seconds */
  boostSec: number;
}

export interface FoghornSpec {
  minGap: number;
  maxGap: number;
  /** seconds the horn holds */
  duration: number;
}

export interface HazardPlan {
  searchlights?: SearchlightSpec[];
  lightning?: LightningSpec;
  foghorn?: FoghornSpec;
  /** how dark the site reads, 0..1 — campaign levels do not report their own night factor */
  darkness?: number;
}

/**
 * Campaign mission levels never expose `getTimeOfDayDarkness` (only the open city does), so the
 * plan carries its own night factor. Beams blend with weather darkness on top.
 */
export function planDarkness(plan: HazardPlan | null | undefined, weatherDarkness = 0): number {
  return Math.min(1, Math.max(plan?.darkness ?? 0.35, weatherDarkness));
}

/* ------------------------------------------------------------------ *
 * The per-mission table
 * ------------------------------------------------------------------ */

export const MISSION_HAZARDS: Record<number, HazardPlan> = {
  // dawn village: two street lamps panning the market square
  1: {
    darkness: 0.5,
    searchlights: [
      { id: "m1_west", x: -13, z: 4, aimX: 2, aimZ: 0, mast: 8, arcDeg: 36, rate: 0.26, phase: 0.0, range: 26, halfAngleDeg: 8, color: 0xffe1a8 },
      { id: "m1_east", x: 14, z: -8, aimX: -2, aimZ: 4, mast: 8.5, arcDeg: 36, rate: 0.22, phase: 2.1, range: 30, halfAngleDeg: 8, color: 0xffe1a8 },
    ],
  },
  // construction site: the tower crane's work light, dead until the yard wakes up
  2: {
    darkness: 0.2,
    searchlights: [
      { id: "m2_crane", x: 22, z: -8, aimX: -2, aimZ: -4, mast: 14, arcDeg: 46, rate: 0.3, phase: 0.6, range: 38, halfAngleDeg: 8.5, requiresThreat: 1, color: 0xdfe9f2 },
    ],
  },
  // night downtown: three floodlights hunting the avenue under the sniper roofs
  3: {
    darkness: 0.9,
    searchlights: [
      { id: "m3_west", x: -11, z: 20, aimX: 4, aimZ: 0, mast: 3.2, arcDeg: 42, rate: 0.28, phase: 0.0, range: 42, halfAngleDeg: 7.5, color: 0xbfe6ff },
      { id: "m3_east", x: 12, z: -6, aimX: -4, aimZ: 14, mast: 3.2, arcDeg: 42, rate: 0.24, phase: 2.4, range: 48, halfAngleDeg: 7.5, color: 0xbfe6ff },
      { id: "m3_north", x: 0, z: -26, aimX: 0, aimZ: -8, mast: 8, arcDeg: 46, rate: 0.2, phase: 4.1, range: 30, halfAngleDeg: 7, color: 0xbfe6ff },
    ],
  },
  // harbour: the fog horn, not a light
  4: {
    darkness: 0.55,
    foghorn: { minGap: 34, maxGap: 52, duration: 10 },
  },
  // storm-lit tower: lightning only
  5: {
    darkness: 0.85,
    lightning: { minGap: 13, maxGap: 21, warn: 0.9, flash: 0.55, visionBoost: 1.55, boostSec: 0.95 },
  },
  // alpine citadel: lightning plus two tower floodlights over the approach
  6: {
    darkness: 0.9,
    lightning: { minGap: 11, maxGap: 19, warn: 0.85, flash: 0.5, visionBoost: 1.6, boostSec: 1.0 },
    searchlights: [
      { id: "m6_west", x: -42, z: 12, aimX: -10, aimZ: 8, mast: 16, arcDeg: 44, rate: 0.24, phase: 0.0, range: 54, halfAngleDeg: 6.5, color: 0xd6d9ff },
      { id: "m6_east", x: 42, z: -30, aimX: 8, aimZ: -26, mast: 16, arcDeg: 44, rate: 0.28, phase: 2.8, range: 54, halfAngleDeg: 6.5, color: 0xd6d9ff },
    ],
  },
};

export function hazardPlanFor(missionId: number): HazardPlan | null {
  return MISSION_HAZARDS[missionId] ?? null;
}

/* ------------------------------------------------------------------ *
 * Searchlight geometry
 * ------------------------------------------------------------------ */

const DEG = Math.PI / 180;

/** Beam aim point after `t` seconds of panning: the aim point swung around the mast foot. */
export function sweepTarget(spec: SearchlightSpec, t: number): { x: number; z: number; bearingRad: number } {
  const dx = spec.aimX - spec.x;
  const dz = spec.aimZ - spec.z;
  const base = Math.atan2(dx, dz);
  const dist = Math.max(2, Math.hypot(dx, dz));
  const sweep = (spec.arcDeg ?? 35) * DEG * Math.sin((spec.rate ?? 0.35) * t + (spec.phase ?? 0));
  const bearing = base + sweep;
  return {
    x: spec.x + Math.sin(bearing) * dist,
    z: spec.z + Math.cos(bearing) * dist,
    bearingRad: bearing,
  };
}

/**
 * Is the operative inside the beam cone, and how deep? Returns 0..1 where 1 is dead centre.
 * Pure dot-product geometry — the caller still has to prove line of sight.
 */
export function coneFactor(
  origin: { x: number; y: number; z: number },
  target: { x: number; y: number; z: number },
  point: { x: number; y: number; z: number },
  halfAngleDeg: number,
  range: number,
): number {
  const ax = target.x - origin.x;
  const ay = target.y - origin.y;
  const az = target.z - origin.z;
  const aLen = Math.hypot(ax, ay, az);
  if (aLen < 1e-4) return 0;
  const px = point.x - origin.x;
  const py = point.y - origin.y;
  const pz = point.z - origin.z;
  const pLen = Math.hypot(px, py, pz);
  if (pLen < 1e-4 || pLen > range) return 0;
  const cos = (ax * px + ay * py + az * pz) / (aLen * pLen);
  const cosLimit = Math.cos(halfAngleDeg * DEG);
  if (cos <= cosLimit) return 0;
  // 0 at the cone edge, 1 on the axis — squared so the middle of the beam is the dangerous part
  const t = (cos - cosLimit) / Math.max(1e-4, 1 - cosLimit);
  return t * t;
}

export interface ExposureStep {
  current: number;
  /** 0..1 beam depth from `coneFactor` (0 = not lit) */
  factor: number;
  crouched: boolean;
  dt: number;
}

export const EXPOSURE_RISE = 0.75;
export const EXPOSURE_RISE_CROUCHED = 0.3;
export const EXPOSURE_FALL = 0.4;

/** Integrate the "you are standing in a spotlight" meter. */
export function stepExposure({ current, factor, crouched, dt }: ExposureStep): number {
  if (factor <= 0) return Math.max(0, current - EXPOSURE_FALL * dt);
  const rate = (crouched ? EXPOSURE_RISE_CROUCHED : EXPOSURE_RISE) * (0.35 + 0.65 * factor);
  return Math.min(1, current + rate * dt);
}

/** Seconds from dark to fully lit — the number the player actually feels. */
export function timeToSpot(factor: number, crouched: boolean): number {
  const rate = (crouched ? EXPOSURE_RISE_CROUCHED : EXPOSURE_RISE) * (0.35 + 0.65 * Math.max(0, factor));
  return rate <= 0 ? Infinity : 1 / rate;
}

/* ------------------------------------------------------------------ *
 * Storm schedule
 * ------------------------------------------------------------------ */

export interface StormState {
  /** seconds until the next pre-flash */
  untilWarn: number;
  /** 0 = idle, 1 = pre-flash warning, 2 = main flash */
  phase: 0 | 1 | 2;
  /** seconds left in the current phase */
  left: number;
}

export function stormGap(spec: LightningSpec, rng: () => number): number {
  return spec.minGap + (spec.maxGap - spec.minGap) * rng();
}

/**
 * Flash envelope 0..1 for a strike that began `t` seconds ago: a stutter, then a decay. The
 * double-pulse matters — a single smooth ramp reads as a light being switched on, not lightning.
 */
export function flashEnvelope(t: number, flashSec: number): number {
  if (t <= 0 || t >= flashSec) return 0;
  const u = t / flashSec;
  const stutter = u < 0.18 ? 1 : u < 0.3 ? 0.35 : u < 0.46 ? 0.9 : 1;
  const decay = Math.pow(1 - Math.min(1, (u - 0.2) / 0.8), 1.6);
  return Math.max(0, stutter * (u < 0.2 ? 1 : decay));
}

/** Pre-flash warning strength: a distant sheet-lightning glow, no vision boost. */
export function warnEnvelope(t: number, warnSec: number): number {
  if (t <= 0 || t >= warnSec) return 0;
  const u = t / warnSec;
  return 0.28 * Math.sin(u * Math.PI) ** 2;
}

/* ------------------------------------------------------------------ *
 * Fog horn
 * ------------------------------------------------------------------ */

export interface HornState {
  active: boolean;
  /** seconds of horn left */
  left: number;
  /** seconds until the next horn */
  nextIn: number;
}

export function hornState(elapsed: number, spec: FoghornSpec): HornState {
  const period = Math.max(spec.duration + 4, (spec.minGap + spec.maxGap) / 2);
  const cycle = elapsed % period;
  if (cycle < spec.duration) {
    return { active: true, left: spec.duration - cycle, nextIn: 0 };
  }
  return { active: false, left: 0, nextIn: period - cycle };
}

/* ------------------------------------------------------------------ *
 * HUD copy
 * ------------------------------------------------------------------ */

export interface HazardHud {
  kind: HazardKind;
  label: string;
  detail: string;
  /** 0..1 progress bar (beam exposure, flash strength) */
  level: number;
  accent: string;
}

export function searchlightHud(exposure: number, crouched: boolean, lit: boolean): HazardHud | null {
  if (!lit && exposure <= 0.02) return null;
  const pct = Math.round(exposure * 100);
  return {
    kind: "searchlight",
    label: lit ? "Searchlight · in beam" : "Searchlight · breaking contact",
    detail: lit
      ? `${pct}% exposed${crouched ? " · crouched" : ""} — break the cone`
      : `${pct}% — keep moving`,
    level: exposure,
    accent: exposure > 0.65 ? "#ef4444" : exposure > 0.3 ? "#f59e0b" : "#38bdf8",
  };
}

export function stormHud(strength: number, boosted: boolean): HazardHud | null {
  if (strength <= 0.01) return null;
  return {
    kind: "lightning",
    label: boosted ? "Lightning · exposed" : "Storm · sheet lightning",
    detail: boosted ? "Snipers can see you in the flash — get under cover" : "Flash incoming",
    level: Math.min(1, strength),
    accent: boosted ? "#ef4444" : "#a5b4fc",
  };
}

export function hornHud(state: HornState): HazardHud | null {
  if (!state.active) return null;
  return {
    kind: "foghorn",
    label: "Fog horn · noise masked",
    detail: `${Math.ceil(state.left)}s of cover for your footsteps`,
    level: Math.min(1, state.left / 10),
    accent: "#22d3ee",
  };
}
