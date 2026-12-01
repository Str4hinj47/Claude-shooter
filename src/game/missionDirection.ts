/**
 * Mission direction maths.
 *
 * The Game class owns the stateful side of a mission (spawning, HUD emissions, geometry
 * queries); every *decision* that can be argued about lives here as a pure function so it
 * can be probed without a WebGL context — see `test/mission-direction-probe.html`.
 *
 * The two questions this file answers:
 *   1. Which objective is the player actually on, and what should the HUD say about it?
 *   2. How loudly has the mission escalated, and how many reinforcements does that buy?
 */

export type ThreatLevel = 0 | 1 | 2 | 3;

export const THREAT_LABELS: Record<ThreatLevel, string> = {
  0: "CALM",
  1: "CONTACT",
  2: "SWEEP",
  3: "LOCKDOWN",
};

export const THREAT_ACCENTS: Record<ThreatLevel, string> = {
  0: "#9ca3af",
  1: "#fbbf24",
  2: "#f59e0b",
  3: "#ef4444",
};

const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));

/* ------------------------------------------------------------------ *
 * Objective staging
 * ------------------------------------------------------------------ */

/**
 * Index of the objective the HUD should spotlight: the first unfinished slot in the
 * mission's authored order. `-1` when everything is done (mission is on its way out).
 *
 * The order is authored, not enforced — a player may clear a later slot first, and the
 * spotlight simply moves to the next thing still open.
 */
export function nextActiveIndex(done: readonly boolean[]): number {
  for (let i = 0; i < done.length; i++) if (!done[i]) return i;
  return -1;
}

export interface StageView {
  stage: number;
  active: boolean;
}

/** 1-based stage numbers plus the single spotlighted slot, for a list of done flags. */
export function stageView(done: readonly boolean[]): StageView[] {
  const activeIdx = nextActiveIndex(done);
  return done.map((_, i) => ({ stage: i + 1, active: i === activeIdx }));
}

/** Completed count over the slots that count toward completion (extract/travel excluded). */
export function objectiveTally(
  objectives: readonly { id: string; done: boolean }[],
): { done: number; total: number; allDone: boolean } {
  const trackable = objectives.filter((o) => o.id !== "extract" && o.id !== "travel");
  const done = trackable.filter((o) => o.done).length;
  return { done, total: trackable.length, allDone: trackable.length > 0 && done >= trackable.length };
}

/* ------------------------------------------------------------------ *
 * Escalation ladder
 * ------------------------------------------------------------------ */

export interface ThreatInputs {
  /** a guard has actually seen / heard the player */
  firstContact: boolean;
  /** kills of the authored roster (reinforcements do not count) */
  coreKills: number;
  /** authored roster size, boss excluded */
  roster: number;
  alerts: number;
  bossHurt: boolean;
  bossKilled: boolean;
}

/**
 * ladder: 0 calm → 1 contact → 2 sweep → 3 lockdown
 *  - contact  : any contact at all
 *  - sweep    : a third of the roster down, or two separate alerts
 *  - lockdown : 60 % down, a wounded boss in the room, or the boss already dead
 */
export function threatTargetLevel(t: ThreatInputs): ThreatLevel {
  const roster = Math.max(1, t.roster);
  const frac = t.coreKills / roster;
  let level: ThreatLevel = 0;
  if (t.firstContact || t.coreKills > 0) level = 1;
  if (frac >= 0.34 || t.alerts >= 2) level = 2;
  if (frac >= 0.6 || (t.bossHurt && frac >= 0.34) || t.bossKilled) level = 3;
  return level;
}

/** Total reinforcements a mission will ever send, from its authored roster. */
export function reinforcementBudget(roster: number): number {
  return Math.round(clamp(roster * 0.35, 2, 8));
}

/** Seconds between reinforcement waves. A live jammer net runs them hotter. */
export function waveInterval(level: ThreatLevel, jamming: boolean): number {
  const base = level >= 3 ? 20 : 30;
  return base * (jamming ? 0.75 : 1);
}

/** Squad size for a wave, never more than what is left in the budget. */
export function waveSize(level: ThreatLevel, budget: number): number {
  if (budget <= 0) return 0;
  return Math.min(budget, level >= 3 ? 3 : 2);
}

export type ThreatDetailState = {
  commsDown: boolean;
  /** seconds to the next wave, null when none is queued */
  waveIn: number | null;
  budget: number;
};

export function threatDetail(state: ThreatDetailState): string {
  if (state.commsDown) return "Comms network down · no reinforcements";
  if (state.waveIn !== null && state.waveIn > 0) return `Reinforcements inbound · ${Math.ceil(state.waveIn)}s`;
  if (state.budget > 0) return `${state.budget} more held in reserve`;
  return "No reinforcements left";
}

/* ------------------------------------------------------------------ *
 * Navigation helpers
 * ------------------------------------------------------------------ */

const COMPASS = [
  "north",
  "north-east",
  "east",
  "south-east",
  "south",
  "south-west",
  "west",
  "north-west",
] as const;

/** Compass word for a delta, in the game's +Z = north / +X = east frame. */
export function compassFromDelta(dx: number, dz: number): string {
  const ang = Math.atan2(dx, dz);
  const idx = Math.round(((ang + Math.PI * 2) % (Math.PI * 2)) / (Math.PI / 4)) % 8;
  return COMPASS[idx];
}

/** Short HUD suffix for a distance in metres. */
export function distanceLabel(metres: number | null | undefined): string {
  if (metres === null || metres === undefined || !Number.isFinite(metres)) return "";
  return `${Math.max(0, Math.round(metres))}m`;
}
