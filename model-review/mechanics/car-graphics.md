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

## Known limits

* **Shut lines / panel gaps** are geometry, not shading: each body is one paint mesh, so there are no
  door shut lines to highlight. Adding them needs per-model UV work or authored cut geometry.
* **Badges and wipers** are not present in the source GLBs; they would have to be authored as decals.
* The reflection probe is a single capture at the player's position (one 128² cube + PMREM, measured
  at ~30 ms in the range level under SwiftShader; it runs off-cadence, so it never shows up per frame). Cars far away reflect the player's
  surroundings rather than their own block — standard practice, and invisible in motion.
* Wheel track on the Audi sits flush with the widest body point, so the front tyre looks proud of the
  arch in low-angle shots; fixing it means moving the wheel pivots per model.
