# Site hazards — every compound now behaves differently

Probe: `test/mission-hazard-probe.html` (61 pure checks, plus 6–22 site-geometry checks per mission
against the real built level).
Figures: `mission-hazard-m3.png` (night downtown, two rooftop floodlights converging on the avenue),
`mission-hazard-sweep.png` (four frames 1.4 s apart — the pans are not static),
`mission-hazard-storm.png` (mission 6 under a lightning flash, tower beams still sweeping),
`mission-hazard-hud.png` (the live exposure readout).

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/hazprobe.cjs   # maths + mast footing (489 checks)
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/haztest.cjs    # the live system + HUD
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/hazscenez.cjs  # scene figures
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/hazfig.cjs     # HUD + sweep + storm figures
```

Code: `src/game/missionHazards.ts` (pure: the plan table, sweep geometry, cone test, exposure ramp,
storm schedule, horn window, HUD copy), `src/game/fx/siteHazards.ts` (masts, beams, pools, lightning,
timers), `Game.ts` (`siteHazards` build/dispose, `updateSiteHazards`, `hazardLosClear`,
`onSpotlightMade`, noise masking in `emitNoise`, vision boost in the enemy host, HUD payload),
`GameHud.tsx` (the hazard plaque), `fx.ts` (`thunder`, `fogHorn`).

## 1. The problem

The missions were seven different *places* with one identical *rule set*: walk in, crouch, headshot,
collect. Direction, threat and checkpoints made the objectives legible, but nothing in the site
itself pushed back — no piece of machinery that made mission 3 feel like a night raid and mission 4
like a fog-bound port.

Each compound now has one piece of site machinery that changes how you move:

| mission | hazard | what it does to you |
|---|---|---|
| 1 · village (dawn) | two curfew searchlights on the square | slow pans across the market; standing in the beam builds exposure |
| 2 · construction | the tower crane's work light | dead until the yard alerts (threat 1); then it hunts the crane's arc |
| 3 · downtown (night) | three floodlights: two rooftops, one street | rooftop beams come down steeply on the avenue under the sniper roofs |
| 4 · harbour (fog) | the fog horn | 10 s of cover every ~40 s: footfalls, landings and reloads stop carrying |
| 5 · Apex tower | lightning | a 0.9 s warning glow, then a flash that multiplies guard vision 1.55× |
| 6 · citadel | lightning + two tower floodlights | the same storm, tighter (1.6× for 1 s) and lit by the gate towers |

## 2. The searchlight

The mast is a fixture — pole, foot, housing, lens — with an additive cone and a ground pool. It pans
around its aim point: `sweepTarget()` rotates the aim point around the mast foot by
`arc · sin(rate·t + phase)`, so two masts never sync and the pattern is readable without a script.

Exposure is a single scalar in `[0,1]`:

```
in the cone, on the axis       +0.75 / s   (crouched: +0.30 / s)
in the cone, at the rim        ×0.35 of that
out of the cone                −0.40 / s
at 1.0                        MADE: guards within 34 m are alerted, meter drops to 0.34, 7 s lockout
```

Standing dead-centre gets you made in **1.3 s**; crouched gives you **3.3 s**, and once you break
contact the meter takes 2.5 s to cool, so the chip stays up long enough to read. The beam turns amber
as your exposure climbs, so the meter has a visual twin in the world, and the HUD plaque
(`◈ SEARCHLIGHT · IN BEAM`, percentage, bar) is the precise version.

Three details that matter:

* **Line of sight is paid for only when you are inside a cone.** `hazardLosClear()` runs a ray
  through `level.spatialColliders.queryRay`; at most three masts are ever candidate-lit, so the
  frame cost is a ray or two, not three per frame.
* **A mast pans flat.** The aim height is sampled once at the centre aim point; the first cut
  re-sampled ground height at every swept position, so a pan that crossed a roof pointed the lamp at
  the roof — the beam climbed into the sky and stopped covering the ground it was there to cover.
  The probe now checks every mast's throw against its declared `range` (`the beam reaches its
  landing point`), which is what catches that class of bug.
* **The masts are placed against the built level, not eyeballed.** For each mission the probe builds
  the real level and asserts: the foot is on ground or a roof, the pole is not inside a wall, the
  head clears the roofline, the beam lands on open ground at ground height, the beam runs in the
  open (≤20 % of 24 samples inside geometry), the pan sweeps at least two mission points within 7 m,
  and the throw fits inside `range`.

## 3. The storm

Lightning is a three-phase machine: idle → **warn** (0.9 s of sheet-glow, 0.28 peak) → **flash**
(0.55 s, double-pulsed: 1 → 0.35 → 0.9 → decay). The flash drives a hemisphere + directional light
added to the scene, so it lights *the world*, and for its duration
`host.playerVisionRangeMult` is multiplied by 1.55 (mission 6: 1.6). Guards see further in the
light — the counter is the 0.9 s warning and whatever cover is nearest.

The stutter in `flashEnvelope` is not decoration: a single smooth ramp reads as a lamp being
switched on. The double pulse reads as lightning.

## 4. The fog horn

`hornState()` gives a 10 s window every ~43 s. While it holds, `emitNoise()` drops
`footstep`/`land`/`reload` on the floor: guards never hear them. Gunshots, impacts, vehicles and
shatters still carry — a horn does not mask a rifle — so the horn is a *movement* window, not a
free kill window. The HUD shows `◈ FOG HORN · NOISE MASKED` with the seconds left.

## 5. Measured

Live system, real game, on the range geometry (29 checks, 0 failures):

```
beam          standing in the cone → exposure climbs; lit = true; HUD chip = searchlight
made          held for ~2 s → onSpotted fires once; meter drops to 0.34, not 0
lockout       no second spot inside the 7 s window
leave         stepping out → 0.40/s decay; chip switches to "breaking contact" first
wall          losClear = false → exposure stays 0
crouch        10 ticks crouched 0.30 vs standing 0.75
HUD           chip reaches the DOM with the live percentage and the bar width
horn          40 ticks → one horn start, noiseMasked = true
masked        emitNoise(footstep) during the horn → guard suspicion unchanged
unmasked      same call with the horn off → suspicion rises
gunshot       emitNoise(gunshot) during the horn → still registers
storm         peak flash 1.0, visionBoost > 1 while flashing, ≥3 thunder triggers, decays to 0
```

Site geometry (489 checks, 0 failures across the pure probe and missions 1–6): every mast footing,
aim landing, throw, pan coverage and level-geometry assertion listed in §2, plus the plan table
(6 plans, 8 masts, unique ids, arcs 36–46°, rates 0.20–0.30 rad/s, half-angles 7–8.5°).

## 6. Known limits

* The full campaign load (`startMission(3)`) still cannot run in this headless container — SwiftShader
  runs out of memory building the level, identically at the base commit. So the *construction* path
  (plan lookup → `new SiteHazardSystem` → `missionRoot`) is exercised live with an equivalent instance
  against the range level, and the *plan* is verified against the real mission geometry by the probe,
  but the two have not been photographed together in one live campaign frame. The scene probe
  (`test/mission-hazard-scene.html`) builds the real M1/M3/M6 levels and runs the real system on them,
  which is the closest headless equivalent.
* The beams are shell cones, not volumetrics: seen from inside the cone's bounding volume at close
  range they read as a wash rather than a shaft. In the missions the masts sit 18–45 m from the play
  space, which keeps the camera outside them.
* Mission 4's horn has no visual — it is audio plus HUD. The harbour has its own fog, so a horn sound
  with no prop is the honest read, but a horn buoy on the quay would sell it better.
* A mast that a player stands under can be occluded by geometry while the cone still contains the
  eye; the LOS ray is what decides, and it uses the level collider grid, so very thin props (railings,
  wires) will not block a beam that visually seems blocked.
