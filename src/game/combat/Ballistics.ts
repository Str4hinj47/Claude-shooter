import * as THREE from "three";

/**
 * Small-arms ballistics.
 *
 * Rounds are real projectiles, not hitscan: each one leaves the muzzle at the weapon's actual
 * muzzle velocity, is pulled down by gravity and slowed by drag every frame, and only then does it
 * ray-cast the slice of air it is about to occupy. That gives the behaviour you would expect from
 * a rifle — travel time at range, hold-over needed past ~150 m, energy (and therefore damage)
 * bleeding off with distance, rounds punching through glass, planks and bodies, and ricochets off
 * steel at a grazing angle.
 *
 * The system itself knows nothing about the game's entities: the caller supplies a `cast` function
 * plus per-round callbacks, which keeps it testable from a probe page with three planes and a wall.
 */

export type BulletSurface = "dirt" | "metal" | "wood" | "concrete" | "glass" | "flesh" | "water";

export interface BulletCastHit {
  point: THREE.Vector3;
  normal: THREE.Vector3;
  object: THREE.Object3D | null;
  surface: BulletSurface;
  distance: number;
}

export type BulletCast = (from: THREE.Vector3, to: THREE.Vector3, ignore: Set<THREE.Object3D>) => BulletCastHit | null;

export interface BulletHit {
  point: THREE.Vector3;
  normal: THREE.Vector3;
  object: THREE.Object3D | null;
  surface: BulletSurface;
  /** impact speed in m/s */
  speed: number;
  /** impact speed as a fraction of muzzle velocity, 0..1 */
  energy: number;
  /** distance flown in metres when it struck */
  distance: number;
  /** unit direction of travel at impact */
  dir: THREE.Vector3;
  /** damage this round would deal here, already reduced by drag and by any punches through cover */
  damage: number;
  /** punch-through losses already suffered */
  penetrations: number;
  bounces: number;
}

export interface BulletRoundOptions {
  from: THREE.Vector3;
  dir: THREE.Vector3;
  /** muzzle velocity, m/s */
  speed: number;
  damage: number;
  /** quadratic drag coefficient, 1/m (dv/dt = -k·v²) */
  drag?: number;
  /** how many surfaces the round can punch through */
  pierce?: number;
  /** optional tracer drawn along the round's real path */
  tracer?: boolean;
  tracerColor?: number;
  /** arbitrary per-round metadata carried through to the callbacks (suppressed, owner, …) */
  meta?: Record<string, string | number | boolean>;
  onHit: (hit: BulletHit) => void;
  /** round punched through: entry-side puff, called with the entry hit */
  onExit?: (hit: BulletHit) => void;
  /** round deflected off steel/concrete: called with the hit and the new heading */
  onRicochet?: (hit: BulletHit, dir: THREE.Vector3) => void;
  /** ran out of world without hitting anything (called with the last slice flown) */
  onSegment?: (from: THREE.Vector3, to: THREE.Vector3, round: BulletRound) => boolean | void;
}

const GRAVITY = 9.81;
const MAX_RANGE = 520;
const MAX_LIFE = 3.2;

/** How much velocity and damage survive punching through each material, and what it costs. */
const PIERCE: Partial<Record<BulletSurface, { speed: number; damage: number; minEnergy: number }>> = {
  flesh: { speed: 0.74, damage: 0.62, minEnergy: 0.42 },
  glass: { speed: 0.95, damage: 0.9, minEnergy: 0.05 },
  wood: { speed: 0.7, damage: 0.58, minEnergy: 0.34 },
  metal: { speed: 0.56, damage: 0.44, minEnergy: 0.86 },
  dirt: { speed: 0.5, damage: 0.3, minEnergy: 0.97 },
};

export class BulletRound {
  readonly pos = new THREE.Vector3();
  readonly vel = new THREE.Vector3();
  readonly origin = new THREE.Vector3();
  readonly muzzleDir = new THREE.Vector3();
  readonly muzzleSpeed: number;
  readonly opts: BulletRoundOptions;
  readonly ignore = new Set<THREE.Object3D>();
  damage: number;
  pierce: number;
  bounces = 0;
  traveled = 0;
  age = 0;
  energy = 1;
  alive = true;
  /** tracer head position, in metres behind the round */
  tracerTail = 0;

  constructor(opts: BulletRoundOptions) {
    this.opts = opts;
    this.origin.copy(opts.from);
    this.pos.copy(opts.from);
    this.muzzleDir.copy(opts.dir).normalize();
    this.vel.copy(this.muzzleDir).multiplyScalar(opts.speed);
    this.muzzleSpeed = opts.speed;
    this.damage = opts.damage;
    this.pierce = opts.pierce ?? 1;
  }

  get speed() {
    return this.vel.length();
  }

  buildHit(cast: BulletCastHit): BulletHit {
    const speed = this.vel.length();
    this.energy = clamp01(speed / this.muzzleSpeed);
    return {
      point: cast.point.clone(),
      normal: cast.normal.clone(),
      object: cast.object,
      surface: cast.surface,
      speed,
      energy: this.energy,
      distance: this.traveled + cast.distance,
      dir: this.vel.clone().normalize(),
      // Real rounds lose wounding potential with the square-ish of retained velocity.
      damage: this.damage * Math.pow(this.energy, 1.55),
      penetrations: 0,
      bounces: this.bounces,
    };
  }
}

const clamp01 = (v: number) => (v < 0 ? 0 : v > 1 ? 1 : v);

export class BallisticsSystem {
  private rounds: BulletRound[] = [];
  /** diagnostics for the probes */
  readonly stats = { fired: 0, impacts: 0, penetrations: 0, ricochets: 0, expired: 0 };

  fire(opts: BulletRoundOptions): BulletRound {
    const r = new BulletRound(opts);
    this.rounds.push(r);
    this.stats.fired++;
    return r;
  }

  clear() {
    this.rounds.length = 0;
  }

  get active() {
    return this.rounds.length;
  }

  update(dt: number, cast: BulletCast) {
    if (this.rounds.length === 0) return;
    const step = Math.min(dt, 1 / 30);
    for (let i = this.rounds.length - 1; i >= 0; i--) {
      const r = this.rounds[i];
      if (r.alive) this.stepRound(r, step, cast);
      if (!r.alive) this.rounds.splice(i, 1);
    }
  }

  private stepRound(r: BulletRound, dt: number, cast: BulletCast) {
    r.age += dt;
    const drag = r.opts.drag ?? 0;
    // Gravity + quadratic drag, then the slice of air this round is about to cross.
    r.vel.y -= GRAVITY * dt;
    if (drag > 0) {
      const sp = r.vel.length();
      r.vel.multiplyScalar(1 / (1 + drag * sp * dt));
    }
    r.energy = clamp01(r.vel.length() / r.muzzleSpeed);
    const from = r.pos;
    const to = from.clone().addScaledVector(r.vel, dt);
    const hit = cast(from, to, r.ignore);

    if (hit) {
      const info = r.buildHit(hit);
      const dir = info.dir;
      // Grazing hits on hard surfaces deflect instead of stopping, if the round still has life.
      const hard = hit.surface === "metal" || hit.surface === "concrete";
      const cosI = Math.abs(dir.dot(hit.normal));
      if (hard && cosI < 0.34 && r.bounces < 1 && info.energy > 0.22) {
        r.bounces++;
        this.stats.ricochets++;
        const n = hit.normal;
        // reflect, then flatten the vertical component a touch: ricochets skip rather than bounce
        r.vel.addScaledVector(n, -2 * r.vel.dot(n));
        r.vel.multiplyScalar(0.46);
        r.vel.y += 1.2;
        r.damage *= 0.3;
        r.pierce = 0;
        r.pos.copy(hit.point).addScaledVector(r.vel.clone().normalize(), 0.04);
        if (hit.object) r.ignore.add(hit.object);
        r.opts.onRicochet?.(info, r.vel.clone().normalize());
        return;
      }

      const spec = PIERCE[hit.surface];
      if (spec && r.pierce > 0 && info.energy >= spec.minEnergy && (hit.surface !== "metal" || info.energy > 0.8)) {
        r.pierce--;
        this.stats.penetrations++;
        r.damage *= spec.damage;
        r.vel.multiplyScalar(spec.speed);
        if (hit.object) r.ignore.add(hit.object);
        // Exit wound / hole sits just past the surface it punched.
        const thickness = hit.surface === "flesh" ? 0.42 : hit.surface === "glass" ? 0.02 : 0.09;
        r.pos.copy(hit.point).addScaledVector(info.dir, thickness);
        r.opts.onExit?.(info);
        return;
      }

      r.alive = false;
      this.stats.impacts++;
      r.opts.onHit(info);
      return;
    }

    r.traveled += from.distanceTo(to);
    r.pos.copy(to);
    if (r.opts.onSegment && r.opts.onSegment(from, to, r)) {
      r.alive = false;
      return;
    }
    if (r.traveled > MAX_RANGE || r.age > MAX_LIFE) {
      r.alive = false;
      this.stats.expired++;
    }
  }
}
