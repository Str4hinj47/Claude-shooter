# Mission review — 3 / 4 / 5 / 6 (round 2)

Probe: `test/level-probe.html` with `?mission=N&at=x,y,z&look=x,y,z&fov=`, run headless.
Images in this folder are the before/after pairs actually reviewed.

## What was broken

| # | Mission | Defect | Fix |
|---|---------|--------|-----|
| 3 | DEAD DROP (downtown night) | Street reads flat: every facade's window grid is the same warm emissive panel, the asphalt is lit uniformly, cars sit half-in the roadway. Nothing game-breaking. | Reviewed only — no change this round (see "left as is"). |
| 4 | BLACK LEDGER (harbor docks) | **Spawn was inside the cargo-ship hull** (`spawn [0,-10]`, deck at y=3.5): the player opened the mission standing inside an unlit red hull interior with the camera buried in geometry. | Spawn moved to the quay at `[0, 6, 200]`, clear zone moved with it. |
| 4 | — | Gangway landing floated in mid-air at y=2.9 with nothing holding it up (it read as a levitating crate over the quay). | Landing carried on a four-post steel frame with handrails; pallets and a coiled mooring cable added either side. |
| 4 | — | Southern quay (ship → extraction boat) was bare concrete. | `dressPortQuay()`: painted trailer bays, hatched no-go box, three stacked boxes, cable reels, pallets, drums, stains, puddles. |
| 5 | HOSTILE TAKEOVER (Apex HQ) | 28 m approach from spawn to the compound was an empty asphalt apron — two streetlights, nothing else. | `dressHQApproach()`: driveway with lane paint, valet bays + parked cars, clipped hedge planters, lit MERIDIAN monument sign, guard checkpoint (booth, boom barrier, anti-ram blocks), bollard line, apron wear. |
| 6 | THE SOVEREIGN CONTRACT (Ironridge) | Same emptiness at three times the scale: 40 m run-in and a 100 m parade ground with nothing but two lamps and one sandbag row. | `dressCitadelApproach()`: service road, checkpoint, floodlight masts, parked trucks, gate hardware, wall pilasters/cap/razor wire. `dressCitadelCourtyard()`: four floodlight masts with spill pools, painted formation lanes, stacked conex boxes, staging crates, drums, sandbags, truck, apron wear. |
| 4/5/6 | all night maps | Street-lamp "volumetric" shafts were flat additive cones with hard triangle edges (`opacity 0.045`, no falloff), and only the 4 nearest lamps get a real spotlight, so distant lamps had no ground light at all. | New `lightShaftMaterial()` (rim-angle + height falloff shader) on both cone sites, plus an additive radial `K.lampPool()` under every lit lamp so spill exists without a real light. |

## Before / after

- `m4_spawn_inside_hull_before.png` → `m4_spawn_after.png`, `m4_quay_after.png`
- `m5_approach_before.png` → `m5_approach_after.png`
- `m6_approach_before.png` → `m6_approach_after.png`, `m6_parade_after.png`
- `m3_avenue_review.png`

Mission 1 (village) and 2 (construction) were reviewed in the previous round.

## Left as is (reviewed, not horrible)

- **M3 facades**: the lit-window grids are large and uniform (2 m bays, 3.4 m floors) and the asphalt is evenly lit, so the avenue reads stylised rather than photoreal. Fixing it means rebuilding the procedural facade generator, which would change all six levels — out of scope for this pass.
- **M3 parked cars** sit close to the live lane; they are cover, and the AI pathing already routes around their colliders.
- **Crack decals**: `crackTex` produces scribble-like branched lines that read as marker pen at close range. Cosmetic, pre-existing, low priority.
- **Night ambient** is deliberately high enough to keep enemies readable at 60 m; raising contrast was judged worse for gameplay than the flat look is for mood.

## Regressions checked

- `npx tsc --noEmit` clean, `npx vite build` ✓.
- Object/triangle counts after the dressing passes: M4 1962 / 118k, M5 1020 / 91k, M6 2725 / 210k (was 1741 / 137k). No new lights added — the fake shafts/pools cost fill rate only.
- All added props are the existing crafted kit (crates, barrels, containers, hedges, pallets, reels), not placeholder boxes.

## Controls work shipped in the same round

**Driving camera.** `CameraSettings` grew from 4 numbers to 10 numbers + 2 toggles, all exposed in
the pause menu's VEHICLE CAMERA TUNING panel and persisted in `localStorage["overtake-camera"]`:

| Setting | Range | What it does |
|---|---|---|
| Distance / Height / FOV / Look Ahead | as before (height now to 10 m) | rig geometry |
| Pitch | −30…+40° | raises/lowers the look target; consistent sign on chase and hood/bumper |
| Shoulder | −4…+4 m | lateral camera offset, look target offset 55 % so the car stays framed |
| Smoothing | 0…1 | positional lag, 30 → 3.6 damp rate; snaps on entry/teleport |
| Speed FOV | 0…1 | up to +14° of FOV at top speed |
| Body Motion | 0…1 | how much suspension heave/pitch the camera inherits |
| Impact Shake | 0…1 | crash trauma shake (now decays in the driving branch too, it never did) |
| Collision | on/off | wall pull-in raycast |
| Invert Look | on/off | per-camera vertical invert, XOR with the global setting |

Two new presets were added alongside the six existing ones: **drone** (13 m out, 9 m up, heavy
lag, low body motion) and **side** (2.6 m shoulder, drift camera). `CAMERA_ORDER` is now 8 long.

**On-foot turn-to-run.** `SoldierRig.updateLocomotion` no longer damps velocity straight at the
camera-relative input vector. In free run (`isPlayer`, not aiming, not busy) the velocity heading
is swung toward the requested heading at a capped rate (11.5 rad/s walking, 7.2 rad/s sprinting)
while the speed damps as before, and the body now faces the *travel* direction rather than the
stick direction. Aiming/ADS keeps the old strafe behaviour.

`test/loco-probe.html` (run with the headless probe) drives a real rig: 1.2 s sprint at +Z, then a
90° camera snap with W still held.

```
before fix (velocity snapped, body caught up)   slip body↔velocity ≈ 90° for ~0.2 s
after  fix                                      worst slip 13.9°, settles <1° in 0.5 s
sustained camera pan (92°/s) while sprinting     body/velocity slip 3.1°
constant speed through the snap                  7.6 m/s → 7.6 m/s (no stall)
```
