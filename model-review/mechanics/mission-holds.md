# Hold objectives — the one beat that will not let you keep moving

Probe: `test/mission-hold-probe.html` (48 pure checks).
Figures: `mission-hold-hud.png` (holding: cyan zone ring, live countdown, `HOLD` directive),
`mission-hold-lost.png` (walked away too long: red row, "cover lost", red directive).

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/holdprobe.cjs   # the maths
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/holdtest.cjs    # the live objective path (20 checks)
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/holdfig.cjs     # the two figures
```

Code: `src/game/missionHold.ts` (pure clock/grace/decay/HUD copy), `Game.ts`
(`stepHoldObjective`, `onHoldStarted`, `hasActiveHold`, `updateHoldZone`, hold pressure on the wave
cadence, `HOLD` directive), `GameHud.tsx` (row countdown + bar), `story.ts` (three beats + intel).

## 1. The problem

Every objective in the campaign was the same verb: *go somewhere and do something there*. Nothing
ever asked you to stay put, so no mission could ever put you on the back foot — the optimal play was
always to keep moving, and the compound's reaction (threat, waves, hazards) could always be walked
away from.

A hold objective inverts that: the zone is the objective, and the game is what happens while you
stand in it.

| mission | beat | clock | zone |
|---|---|---|---|
| 2 · Glass Vault | "Hold the vault floor while the case drills" | 25 s | 7 m on the west site office floor |
| 3 · Dead Drop | "Hold the uplink while the manifest mirrors" | 30 s | 6 m in the mainframe room |
| 5 · Hostile Takeover | "Hold the lobby until Brick's truck clears the gate" | 35 s | 7 m in the lobby |

Each one sits directly after the objective it depends on (the diamond, the scrub, the bonds case), so
the beat arrives when you already have something worth losing, and before the boss.

## 2. The clock

```
inside the zone, alive     +1.00 s / s
outside, first 4 s          paused — announced, nothing lost
outside, past 4 s          −0.60 s / s
dead (health 0)            frozen — dying is already priced elsewhere
at the duration            done → milestone, +25 HP, checkpoint, `OBJECTIVE SECURED`
```

The alarm trips **0.4 s** into the hold: threat floor of **ALERT 2 (SWEEP)**, and while a hold is
live `scheduleReinforcementWave()` runs the cadence at **0.6×** — roughly one wave per 12 s instead of
20 s, until the slot clears. That is the whole point of the beat: the clock is not the pressure, the
compound reacting to the clock is.

The clock runs on **wall time** (`rawDt`), not the scaled frame delta, so hitstop and slow-motion
cannot stretch a hold out; it is clamped at 0.25 s per frame so a stalled tab cannot bank ten seconds
of progress in one tick.

## 3. Reading it

* **In the world**: a flat additive ring at the zone centre, scaled to the radius, pulsing on the
  state — cyan while holding, amber while paused, red and fast when the meter has been wiped. The
  ring's colour *is* the state, so a player watching the world does not have to read the HUD.
* **Objective row**: the countdown replaces the `n/total` chip, with a progress bar and one line of
  copy (`0:29 left · stay in the zone` / `paused — back in the zone in 3s` / `cover lost — start
  again in the zone`).
* **Directive bar**: switches to `HOLD · <label> — 0:29 on the clock` with the metres to the zone.
* Intel: each hold has a `hints` entry, so the briefing screen tells you what you are about to sign
  up for, and the briefing prose lists the beat in the same breath as the objectives.

## 4. Measured

Pure (48 checks, 0 failures): clock accumulation, completion exactly once and no overshoot, the radius
edge counting, the 4 s grace holding the clock, the bleed rate after it, the floor, the alarm firing
once, dead/zero-dt no-ops, every HUD status string and accent, clock formatting, and the mission table
(three beats, on mission 2/3/5, each with a zone, 25–35 s, radius 6–7, never first or last, every one
after its parent objective, objective ids unique).

Live, through the real frame path (20 checks, 0 failures):

```
hold       8 × 0.25 s in the zone → progress 2, hold flag, countdown "0:29", accent cyan
alarm      threat level 2 (from 0), the hold sets reinforcement pressure
leave      8 × 0.25 s out → clock unchanged, amber "paused"
bleed      24 × 0.25 s out → progress strictly lower
finish     run out the last 1.4 s → done, holdInfo cleared, pressure cleared,
           checkpoint captured ("Checkpoint · 1/1 Hold the uplink while the manifest mirrors"),
           runtime map entry removed
death      health 0 → clock frozen
world      ring visible, centre within 0.5 m of the zone, scaled to radius 6.0, colour #38bdf8
directive  verb "HOLD", text carries the clock
```

## 5. Known limits

* The live test drives `updateObjectives()` directly with a fixed 0.25 s step instead of waiting on
  the render loop, because frames in this container run at roughly 1 fps on SwiftShader (the game's
  own FPS readout sticks at 20). The same code path, deterministic input.
* A hold can be lost and restarted forever — there is no fail state, by design. On a checkpoint retry
  the hold starts from zero even though the checkpoint may sit inside the zone; the alternative
  (persisting hold progress) would let a player bank 29 seconds and die on purpose.
* Reinforcement pressure shortens the *next* wave only. If the budget is already spent (or the comms
  net is down) a hold is quiet, which is correct for a compound you have already emptied.
* The ring is drawn on the ground plane; on a mission whose zone sits on a rooftop deck it would need
  a per-storey offset. All three current zones are at street level.
