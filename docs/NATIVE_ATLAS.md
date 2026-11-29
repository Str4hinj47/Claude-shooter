# Westgate Bay field atlas

**M** opens the atlas in the native game. **2D Plan** is a north-up street plan; **3D Relief** is an orthographic model of the same neighborhoods. Switch with the buttons or **V**. The destination, selection, zoom setting and world-space focus are shared.

[![Westgate Bay in relief with the street route from 420 Crescent to the Iron Pit](atlas/relief.webp)](atlas/relief.webp)

[View the same trip in the 2D plan](atlas/plan.webp). Both images are captures from the native client.

| Action | Control |
| --- | --- |
| Inspect a landmark | Click its pictogram, or find it by name, type (e.g. `gym`) or district in **Places** |
| Navigate | **Route here**, right-click a pictogram, or right-click the chart to drop a pin |
| Move around | Left-drag to pan; wheel to zoom at the pointer; right-drag in relief to orbit |
| Recover your bearings | **C** centers on you; **R** fits the city; **Fit route** frames the trip from start to destination; the compass and scale follow the camera |
| Leave | **M** or **Esc** |

Solid vermilion lines follow the street network. Dashed legs show the approach from the street to the actual destination. **Direct bearing** means there is no street itinerary, or you are navigating by air or water. The radar shows the same route, remaining distance, and next street instruction. A personal pin survives save/load; clearing it or arriving at it resumes an underlying objective rather than canceling the mission. Fast travel and chapter deployment are separate, explicit actions.

### What the map draws

- The shipped heightfield supplies shoreline and elevation contours. Road centerlines, bridges and circulating roundabout lanes come from the native world survey. No real-world tiles, aerial imagery, or location service is involved.
- Facade shells, fitted house models, authored landmark silhouettes and native procedural building generators supply oriented footprints and heights. Native detached houses contribute a gabled body and a garage wing; Ironworks contributes its pavilion, not the individual gym stations. Slate is the only building material; facet values distinguish sides and roofs. There is no traversal of prop meshes, facade details or physics colliders.
- The map and radar share a place index built from the current session (including chapter unlocks and property ownership). Symbols stay upright during orbit. At small scales nearby symbols yield to the selected place, destination, home and gym; the searchable list keeps every place accessible.
- The street graph is built once per world load. The pin stays where you place it. For a road route, the solver snaps the trip endpoints to **segments**, then follows at-grade intersections and the one-way roundabout lanes. Picking a bridge targets the deck, not the riverbed. Routing uses an additional cartographic road layer and does not modify traffic or world physics.

### Open-source GitHub projects

| Project | How it helped |
| --- | --- |
| [Mapbox Maki v8.0.0](https://github.com/mapbox/maki/tree/v8.0.0) · CC0 | **Shipped artwork.** A small subset of the actual [POI SVGs](https://github.com/mapbox/maki/tree/v8.0.0/icons), including `home`, `fitness-centre`, `car-repair` and `hospital`, is bundled in `native/assets/fonts/AtlasSymbols.ttf`. The CC0 dedication is alongside it. |
| [MapLibre Native](https://github.com/maplibre/maplibre-native) · BSD-2-Clause | **Rendering reference:** [fill-extrusion layer](https://github.com/maplibre/maplibre-native/blob/main/src/mln/renderer/layers/render_fill_extrusion_layer.cpp). We use the footprint/base/height representation with a local orthographic camera, not MapLibre's tile engine. |
| [Open Source Routing Machine](https://github.com/Project-OSRM/osrm-backend) · BSD-2-Clause | **Routing reference:** [phantom nodes](https://github.com/Project-OSRM/osrm-backend/blob/master/include/engine/phantom_node.hpp) represent locations along edges. The native solver uses temporary start/end positions on existing links instead of routing via the nearest distant vertex. No OSRM server or OSM dataset is required. |

### Rebuild and verify

The small survey sidecar and symbol font are checked in. `npm run export:native` refreshes `westgate_atlas.json` along with the existing world assets. To regenerate the font, check out Maki `v8.0.0`, install Python `fonttools`, and run `python scripts/build-atlas-symbols.py /path/to/maki`. None of those tools is required to play.

Build the native client as in [native/README.md](../native/README.md). `ctest --test-dir native/build -C Release --output-on-failure` runs the native regressions, including geometry/projection, routes across the actual city, pin lifecycle, and ImGui click/drag/toggle tests. The input test is built when the desktop target is enabled and does not require a GPU. For offscreen captures on a supported adapter:

```text
WestgateBay --screen atlas-3d --headless-shot atlas-relief.png --res 1440x900 --frames 3
WestgateBay --screen atlas-2d --headless-shot atlas-plan.png --res 1440x900 --frames 3
```
