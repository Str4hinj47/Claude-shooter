# Westgate Bay — native playtest sheet

Branch: `arena/d0196e1f-claude-shooter` — the build below is the current tip.

## Start it

**Windows** (needs CMake + VS2022 Build Tools; the script finds them, configures, builds,
runs the atlas tests, then opens the launcher):

```bat
native\build-windows.bat
```

**Linux / macOS** (wgpu-native cannot be fetched offline, so build in the existing tree):

```sh
cd native/build && cmake . && ninja      # or: cmake --build build --config Release
./WestgateLauncher                        # cinematic key art -> PLAY WESTGATE BAY
```

Launcher order: key art screen → **PLAY WESTGATE BAY** → the client boots at the
Chapter 00 range. If a save exists the button reads **CONTINUE OPERATION**.

## Controls

| Action | Key |
| --- | --- |
| Move / drive / sprint / crouch / jump+handbrake | `WASD` / `Shift` / `C` / `Space` |
| Fire / punch, 3D optic ADS, 6-slot weapon wheel | `LMB`, `RMB`, hold `Tab` |
| Holster / draw, corner lean (foot) / turn signals (car) | `H`, `Q` / `E` |
| Enter / exit vehicle, safehouse | `F` / `G` |
| Shops, benches, recon binoculars (2×–8×) | `B` |
| **City Atlas** (2D plan ⇄ 3D relief), fast travel | `M` |
| Fruit Phone | `P` |
| Takedown / 1st-person, orbit cam | `V`, `O` |
| Pause / settings | `Esc` |
| Window ⇄ fullscreen (any screen) | `F11` or `Alt+Enter` |

Studios are on the pause screen: **3D Gunsmith Workbench**, **3D Savile Row Wardrobe**,
**3D Customs Garage**, and **Open City Atlas**.

## What to look at in this build

1. **Weapons** — open the Gunsmith, pick Side Profile, zoom into the receiver. Surfaces are
   bead-blasted anodised aluminium with face-mill arcs, handling scratches and worn chamfers,
   and every weapon carries its own engraved ID plate (manufacturer, model, serial, calibre,
   proof stamps, data matrix). The player's serial tag is stamped as a `BUILD …` line.
2. **City Atlas** — `M`. Shared selection/zoom between the north-up plan and the orthographic
   relief, vermilion street routing, dashed approach legs, 69 destinations, route strip on the HUD radar.
3. **Launcher** — full-bleed cinematic key art rendered as a real WebGPU texture.
4. **Finishes** — Cerakote/anodised palettes per zone (receiver, handguard, hardware) with
   the polish ⇄ surface-sheen slider.

## Known / intentional

- Headless `--first-person` captures do not draw the viewmodel; inspect firearms in the Gunsmith.
- Traffic is 3rd-party-streamed: a headless still may report `veh=0`.
- Still frames are captured on SwiftShader in CI, so they look flatter than a real GPU run.

## Bug reports I can act on

Any combination of these gives me a reproducible frame:

```sh
./WestgateBay --headless-shot shot.png --frames 10 --res 1600x900 \
  --teleport "72,6.5,-232,20" --tod 9 --screen atlas-2d
```

`--screen` accepts `main-menu`, `pause`, `settings`, `gameplay`, `atlas-2d`, `atlas-3d`.
`--gunsmith <slot>` with `--gunsmith-preset 0..3`, `--gunsmith-yaw/pitch/zoom`,
`--gunsmith-target "x,y,z"` frames any part of any firearm.
