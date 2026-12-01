# Authored downtown buildings (hero pass)

The eight procedural set pieces in the downtown core are now replaced by hand-authored GLB
models, one per typology plus corner landmarks. Everything else in the city is untouched: this
is a *hero* pass, not a district rebuild.

| Site (district id) | Asset | MB | Tris | Meshes | Mats | W x D x H (m) |
|---|---|---|---|---|---|---|
| `corner_heritage` | `bldg_01_mercer_exchange` | 13.6 | 109 662 | 102 | 45 | 20.9 x 18.3 x 23.4 |
| `union_depository` | `bldg_02_meridian_financial` | 6.2 | 39 924 | 106 | 42 | 29.0 x 25.0 x 54.8 |
| `viaduct_annex_2` | `bldg_03_linden_courtyard` | 8.6 | 50 382 | 119 | 47 | 26.0 x 22.0 x 23.9 |
| `city_hall` | `bldg_04_civic_athenaeum` | 3.7 | 17 322 | 82 | 43 | 32.0 x 22.0 x 18.6 |
| `riverfront_foundry` | `bldg_05_foundry_works` | 3.2 | 7 994 | 54 | 26 | 26.0 x 18.0 x 24.3 |
| `fire_station` | `bldg_06_precinct7_ems` | 1.8 | 3 122 | 52 | 25 | 22.0 x 18.0 x 19.6 |
| `river_hotel` | `bldg_07_grand_astoria_hotel` | 2.4 | 2 990 | 36 | 16 | 24.0 x 20.0 x 32.4 |
| `civic_annex` | `bldg_08_orpheum_theater` | 2.1 | 1 640 | 37 | 19 | 24.0 x 22.0 x 22.8 |

40 MB total / ~233 k triangles / ~263 materials, streamed per chunk like any other GLB, so only
the two or three sites inside the near radius are ever resident.

Contact sheet: `model-review/buildings/authored_heroes_ingame.png` (one tile per site, shot from
that site's frontage inside the running district builder).

## How a site is swapped

`src/game/city/AuthoredBuildings.ts` holds the registry (`AUTHORED_BUILDINGS`), the site table
(`AUTHORED_SITES`) and `buildAuthoredSite()`, which attaches the GLB, tags it
`userData.noMerge`, freezes its matrices, adds the collider box and the far LOD slab.

`DowntownDistrict.ts` calls it for the fire station, city hall, the union depository, the river
hotel, the Mercer corner block, the viaduct annex, the Orpheum annex and the riverfront foundry;
each falls back to its original procedural builder when no authored asset is registered, so a
missing file degrades instead of emptying the block.

Three details worth keeping in mind:

- **Frontage.** Every asset puts its entrance, canopy and street furniture on local +Z, so the
  runtime yaw is `facingYawForSite(roads, x, z)`: the direction from the site to the nearest
  sampled road centreline. Sites that face something other than a road carry an explicit `yaw`
  in `AUTHORED_SITES` (only the foundry, which turns into the riverfront alley).
- **No apron.** Each GLB ships its own ~2.5 m site work (curb, tactile paving, trees, benches),
  so the authored path must never add a plaza slab under it — the two would z-fight.
- **Hero assets ignore the house-GLB budget.** Low-VRAM profile sets `maxHouseGlbs: false` to
  skip decorative house models; a hero building is the site's only geometry, so
  `attachGlbToGroup({ hero: true })` bypasses that gate. Verified under the `safe` profile.

## Verification

`test/authored-city-probe.html` boots just the city layer — real `RoadNetwork` from
`populateWestgateRoads()`, a `WorldHeightSystem`, the `CityChunkDispatcher` with
`registerDowntownDistrict()` and one stub chunk per authored site — then renders the sites. No
game boot, so it runs headless in seconds.

```bash
npx vite --host 0.0.0.0 --port 5173 &
node test/run-authored-probes.cjs city                        # 56/56, 64/64 with night=1
node test/run-authored-probes.cjs city "night=1"
node test/run-authored-probes.cjs city "site=city_hall&dist=34&eye=10" city_hall.png
node test/run-authored-probes.cjs asset                       # 72/72 across the eight GLBs
```

Assertions per site: the GLB attaches within 6 m of its site, its yaw-rotated footprint matches
the asset spec, height and base height match, the collider box matches the asset height, a LOD
slab exists, and the frontage points at the nearest road (or the site's explicit yaw). Night runs
add a check that the asset's emissive materials actually light up.

`test/authored-building-probe.html` is the asset-only counterpart: it loads the eight GLBs in
isolation and checks footprint, centre, base, triangle counts, PBR maps and texture sizes.
