# Firefight pass — real ballistics, wounds, suppression

Probes: `test/ballistics-probe.html` (numeric + diagram) and `test/wound-probe.html` (rendered rig).
Images in this folder: `ballistics.png`, `wounds_progression.png`, `wounds_closeup.png`.

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/ballprobe.cjs /tmp/out.png
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/woundprobe.cjs /tmp/out.png "?solo=1&cam=close"
```

## 1. Bullets are projectiles now

`src/game/combat/Ballistics.ts` replaces the old "raycast from the muzzle every time the trigger
is pulled" path. Every pellet — including all seven of the shotgun — becomes a round with a real
muzzle velocity, and `Game` only resolves the hit when the round physically arrives.

| What | How |
|---|---|
| Travel time | 330–880 m/s per weapon; a round advances one slice per frame and ray-casts only that slice, so nothing tunnels |
| Gravity | 9.81 m/s² applied every step — 0.18 m of drop at 160 m with a carbine, 1.4 m with a pistol |
| Drag | quadratic, `dv/dt = -k·v²`, per-weapon coefficient (buckshot dies fast, 7.62 barely notices) |
| Damage | scales with retained energy, `dmg × (v/v₀)^1.55`, so a slow round at range hurts less |
| Punch-through | bodies, glass, planks and thin steel — up to 2 surfaces for rifle calibres; each punch costs velocity and damage, and leaves an exit spray |
| Ricochet | steel and concrete at under a 20° incidence deflect the round with 30% damage and a whine |
| Lead | hits are resolved on arrival against where the target *is then*, not where it was when the trigger broke |

Measured (`ballistics.png`):

```
carbine 880 m/s @160 m → 0.183 s flight · 0.18 m drop · 836 m/s · 31.5 of 34 damage
pistol  330 m/s @160 m → 0.55 s flight  · 1.40 m drop · 255 m/s · 22.8 of 34 damage
plank at 28 m          → punched through at 872 m/s, exits and still kills at 161 m
pavement at 0.1°       → ricochet at 247 m, 815 m/s
```

The tracer is drawn along the round's real path with the round's real speed, and every impact
effect (sparks, dust, blood) fires when the bullet lands rather than when the trigger breaks.

## 2. Getting shot leaves wounds

`src/character/Wounds.ts` sticks a blood decal to the bone the round actually hit — the hit point
is converted into bone space with the bone's inverse world matrix, so an arm wound stays on the arm
when he raises the rifle.

* **Entry** — a torn hole with a soaked halo and thrown droplets, sized by severity, tighter on
  limbs and the head than on the torso.
* **Run** — blood creeping down the limb over ~1.8 s, oriented by world-down projected onto the
  bone's skin plane, so it hangs the right way on an arm, a thigh or the face.
* **Drips** — with `bleedLevel` up, the rig hands world positions to `onBleed`, which sprays a few
  droplets and leaves a small stain on the floor.
* Capped at 22 decals per character, oldest recycled; cleared on respawn.

Placement in game is a real raycast at wound height from the shooter's side, so decals sit on the
armour plate instead of hovering in front of it. Enemies get the same treatment: a leg hit puts a
limp in their stride and actually slows them (`rig.legWound`, `rig.woundSlow`), because enemy
locomotion runs through the same `SoldierRig`.

## 3. Wounds change how he plays

| Zone | Effect |
|---|---|
| Leg | limp: cadence hitch once per stride, hip drop and torso roll, 26% slower movement, sprint still allowed but heavy |
| Arm | weapon instability: spread up to +85% until it settles |
| Torso | keeps bleeding — 1.6 HP/s at full severity, decaying over ~45 s, and it drives the decal bleed rate |

HUD: `BLEEDING` / `LEG WOUND` / `ARM WOUND` chips next to vitals, plus `BloodOverlay` — a
procedurally painted blood-on-the-lens layer (spatter at the edges, runs from the top) whose
opacity follows total blood loss.

## 4. Suppression

Rounds that miss but crack past within 7.5 m now call `onNearMiss`: camera trauma, shake, a
supersonic crack sound (`Sfx.crack`) and a `suppression` value that decays over ~1.6 s. Suppression
adds up to +50% spread, so a squad spraying at him actually degrades his aim while it lasts, and the
HUD shows `SUPPRESSED`.

## 5. Files touched

* `src/game/combat/Ballistics.ts` (new) — flight, drag, penetration, ricochet, energy.
* `src/character/Wounds.ts` (new) — splatter/run textures, bone-space decals, drips.
* `src/character/rifle.ts` — `muzzleVelocity`, `ballisticDrag`, `pierce` per weapon.
* `src/game/Game.ts` — `onShot` fires rounds, `onBulletImpact/Exit/Ricochet/Flight`, wound state,
  suppression, `damage()` now takes the impact point.
* `src/game/Enemy.ts` — passes shooter position/impact to `onPlayerHit`, reports near misses.
* `src/game/fx.ts` — tracer speed/dash, `ricochet`, `crack`, `fleshHit`.
* `src/character/SoldierRig.ts` — `addWound`, limp animation, `woundSlow`, `onBleed`.
* `src/components/ui/BloodOverlay.tsx` (new) + `GameHud.tsx` — screen blood, wound chips.

`npx tsc --noEmit` clean · `npx vite build` ✓ · launcher boots with no console errors.
