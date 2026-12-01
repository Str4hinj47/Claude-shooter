# City prop sweep — verdicts

Evidence produced with `test/prop-probe.html` (renders every `PropBatcher` prototype through the
real `registerWestgatePropPrototypes()` code at 1500x760), driven from a headless Chromium:

```
node test/model-probe.mjs ...                       # vehicle GLBs
# props (any dev server on :5173)
node /tmp/propprobe.cjs out.png "?ids=oak_tree,pine_tree&spacing=9&camY=6.5"
node /tmp/propprobe.cjs out.png "?glb=1"            # GLB street-furniture swap path
```

## 1. The GLB prop upgrade was a trap (both ways)

`upgradeWestgatePropsWithGlbs()` replaced eight procedural prototypes with asset-pack GLBs a
moment after the world was built. Both halves of that were wrong:

* **Trees.** `tree_oak/tree_palm/tree_pine` are single-lobe lollipops with 6 fronds and
  `metallicFactor 0.4`. With no IBL to reflect, the metalness eats the diffuse term and paints a
  white specular sheen across the crown, so the skyline read as toony plastic. The procedural
  builds already had 18 fronds, a bark texture, boughs and per-instance hue variation.
* **Furniture.** `park_bench/trashcan_metal/dumpster_bin/sign_stop` are meshopt +
  `KHR_mesh_quantization` exports whose dequantisation scale lives on the node. Three normalises
  the positions into 0..1 and the node scale (~5e-05) then shrinks every vertex onto the origin,
  so after `fitGlbToDimension()` the props are **0.00 m wide and invisible**. Reproduce with
  `?glb=1`: the bench reports `box=0.00..0.00 w=0.00`.

Both lists are now empty; the procedural kit is the single source of truth. `sanitizePropMaterial()`
stays in `PropModels.ts` so any future GLB prop lands with metalness ~0, roughness 0.62-0.94 and a
lifted near-black albedo instead of a plastic sheen.

## 2. Prototype triangle counts (before -> after)

| prototype | before | after | change |
|---|---|---|---|
| palm_tree | 4520 | 4520 | untouched — already reads well |
| oak_tree | 2200 | 2920 | 15 smooth lobes at icosa detail 2, boughs, baked height gradient |
| pine_tree | 86 | 180 | 9 open-ended ragged tiers with drooping rims (was 3 closed cones) |
| bush | 80 | 400 | 5 overlapping clumps with noise |
| rock | 36 | 144 | subdivided + weathered dodecahedron |
| park_bench | 48 | 240 | 4 seat slats + 3 back slats + cast frame with armrests |
| trashcan | 40 | 442 | tapered fluted body, rim ring, domed lid |
| dumpster | 12 | 340 | ribbed body, hinged sloped lids, pocket bar, 4 castors |
| stop_sign | 56 | 96 | octagon + white retro-reflective border ring |
| streetlight | 344 | 344 | untouched (fluted base, cobra head, banner already read fine) |
| traffic_light | 528 | 528 | untouched — see next pass |
| hydrant | 412 | 412 | untouched (bolted flange, pentagon nut, steamer port) |

All of these are `InstancedMesh` parts inside `PropBatcher` spatial buckets, so the extra triangles
cost nothing in draw calls.

## 3. Notes from the sweep

* A light car in a probe render showed a cross-hatch over its paint. That is shadow acne from the
  probe's own light rig, not the model — `sun.shadow.bias = -0.0006`, `normalBias = 0.03` fixes it.
* `dumpster` used `materialFor(..., family: "metal")`, whose procedural texture tiles into wide
  stripes across a 1.6 m face and read as corrugated siding. It now uses flat painted steel and
  lets the new rib geometry carry the detail.
* `traffic_light` (the instanced decorative mast) still shows two bare black boxes: the lenses are
  0.1 m discs recessed behind 0.13 m visors, and there is no backplate. The live signal heads the
  player actually obeys are the `TrafficSignals` pods, so this is cosmetic — but it is the obvious
  next item.
* Untouched this pass: building facades, storefronts, rooftop clutter, roads and terrain.
