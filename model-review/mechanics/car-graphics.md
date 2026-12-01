# Car graphics: reading as production cars, not toys

Status: shipped on `arena/d0196e1f-claude-shooter`.
Scope: the vehicle visual pipeline — `src/game/vehicles/ModelLibrary.ts`, `src/game/vehicles/carEnv.ts` (new),
`src/game/vehicles/vehicleLights.ts`, and the probe/capture harness under `test/`.

The geometry was never the problem. `public/models/audi.glb` is the real car: 67 meshes, a 1 984-tri
paint shell, a separate glass shell, chrome mirrors, a carbon grille, brake discs and a plate quad.
What made the traffic read as toy cars was everything *around* that geometry: paint that reflected a
sky-only IBL, glass you could not see through, headlights that glowed white at noon, and a blank white
number plate.

## What changed

### 1. Cars reflect the city they are standing in (`carEnv.ts`)

Car paint is almost a pure mirror — what sells a real car is *what it reflects*. The level IBL is a
sky-only cubemap, so every horizontal panel reflected a flat gradient and read as injection-moulded
plastic. `carEnv.ts` adds a vehicle reflection probe:

* `captureCarEnvironment(renderer, scene, position)` renders the live scene (road, facades, sky) into a
  128² cube from roughly belt height, prefilters it with `PMREMGenerator` and returns the texture.
* `registerCarMaterial(material)` collects every vehicle material — including the per-instance paint,
  glass, rim and trim clones made by `ModelLibrary.create`, and the lamp lenses made by
  `separateLampLenses`.
* `setCarEnvironment(texture)` attaches that texture as an explicit `envMap` on those materials only.
  The scene `environment` (and therefore ambient light on the city, NPCs and weapons) is untouched.

`Game.updateCarReflection` refreshes the probe when the player has moved more than 300 m, when the
time-of-day IBL has been rebuilt, or on the first frames of a level — throttled to at most one cube
render every 8 s, with the vehicle root hidden during the capture so the player's own car does not
flood the probe.

### 2. Materials: base coat + clearcoat, glass you can see through, dark chrome trim

| Surface | Before | After |
| --- | --- | --- |
| Paint | metalness 0.44, roughness 0.21, cc 1.0 / 0.06, env 1.45 | metalness 0.58, roughness 0.30, clearcoat 1.0 / **0.035**, env 1.55 |
| Glass | opacity 0.76 (blacked out) | opacity **0.52**, roughness 0.02, env 2.1, `depthWrite:false` |
| Chrome | metalness 1.0, roughness 0.08 | metalness 1.0, roughness **0.06**, env 1.95 |
| Rims | metalness 0.88, roughness 0.18 | metalness 0.92, roughness **0.24** (alloy, not mirror-plate) |
| Tyres | roughness 0.86, env 0.55 | env **0.42** (rubber stays dark under a bright probe) |
| Trim / carbon | roughness 0.42, metalness 0.16 | roughness 0.45, metalness 0.20, env 1.1 |
| Lamp lens covers | opacity 0.22 / 0.40 | opacity 0.30 / 0.44 |

### 3. Headlights and tail lights stop glowing in daylight

`vehicleLights.updateVehicleLights` used to run the headlight emissive at `0.45 + d * 0.5` and the
tail lights at a flat `0.55`, i.e. a permanent white glow at noon — the single biggest toy tell on the
front of every car. Now:

* headlights: `0.03 + d * 0.86` (r8 keeps its dimmer 0.8× curve), tail lights `0.12 + d * 0.5`,
  brake lights still snap to `2.8` when braking.
* the unlit headlight material is a dark chrome reflector (`0x363d46`, metalness 0.92, roughness 0.09)
  rather than a light-grey plate, so an off lamp reads as smoked glass over a reflector.
* tail lamp lenses are a deep ruby (`0x6b1018`, metalness 0.55).

### 4. Number plates actually print

The plate quads ship **without a UV attribute** (`mesh_49` in `audi.glb`: 2 triangles, `uv: false`), so
the procedural WESTGATE/Bay State canvas texture could never be sampled and every car carried a blank
white rectangle. `ensurePlateUVs()` planar-unwraps any `plate__*` mesh across its two long axes at load
time.

### 5. Unmapped GLB materials

Materials that do not match a `paint__/glass__/…` prefix keep their authoring name `other__Material.001`
and were left untouched — on the Audi that material is the headlight lens, authored as near-white
polished metal, which rendered as a bright grey slab across the front of the car. Near-white `other__`
materials (luminance >
0.6, metalness > 0.5) are now remapped to dark chrome; mid-tone ones only get the env intensity.

### 6. Panel shading

Body GLBs ship per-face normals, so a shoulder line shows as a folded-paper highlight. Body meshes up to
9 000 triangles now get `toCreasedNormals(34°)` — smooth curvature, crisp shut lines, silhouette
untouched (no subdivision, no vertex displacement).

## Figures

All figures are rendered through `test/car-studio.html` (`light=day&env=city&probe=1`), which builds a
street block, captures a cube probe from belt height and feeds it through the same `carEnv` path the
game uses.

| Figure | What it shows |
| --- | --- |
| `car-before-after.png` | Audi RS6, identical car and camera: **top** previous pipeline (opaque glass, blank plate, sky-only paint), **bottom** now (interior visible, plate legible, facades in the flanks) |
| `car-after-studio.png` | The after frame on its own, rear three-quarter |
| `car-after-front.png` | Front three-quarter: smoked lamp units instead of the white slab |
| `car-fleet-after.png` | Audi / Mercedes S-class / Ferrari / Mustang in the street rig |
| `car-traffic-after.png` | Cheap traffic models (compact, hatch, van, semi) under the same probe — no regressions on the low-poly kit |

## Verification

`test/car-graphics-probe.html` (runner: `/tmp/carprobe.cjs`) drives the real `ModelLibrary` for ten
vehicles — hero cars plus traffic — and asserts:

1. every `plate__` mesh has UVs *and* a map;
2. `setCarEnvironment` reaches every paint / chrome / rim / glass material, including clones;
3. no near-white un-tuned `other__` slab survives on any car;
4. paint is metallic base coat with a sharp clearcoat;
5. glass is translucent with `depthWrite:false`;
6. body normals are Float32 (creased, not per-face);
7. lamps are dark at darkness 0, lit at darkness 1, and brake lenses light up.

Result: **70/70** on audi, mercedes, ferrari, mustang, golf, rangerover, r8, challenger,
police_cruiser and sedan.

Regression suite re-run unchanged: cpprobe, dirprobe, hazprobe, holdprobe, holdtest, bootcheck — all
clean (see the commit message).

## Ingesting a hand-authored asset

`police_cruiser` now renders a dedicated pursuit cruiser converted from an OBJ source. The only thing
the pipeline asks of such an asset is the material contract: name every material `paint__…`,
`glass__…`, `headlight__…`, `detail__…`, `wheel__…` and the normalisation, wheel rigging, lamp wiring,
reflection probe and tuning all apply without further code. The conversion itself (Z-up → Y-up facing,
scale, texture atlas → JPEG, `obj2gltf`) is written up in `model-review/cars/verdicts.md`.

## Door rigging (2026-11-28)

Getting in and out is an IK body animation — walk up, open the door, knee on the sill, duck under the
roof, sit, shut — so a door that pivots off the wrong point reads as a broken car even at traffic
distance. It did: **every** source that models doors separately leaves `rotation.y` on the authored
node spinning about the model origin or an empty marker, so the panel swept 13–31 cm through the
bodywork on the way out (measured hinge slip: challenger 29.6 cm, ferrari 31.2 cm, audi 21.5 cm).

`rigDoors()` in `src/game/vehicles/ModelLibrary.ts` now builds a real hinge per door:

1. find the authored door nodes (`DOOR_NAME`), skipping handles, glass sub-meshes and cards;
2. measure the panel's bbox in wrapper space;
3. drop a `door_pivot_<corner>` group on the shut line — leading edge `±0.03 m` inside the outer skin,
   mid-height, `0.012 m` behind the panel's front edge — and `attach()` the authored node to it, so
   nothing moves in the shut state;
4. swing it 0.2 rad and keep the direction that pushes the panel away from the centreline (`sign`);
5. label corners **geometrically**, not by name: the Mercedes and the Mustang both author `door_fl` on
   the **+X** side, so name-based corners opened the passenger door while the body climbed in on -X.
   Within a side the door nearer the nose is the front one; a single door on a side is always front.

`userData.doors` holds `{ pivot, sign, corner, centre, sourceName }` per door, `userData.driverDoor`
is the front-left pivot and `userData.driverDoorSign` its sign (both still consumed by `vehicleSeats.ts`
and `VehicleDamage.ts`, which now also drives the pivot instead of the authored node).

The panel opens to 64°, eased with a smoothstep so the 0..1 amount reads as a swing rather than a
wipe. Enter/exit without a body animation (carjack, eject) runs `doorPulseAmount(u)` — crack, swing,
dwell, shut over `doorPulseDur = 0.9 s` instead of the old 0.28 s exponential pop; the mount
animation keeps driving the hinge itself via `setDoorAmount()`.

```
model-review/mechanics/car-doors.png   driver door at 64° for all ten bodies
```

Probe `test/car-door-probe.html` (`/tmp/doorprobe.cjs`) measures per car: door nodes found, driver door
wired, driver door on the driver's side, **hinge slip** = worst change in a vertex's distance to the
pivot across the swing (a real hinge is a rigid rotation, so this must be 0), free-edge travel,
free edge behind the hinge line, and the pulse curve. **56/59** — every failure is the rangerover,
which has no openable door to test (below).

| body | pivots | driver pivot (wrapper space) | slip | free edge | ° |
| --- | --- | --- | --- | --- | --- |
| audi | fl fr rl rr | −1.03, 0.71, −0.89 | 0.0 cm | 1.18 m | 64 |
| mercedes | fl fr rl rr | −1.02, 0.70, −1.08 | 0.0 cm | 1.29 m | 64 |
| sedan | fl fr rl rr | −0.95, 0.55, −0.92 | 0.0 cm | 1.23 m | 64 |
| police_cruiser | fl fr rl rr | −0.92, 0.78, −0.78 | 0.0 cm | 1.27 m | 64 |
| ferrari | fl fr | −0.89, 0.54, −0.65 | 0.0 cm | 1.16 m | 64 |
| r8 | fl fr | −1.03, 0.53, −0.80 | 0.0 cm | 1.30 m | 64 |
| mustang | fl fr | −0.87, 0.76, −1.05 | 0.0 cm | 2.02 m | 64 |
| challenger | fl fr | −1.07, 0.80, −1.14 | 0.0 cm | 1.72 m | 64 |
| offroad | fl fr | −0.91, 1.12, −0.72 | 0.0 cm | 1.06 m | 64 |
| golf | fl | −0.89, 0.74, −0.74 | 0.0 cm | 1.18 m | 64 |
| rangerover / crossover / van | — | — | — | — | — |

## Known limits

* **Shut lines / panel gaps** are geometry, not shading: each body is one paint mesh, so there are no
  door shut lines to highlight. Adding them needs per-model UV work or authored cut geometry.
* **Badges and wipers** are not present in the source GLBs; they would have to be authored as decals.
* The reflection probe is a single capture at the player's position (one 128² cube + PMREM, measured
  at ~30 ms in the range level under SwiftShader; it runs off-cadence, so it never shows up per frame). Cars far away reflect the player's
  surroundings rather than their own block — standard practice, and invisible in motion.
* **rangerover, and therefore crossover and van, cannot open a door.** The GLB has proper door
  *markers* (`door_fl/fr/rl/rr` at ±1.05 m, mid-height) but the only geometry under them is the door
  handle: the panels are fused into the single body shell (checked in-engine by bbox over all 132
  meshes — nothing door-shaped exists beside the shell), so there is nothing to swing. The enter
  animation still routes the body through the door gap.
* **Sawtooth fringe on the ripper-sourced doors.** The audi / mercedes / mustang / challenger /
  ferrari door meshes carry hair-thin sliver triangles up to 1.1 m long and ~1 mm wide (worst aspect
  ratio 17 000). Invisible while the panel sits inside the bodywork, obvious the moment it swings
  out. A sliver-strip pass was prototyped and rejected: at any threshold that removed the fringe it
  also ate the challenger's window frame, so the geometry ships as authored and the artifact is
  documented instead.
* The same bodies have no door cards — with the door open you look into a hollow shell. The
  hand-authored cruiser does have them (see its panel in the montage).
* Wheel track on the Audi sits flush with the widest body point, so the front tyre looks proud of the
  arch in low-angle shots; fixing it means moving the wheel pivots per model.
