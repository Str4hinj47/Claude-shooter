/* ------------------------------------------------------------------ */
/*  NPC grenades                                                       */
/*  A frag thrown to flush a player out of cover: real arc, real       */
/*  bounce, real fuse. The field owns the physics; the game owns the   */
/*  damage, because only it knows about armour, wounds and HUD.        */
/* ------------------------------------------------------------------ */
import * as THREE from "three";
import type { CombatFX, Sfx } from "../fx";

export interface GrenadeHost {
  fx: CombatFX;
  sfx: Sfx;
  groundHeightAt: (x: number, z: number, y: number) => number;
  /** the fuse ran out: apply blast damage at this point */
  blast: (pos: THREE.Vector3, radius: number, maxDamage: number) => void;
}

interface LiveGrenade {
  mesh: THREE.Mesh;
  pos: THREE.Vector3;
  vel: THREE.Vector3;
  fuse: number;
  spin: THREE.Vector3;
  active: boolean;
}

const GRAVITY = 9.81;
const FUSE_TIME = 2.35;
const RADIUS = 6.2;
const MAX_DAMAGE = 92;
const POOL = 6;
const _tmp = new THREE.Vector3();

export class GrenadeField {
  readonly group = new THREE.Group();
  private readonly pool: LiveGrenade[] = [];
  private next = 0;

  constructor(private readonly host: GrenadeHost) {
    const geo = new THREE.SphereGeometry(0.058, 10, 8);
    const mat = new THREE.MeshStandardMaterial({ color: 0x2c3326, roughness: 0.62, metalness: 0.45 });
    for (let i = 0; i < POOL; i++) {
      const mesh = new THREE.Mesh(geo, mat);
      mesh.visible = false;
      mesh.castShadow = false;
      this.group.add(mesh);
      this.pool.push({
        mesh,
        pos: new THREE.Vector3(),
        vel: new THREE.Vector3(),
        fuse: 0,
        spin: new THREE.Vector3(),
        active: false,
      });
    }
  }

  get liveCount(): number {
    let n = 0;
    for (const g of this.pool) if (g.active) n++;
    return n;
  }

  /**
   * Lob one from a hand to a point. Velocity is solved so it lands on `to`, with a fixed
   * upwards component so the arc reads as a throw rather than a bullet.
   */
  throwAt(from: THREE.Vector3, to: THREE.Vector3): boolean {
    const g = this.pool[this.next % POOL];
    this.next++;
    g.active = true;
    g.pos.copy(from);
    g.fuse = FUSE_TIME;
    const dx = to.x - from.x;
    const dz = to.z - from.z;
    const vy = 6.4;
    const drop = from.y - to.y; // positive when throwing down onto the target
    const t = Math.max(0.42, (vy + Math.sqrt(Math.max(0.04, vy * vy + 2 * GRAVITY * drop))) / GRAVITY);
    g.vel.set(dx / t, vy, dz / t);
    g.spin.set(Math.random() * 9 - 4.5, Math.random() * 9 - 4.5, Math.random() * 9 - 4.5);
    g.mesh.visible = true;
    g.mesh.position.copy(g.pos);
    return true;
  }

  /** nearest live grenade to a point — drives the HUD warning */
  nearest(pos: THREE.Vector3): { dist: number; x: number; z: number; fuse: number } | null {
    let best: LiveGrenade | null = null;
    let bestD = Infinity;
    for (const g of this.pool) {
      if (!g.active) continue;
      const d = g.pos.distanceTo(pos);
      if (d < bestD) {
        bestD = d;
        best = g;
      }
    }
    if (!best) return null;
    return { dist: bestD, x: best.pos.x, z: best.pos.z, fuse: best.fuse };
  }

  update(dt: number) {
    for (const g of this.pool) {
      if (!g.active) continue;
      g.fuse -= dt;
      g.vel.y -= GRAVITY * dt;
      g.pos.addScaledVector(g.vel, dt);
      const gy = this.host.groundHeightAt(g.pos.x, g.pos.z, g.pos.y);
      const floor = gy + 0.058;
      if (g.pos.y <= floor) {
        g.pos.y = floor;
        if (Math.abs(g.vel.y) > 1.3) {
          g.vel.y = -g.vel.y * 0.34;
          this.host.sfx.thud(_tmp.copy(g.pos));
        } else {
          g.vel.y = 0;
        }
        g.vel.x *= 0.66;
        g.vel.z *= 0.66;
        if (Math.hypot(g.vel.x, g.vel.z) < 0.3) {
          g.vel.x = 0;
          g.vel.z = 0;
        }
      }
      g.mesh.position.copy(g.pos);
      g.mesh.rotation.x += g.spin.x * dt;
      g.mesh.rotation.y += g.spin.y * dt;
      g.mesh.rotation.z += g.spin.z * dt;

      if (g.fuse <= 0) {
        g.active = false;
        g.mesh.visible = false;
        this.host.fx.explosion(g.pos, 0.95);
        this.host.sfx.trunkThud();
        this.host.blast(g.pos.clone(), RADIUS, MAX_DAMAGE);
      }
    }
  }

  clear() {
    for (const g of this.pool) {
      g.active = false;
      g.mesh.visible = false;
    }
  }

  dispose() {
    this.clear();
    this.group.removeFromParent();
  }
}
