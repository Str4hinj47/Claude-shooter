/**
 * "Hold" objectives — the one objective kind that costs time under fire.
 *
 * Everything else in a mission is a place you walk to or a thing you use. A hold is a place you
 * have to *stay in* while the compound converges on you, which is the beat the campaign was
 * missing: the moment you are not allowed to keep moving.
 *
 * The rules are deliberately forgiving rather than punishing:
 *  - the clock only advances while the operative is inside the zone and alive;
 *  - leaving pauses it, and the pause is announced for 4 s before anything is lost;
 *  - past that the meter bleeds at 0.6x, so a careless exit costs seconds, not the objective.
 *
 * Nothing here can fail a mission — a hold that goes wrong costs time and health, which the
 * checkpoint system already prices. The maths is pure; the Game and HUD only read it.
 */

export interface HoldSpec {
  /** seconds of continuous hold required */
  seconds: number;
  /** metres from the objective marker that still counts */
  radius: number;
}

export interface HoldRuntime {
  /** seconds accumulated */
  t: number;
  /** seconds spent outside the zone */
  out: number;
  /** the alarm has been raised by this hold */
  alerted: boolean;
  done: boolean;
}

export type HoldStatus = "idle" | "holding" | "returning" | "lost" | "done";

export const HOLD_GRACE_SEC = 4;
export const HOLD_DECAY = 0.6;
/** how long you must be inside before the compound notices you are holding */
export const HOLD_ALARM_SEC = 0.4;

export function newHold(): HoldRuntime {
  return { t: 0, out: 0, alerted: false, done: false };
}

export interface HoldUpdate {
  state: HoldRuntime;
  /** first time the operative committed to the hold — raise the alarm once */
  started: boolean;
  completed: boolean;
  /** the meter had progress and has just been wiped by staying away too long */
  lost: boolean;
}

export function stepHold(prev: HoldRuntime, spec: HoldSpec, frame: { dt: number; dist: number; alive: boolean }): HoldUpdate {
  const seconds = Math.max(3, spec.seconds);
  const radius = Math.max(1, spec.radius);
  const state: HoldRuntime = { ...prev };
  if (state.done || !frame.alive || frame.dt <= 0) {
    return { state, started: false, completed: false, lost: false };
  }

  let started = false;
  let lost = false;
  if (frame.dist <= radius) {
    state.out = 0;
    state.t = Math.min(seconds, state.t + frame.dt);
    if (!state.alerted && state.t >= Math.min(HOLD_ALARM_SEC, seconds * 0.5)) {
      state.alerted = true;
      started = true;
    }
  } else {
    state.out += frame.dt;
    if (state.out > HOLD_GRACE_SEC && state.t > 0) {
      const before = state.t;
      state.t = Math.max(0, state.t - frame.dt * HOLD_DECAY);
      if (before > 0 && state.t === 0) lost = true;
    }
  }

  let completed = false;
  if (state.t >= seconds && !state.done) {
    state.done = true;
    completed = true;
  }
  return { state, started, completed, lost };
}

export function holdRemaining(rt: HoldRuntime, spec: HoldSpec): number {
  return Math.max(0, Math.ceil(spec.seconds - rt.t));
}

export function holdFraction(rt: HoldRuntime, spec: HoldSpec): number {
  return Math.min(1, Math.max(0, rt.t / Math.max(1, spec.seconds)));
}

export function holdStatus(rt: HoldRuntime, spec: HoldSpec, dist: number): HoldStatus {
  if (rt.done) return "done";
  if (!rt.alerted) return "idle";
  if (rt.t <= 0) return "lost";
  if (dist > spec.radius) return rt.out <= HOLD_GRACE_SEC ? "returning" : "lost";
  return "holding";
}

/** "1:04" — the countdown the objective row shows. */
export function clockLabel(seconds: number): string {
  const s = Math.max(0, Math.ceil(seconds));
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;
}

export interface HoldHud {
  remaining: string;
  fraction: number;
  detail: string;
  accent: string;
  /** the HUD should pulse this row: you are losing ground */
  urgent: boolean;
}

export function holdHud(rt: HoldRuntime, spec: HoldSpec, dist: number): HoldHud | null {
  if (rt.done) return null;
  const status = holdStatus(rt, spec, dist);
  const remaining = clockLabel(holdRemaining(rt, spec));
  if (status === "idle") {
    return { remaining, fraction: 0, detail: "Get in the zone to start the clock", accent: "#94a3b8", urgent: false };
  }
  if (status === "holding") {
    return {
      remaining,
      fraction: holdFraction(rt, spec),
      detail: `${remaining} left · stay in the zone`,
      accent: "#38bdf8",
      urgent: false,
    };
  }
  if (status === "returning") {
    return {
      remaining,
      fraction: holdFraction(rt, spec),
      detail: `paused — back in the zone in ${Math.max(1, Math.ceil(HOLD_GRACE_SEC - rt.out))}s`,
      accent: "#f59e0b",
      urgent: false,
    };
  }
  return {
    remaining,
    fraction: holdFraction(rt, spec),
    detail: "cover lost — start again in the zone",
    accent: "#ef4444",
    urgent: true,
  };
}
