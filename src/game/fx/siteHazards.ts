import * as THREE from "three";
import {
  coneFactor,
  flashEnvelope,
  hornHud,
  hornState,
  planDarkness,
  searchlightHud,
  stepExposure,
  stormGap,
  stormHud,
  sweepTarget,
  type FoghornSpec,
  type HazardHud,
  type HazardPlan,
  type LightningSpec,
  type SearchlightSpec,
  warnEnvelope,
} from "../missionHazards";

/**
 * The three.js half of the per-mission site hazards: searchlight masts, storm lightning and the
 * harbour fog horn. All the maths lives in `missionHazards.ts` (pure, probed); this file owns the
 * meshes, the timers and the callbacks the game reacts to.
 *
 * Deliberate choices:
 *  - the beam is a vertex-faded additive cone, not a spotlight, so it costs nothing on the
 *    integrated-GPU tier and still reads from 120 m;
 *  - only a mast the player is actually inside pays for a line-of-sight query;
 *  - lightning is a pulsing hemisphere + directional light, so it lights the world (and the
 *    guards' vision) instead of only tinting the sky.
 */

export interface HazardContext {
  playerEye: THREE.Vector3;
  crouched: boolean;
  threatLevel: number;
  darkness: number;
  losClear: (from: THREE.Vector3, to: THREE.Vector3) => boolean;
}

export interface HazardCallbacks {
  onSpotted: (mastId: string, at: THREE.Vector3) => void;
  onThunder: (near: boolean) => void;
  onHornStart: () => void;
}

interface Mast {
  spec: SearchlightSpec;
  head: THREE.Vector3;
  /** ground height of the pan's aim point: a mast pans flat, it does not climb rooftops */
  aimY: number;
  range: number;
  halfAngleDeg: number;
  pivot: THREE.Group;
  beam: THREE.Mesh;
  beamMat: THREE.MeshBasicMaterial;
  core: THREE.Mesh;
  coreMat: THREE.MeshBasicMaterial;
  lens: THREE.Mesh;
  lensMat: THREE.MeshBasicMaterial;
  pool: THREE.Mesh;
  poolCore: THREE.Mesh;
  poolMat: THREE.MeshBasicMaterial;
  baseColor: THREE.Color;
  power: number;
}

const HAZARD_DEFAULTS = {
  mast: 9,
  arcDeg: 35,
  rate: 0.35,
  phase: 0,
  range: 40,
  halfAngleDeg: 7,
  color: 0xdbeafe,
};

export class SiteHazardSystem {
  readonly group = new THREE.Group();

  /** 0..1 how made you are by the searchlights */
  exposure = 0;
  /** enemy vision multiplier this frame (1 when no storm) */
  visionBoost = 1;
  /** true while the fog horn masks footsteps */
  noiseMasked = false;
  /** 0..1 lightning brightness for external tinting */
  flash = 0;

  private readonly masts: Mast[] = [];
  private readonly lightning: LightningSpec | null;
  private readonly foghorn: FoghornSpec | null;
  private readonly scene: THREE.Scene;
  private readonly groundAt: (x: number, z: number) => number;
  private readonly cb: HazardCallbacks;
  private readonly rng: () => number;
  private readonly baseDark: number;
  /** 0..1 darkness used for beam opacity: the plan's night factor, lifted by live weather */
  private dark = 0.35;

  private t = 0;
  private spottedCd = 0;
  private litId = "";
  private litAny = false;

  private stormPhase: 0 | 1 | 2 = 0;
  private stormLeft = 6;
  private stormElapsed = 0;
  private stormFlashLeft = 0;
  private stormBoostLeft = 0;
  private thundered = false;
  private hemi: THREE.HemisphereLight | null = null;
  private bolt: THREE.DirectionalLight | null = null;

  private hornWasActive = false;

  private aimPoint = new THREE.Vector3();

  constructor(
    plan: HazardPlan,
    opts: {
      scene: THREE.Scene;
      parent: THREE.Object3D;
      groundAt: (x: number, z: number) => number;
      callbacks: HazardCallbacks;
      rng?: () => number;
    },
  ) {
    this.scene = opts.scene;
    this.groundAt = opts.groundAt;
    this.cb = opts.callbacks;
    this.rng = opts.rng ?? Math.random;
    this.lightning = plan.lightning ?? null;
    this.foghorn = plan.foghorn ?? null;
    this.baseDark = planDarkness(plan);

    opts.parent.add(this.group);
    for (const spec of plan.searchlights ?? []) this.buildMast(spec);
    if (this.lightning) this.buildStorm();
    if (this.lightning) this.stormLeft = 7 + this.rng() * 4;
  }

  /* ---------------------------------------------------------------- */
  /* build                                                             */
  /* ---------------------------------------------------------------- */

  private buildMast(spec: SearchlightSpec) {
    const mast = spec.mast ?? HAZARD_DEFAULTS.mast;
    const gy = this.groundAt(spec.x, spec.z);
    const head = new THREE.Vector3(spec.x, gy + mast, spec.z);
    // Sample the height once, at the centre aim point: sweeping across a roof must not make the
    // lamp aim at the roof (that turned a panning beam into a searchlight pointed at the sky).
    const aimY = this.groundAt(spec.aimX, spec.aimZ);
    const color = new THREE.Color(spec.color ?? HAZARD_DEFAULTS.color);

    const steel = new THREE.MeshStandardMaterial({ color: 0x2b3038, roughness: 0.72, metalness: 0.55 });
    const pole = new THREE.Mesh(new THREE.CylinderGeometry(0.16, 0.24, mast, 8), steel);
    pole.position.set(spec.x, gy + mast * 0.5, spec.z);
    this.group.add(pole);

    // cross-brace foot, reads as installed plant rather than a floating stick
    const foot = new THREE.Mesh(new THREE.CylinderGeometry(0.55, 0.75, 0.5, 8), steel);
    foot.position.set(spec.x, gy + 0.25, spec.z);
    this.group.add(foot);

    const pivot = new THREE.Group();
    pivot.position.copy(head);
    this.group.add(pivot);

    const housing = new THREE.Mesh(new THREE.BoxGeometry(0.72, 0.62, 0.9), steel);
    housing.position.set(0, 0, 0.28);
    pivot.add(housing);

    const lensMat = new THREE.MeshBasicMaterial({
      color: color.clone(),
      transparent: true,
      opacity: 0.9,
      blending: THREE.AdditiveBlending,
      depthWrite: false,
    });
    const lens = new THREE.Mesh(new THREE.CircleGeometry(0.34, 14), lensMat);
    lens.position.set(0, 0, 0.74);
    pivot.add(lens);

    const range = spec.range ?? HAZARD_DEFAULTS.range;
    const halfAngleDeg = spec.halfAngleDeg ?? HAZARD_DEFAULTS.halfAngleDeg;
    const beamGeo = this.buildBeamGeometry(color);
    const beamMat = new THREE.MeshBasicMaterial({
      color,
      vertexColors: true,
      transparent: true,
      opacity: 0.12,
      side: THREE.FrontSide,
      depthWrite: false,
      blending: THREE.AdditiveBlending,
      fog: false,
    });
    const beam = new THREE.Mesh(beamGeo, beamMat);
    beam.frustumCulled = false;
    pivot.add(beam);

    // hot inner core: two nested cones read as a beam, one shell reads as a grey wedge
    const coreMat = new THREE.MeshBasicMaterial({
      color: color.clone().lerp(WHITE, 0.55),
      vertexColors: true,
      transparent: true,
      opacity: 0.25,
      side: THREE.FrontSide,
      depthWrite: false,
      blending: THREE.AdditiveBlending,
      fog: false,
    });
    const core = new THREE.Mesh(beamGeo, coreMat);
    core.frustumCulled = false;
    pivot.add(core);

    const poolMat = new THREE.MeshBasicMaterial({
      color,
      transparent: true,
      opacity: 0.2,
      depthWrite: false,
      blending: THREE.AdditiveBlending,
      fog: false,
    });
    const pool = new THREE.Mesh(new THREE.CircleGeometry(1, 26), poolMat);
    pool.rotation.x = -Math.PI * 0.5;
    pool.frustumCulled = false;
    this.group.add(pool);

    const poolCore = new THREE.Mesh(new THREE.CircleGeometry(1, 20), poolMat.clone());
    poolCore.rotation.x = -Math.PI * 0.5;
    poolCore.frustumCulled = false;
    this.group.add(poolCore);

    this.masts.push({
      spec,
      head,
      aimY,
      range,
      halfAngleDeg,
      pivot,
      beam,
      beamMat,
      core,
      coreMat,
      lens,
      lensMat,
      pool,
      poolCore,
      poolMat,
      baseColor: color,
      power: 0,
    });
  }

  /** Unit length along +Z from the apex, with a vertex-colour fade toward the far end. */
  private buildBeamGeometry(color: THREE.Color): THREE.BufferGeometry {
    const geo = new THREE.ConeGeometry(1, 1, 22, 1, true);
    geo.translate(0, -0.5, 0);
    geo.rotateX(-Math.PI * 0.5);
    const pos = geo.getAttribute("position");
    const colors = new Float32Array(pos.count * 3);
    for (let i = 0; i < pos.count; i++) {
      const z = THREE.MathUtils.clamp(pos.getZ(i), 0, 1);
      const k = Math.pow(1 - z, 1.4);
      colors[i * 3] = color.r * k;
      colors[i * 3 + 1] = color.g * k;
      colors[i * 3 + 2] = color.b * k;
    }
    geo.setAttribute("color", new THREE.BufferAttribute(colors, 3));
    return geo;
  }

  private buildStorm() {
    this.hemi = new THREE.HemisphereLight(0xdbe7ff, 0x2a3344, 0);
    this.hemi.name = "hazard-storm-hemi";
    this.scene.add(this.hemi);
    this.bolt = new THREE.DirectionalLight(0xe6efff, 0);
    this.bolt.name = "hazard-storm-bolt";
    this.bolt.position.set(60, 90, -40);
    this.scene.add(this.bolt);
  }

  /* ---------------------------------------------------------------- */
  /* frame                                                             */
  /* ---------------------------------------------------------------- */

  update(dt: number, ctx: HazardContext) {
    this.t += dt;
    this.litId = "";
    this.litAny = false;
    let best = 0;

    this.dark = Math.min(1, Math.max(this.baseDark, ctx.darkness));

    for (const m of this.masts) {
      const gated = (m.spec.requiresThreat ?? 0) > 0 && ctx.threatLevel < (m.spec.requiresThreat ?? 0);
      const want = gated ? 0 : 1;
      m.power = THREE.MathUtils.damp(m.power, want, 2.2, dt);
      const on = m.power > 0.01;

      const target = sweepTarget(m.spec, this.t);
      const ty = m.aimY + 0.06;
      this.aimPoint.set(target.x, ty, target.z);

      m.pivot.lookAt(this.aimPoint);
      const len = Math.max(4, m.head.distanceTo(this.aimPoint));
      // The shaft is drawn along the full throw and fades to nothing at the tip, so a 40 m beam
      // tapers out of the fog instead of ending in mid-air or reading as a sheet across the sky.
      const drawLen = len;
      const spread = Math.tan((m.halfAngleDeg * Math.PI) / 180) * drawLen;
      m.beam.scale.set(spread, spread, drawLen);
      m.core.scale.set(spread * 0.42, spread * 0.42, drawLen * 0.995);
      m.core.visible = on;
      m.beam.visible = on;
      m.lens.visible = on;
      m.pool.visible = on;
      m.poolCore.visible = on;

      // pool sits where the cone lands, sized to the cone footprint
      const poolR = Math.max(1.5, spread * 1.05);
      m.pool.position.set(target.x, ty + 0.05, target.z);
      m.pool.scale.set(poolR, poolR * 1.7, 1);
      m.pool.rotation.z = target.bearingRad;
      m.poolCore.position.set(target.x, ty + 0.07, target.z);
      m.poolCore.scale.set(poolR * 0.55, poolR * 0.9, 1);
      m.poolCore.rotation.z = target.bearingRad;

      // lit → the beam warms toward amber so the player can see the trap closing
      const heat = m.power * (this.litAny ? this.exposure : this.exposure * 0.5);
      m.beamMat.color.copy(m.baseColor).lerp(HOT, heat * 0.8);
      m.coreMat.color.copy(m.baseColor).lerp(WHITE, 0.5).lerp(HOT, heat * 0.9);
      m.poolMat.color.copy(m.baseColor).lerp(HOT, heat * 0.85);
      m.lensMat.color.copy(m.baseColor).lerp(HOT, heat);
      m.beamMat.opacity = (0.1 + 0.14 * this.dark) * m.power * (1 + heat * 0.45);
      m.coreMat.opacity = m.beamMat.opacity * 2.0;
      m.poolMat.opacity = (0.14 + 0.26 * this.dark) * m.power * (1 + heat * 0.5);
      (m.poolCore.material as THREE.MeshBasicMaterial).opacity = m.poolMat.opacity * 1.15;
      m.lensMat.opacity = 0.55 + 0.4 * heat;

      if (!on) continue;
      const factor = coneFactor(m.head, this.aimPoint, ctx.playerEye, m.halfAngleDeg, m.range);
      if (factor <= 0) continue;
      // only pay for the ray when the operative is actually inside the cone
      if (!ctx.losClear(m.head, ctx.playerEye)) continue;
      if (factor > best) {
        best = factor;
        this.litId = m.spec.id;
      }
    }

    this.litAny = best > 0;
    this.exposure = stepExposure({ current: this.exposure, factor: best, crouched: ctx.crouched, dt });
    if (this.spottedCd > 0) this.spottedCd -= dt;
    if (this.exposure >= 1 && this.spottedCd <= 0) {
      this.spottedCd = 7;
      this.exposure = 0.34;
      this.cb.onSpotted(this.litId || "searchlight", ctx.playerEye);
    }

    this.updateStorm(dt);
    this.updateHorn();
  }

  private updateStorm(dt: number) {
    const spec = this.lightning;
    if (!spec) return;
    this.stormElapsed += dt;
    let env = 0;

    if (this.stormPhase === 0) {
      this.stormLeft -= dt;
      if (this.stormLeft <= 0) {
        this.stormPhase = 1;
        this.stormElapsed = 0;
        this.stormLeft = spec.warn;
      }
    } else if (this.stormPhase === 1) {
      this.stormLeft -= dt;
      env = warnEnvelope(this.stormElapsed, spec.warn);
      if (this.stormLeft <= 0) {
        this.stormPhase = 2;
        this.stormElapsed = 0;
        this.stormLeft = Math.max(spec.flash, spec.boostSec);
        this.thundered = false;
        this.stormFlashLeft = spec.flash;
        this.stormBoostLeft = spec.boostSec;
        if (this.bolt) {
          const a = this.rng() * Math.PI * 2;
          this.bolt.position.set(Math.sin(a) * 90, 110, Math.cos(a) * 90);
        }
      }
    } else {
      this.stormLeft -= dt;
      this.stormFlashLeft = Math.max(0, this.stormFlashLeft - dt);
      this.stormBoostLeft = Math.max(0, this.stormBoostLeft - dt);
      env = flashEnvelope(this.stormElapsed, spec.flash);
      if (!this.thundered && this.stormElapsed > 0.06) {
        this.thundered = true;
        this.cb.onThunder(env > 0.4);
      }
      if (this.stormLeft <= 0) {
        this.stormPhase = 0;
        this.stormLeft = stormGap(spec, this.rng);
        this.stormElapsed = 0;
        env = 0;
      }
    }

    this.flash = env;
    if (this.hemi) this.hemi.intensity = env * 3.6;
    if (this.bolt) this.bolt.intensity = env * 2.4;
    this.visionBoost = this.stormBoostLeft > 0 ? spec.visionBoost : 1;
  }

  private updateHorn() {
    const spec = this.foghorn;
    if (!spec) return;
    // the first horn arrives after the insertion, not on top of it
    const state = hornState(Math.max(0, this.t - 12), spec);
    if (state.active && !this.hornWasActive) this.cb.onHornStart();
    this.hornWasActive = state.active;
    this.noiseMasked = state.active;
  }

  /* ---------------------------------------------------------------- */
  /* readouts                                                          */
  /* ---------------------------------------------------------------- */

  hud(): HazardHud | null {
    const lit = searchlightHud(this.exposure, false, this.litAny);
    if (this.litAny || this.exposure > 0.02) return lit;
    const storm = stormHud(this.flash, this.visionBoost > 1);
    if (storm) return storm;
    if (this.foghorn) return hornHud(hornState(Math.max(0, this.t - 12), this.foghorn));
    return null;
  }

  /** true while a mast is putting light on the operative this frame */
  get lit(): boolean {
    return this.litAny;
  }

  get stormActive(): boolean {
    return this.flash > 0.01;
  }

  dispose() {
    const geometries = new Set<THREE.BufferGeometry>();
    const materials = new Set<THREE.Material>();
    this.group.traverse((o) => {
      const mesh = o as THREE.Mesh;
      if (mesh.geometry) geometries.add(mesh.geometry);
      const mat = mesh.material as THREE.Material | THREE.Material[] | undefined;
      if (Array.isArray(mat)) mat.forEach((m) => materials.add(m));
      else if (mat) materials.add(mat);
    });
    geometries.forEach((g) => g.dispose());
    materials.forEach((m) => m.dispose());
    this.group.clear();
    this.group.removeFromParent();
    if (this.hemi) {
      this.scene.remove(this.hemi);
      this.hemi.dispose();
      this.hemi = null;
    }
    if (this.bolt) {
      this.scene.remove(this.bolt);
      this.bolt.dispose();
      this.bolt = null;
    }
    this.masts.length = 0;
  }
}

const HOT = new THREE.Color(0xffa63d);
const WHITE = new THREE.Color(0xffffff);
