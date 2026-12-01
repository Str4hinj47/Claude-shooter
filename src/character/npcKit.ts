import * as THREE from "three";
import { RoundedBoxGeometry } from "three/examples/jsm/geometries/RoundedBoxGeometry.js";

/**
 * Procedural presentation kit for Rocketbox-sourced NPCs (enemies, allies, bosses).
 *
 * The stock character GLBs ship a baked uniform and little else: no plate carrier, no hat on the
 * bare-headed models, no faction marker, no kneepads, and a holster that floats off the thigh.
 * A squad of twelve guards therefore reads as one model photocopied twelve times.
 *
 * This module builds an inexpensive bone-attached loadout authored in METRES in a WORLD-ALIGNED
 * frame at bind pose (+Y up, +Z forward, character's right = -X), which is the same convention
 * `equipment.ts` uses for the player, so it drops onto every Rocketbox skeleton without retuning.
 * `npcLook()` turns a spawn seed into a deterministic wardrobe, so two guards standing next to
 * each other never look like twins.
 *
 * Measurements below were raycast off the real GLBs at bind pose (chest front z=+0.14, back
 * z=-0.13, shoulder span ±0.16, face plane z=+0.14, head top +0.21, thigh outer x=-0.17).
 */

export type NpcHeadwear = "none" | "cap" | "beanie" | "boonie" | "helmet";
export type NpcVest = "none" | "light" | "heavy";
export type NpcPack = "none" | "sling" | "daypack";

export interface NpcLook {
  /** stable identity seed (spawn index / body id) */
  seed: number;
  /** extra height multiplier, 0.96 .. 1.045 */
  height: number;
  /** X/Z girth multiplier, 0.93 .. 1.08 */
  build: number;
  /** skin albedo multiplier, 0.9 .. 1.06 */
  skin: number;
  /** -1 (cool) .. +1 (warm) skin bias so faces are not all the same tone */
  warmth: number;
  headwear: NpcHeadwear;
  shades: boolean;
  vest: NpcVest;
  pack: NpcPack;
  armband: boolean;
  kneePads: boolean;
  shoulderPlates: boolean;
  earpiece: boolean;
  /** faction accent (mission tint), used on armband / straps / patches */
  accent: number;
  /** carrier / pack fabric colour */
  gear: number;
}

export interface NpcKitOptions {
  vest: NpcVest;
  pack: NpcPack;
  headwear: NpcHeadwear;
  shades: boolean;
  armband: boolean;
  kneePads: boolean;
  shoulderPlates: boolean;
  earpiece: boolean;
  accent: number;
  gear: number;
  /** girth multiplier applied to the carrier/headwear */
  fit?: number;
}

export interface NpcKit {
  attach: (bones: Record<string, THREE.Object3D>) => void;
  setVisible: (v: boolean) => void;
  dispose: () => void;
  /** number of meshes in the kit, for probes/tests */
  readonly meshCount: number;
}

/* ------------------------------------------------------------------ */
/* geometry helpers                                                    */
/* ------------------------------------------------------------------ */

function makeMesh(
  geo: THREE.BufferGeometry,
  mat: THREE.Material,
  x = 0,
  y = 0,
  z = 0,
  rx = 0,
  ry = 0,
  rz = 0,
) {
  const m = new THREE.Mesh(geo, mat);
  m.position.set(x, y, z);
  m.rotation.set(rx, ry, rz);
  m.castShadow = true;
  m.receiveShadow = true;
  return m;
}

function rbox(
  w: number,
  h: number,
  d: number,
  r: number,
  mat: THREE.Material,
  x = 0,
  y = 0,
  z = 0,
  rx = 0,
  ry = 0,
  rz = 0,
) {
  const geo = new RoundedBoxGeometry(w, h, d, 3, Math.min(r, w / 2.2, h / 2.2, d / 2.2));
  return makeMesh(geo, mat, x, y, z, rx, ry, rz);
}

/** squashed hemisphere, used for every crown so heads never get a hard seam */
function dome(radius: number, mat: THREE.Material, x = 0, y = 0, z = 0, squash = 1, thetaLen = Math.PI * 0.55) {
  const geo = new THREE.SphereGeometry(radius, 20, 12, 0, Math.PI * 2, 0, thetaLen);
  const m = makeMesh(geo, mat, x, y, z);
  m.scale.set(1, squash, 1);
  return m;
}

function cyl(
  rTop: number,
  rBot: number,
  h: number,
  seg: number,
  mat: THREE.Material,
  x = 0,
  y = 0,
  z = 0,
  rx = 0,
  ry = 0,
  rz = 0,
) {
  return makeMesh(new THREE.CylinderGeometry(rTop, rBot, h, seg), mat, x, y, z, rx, ry, rz);
}

/* ------------------------------------------------------------------ */
/* the kit                                                             */
/* ------------------------------------------------------------------ */

export function buildNpcKit(o: NpcKitOptions): NpcKit {
  const fabric = new THREE.MeshPhysicalMaterial({
    color: 0x2b3037,
    roughness: 0.9,
    metalness: 0.02,
    sheen: 0.5,
    sheenRoughness: 0.8,
    sheenColor: new THREE.Color(0xb6c0cc),
  });
  const plate = new THREE.MeshPhysicalMaterial({
    color: 0x353b45,
    roughness: 0.6,
    metalness: 0.22,
    clearcoat: 0.12,
    clearcoatRoughness: 0.5,
    sheen: 0.2,
  });
  const accent = new THREE.MeshStandardMaterial({ color: 0x8899aa, roughness: 0.62, metalness: 0.12 });
  const cloth = new THREE.MeshPhysicalMaterial({
    color: 0x1c2027,
    roughness: 0.94,
    metalness: 0.0,
    sheen: 0.75,
    sheenRoughness: 0.85,
    sheenColor: new THREE.Color(0x8d99a8),
  });
  const dark = new THREE.MeshStandardMaterial({ color: 0x14171c, roughness: 0.52, metalness: 0.45 });
  const rigid = new THREE.MeshPhysicalMaterial({
    color: 0x23282f,
    roughness: 0.38,
    metalness: 0.28,
    clearcoat: 0.4,
    clearcoatRoughness: 0.3,
  });
  const lensMat = new THREE.MeshPhysicalMaterial({
    color: 0x0d1218,
    roughness: 0.07,
    metalness: 0.72,
    clearcoat: 1,
    clearcoatRoughness: 0.04,
    envMapIntensity: 1.1,
  });
  const metal = new THREE.MeshStandardMaterial({ color: 0x7b838d, roughness: 0.32, metalness: 0.9 });

  fabric.color.setHex(o.gear);
  plate.color.copy(fabric.color).multiplyScalar(1.1);
  cloth.color.copy(fabric.color).multiplyScalar(0.72);
  accent.color.setHex(o.accent);

  const torso = new THREE.Group();
  torso.name = "NpcKitTorso";
  const head = new THREE.Group();
  head.name = "NpcKitHead";
  const lArm = new THREE.Group();
  lArm.name = "NpcKitLArm";
  const rLeg = new THREE.Group();
  rLeg.name = "NpcKitRLeg";
  const lLeg = new THREE.Group();
  lLeg.name = "NpcKitLLeg";
  const groups = [torso, head, lArm, rLeg, lLeg];

  const heavy = o.vest === "heavy";

  /* ---------------- torso: plate carrier ---------------- */
  if (o.vest !== "none") {
    const hw = 0.132; // carrier half width
    const front = 0.162; // chest surface is at z=+0.16 (raycast at bind pose)
    const back = -0.152;

    torso.add(rbox(hw * 2, heavy ? 0.34 : 0.3, 0.036, 0.016, plate, 0, heavy ? -0.105 : -0.098, front));
    torso.add(rbox(hw * 1.92, heavy ? 0.36 : 0.32, 0.03, 0.014, plate, 0, heavy ? -0.1 : -0.092, back));
    // rib cummerbund bridging front and back panels
    for (const sx of [-1, 1]) {
      torso.add(rbox(0.04, heavy ? 0.2 : 0.17, 0.3, 0.016, fabric, sx * hw * 0.98, -0.12, 0.005));
      torso.add(rbox(0.018, 0.04, 0.028, 0.006, accent, sx * hw * 1.05, -0.05, 0.1));
    }
    // shoulder straps arcing over the trapezius
    for (const sx of [-1, 1]) {
      torso.add(rbox(0.05, 0.05, 0.3, 0.016, fabric, sx * 0.074, 0.096, 0.004, 0.05));
      torso.add(rbox(0.04, 0.016, 0.22, 0.005, accent, sx * 0.074, 0.122, 0.004, 0.05));
    }
    // magazine bank
    const pouches = heavy ? [-0.072, -0.024, 0.024, 0.072] : [-0.056, 0, 0.056];
    for (const px of pouches) {
      torso.add(rbox(heavy ? 0.052 : 0.058, 0.115, 0.05, 0.012, fabric, px, -0.19, front + 0.038));
      torso.add(rbox(heavy ? 0.04 : 0.046, 0.016, 0.052, 0.006, accent, px, -0.137, front + 0.04));
    }
    // admin pouch + radio on the weak side + whip antenna
    torso.add(rbox(0.085, 0.075, 0.032, 0.01, fabric, -0.092, -0.03, front + 0.032));
    torso.add(rbox(0.05, 0.1, 0.045, 0.01, rigid, 0.132, 0.0, front + 0.002, 0, 0.22));
    torso.add(cyl(0.005, 0.007, 0.21, 10, dark, 0.14, 0.12, front - 0.02, 0, 0, -0.06));
    // drag handle + faction patch on the back panel
    torso.add(rbox(0.075, 0.02, 0.02, 0.006, dark, 0, 0.058, back - 0.03));
    torso.add(rbox(0.07, 0.045, 0.008, 0.003, accent, 0.07, -0.055, back - 0.028));
  }

  if (o.shoulderPlates) {
    for (const sx of [-1, 1]) {
      torso.add(rbox(0.115, 0.085, 0.21, 0.03, plate, sx * 0.183, 0.072, 0.0, 0, 0, sx * 0.16));
      torso.add(rbox(0.028, 0.028, 0.15, 0.008, accent, sx * 0.194, 0.026, 0.0));
    }
  }

  if (o.pack === "daypack") {
    torso.add(rbox(0.24, 0.27, 0.14, 0.03, fabric, 0, -0.1, -0.238));
    torso.add(rbox(0.19, 0.1, 0.05, 0.014, fabric, 0, -0.21, -0.29));
    torso.add(rbox(0.21, 0.02, 0.12, 0.006, dark, 0, 0.02, -0.24));
    torso.add(cyl(0.042, 0.042, 0.24, 16, cloth, 0, 0.052, -0.245, 0, 0, Math.PI / 2));
  } else if (o.pack === "sling") {
    torso.add(rbox(0.15, 0.19, 0.07, 0.02, fabric, 0.16, -0.26, 0.04, 0, 0.3, 0.1));
    torso.add(rbox(0.09, 0.03, 0.012, 0.004, accent, 0.158, -0.205, 0.045, 0, 0.3, 0.1));
    torso.add(rbox(0.045, 0.5, 0.02, 0.006, cloth, 0.0, -0.05, 0.185, 0, 0, 0.42));
  }

  /* ---------------- head: crowns, shades, earpiece ---------------- */
  if (o.headwear === "cap") {
    head.add(dome(0.101, cloth, 0, 0.148, 0.006, 0.82));
    head.add(cyl(0.103, 0.105, 0.03, 20, cloth, 0, 0.113, 0.006));
    head.add(rbox(0.2, 0.012, 0.115, 0.004, cloth, 0, 0.112, 0.155, 0.14));
    head.add(rbox(0.028, 0.016, 0.012, 0.004, accent, 0, 0.152, 0.135));
  } else if (o.headwear === "beanie") {
    head.add(dome(0.099, cloth, 0, 0.138, 0.006, 1.0, Math.PI * 0.62));
    head.add(cyl(0.1, 0.103, 0.05, 20, cloth, 0, 0.098, 0.006));
  } else if (o.headwear === "boonie") {
    head.add(dome(0.1, cloth, 0, 0.145, 0.006, 0.9));
    head.add(cyl(0.163, 0.17, 0.012, 24, cloth, 0, 0.118, 0.006));
    head.add(cyl(0.101, 0.103, 0.03, 20, accent, 0, 0.126, 0.006));
  } else if (o.headwear === "helmet") {
    head.add(dome(0.118, rigid, 0, 0.128, 0.0, 0.99, Math.PI * 0.6));
    head.add(cyl(0.121, 0.123, 0.032, 22, rigid, 0, 0.058, 0.0));
    for (const sx of [-1, 1]) {
      head.add(rbox(0.014, 0.026, 0.11, 0.005, dark, sx * 0.114, 0.105, 0.005));
      head.add(rbox(0.012, 0.055, 0.012, 0.004, dark, sx * 0.092, 0.03, 0.03));
    }
    head.add(rbox(0.05, 0.028, 0.018, 0.006, metal, 0, 0.152, 0.108));
    head.add(rbox(0.1, 0.016, 0.014, 0.004, accent, 0, 0.176, 0.02));
  }

  if (o.shades) {
    for (const sx of [-1, 1]) {
      head.add(rbox(0.05, 0.026, 0.014, 0.008, lensMat, sx * 0.037, 0.062, 0.146, 0, sx * 0.26));
      head.add(rbox(0.012, 0.008, 0.07, 0.003, dark, sx * 0.072, 0.064, 0.105));
    }
    head.add(rbox(0.022, 0.006, 0.008, 0.002, dark, 0, 0.064, 0.15));
  }

  if (o.earpiece) {
    for (const sx of [-1, 1]) {
      head.add(cyl(0.024, 0.024, 0.018, 14, rigid, sx * 0.092, 0.022, 0.005, 0, 0, Math.PI / 2));
      head.add(cyl(0.015, 0.015, 0.024, 12, dark, sx * 0.1, 0.022, 0.005, 0, 0, Math.PI / 2));
      head.add(rbox(0.007, 0.007, 0.075, 0.002, dark, sx * 0.082, 0.0, 0.085, 0.45));
    }
    head.add(rbox(0.011, 0.007, 0.018, 0.003, accent, 0.092, 0.042, -0.005));
  }

  /* ---------------- arm band (hugs the upper arm) ---------------- */
  if (o.armband) {
    lArm.add(cyl(0.062, 0.062, 0.05, 18, accent, 0, 0, 0));
    lArm.add(cyl(0.064, 0.064, 0.012, 18, dark, 0, 0.03, 0));
  }

  /* ---------------- legs: kneepads + thigh holster ----------------
     Both are positioned from the actual joint positions at attach time (knee bone for the
     pads, hip -> knee direction for the holster), so they stay on the limb even though the
     Rocketbox bind pose is a mid-stride stance. */
  const rThigh = new THREE.Group();
  rThigh.name = "NpcKitRThigh";
  groups.push(rThigh);
  if (o.kneePads) {
    for (const grp of [rLeg, lLeg]) {
      // authored around the knee joint: +Y up, +Z forward
      grp.add(rbox(0.1, 0.125, 0.05, 0.018, plate, 0, -0.012, 0.066));
      grp.add(rbox(0.086, 0.018, 0.028, 0.006, accent, 0, -0.076, 0.072));
      grp.add(rbox(0.09, 0.018, 0.042, 0.006, dark, 0, 0.052, 0.07));
    }
  }
  if (o.vest !== "none" || o.kneePads) {
    // right-thigh drop-leg holster (character's right side)
    rThigh.add(rbox(0.07, 0.12, 0.055, 0.014, rigid, 0, 0, 0, 0, 0, -0.05));
    rThigh.add(rbox(0.026, 0.022, 0.026, 0.005, accent, 0, 0.052, 0.006));
    rThigh.add(rbox(0.03, 0.05, 0.03, 0.008, dark, -0.008, 0.072, -0.022, 0, 0, 0.35)); // pistol grip
    rThigh.add(rbox(0.058, 0.026, 0.052, 0.008, fabric, 0.0, 0.074, -0.01)); // drop strap
    rThigh.add(rbox(0.055, 0.02, 0.05, 0.006, fabric, 0.0, -0.048, -0.005)); // thigh strap
  }

  let meshCount = 0;
  for (const g of groups) {
    g.traverse((c) => {
      const m = c as THREE.Mesh;
      if (!m.isMesh) return;
      meshCount++;
      m.name = "NpcKitMesh";
      m.userData.npcKit = true;
    });
  }

  const fit = o.fit ?? 1;
  const attach = (bones: Record<string, THREE.Object3D>) => {
    const worldQ = new THREE.Quaternion();
    const ws = new THREE.Vector3();
    const mount = (
      bone: THREE.Object3D | undefined,
      grp: THREE.Group,
      quat?: THREE.Quaternion,
      fitX = 1,
      fitY = 1,
      fitZ = 1,
    ) => {
      if (!bone) return;
      bone.updateWorldMatrix(true, false);
      bone.getWorldQuaternion(worldQ);
      bone.getWorldScale(ws);
      const s = ws.x > 1e-4 ? 1 / ws.x : 100;
      grp.quaternion.copy(quat ?? worldQ.invert());
      grp.scale.set(s * fitX, s * fitY, s * fitZ);
      bone.add(grp);
    };
    /** place a group at an exact world point (metres) while rigidly binding it to a bone */
    const mountWorld = (bone: THREE.Object3D | undefined, grp: THREE.Group, worldPos: THREE.Vector3, worldQuat: THREE.Quaternion) => {
      if (!bone) return;
      bone.updateWorldMatrix(true, false);
      const bq = bone.getWorldQuaternion(new THREE.Quaternion());
      const bp = bone.getWorldPosition(new THREE.Vector3());
      bone.getWorldScale(ws);
      const s = ws.x > 1e-4 ? 1 / ws.x : 100;
      const inv = bq.clone().invert();
      grp.quaternion.copy(inv).multiply(worldQuat);
      grp.position.copy(worldPos).sub(bp).applyQuaternion(inv).divideScalar(s === 0 ? 1 : s);
      grp.scale.setScalar(s);
      bone.add(grp);
    };

    // body frame from the bind pose, so leg gear can be anchored to real joints
    const hipL = bones["LeftUpLeg"]?.getWorldPosition(new THREE.Vector3());
    const hipR = bones["RightUpLeg"]?.getWorldPosition(new THREE.Vector3());
    const spineP = (bones["Spine2"] ?? bones["Spine"])?.getWorldPosition(new THREE.Vector3());
    const hipsP = bones["Hips"]?.getWorldPosition(new THREE.Vector3());
    const ZERO_Q = new THREE.Quaternion();
    const bodyUp = new THREE.Vector3(0, 1, 0);
    if (spineP && hipsP) bodyUp.copy(spineP).sub(hipsP).normalize();
    const bodyRight = new THREE.Vector3(-1, 0, 0);
    if (hipL && hipR) bodyRight.copy(hipR).sub(hipL).normalize();
    const bodyFwd = new THREE.Vector3().crossVectors(bodyUp, bodyRight).normalize();

    // world-aligned frame: gear authored +Y up / +Z forward resolves to the same in world space
    mount(bones["Spine2"] ?? bones["Spine"] ?? bones["Hips"], torso, undefined, fit, 1, fit);
    mount(bones["Head"], head, undefined, fit, 1, fit);
    const kneeL = bones["LeftLeg"]?.getWorldPosition(new THREE.Vector3());
    const kneeR = bones["RightLeg"]?.getWorldPosition(new THREE.Vector3());
    if (kneeR) mountWorld(bones["RightLeg"], rLeg, kneeR.clone().addScaledVector(bodyFwd, 0.062 * fit), ZERO_Q);
    else mount(bones["RightUpLeg"], rLeg, undefined, fit, 1, fit);
    if (kneeL) mountWorld(bones["LeftLeg"], lLeg, kneeL.clone().addScaledVector(bodyFwd, 0.062 * fit), ZERO_Q);
    else mount(bones["LeftUpLeg"], lLeg, undefined, fit, 1, fit);
    // drop-leg holster: ~40% down the right thigh, on the outside
    if (hipR && kneeR) {
      const thigh = new THREE.Vector3().subVectors(kneeR, hipR).normalize();
      mountWorld(
        bones["RightUpLeg"],
        rThigh,
        hipR.clone().addScaledVector(thigh, 0.34).addScaledVector(bodyRight, 0.088 * fit).addScaledVector(bodyFwd, 0.02),
        ZERO_Q,
      );
    }
    // band hugs the upper arm: align its axis with the limb direction
    const up = bones["LeftArm"];
    const fore = bones["LeftForeArm"];
    if (up && fore) {
      const a = up.getWorldPosition(new THREE.Vector3());
      const b = fore.getWorldPosition(new THREE.Vector3());
      const dir = b.sub(a).normalize();
      const align = new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 1, 0), dir);
      up.getWorldQuaternion(worldQ);
      mount(up, lArm, worldQ.invert().multiply(align), fit, 1, fit);
    } else if (up) {
      mount(up, lArm, undefined, fit, 1, fit);
    }
  };

  const setVisible = (v: boolean) => {
    for (const g of groups) g.visible = v;
  };

  const dispose = () => {
    for (const g of groups) {
      g.traverse((c) => {
        const m = c as THREE.Mesh;
        if (m.isMesh) m.geometry.dispose();
      });
    }
    fabric.dispose();
    plate.dispose();
    accent.dispose();
    cloth.dispose();
    dark.dispose();
    rigid.dispose();
    lensMat.dispose();
    metal.dispose();
  };

  return { attach, setVisible, dispose, meshCount };
}

/* ------------------------------------------------------------------ */
/* deterministic per-NPC wardrobe                                      */
/* ------------------------------------------------------------------ */

function hash01(seed: number, salt: number) {
  let x = (Math.imul(seed | 0, 0x9e3779b1) ^ Math.imul(salt | 0, 0x85ebca6b)) >>> 0;
  x ^= x >>> 15;
  x = Math.imul(x, 0x2545f491) >>> 0;
  x ^= x >>> 13;
  x = Math.imul(x, 0xc2b2ae35) >>> 0;
  x ^= x >>> 16;
  return (x >>> 0) / 4294967295;
}

function pick<T>(seed: number, salt: number, table: readonly T[]): T {
  return table[Math.min(table.length - 1, Math.floor(hash01(seed, salt) * table.length))];
}

function chance(seed: number, salt: number, p: number) {
  return hash01(seed, salt) < p;
}

/** models whose GLB already ships helmet / cap / hard hat geometry */
const BAKED_HEADWEAR = /military|police|security|construction|firefighter|delivery/i;
/** uniformed factions: they already read as security, so they get the full tactical kit */
const UNIFORMED = /military|police|security|construction|firefighter/i;

export interface NpcLookInput {
  seed: number;
  model: string;
  /** "neutral" = hostage / rescue NPC: no carrier, no faction marker */
  role?: "grunt" | "sniper" | "heavy" | "boss" | "ally" | "neutral";
  boss?: boolean;
  /** mission tint [body, accent] */
  tint: [number, number];
  /** mission gear colour hex string, keeps the kit in palette */
  gearColor?: string;
}

export function npcLook(input: NpcLookInput): NpcLook {
  const { seed, model, role, tint } = input;
  const uniformed = UNIFORMED.test(model);
  const bareHead = !BAKED_HEADWEAR.test(model);
  const heavy = role === "heavy";
  const sniper = role === "sniper";
  const boss = role === "boss" || input.boss === true;
  const neutral = role === "neutral";

  let headwear: NpcHeadwear = "none";
  if (bareHead) headwear = pick<NpcHeadwear>(seed, 11, ["none", "cap", "cap", "beanie", "boonie"]);
  if (sniper && bareHead) headwear = "boonie";
  if (heavy && bareHead) headwear = "helmet";
  if (boss) headwear = pick<NpcHeadwear>(seed, 12, ["none", "cap", "beanie"]);

  const gearBase = new THREE.Color(input.gearColor ?? tint[0]);
  gearBase.multiplyScalar(boss ? 1.05 : 0.95);

  const look: NpcLook = {
    seed,
    height: 0.965 + hash01(seed, 1) * 0.075,
    build: 0.95 + hash01(seed, 2) * 0.12,
    skin: 0.9 + hash01(seed, 3) * 0.16,
    warmth: hash01(seed, 20) * 2 - 1,
    headwear,
    shades: sniper ? true : heavy ? chance(seed, 5, 0.1) : chance(seed, 4, 0.4),
    vest: uniformed ? (heavy ? "heavy" : chance(seed, 6, 0.4) ? "heavy" : "light") : chance(seed, 7, 0.62) ? "light" : "none",
    pack: uniformed ? (chance(seed, 8, 0.35) ? "daypack" : "none") : chance(seed, 9, 0.35) ? "sling" : "none",
    armband: !boss && chance(seed, 10, 0.72),
    kneePads: uniformed && chance(seed, 13, 0.6),
    shoulderPlates: heavy,
    earpiece: /police|security|business|military/i.test(model) && chance(seed, 14, 0.7),
    accent: tint[1],
    gear: gearBase.getHex(),
  };
  if (boss) {
    look.vest = "light";
    look.pack = "none";
    look.height = 1.02 + hash01(seed, 15) * 0.02;
    look.build = 1.02 + hash01(seed, 16) * 0.05;
    look.kneePads = false;
  }
  if (heavy) {
    look.height = 1.02 + hash01(seed, 17) * 0.035;
    look.build = 1.06 + hash01(seed, 18) * 0.05;
    look.kneePads = true;
  }
  if (sniper) look.build = 0.93 + hash01(seed, 19) * 0.05;
  if (neutral) {
    look.vest = "none";
    look.armband = false;
    look.kneePads = false;
    look.shoulderPlates = false;
    look.pack = chance(seed, 9, 0.3) ? "sling" : "none";
  }
  return look;
}
