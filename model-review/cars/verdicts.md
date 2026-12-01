# Vehicle realism sweep — verdicts (22 kinds)

Evidence: `/tmp/cap_*.png` captures (3-quarter, chase rig scaled to vehicle bulk) plus the contact
sheets `model-review/cars/*.png`. All fixes are in-engine (shader + loader + material tagging).

| # | Vehicle | Verdict | Notes |
|---|---------|---------|-------|
| 0 | Police cruiser | **Cartoon-flagged** | Black/white split reads correctly now (livery texture was only a 256x128 plate), but the body is low-poly with hard panel facets. Needs a better source model. |
| 1 | Taxi | Realistic | Yellow cab, clean panels, correct roof sign. |
| 2 | Sedan | Realistic | Neutral body, correct glass/rim split. |
| 3 | Mustang | Realistic | Blue paint, chrome trim, dark grille read correctly after the paint-spec fix. |
| 4 | Ferrari 458 | Realistic | Red now stays red (hood `srgba(204,23,72)`, flank `srgba(100,5,12)`). |
| 5 | Range Rover | Realistic | |
| 6 | Speedboat | Realistic | Navy hull, red waterline, chrome rails. |
| 7 | Cruiser boat (RIB) | Realistic | White tubes/rub strake read correctly. |
| 8 | Helicopter (Bell 407) | Realistic | Red/white livery, glass canopy. |
| 9 | Ambulance | Realistic-ish | Atlas texture had no UVs and sprayed atlas noise (it rendered pink); now flat white with the correct base colour. No red graphics — flagged as a livery gap, not a model gap. |
| 10 | Firetruck | Realistic-ish | Red box body, black cab glass. No ladder/gold striping — livery gap. |
| 11 | Delivery van | Realistic-ish | Off-white box van, correct proportions. Livery gap. |
| 12 | Semi (Peterbilt) | Realistic | Red cab, long trailer. |
| 13 | Audi | Realistic | |
| 14 | Challenger | Realistic | |
| 15 | R8 | Realistic | |
| 16 | Golf | Realistic | |
| 17 | Mercedes | Realistic | |
| 18 | Offroad (Baja) | Realistic | Red 4x4, aux lights, chunky tyres. |
| 19 | Kraz 6x6 | Realistic-ish | Red heavy truck, black bed. Utilitarian panels are blocky by design. |
| 20 | Prop plane (Skyhawk) | Realistic | Red/white, spinning prop, gear. |
| 21 | Executive jet (G650) | Realistic | Red fuselage, swept wing. |

## In-engine fixes applied
- Albedo 0.55x + paint-hue-tinted clearcoat + paint-tinted attenuated IBL specular; post-lighting
  chroma restore 1.45 (kills the blue-sky wash that turned red cars magenta).
- Rim/chrome reflection balanced (0.58/0.34, 0.92/0.16).
- Vertical AO gradient baked into vehicle vertex colours (sill 0.58 -> roof 1.0).
- Split GLB normals welded between coincident vertices agreeing within 35 degrees (hard panel gaps
  stay hard).
- Atlas/palette "livery" textures with no TEXCOORD_0 now fall back to the image mean colour, with
  authored livery colours for the branded vehicles (firetruck red, ambulance white, van off-white).
- Chase camera and garage orbit scale with vehicle bulk, so trucks/aircraft are no longer cropped.

## Kerbside / traffic bodies (2026-12-01 sweep)

The old per-id GLBs were reviewed from raw geometry, not from a lit chase shot, using
`test/model-probe.mjs` (renders any list of `public/models/*.glb` in one row, 1400x720):

```
node test/model-probe.mjs "golf,rangerover,kraz,mercedes,challenger" test/shots/fleet.png   # dev server on :5173
```

- `model-review/cars/parked_fleet_before.png` — the eight ids traffic used to spawn:
  compact, hatch, crossover, taxi, police_cruiser (smooth but cartoon-simple) plus
  **van, delivery, garbage_truck, firetruck: ~1.2k-tri Kenney slabs with cylinder wheels,
  authored at 2.7-3.5 m** so they were also half the length of a real car.
- `model-review/cars/parked_fleet_after.png` — the bodies those ids spawn now:
  golf 4.15 m, rangerover 4.96 m, kraz 8.00 m, mercedes 5.25 m, challenger 5.03 m.

Mapping lives in `MODEL_SOURCE` (`src/game/vehicles/ModelLibrary.ts`); each id keeps its own
paint, spawn weight and `NPC_SPECS` physics, and `preparedScene()` parses each GLB once so
shared bodies cost no extra VRAM. Taxis get a procedural roof sign
(`attachTaxiRoofSign`) so they stay readable on the Mercedes body.

Note: the cross-hatch that appears on a light car in a naive probe render is shadow acne from
the probe's own light rig, not the model — `sun.shadow.bias = -0.0006`, `normalBias = 0.03`.

## Outstanding (needs source assets, not shaders)
- ~~Police cruiser body geometry~~ — resolved: `police_cruiser` now renders the challenger body,
  and the procedural lightbar is re-attached at the new roof height.
- ~~Delivery van body~~ — resolved: `delivery`/`garbage_truck` now render the kraz heavy-truck body.
- Real livery/decal textures for ambulance and firetruck (their GLBs ship atlas images with no UVs,
  so nothing can be mapped). Firetruck has no spawn weight today, so it is never seen.

## Real-car material pass (2026-11-28)

Verdict: **the bodies were already the real cars — the surfaces were not.** Every hero GLB ships a
separate paint shell, glass shell, chrome, lamp units, brake discs and a plate quad, so the fidelity
gap was entirely in what those surfaces did with light. Fixed in `src/game/vehicles/carEnv.ts`
(live city reflection probe attached to vehicle materials only), `ModelLibrary.ts` (metallic base
coat + sharp clearcoat, glass at 0.52 opacity, alloy/chrome/rubber roughness, plate UVs, unmapped
`other__` lamp lenses, creased body normals) and `vehicleLights.ts` (lamps dark in daylight).

Evidence: `model-review/mechanics/car-graphics.md`, figures `car-before-after.png`,
`car-after-front.png`, `car-fleet-after.png`, `car-traffic-after.png`; probe
`test/car-graphics-probe.html` 70/70 over ten vehicles.

Still needs authoring, not shading: door shut lines / panel gaps (one paint mesh per body), badges,
wipers, and the Audi front track sitting flush with the widest body point.

## Pursuit cruiser asset (2026-11-28)

The `police_cruiser` id used to render the challenger body with a procedural lightbar glued on top, so
patrol cars read as a green muscle car with a siren. It now renders a dedicated pursuit cruiser
(`public/models/police_car.glb`) converted from the user's `Police_Car_8` source.

| | |
| --- | --- |
| Source | OBJ + MTL + BMP textures (plus FBX/.max), 3ds Max export, Z-up, 143 model units long |
| Output | `public/models/police_car.glb`, 2.1 MB, 23.6k triangles, 5 JPEG atlases, 10 nodes |
| Scale | ×0.0327 → **4.69 m long, 1.90 m wide, 1.53 m tall**, wheelbase 2.75 m (matches `NPC_SPECS.police_cruiser`) |
| Facing | rotated 180° about Y during conversion so the nose points at −Z like the rest of the fleet |

Conversion recipe (tooling is not a repo dependency):

```bash
# 1. textures: BMP -> JPEG, body atlas down to 2048
convert "Textures Body 1.bmp" -resize 2048x2048 -quality 90 body1.jpg   # …and the other five
# 2. transform + smooth normals + emit a clean MTL that points at the JPEGs
#    (180° about Y, scale 0.0327, centre on X/Z, sit on Y=0)
# 3. OBJ -> glTF
npx obj2gltf -i police.obj -o police_car.glb -b
```

Material contract — the seven authored atlases map onto the same prefixes every other car uses, so
the whole tuning pass applies unchanged:

| Source material | Pipeline name | Why |
| --- | --- | --- |
| `Textures_Body_1` | `paint__police` | sheriff livery body panels |
| `Textures_Body_2` | `detail__police_tint` | tinted glass, lenses, grille, plate region |
| `Glass` | `glass__police` | real glazing, see-through |
| `Texture_inside` | `detail__police_inside` | cabin |
| `Texture_lights_on` | `headlight__police_lights` | light atlas — also used as the **emissive map**, so the lightbar, grille LEDs and lenses light up with darkness |
| `Glass_Light` | `headlight__police_cover` | lamp lens cover |
| `Textures_wheel` | `wheel__police` | tyre + steel wheel + brake disc in one atlas |

Fixes needed to make it behave like a fleet car:

* `MODEL_SOURCE` values are now plain asset names (`police_cruiser → "police_car"`), because the
  converted asset is not itself a traffic id. `ORIENTATION`, `prepareNpcModel`, `tuneAutomotiveMaterial`,
  `upgradeVehicleMeshResolution` and `rigWheels` take the source name.
* `rigWheels` only recognised rubber tagged `tire__`; the cruiser's hand-named `wheel__` atlas left the
  car with **no wheel pivots at all** (no spin, no steering). Tyre detection is now `^(tire|wheel)__`.
  Result: four pivots at ±0.70 m track, 0.336 m radius, 2.75 m wheelbase.
* The converted asset keeps its own roof lightbar, so the procedural bar in `attachPoliceLightbar`
  sits directly on top of it — the flashing red/blue boxes are what make a cruiser readable at
  distance, so the overlap is deliberate and lines up within a few centimetres.

Figures: `police-cruiser-before-after.png` (challenger body vs new asset, same camera),
`police-cruiser-day.png`, `police-cruiser-front.png`, `police-cruiser-night.png` (lightbar and lens
emissive with the atlas).

Known limits: every lamp (headlight, tail bar, lightbar, grille LEDs) shares one atlas material, so
braking has no separate tail-lamp material — the game's rear lamp glow sprites are what brighten under
braking. Front/rear plates are baked into the detail atlas (`211-M138 PURSUIT`), not separate plate
quads.

## Door animation sweep (2026-11-28)

Verdict: **the animation was fine — the hinges were fiction.** Every body with separate door nodes
rotated the authored node about its own origin, which for these rips is the model origin or an empty
marker, so a panel drifted 13–31 cm through the fender/shut face on its way out. The interior climb-in
animation reads correctly; the door it goes through did not.

What changed (`src/game/vehicles/ModelLibrary.ts`, `VehicleSystem.ts`, `damage/VehicleDamage.ts`):

- `rigDoors()` puts a `door_pivot_<corner>` group on each panel's real shut line and `attach()`es the
  door to it, so the swing is a rigid rotation about the hinge (probe: vertex slip **0.0 cm**, was
  13–31 cm on every wired car) and the panel, its glass and its mirror travel together;
- corner labels are geometric, not authored: the Mercedes and the Mustang both name their `+X` door
  `door_fl`, so the driver's door was the passenger door on those two — now every car opens the door
  the body actually climbs through;
- 64° opening with a smoothstep ease, and a timed enter/exit pulse (crack → swing → dwell → shut over
  0.9 s) instead of the 0.28 s exponential pop;
- crash-ajar and door tear-off now drive the pivot with the measured outward sign, so a damaged door
  hangs on its hinge instead of rotating through the body.

Coverage per body (probe `test/car-door-probe.html`, **56/59**):

| body | doors rigged | verdict |
| --- | --- | --- |
| audi, mercedes, sedan, police_cruiser | fl fr rl rr | hinge-correct, 64°, no panel/body clipping |
| ferrari, r8, mustang, challenger, offroad | fl fr | hinge-correct, 64° |
| golf (`compact`, `hatch`) | fl | hinge-correct, 64° |
| rangerover (`crossover`, `van`) | none | **not riggable** — panels are fused into the shell; the door nodes hold only handles |
| compact/crossover/hatch/van/taxi/kraz/ambulance/semi/firetruck/garbage_truck (Kenney boxes) | none | no door geometry at all |

Figure: `model-review/mechanics/car-doors.png` — driver door open on all ten bodies, same camera.
Mechanics and the per-car pivot measurements: `model-review/mechanics/car-graphics.md`, "Door rigging".
