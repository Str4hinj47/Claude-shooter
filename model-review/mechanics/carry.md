# Carry weight — the gun in his hands has a price

Probe: `test/load-probe.html` (drives a real `SoldierRig`, measures, draws the table).
Image in this folder: `carry-load.png`.

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/loadprobe.cjs   # numbers
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/loadfig.cjs     # carry-load.png
```

## 1. Every weapon weighs

`WeaponSpec.weight` (unloaded, kg) is now a first-class stat of the gun, and the *combat load* is
assembled from the parts he is actually carrying — not from a hand-tuned per-weapon multiplier:

```
load = gun
     + optic    (0.09 red dot … 0.52 8× scope)
     + muzzle   (0.16 brake … 0.50 Osprey)
     + rail     (0 vfg / angled / 0.16 PEQ-15)
     + magazine (0 standard / 0.12 extended / 0.42 drum)
     + loaded mag + 55% of the reserve, at 11 g (9 mm) … 45 g (12-gauge) a round
```

That single number lives in `weaponCarryKg()` (`src/game/progression.ts`) and both the sim and the
armoury read it, so the bench, the menu and the body can never disagree. `Game.weaponLoadKg()` feeds
it to `rig.equipMass` every frame — swap the drum for a standard mag or drop the suppressor and he
is measurably lighter on the next stride.

## 2. Mass slows the walk, and the sprint far harder

`SoldierRig.getLoadSlow()` multiplies both ground speeds:

```
walk   × (1.03 − clamp((kg − 0.9) · 0.038, 0, 0.20))
sprint × (1.06 − clamp((kg − 0.9) · 0.055, 0, 0.32))
```

Light kit is still brisk (a pistol is quicker than empty-handed pace, which is what an unencumbered
soldier in boots should feel like); a scoped, suppressed DMR costs **30% of his top speed**. The
clamp means the curve bites hard up to ~7 kg and then flattens, so no load is unplayable.

Measured on the rig (2.5 s of held input, settled ground speed):

| kit | load | walk | run | reload | sway cold / held |
|---|---|---|---|---|---|
| unarmed | 0.00 kg | 3.44 m/s | 8.06 m/s | 100% | 0.23° / 0.40° |
| P226-SD | 2.30 kg | 3.26 m/s | 7.47 m/s (−7%) | 96% | 0.40° / 0.71° |
| MP-9 SD | 4.61 kg | 2.97 m/s | 6.51 m/s (−19%) | 88% | 0.75° / 1.34° |
| M4A1-S (holo + can + vfg) | 5.01 kg | 2.91 m/s | 6.34 m/s (−21%) | 86% | 0.81° / 1.45° |
| M870-S (Osprey + angled) | 5.74 kg | 2.82 m/s | 6.03 m/s (−25%) | 84% | 0.92° / 1.65° |
| MK14-SD (8× + can + PEQ) | 6.83 kg | 2.77 m/s | 5.62 m/s (−30%) | 80% | 1.08° / 1.94° |

Winded on top of the DMR: **5.20 m/s** run (−35% from unarmed), reload down to 59%.

## 3. The rest of the mechanics in this pass

**Weighted shouldering.** The time to bring the sights up is `lerp(19, 9.5, massN)` — a pistol snaps
up in ~0.05 s, the loaded DMR takes twice as long, and until `aimBlend` crosses 0.55 the shot is
going where the barrel points, not where the optic does.

**Sights that wander, and a shot that follows them.** While shouldering, the sight drifts on a
two-sine wander whose amplitude is

```
amp = (0.00055 + massN · 0.0021) · (1 + aimHold · 1.35) · (1 + staminaFatigue · 1.1)
```

so a heavy gun sways ~4.8× as far as a pistol, holding the aim for 6 s adds 135%, and blown lungs
add another 110%. This is not decoration: `Game.onShot` rotates the real shot direction by
`rig.aimSwayYaw/Pitch`, and the weapon mesh is offset by the same angles, so the wobble you see is
the wobble you shoot. Sway is measured in the table above (yaw, peak-to-peak, after 12 s of holding).

**Weight costs wind.** Sprinting drains stamina by `0.86 + kg · 0.055` × the base rate (≈1.24× at the
DMR's 6.8 kg), and `staminaFatigue` — the same 0→1 curve the HUD calls WINDED — then feeds back into
sway, reload, the dodge burst and a final −7.5% off the sprint. Heavy kit costs speed twice: once
directly, once through the lungs.

**Reload and dodge.** A magazine change runs at `(1 − massN·0.20) · (1 − fatigue·0.26)` — 80% for the
DMR, 59% when he is blown. The dodge burst loses up to 20% to bulk and 18% to spent lungs, so a
heavy player cannot panic-roll out of a bad corner the way a pistol-only player can.

**Enemies carry it too.** Enemy rigs keep the default 3.0 kg, so their pursuit and sprint speeds drop
a few percent across the board — an enemy with a rifle now moves like a man with a rifle.

## 4. What you see

* **HUD `LOAD` row** under the stamina bar: kg on the body, a bar that shifts from slate to amber to
  orange, and the `−NN%` it costs his run. `HEAVY LOAD` (>5.2 kg) and `WINDED` (>0.35 fatigue) join
  the existing BLEEDING / LEG WOUND / SUPPRESSED chips.
* **Armoury**: each weapon button in the primary strip now prints its combat load and the walk
  penalty, and the bench telemetry bar reads `LOAD 6.8kg · MOBILITY −30% run / −17% walk · SWAY ×4.8`.
* **In the hands**: heavy kit sits lower and comes up slower, and the sight picture keeps creeping —
  visibly worse on the DMR than on the pistol, which is now the build's whole trade-off.
