/**
 * Mid-mission checkpoints.
 *
 * A mission used to be all-or-nothing: dying called `onMissionEnd(..., false)` and the only way
 * back in was `startMission()` — a full level rebuild followed by the deployment cinematic and
 * the phone briefing, i.e. every objective cleared since the start had to be done again.
 *
 * The checkpoint here is deliberately *not* a world snapshot. The world keeps running (dead
 * guards stay dead, wrecked props stay wrecked, a burned jammer net stays down); the checkpoint
 * only remembers where the operative stood when the last objective fell, and the respawn is an
 * in-place one: same `missionSeq`, no reload, no cinematic, full kit.
 *
 * Everything decision-shaped lives in this file so it can be probed without WebGL —
 * see `test/mission-checkpoint-probe.html`.
 */

export interface MissionCheckpoint {
  /** where the operative was standing when the checkpoint was secured */
  x: number;
  y: number;
  z: number;
  yawDeg: number;
  /** HUD line, e.g. "Checkpoint · 2/4 Scrub the corporate mainframe" */
  label: string;
  /** objective index (display order) that created this checkpoint; -1 = insertion */
  objectiveIndex: number;
  /** mission clock at capture, seconds */
  missionSec: number;
}

export interface CheckpointInput {
  x: number;
  y: number;
  z: number;
  yawDeg: number;
  label: string;
  objectiveIndex: number;
  missionSec: number;
}

export function makeCheckpoint(input: CheckpointInput): MissionCheckpoint {
  return {
    x: input.x,
    y: input.y,
    z: input.z,
    yawDeg: ((input.yawDeg % 360) + 360) % 360,
    label: input.label,
    objectiveIndex: input.objectiveIndex,
    missionSec: Math.max(0, input.missionSec),
  };
}

/**
 * Checkpoints only ever move forward through the objective chain (or from the insertion point to
 * the first objective). Re-securing an earlier slot — which a player can do by clearing out of
 * order — must not teleport the respawn backwards, and nothing is captured after extraction.
 */
export function shouldReplaceCheckpoint(
  current: MissionCheckpoint | null,
  next: { objectiveIndex: number; isExtract: boolean },
): boolean {
  if (next.isExtract) return false;
  if (!current) return true;
  return next.objectiveIndex > current.objectiveIndex;
}

/** "Checkpoint · 2/4 Scrub the corporate mainframe" */
export function checkpointLabel(objectiveIndex: number, total: number, objectiveLabel: string): string {
  if (objectiveIndex < 0) return "Checkpoint · insertion";
  const slot = total > 0 ? Math.min(total, objectiveIndex + 1) : objectiveIndex + 1;
  return `Checkpoint · ${slot}/${Math.max(total, slot)} ${objectiveLabel}`;
}

/** How long the respawned operative cannot be hurt — enough to break contact, not to fight from. */
export const CHECKPOINT_GRACE_SEC = 2.0;

/** Anything the K.I.A. panel needs to describe the resume point. */
export function checkpointResumeHint(checkpoint: MissionCheckpoint | null): string | null {
  if (!checkpoint) return null;
  return checkpoint.label;
}
