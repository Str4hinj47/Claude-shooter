/* ------------------------------------------------------------------ */
/*  Vehicle mounting — getting in and out of a car, for any character  */
/*                                                                     */
/*  Nobody in this project has a mocap clip for opening a car door, so */
/*  the motion is built the way the rest of the rig is: target the     */
/*  joints in world space (hips on the seat, feet on the floor pan,    */
/*  hands on the wheel or the door frame) and let two-bone IK do the   */
/*  rest. That is body-agnostic — the player, a police officer and a   */
/*  pedestrian all use this same code path with their own bones.       */
/* ------------------------------------------------------------------ */
import * as THREE from "three";
import { clamp } from "./math";

export interface MountBones {
  hips: THREE.Object3D;
  spine: THREE.Object3D;
  spine1: THREE.Object3D;
  spine2: THREE.Object3D;
  neck: THREE.Object3D;
  head: THREE.Object3D;
  lArm: THREE.Object3D;
  lFore: THREE.Object3D;
  lHand: THREE.Object3D;
  rArm: THREE.Object3D;
  rFore: THREE.Object3D;
  rHand: THREE.Object3D;
  lUpLeg: THREE.Object3D;
  lLeg: THREE.Object3D;
  lFoot: THREE.Object3D;
  rUpLeg: THREE.Object3D;
  rLeg: THREE.Object3D;
  rFoot: THREE.Object3D;
}

const BONE_NAMES: Record<keyof MountBones, string> = {
  hips: "Hips",
  spine: "Spine",
  spine1: "Spine1",
  spine2: "Spine2",
  neck: "Neck",
  head: "Head",
  lArm: "LeftArm",
  lFore: "LeftForeArm",
  lHand: "LeftHand",
  rArm: "RightArm",
  rFore: "RightForeArm",
  rHand: "RightHand",
  lUpLeg: "LeftUpLeg",
  lLeg: "LeftLeg",
  lFoot: "LeftFoot",
  rUpLeg: "RightUpLeg",
  rLeg: "RightLeg",
  rFoot: "RightFoot",
};

/** resolve Mixamo/UE bone names under any character root, however the GLB spelled them */
export function resolveMountBones(root: THREE.Object3D): MountBones | null {
  const found: Partial<Record<keyof MountBones, THREE.Object3D>> = {};
  root.traverse((o) => {
    const raw = o.name.replace(/^mixamorig:?/, "");
    for (const key of Object.keys(BONE_NAMES) as (keyof MountBones)[]) {
      if (found[key]) continue;
      if (raw === BONE_NAMES[key] || o.name === BONE_NAMES[key]) found[key] = o;
    }
  });
  for (const key of Object.keys(BONE_NAMES) as (keyof MountBones)[]) {
    if (!found[key]) return null;
  }
  return found as MountBones;
}

/** A fully specified pose frame in world space. `weight` blends the whole thing in. */
/** a blank frame, for callers that reuse one every tick */
export function makeMountFrame(): MountFrame {
  return {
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
}

export interface MountFrame {
  weight: number;
  hip: THREE.Vector3;
  footL: THREE.Vector3;
  footR: THREE.Vector3;
  handL: THREE.Vector3;
  handR: THREE.Vector3;
  /** body facing (radians, same convention as SoldierRig.root.rotation.y) */
  yaw: number;
  /** extra forward pitch of the torso, radians (ducking into the cabin) */
  torsoPitch: number;
  /** head pitch, radians (looking at the wheel / out of the windscreen) */
  headPitch: number;
  /** 0..1 how much of the normal walking stride to keep (0 = legs fully IK'd) */
  footLock: number;
  /** extra body turn away from the car's heading, radians (he turns in towards the door) */
  yawOffset?: number;
}

const _v1 = new THREE.Vector3();
const _v2 = new THREE.Vector3();
const _v3 = new THREE.Vector3();
const _v4 = new THREE.Vector3();
const _qa = new THREE.Quaternion();
const _qb = new THREE.Quaternion();
const _qc = new THREE.Quaternion();

function rotateWorld(bone: THREE.Object3D, dq: THREE.Quaternion) {
  const wq = bone.getWorldQuaternion(_qa);
  const pq = bone.parent!.getWorldQuaternion(_qb).invert();
  wq.premultiply(dq);
  bone.quaternion.copy(pq.multiply(wq));
  bone.updateMatrixWorld(true);
}

function twoBoneIK(
  a: THREE.Object3D,
  b: THREE.Object3D,
  c: THREE.Object3D,
  target: THREE.Vector3,
  pole: THREE.Vector3,
  stretch = 0.999,
) {
  a.updateWorldMatrix(true, false);
  const A = a.getWorldPosition(_v1.clone());
  const Bp = b.getWorldPosition(_v2.clone());
  const C = c.getWorldPosition(_v3.clone());
  const l1 = A.distanceTo(Bp);
  const l2 = Bp.distanceTo(C);
  const AT = target.clone().sub(A);
  let d = AT.length();
  d = clamp(d, Math.abs(l1 - l2) + 1e-3, (l1 + l2) * stretch);
  const axis = AT.normalize();
  const pp = pole.clone().sub(axis.clone().multiplyScalar(pole.dot(axis)));
  if (pp.lengthSq() < 1e-6) pp.set(0, -1, 0);
  pp.normalize();
  const x = (l1 * l1 - l2 * l2 + d * d) / (2 * d);
  const h = Math.sqrt(Math.max(0, l1 * l1 - x * x));
  const E = A.clone().add(axis.clone().multiplyScalar(x)).add(pp.multiplyScalar(h));
  const T = A.clone().add(axis.clone().multiplyScalar(d));
  rotateWorld(a, new THREE.Quaternion().setFromUnitVectors(Bp.clone().sub(A).normalize(), E.clone().sub(A).normalize()));
  b.getWorldPosition(Bp);
  c.getWorldPosition(C);
  rotateWorld(b, new THREE.Quaternion().setFromUnitVectors(C.clone().sub(Bp).normalize(), T.clone().sub(Bp).normalize()));
}

/**
 * Blend a character from whatever pose it is currently in toward a world-space mount pose.
 * Every target is lerped from where that joint *is* right now, so a weight ramp is a smooth
 * transition rather than a snap, and the same call handles the whole get-in sequence.
 */
export function applyMountPose(bones: MountBones, frame: MountFrame) {
  const w = clamp(frame.weight, 0, 1);
  if (w <= 0.0001) return;

  const yawFwd = _v1.set(Math.sin(frame.yaw), 0, Math.cos(frame.yaw)).normalize();
  const yawRight = _v2.set(Math.cos(frame.yaw), 0, -Math.sin(frame.yaw)).normalize();

  // ---- hips: pull the pelvis onto the target, then everything else follows from IK
  const hips = bones.hips;
  const hipNow = hips.getWorldPosition(new THREE.Vector3());
  const hipTarget = hipNow.clone().lerp(frame.hip, w);
  hips.parent!.updateWorldMatrix(true, false);
  hips.position.copy(hips.parent!.worldToLocal(hipTarget));
  hips.updateMatrixWorld(true);

  // ---- torso: upright and turned with the seat, plus a duck under the roofline
  const torsoQ = _qa.setFromEuler(new THREE.Euler(frame.torsoPitch * w, 0, 0, "YXZ"));
  const yawQ = new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(0, 1, 0), frame.yaw);
  // desired world orientation of the chest chain: seat yaw, forward pitch
  for (const [bone, k] of [
    [bones.spine, 0.34],
    [bones.spine1, 0.33],
    [bones.spine2, 0.33],
  ] as [THREE.Object3D, number][]) {
    const cur = bone.getWorldQuaternion(new THREE.Quaternion());
    const want = yawQ.clone().multiply(_qc.setFromEuler(new THREE.Euler(frame.torsoPitch, 0, 0, "YXZ")));
    const blended = cur.slerp(want, k * w);
    const pq = bone.parent!.getWorldQuaternion(new THREE.Quaternion()).invert();
    bone.quaternion.copy(pq.multiply(blended));
    bone.updateMatrixWorld(true);
  }
  void torsoQ;

  // ---- head: level, looking where the seat faces
  for (const [bone, k] of [
    [bones.neck, 0.45],
    [bones.head, 0.6],
  ] as [THREE.Object3D, number][]) {
    const cur = bone.getWorldQuaternion(new THREE.Quaternion());
    const want = yawQ.clone().multiply(_qc.setFromEuler(new THREE.Euler(frame.headPitch + frame.torsoPitch * 0.5, 0, 0, "YXZ")));
    const blended = cur.slerp(want, k * w);
    const pq = bone.parent!.getWorldQuaternion(new THREE.Quaternion()).invert();
    bone.quaternion.copy(pq.multiply(blended));
    bone.updateMatrixWorld(true);
  }

  // ---- legs: knees forward, feet on the target points
  const legPole = yawFwd.clone().multiplyScalar(0.85).addScaledVector(yawRight, 0.1);
  for (const [up, calf, foot, target, side] of [
    [bones.lUpLeg, bones.lLeg, bones.lFoot, frame.footL, 1],
    [bones.rUpLeg, bones.rLeg, bones.rFoot, frame.footR, -1],
  ] as [THREE.Object3D, THREE.Object3D, THREE.Object3D, THREE.Vector3, number][]) {
    if (frame.footLock > 0.98) continue;
    const cur = foot.getWorldPosition(_v3.clone());
    const to = cur.lerp(target, w);
    const pole = legPole.clone().addScaledVector(yawRight, side * 0.12);
    twoBoneIK(up, calf, foot, to, pole, 0.9995);
    // keep the sole flat on the floor pan
    const footQ = foot.getWorldQuaternion(new THREE.Quaternion());
    const wantFoot = yawQ.clone().multiply(_qc.setFromEuler(new THREE.Euler(0.18 * w, 0, 0, "YXZ")));
    const pq = foot.parent!.getWorldQuaternion(new THREE.Quaternion()).invert();
    foot.quaternion.copy(pq.multiply(footQ.slerp(wantFoot, 0.85 * w)));
    foot.updateMatrixWorld(true);
  }

  // ---- arms: elbows down and out, hands on the wheel / door frame
  const armPole = _v4.set(0, -1, 0).addScaledVector(yawRight, 0.35).normalize();
  for (const [arm, fore, hand, target, side] of [
    [bones.lArm, bones.lFore, bones.lHand, frame.handL, 1],
    [bones.rArm, bones.rFore, bones.rHand, frame.handR, -1],
  ] as [THREE.Object3D, THREE.Object3D, THREE.Object3D, THREE.Vector3, number][]) {
    const cur = hand.getWorldPosition(_v3.clone());
    const to = cur.lerp(target, w);
    const pole = armPole.clone().addScaledVector(yawRight, side * 0.25).addScaledVector(yawFwd, -0.15);
    twoBoneIK(arm, fore, hand, to, pole, 0.995);
    const wantHand = yawQ.clone().multiply(_qc.setFromEuler(new THREE.Euler(-0.5 * w, 0, 0, "YXZ")));
    const pq = hand.parent!.getWorldQuaternion(new THREE.Quaternion()).invert();
    const q = hand.getWorldQuaternion(new THREE.Quaternion()).slerp(wantHand, 0.5 * w);
    hand.quaternion.copy(pq.multiply(q));
    hand.updateMatrixWorld(true);
  }
}

/* ------------------------------------------------------------------ */
/*  Vehicle seat anchors                                               */
/* ------------------------------------------------------------------ */

export interface MountAnchors {
  /** where the body sits: hips, in world space, while driving */
  hip: THREE.Vector3;
  /** ankle targets on the floor pan */
  footL: THREE.Vector3;
  footR: THREE.Vector3;
  /** hand targets, 9 and 3 on the wheel */
  handL: THREE.Vector3;
  handR: THREE.Vector3;
  /** standing point on the pavement outside the driver's door */
  doorOut: THREE.Vector3;
  /** the door aperture the body passes through */
  doorIn: THREE.Vector3;
  /** ground point under the seat (root position while seated) */
  seatRoot: THREE.Vector3;
  /** car facing */
  yaw: number;
  /** roof height above the ground, used to duck */
  roofY: number;
  /** door hinge, for the hand-on-the-door beat */
  handle: THREE.Vector3;
}

/* ------------------------------------------------------------------ */
/*  The sequence itself                                                */
/* ------------------------------------------------------------------ */

type Stage = "approach" | "openDoor" | "stepIn" | "settle" | "seated" | "rise" | "stepOut" | "stand";

export interface MountSequence {
  mode: "enter" | "exit";
  t: number;
  duration: number;
  stage: Stage;
  done: boolean;
}

export function easeInOut(x: number): number {
  const t = clamp(x, 0, 1);
  return t * t * (3 - 2 * t);
}

function smooth(x: number): number {
  const t = clamp(x, 0, 1);
  return t * t * (3 - 2 * t);
}

/**
 * How far the driver's door should be open at this point of the sequence — the body waits for
 * the door, and the door shuts behind it.
 */
export function doorAmountFor(mode: "enter" | "exit", u: number): number {
  if (mode === "enter") {
    if (u < 0.05) return 0;
    if (u < 0.2) return smooth((u - 0.05) / 0.15);
    if (u < 0.9) return 1;
    return 1 - smooth((u - 0.9) / 0.1);
  }
  if (u < 0.09) return smooth(u / 0.09);
  if (u < 0.6) return 1;
  return 1 - smooth((u - 0.6) / 0.25);
}

const ENTER_TIME = 1.28;
const EXIT_TIME = 1.05;

/**
 * Produce the pose frame for one moment of a get-in or get-out, plus where the body's root
 * should be. Everything is derived from the anchors, so it works for any car and any rig.
 */
export function sampleMount(
  anchors: MountAnchors,
  mode: "enter" | "exit",
  t: number,
  duration: number,
  out: MountFrame,
  rootOut: THREE.Vector3,
  hipHeight = 0.97,
): Stage {
  const u = clamp(t / duration, 0, 1);
  const fwd = new THREE.Vector3(Math.sin(anchors.yaw), 0, Math.cos(anchors.yaw));
  const right = new THREE.Vector3(Math.cos(anchors.yaw), 0, -Math.sin(anchors.yaw));

  out.yaw = anchors.yaw;
  out.yawOffset = 0;
  out.footLock = 0;
  out.handL.copy(anchors.handL);
  out.handR.copy(anchors.handR);
  out.footL.copy(anchors.footL);
  out.footR.copy(anchors.footR);
  out.hip.copy(anchors.hip);
  out.torsoPitch = 0;
  out.headPitch = 0;

  // the standing poses, outside the car
  const standHip = anchors.doorOut.clone().setY(anchors.doorOut.y + hipHeight);
  const standFootL = anchors.doorOut.clone().addScaledVector(fwd, 0.16).addScaledVector(right, 0.1).setY(anchors.doorOut.y + 0.1);
  const standFootR = anchors.doorOut.clone().addScaledVector(fwd, -0.16).addScaledVector(right, -0.1).setY(anchors.doorOut.y + 0.1);
  const nrp = (v: THREE.Vector3, x: number, y: number, z: number) => v.clone().addScaledVector(fwd, x).addScaledVector(right, y).add(new THREE.Vector3(0, z, 0));

  if (mode === "enter") {
    if (u < 0.22) {
      // stood at the door, right hand on the handle, weight on the outside foot
      const k = smooth(u / 0.22);
      rootOut.copy(anchors.doorOut);
      out.hip.copy(standHip);
      out.footL.copy(standFootL);
      out.footR.copy(standFootR);
      out.handR.copy(anchors.handle);
      out.handL.copy(nrp(standHip, 0.06, 0.1, -0.42));
      out.weight = 0.55 * k;
      out.torsoPitch = 0.12 * k;
      // shoulders open towards the door he is reaching for
      out.yawOffset = -0.5 * k;
      out.yaw = anchors.yaw + out.yawOffset;
      return "openDoor";
    }
    if (u < 0.52) {
      // one knee up on the sill, head ducking under the roof
      const k = smooth((u - 0.22) / 0.3);
      rootOut.copy(anchors.doorOut).lerp(anchors.seatRoot, k * 0.82);
      out.hip.copy(standHip).lerp(anchors.hip.clone().setY(anchors.hip.y + 0.06), k);
      out.footL.copy(standFootL);
      out.footR.copy(standFootR).lerp(anchors.footR, k);
      out.handR.copy(anchors.handle).lerp(anchors.handR, k);
      out.handL.copy(nrp(standHip, 0.06, 0.1, -0.42)).lerp(anchors.doorIn, k);
      out.weight = 0.55 + 0.45 * k;
      out.torsoPitch = 0.12 + 0.34 * k;
      out.headPitch = -0.22 * k;
      out.yawOffset = -0.5 * (1 - k);
      out.yaw = anchors.yaw + out.yawOffset;
      return "stepIn";
    }
    // settle into the seat: hips down, both feet on the floor pan, hands to the wheel
    const k = smooth((u - 0.52) / 0.48);
    rootOut.copy(anchors.seatRoot);
    out.hip.copy(anchors.hip.clone().setY(anchors.hip.y + 0.06 * (1 - k)));
    out.footL.copy(anchors.footL);
    out.footR.copy(anchors.footR);
    out.handL.copy(anchors.doorIn).lerp(anchors.handL, k);
    out.handR.copy(anchors.handR);
    out.weight = 1;
    out.torsoPitch = 0.34 * (1 - k);
    out.headPitch = -0.22 * (1 - k);
    return k < 1 ? "settle" : "seated";
  }

  // ---- getting out: door first, legs swing out, then stand up
  if (u < 0.2) {
    const k = smooth(u / 0.2);
    rootOut.copy(anchors.seatRoot);
    out.weight = 1;
    out.torsoPitch = -0.06 * k;
    out.headPitch = -0.1 * k;
    // hands leave the wheel: one to the door frame
    out.handL.copy(anchors.handL).lerp(anchors.doorIn, k);
    out.handR.copy(anchors.handR).lerp(nrp(anchors.hip, 0.1, 0.05, -0.35), k * 0.6);
    return "openDoor";
  }
  if (u < 0.55) {
    const k = smooth((u - 0.2) / 0.35);
    rootOut.copy(anchors.seatRoot).lerp(anchors.doorOut, k);
    // hips stay over the seat while the legs swing out, then push up out of the car
    const rise = smooth((k - 0.3) / 0.7);
    out.hip.copy(anchors.hip).lerp(standHip, rise);
    out.footL.copy(anchors.footL).lerp(standFootL, smooth(k / 0.55));
    out.footR.copy(anchors.footR).lerp(standFootR, smooth((k - 0.35) / 0.65));
    out.handL.copy(anchors.doorIn);
    out.handR.copy(nrp(anchors.hip, 0.1, 0.05, -0.35)).lerp(standHip, k);
    out.weight = 1 - 0.25 * k;
    out.torsoPitch = 0.28 * k * (1 - rise * 0.6);
    out.headPitch = 0;
    return "stepOut";
  }
  const k = smooth((u - 0.55) / 0.45);
  rootOut.copy(anchors.doorOut);
  out.hip.copy(standHip);
  out.footL.copy(standFootL);
  out.footR.copy(standFootR);
  out.handL.copy(anchors.doorIn).lerp(standHip, k);
  out.handR.copy(standHip);
  out.weight = 0.75 * (1 - k);
  out.torsoPitch = 0.2 * (1 - k);
  return k < 1 ? "rise" : "stand";
}

/**
 * The driving pose: hips on the seat, feet on the floor pan, hands on the wheel with the grip
 * points sliding round as the wheel turns (so the shoulders follow a steer without extra work).
 */
export function sampleSeated(anchors: MountAnchors, out: MountFrame, steerAngle = 0, throttle = 0): void {
  const a = anchors;
  out.weight = 1;
  out.yaw = a.yaw;
  out.hip.copy(a.hip);
  out.footL.copy(a.footL);
  out.footR.copy(a.footR);
  const turn = clamp(steerAngle, -1, 1) * 0.6;
  const c = Math.cos(turn);
  const s = Math.sin(turn);
  const grip = (base: THREE.Vector3, sign: number, out2: THREE.Vector3) => {
    const dx = base.x - a.hip.x;
    const dz = base.z - a.hip.z;
    return out2.set(
      a.hip.x + dx * c - dz * s * sign,
      base.y - Math.abs(s) * 0.05,
      a.hip.z + dz * c + dx * s * sign,
    );
  };
  grip(a.handL, 1, out.handL);
  grip(a.handR, -1, out.handR);
  out.torsoPitch = 0.04 + Math.abs(throttle) * 0.03;
  out.headPitch = -0.06;
  out.footLock = 0;
}

export class MountAnimation {
  readonly frame: MountFrame = {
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
  readonly root = new THREE.Vector3();
  t = 0;
  stage: Stage = "approach";
  done = false;
  constructor(
    readonly anchors: MountAnchors,
    readonly mode: "enter" | "exit",
    /** hip height of this body while standing — keeps the stand poses correct for short / tall rigs */
    readonly hipHeight = 0.97,
  ) {
    this.duration = mode === "enter" ? ENTER_TIME : EXIT_TIME;
  }
  readonly duration: number;

  /** advance one frame; returns true while the animation is still running */
  update(dt: number): boolean {
    if (this.done) return false;
    this.t += dt;
    this.stage = sampleMount(this.anchors, this.mode, this.t, this.duration, this.frame, this.root, this.hipHeight);
    if (this.t >= this.duration) {
      this.done = true;
      this.stage = this.mode === "enter" ? "seated" : "stand";
      // hold the end pose for the final frame so there is no snap
      sampleMount(this.anchors, this.mode, this.duration, this.duration, this.frame, this.root, this.hipHeight);
      return false;
    }
    return true;
  }

  /** the seated pose, used every frame while driving */
  seatedFrame(out: MountFrame, steerAngle = 0, throttle = 0): void {
    sampleSeated(this.anchors, out, steerAngle, throttle);
  }
}
