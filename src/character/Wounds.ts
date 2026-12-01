import * as THREE from "three";

/**
 * Battle damage on a character: blood decals that stick to the bone that was hit, run downward
 * as the fight goes on, and drip onto the floor through `takeDrip()`.
 *
 * Decals are parented to the bone rather than the rig root so an arm wound stays on the arm when
 * he raises his rifle, and they are placed in bone space with the bone's inverse world matrix so
 * the hit point lands exactly where the round went in.
 */

export interface WoundItem {
  splat: THREE.Mesh;
  run: THREE.Mesh;
  age: number;
  /** 0..1 — how much this wound bleeds */
  severity: number;
  /** 0..1 progress of the blood run growing down the limb */
  growT: number;
  /** the run's final height in bone units */
  runHeight: number;
  /** world-up direction in the bone's space, so the run hangs the right way */
  upLocal: THREE.Vector3;
}

const MAX_WOUNDS = 22;

const UP_Z = new THREE.Vector3(0, 0, 1);
const _v = new THREE.Vector3();
const _m = new THREE.Matrix4();
const _q = new THREE.Quaternion();
const _s = new THREE.Vector3();

/* ------------------------------------------------------------------ */
/*  Procedural blood textures                                          */
/* ------------------------------------------------------------------ */

function canvas(size: number) {
  const c = document.createElement("canvas");
  c.width = c.height = size;
  const g = c.getContext("2d")!;
  return { c, g };
}

function splatterTexture(): THREE.Texture {
  const S = 128;
  const { c, g } = canvas(S);
  g.clearRect(0, 0, S, S);
  const cx = S * 0.5;
  const cy = S * 0.48;
  // soaked halo
  const halo = g.createRadialGradient(cx, cy, 2, cx, cy, S * 0.42);
  halo.addColorStop(0, "rgba(150,12,16,0.99)");
  halo.addColorStop(0.42, "rgba(120,8,12,0.88)");
  halo.addColorStop(0.72, "rgba(84,5,8,0.42)");
  halo.addColorStop(1, "rgba(40,3,5,0)");
  g.fillStyle = halo;
  g.beginPath();
  g.arc(cx, cy, S * 0.42, 0, Math.PI * 2);
  g.fill();
  // torn entry
  g.fillStyle = "rgba(34,2,4,0.97)";
  g.beginPath();
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * Math.PI * 2;
    const r = (S * 0.055 + Math.random() * S * 0.045) * (i % 2 ? 1 : 0.72);
    const x = cx + Math.cos(a) * r * 1.15;
    const y = cy + Math.sin(a) * r;
    if (i === 0) g.moveTo(x, y);
    else g.lineTo(x, y);
  }
  g.closePath();
  g.fill();
  // spray droplets, biased downward (gravity)
  for (let i = 0; i < 46; i++) {
    const a = Math.random() * Math.PI * 2;
    const r = S * (0.1 + Math.pow(Math.random(), 1.6) * 0.36);
    const x = cx + Math.cos(a) * r;
    const y = cy + Math.sin(a) * r * 0.86 + r * 0.12;
    const rad = 0.6 + Math.random() * 2.6;
    g.fillStyle = `rgba(${104 + Math.random() * 60 | 0},5,8,${0.4 + Math.random() * 0.55})`;
    g.beginPath();
    g.ellipse(x, y, rad, rad * (1 + Math.random() * 0.6), 0, 0, Math.PI * 2);
    g.fill();
  }
  // streaks running down from the wound
  for (let i = 0; i < 5; i++) {
    const x = cx + (Math.random() - 0.5) * S * 0.22;
    const w = 1.4 + Math.random() * 2.6;
    const len = S * (0.18 + Math.random() * 0.3);
    const grd = g.createLinearGradient(x, cy, x, cy + len);
    grd.addColorStop(0, "rgba(128,9,13,0.9)");
    grd.addColorStop(1, "rgba(74,4,7,0)");
    g.fillStyle = grd;
    g.fillRect(x - w / 2, cy + S * 0.04, w, len);
  }
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  return tex;
}

function runTexture(): THREE.Texture {
  const S = 96;
  const { c, g } = canvas(S);
  g.clearRect(0, 0, S, S);
  const grd = g.createLinearGradient(0, 0, 0, S);
  grd.addColorStop(0, "rgba(132,10,14,0.94)");
  grd.addColorStop(0.55, "rgba(104,7,11,0.82)");
  grd.addColorStop(0.86, "rgba(78,4,8,0.55)");
  grd.addColorStop(1, "rgba(46,3,6,0)");
  g.fillStyle = grd;
  // slightly wavering run rather than a straight bar
  g.beginPath();
  g.moveTo(S * 0.42, 0);
  g.bezierCurveTo(S * 0.3, S * 0.3, S * 0.56, S * 0.55, S * 0.44, S * 0.94);
  g.lineTo(S * 0.58, S * 0.94);
  g.bezierCurveTo(S * 0.66, S * 0.55, S * 0.44, S * 0.3, S * 0.56, 0);
  g.closePath();
  g.fill();
  // droplet at the leading edge
  g.fillStyle = "rgba(112,8,12,0.8)";
  g.beginPath();
  g.ellipse(S * 0.51, S * 0.9, S * 0.045, S * 0.06, 0, 0, Math.PI * 2);
  g.fill();
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

let sharedSplat: THREE.Texture | null = null;
let sharedRun: THREE.Texture | null = null;
let sharedSplatMat: THREE.MeshStandardMaterial | null = null;
let sharedRunMat: THREE.MeshStandardMaterial | null = null;
let sharedSplatGeo: THREE.PlaneGeometry | null = null;
let sharedRunGeo: THREE.PlaneGeometry | null = null;

function assets() {
  if (!sharedSplat) {
    sharedSplat = splatterTexture();
    sharedRun = runTexture();
    sharedSplatGeo = new THREE.PlaneGeometry(1, 1);
    sharedRunGeo = new THREE.PlaneGeometry(1, 1);
    sharedSplatMat = new THREE.MeshStandardMaterial({
      map: sharedSplat,
      transparent: true,
      depthWrite: false,
      roughness: 0.2,
      metalness: 0.02,
      envMapIntensity: 0.6,
      polygonOffset: true,
      polygonOffsetFactor: -8,
      polygonOffsetUnits: -8,
      side: THREE.DoubleSide,
    });
    sharedRunMat = new THREE.MeshStandardMaterial({
      map: sharedRun,
      transparent: true,
      depthWrite: false,
      roughness: 0.18,
      metalness: 0.02,
      polygonOffset: true,
      polygonOffsetFactor: -8,
      polygonOffsetUnits: -8,
      side: THREE.DoubleSide,
    });
  }
  return { splat: sharedSplat!, run: sharedRun!, splatMat: sharedSplatMat!, runMat: sharedRunMat!, splatGeo: sharedSplatGeo!, runGeo: sharedRunGeo! };
}

export class WoundSet {
  private items: WoundItem[] = [];
  private dripAcc = 0;
  private readonly bones: THREE.Object3D[];

  constructor(bones: THREE.Object3D[]) {
    this.bones = bones;
  }

  get count() {
    return this.items.length;
  }

  get totalSeverity() {
    let s = 0;
    for (const it of this.items) s += it.severity;
    return s;
  }

  clear() {
    for (const it of this.items) {
      it.splat.removeFromParent();
      it.run.removeFromParent();
    }
    this.items.length = 0;
    this.dripAcc = 0;
  }

  /**
   * Place a wound at `worldPoint` (with `worldNormal` the surface it entered through) on whichever
   * bone is nearest, scaled by severity 0..1.
   */
  add(worldPoint: THREE.Vector3, worldNormal: THREE.Vector3, severity: number) {
    const a = assets();
    let bone: THREE.Object3D | null = null;
    let best = Infinity;
    for (const b of this.bones) {
      b.getWorldPosition(_v);
      const d = _v.distanceToSquared(worldPoint);
      if (d < best) {
        best = d;
        bone = b;
      }
    }
    if (!bone) return;
    bone.updateWorldMatrix(true, false);
    _m.copy(bone.matrixWorld).invert();
    bone.getWorldScale(_s);
    const invScale = 1 / Math.max(1e-4, (_s.x + _s.y + _s.z) / 3);

    const localPoint = worldPoint.clone().applyMatrix4(_m);
    const localNormal = worldNormal.clone().transformDirection(_m).normalize();
    if (!Number.isFinite(localNormal.x) || localNormal.lengthSq() < 0.5) localNormal.copy(UP_Z);
    // world "down" expressed in bone space, so blood runs down the limb rather than down its axis
    const downLocal = new THREE.Vector3(0, -1, 0).transformDirection(_m).normalize();
    const upLocal = downLocal.clone().multiplyScalar(-1);
    // basis: +Z out of the skin, +Y world-up projected onto the skin plane
    const xAxis = new THREE.Vector3().crossVectors(upLocal, localNormal).normalize();
    if (xAxis.lengthSq() < 0.5) xAxis.set(1, 0, 0);
    const yAxis = new THREE.Vector3().crossVectors(localNormal, xAxis).normalize();
    _m.makeBasis(xAxis, yAxis, localNormal);
    const basis = _q.setFromRotationMatrix(_m).clone();

    const sev = Math.max(0.25, Math.min(1.6, severity));
    // limbs get tighter spatter than the torso; the bone name is the cheapest signal we have
    const limb = /Head|Neck/.test(bone.name) ? 0.55 : /Arm|Fore|Leg|Hand|Foot/.test(bone.name) ? 0.78 : 1;
    const size = (0.155 + sev * 0.1) * invScale * limb;

    const splat = new THREE.Mesh(a.splatGeo, a.splatMat);
    splat.position.copy(localPoint).addScaledVector(localNormal, 0.012 * invScale);
    splat.quaternion.copy(basis);
    splat.rotateZ((Math.random() - 0.5) * 0.5);
    splat.scale.set(size, size * (0.85 + Math.random() * 0.4), size);
    splat.renderOrder = 3;
    splat.visible = false;
    bone.add(splat);

    // blood run hanging off the bottom of the splat, grown downward in update()
    const run = new THREE.Mesh(a.runGeo, a.runMat);
    const runLen = (0.06 + sev * 0.12) * invScale * limb;
    run.quaternion.copy(basis);
    run.scale.set(size * 0.3, runLen * 0.12, 1);
    run.renderOrder = 3;
    run.visible = false;
    bone.add(run);

    // park the run just under the splat, in the skin plane (up direction = basis Y)
    run.position.copy(splat.position).addScaledVector(yAxis, -runLen * 0.5 * 0.12).addScaledVector(localNormal, 0.0015 * invScale);
    this.items.push({ splat, run, age: 0, severity: sev, growT: 0, runHeight: runLen, upLocal: yAxis.clone() });
    if (this.items.length > MAX_WOUNDS) {
      const old = this.items.shift()!;
      old.splat.removeFromParent();
      old.run.removeFromParent();
    }
  }

  /** Grow the runs, and hand back a world-space drip position every so often. */
  update(dt: number, bleed: number): THREE.Vector3 | null {
    if (this.items.length === 0) return null;
    this.dripAcc += dt * (0.35 + bleed * 2.6);
    const emit = this.dripAcc >= 1;
    if (emit) this.dripAcc = 0;

    for (let i = 0; i < this.items.length; i++) {
      const it = this.items[i];
      it.age += dt;
      if (it.age < 0.05) continue;
      it.splat.visible = true;
      it.run.visible = true;
      it.growT = Math.min(1, it.growT + dt / 1.8);
      const g = it.growT * it.growT * (3 - 2 * it.growT);
      // run grows downward from the splat: keep the top edge pinned to the wound
      const h = Math.max(0.0001, it.runHeight * (0.12 + 0.88 * g));
      it.run.scale.y = h;
      it.run.position.copy(it.splat.position).addScaledVector(it.upLocal, -h * 0.5 - it.splat.scale.y * 0.22);
    }

    if (!emit) return null;
    // bleeding harder means more drips; the drop starts at the lowest wound
    const it = this.items[this.items.length - 1];
    it.splat.getWorldPosition(_v);
    return _v.clone();
  }
}
