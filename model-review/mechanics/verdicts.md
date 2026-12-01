# Mission mechanics sweep — guidance beacons & mission props

Evidence: `test/beacon-probe.html` (day + night) and `test/level-probe.html` (any mission id,
real `buildLevel()`, level's own lighting). Both render headlessly through `puppeteer-core` +
`@sparticuz/chromium` on the dev server.

```
node /tmp/beaconprobe.cjs out.png "?cam=street&night=1"
node /tmp/levelprobe.cjs out.png "?mission=2&at=0,5,24&look=0,1,0&fov=70"
```

## 1. Guidance beacons (was: flat additive cylinders)

Old markers: `CylinderGeometry(0.28, 1.15, 16)` with `MeshBasicMaterial({ opacity: 0.16 })`,
plus a `RingGeometry` lying on the ground. At any brightness they read as a translucent plastic
tube, and on a bright sky additive blending only ever washes to white.

`src/game/fx/beacon.ts` now owns the marker (`GuidanceBeacon`), used by all three markers:

| marker | colour | radius | height |
|---|---|---|---|
| extraction | amber → green when objectives clear | `max(1.5, zone×1.15)` | 34 m |
| contract approach | amber | 4.6 m | 40 m |
| rescue | amber | 0.95 m | 5.5 m |

Layers:

* **haze shell** — normal blending, fresnel-weighted so the column is soft at the silhouette and
  dense through the core; keeps its colour against a bright sky where additive cannot.
* **glow shell** — additive, 55% radius, supplies the actual light reading (and feeds bloom).
* **dust** — two scrolling fbm noise fields at different rates, so the shaft looks like dust in a
  beam and never visibly loops.
* **energy band** — a soft band climbing the column every ~6 s, giving direction without strobing.
* **ground pool** — radial gradient with a hot centre, a rotating 18-segment dashed ring and a
  1.6 s breathing pulse, so the marker still reads from directly above or at long range.

Intensity is driven by gameplay: the extraction marker sits at 0.3 until every objective is done
(amber), then flips green and swells to 0.85 + a proximity term; the approach marker swells as the
player drives closer. Colour changes are uniform updates, no rebuilds.

## 2. Mission props

* **Shipping containers** (`LevelKit.container`) — were `materialFor(color, family: "metal")`,
  whose procedural texture tiles into wide horizontal bands across a 6 m face and fights the
  corrugation ribs (same failure as the city dumpster). Now flat painted steel with alternating
  deep/shallow ribs, side rails and a roof lip so the corrugation reads under a grazing sun.
* **Aggregate piles** (`LevelKit.gravelPile`) — were 8-sided `ConeGeometry` party hats in flat
  white. Now an irregular noise-displaced dome with 14 instanced stones that spilled around the
  base, used by the construction site (3 piles) and the dock.

## 3. Open items for the next pass

* The construction site ground still reads as snow-white concrete under the overcast sky; that is
  the level's ground material, not a prop.
* Destroyable "jammer" boxes are still flat red crates with a pole; they could take the same
  treatment as the containers. They now *matter* mechanically — see §4 — so the flat read is a
  bigger deal than it was.
* Mission 6 (citadel) and mission 5 (HQ) interior props have not been reviewed yet.

## 4. Mission direction & checkpoints (2026-11 pass)

Objective staging, the escalation ladder and reinforcement waves are written up in
`mission-direction.md` (figures `mission-direction-hud.png`, `-hud-sweep.png`, `-briefing.png`,
probe `test/mission-direction-probe.html`). Two consequences for this file:

* jammers / relays are no longer decoration — a live comms net runs reinforcement waves 25 % hotter,
  and cutting it stops them permanently;
* the `top-36` dialogue overlap that hid objectives on 4- and 5-objective missions is fixed by
  putting radio traffic in the same flow column as the objective chain.

Checkpoints are written up separately in `mission-checkpoints.md` (figures
`mission-checkpoint-hud.png`, `mission-checkpoint-kia.png`, probe
`test/mission-checkpoint-probe.html`): death now resumes at the last secured objective on the same
`missionSeq`, without rebuilding the level or replaying the deployment.

## 5. Site hazards (2026-11 pass)

Written up in `mission-hazards.md` (figures `mission-hazard-m3.png`, `-sweep.png`, `-storm.png`,
`-hud.png`; probes `test/mission-hazard-probe.html` + `test/mission-hazard-scene.html`). Each
compound now has one piece of machinery that changes how you move through it: curfew searchlights
that pan the village square, a crane work light that wakes with the site, three floodlights over the
night avenue, the harbour fog horn (10 s where footfalls stop carrying), and lightning that warns for
0.9 s and then multiplies guard vision while it flashes.

Two consequences for this file:

* The downtown avenue and the citadel approach now have a *reason* to be crossed at a crouch and in
  the dark, which is the first thing in the game that punishes standing in the open without an enemy
  actually seeing you;
* `emitNoise` is now kind-aware during the horn — footfalls/landings/reloads are dropped but gunfire
  still carries, so the horn is a movement window and not a free kill window.

## 6. Hold objectives (2026-11 pass)

Written up in `mission-holds.md` (figures `mission-hold-hud.png`, `mission-hold-lost.png`; probes
`test/mission-hold-probe.html`, `/tmp/holdtest.cjs`). Missions 2, 3 and 5 gained a slot that cannot be
solved by moving: 25–35 seconds standing in a marked zone while the compound comes to you. The alarm
floor lifts to SWEEP on the first second of a hold and the reinforcement cadence runs at 0.6× while it
lasts.

Two consequences for this file:

* the campaign finally has a beat where the pressure system and the objective are the same thing —
  the threat ladder is no longer something you can outrun;
* hold progress is deliberately not part of a checkpoint, so a retry after dying mid-hold starts the
  clock again (see `mission-checkpoints.md` §5 for the same reasoning applied to the world state).

## 7. NPC presentation kit (2026-11 pass)

Written up in `npc-graphics.md` (figures `npc-before.png` / `npc-after.png` / `npc-squad.png` /
`npc-boss.png`; probes `test/npc-kit-probe.html`, `test/npc-enemy-probe.html`,
`test/npc-studio.html`). Every Rocketbox NPC now wears a procedural kit — plate carrier, headwear,
shades, earpiece, faction armband, kneepads, drop-leg holster, pack — plus per-NPC height, girth and skin
variation seeded from the spawn. Rifle hardware follows the finish instead of staying chrome, and the
Rocketbox path no longer draws the player's out-of-place holster and headset cups.

Two consequences for this file:

* silhouettes now carry gameplay information: a heavy reads as armoured from across a room (shoulder
  plates, heavier carrier, wider stance) and a faction's accent colour is on the arm of every guard, so
  you can tell a syndicate detail from your own ally before the first shot;
* the same guard always looks the same, because the wardrobe is a pure function of the spawn seed — a
  retry no longer reshuffles the faces you already learned.
