# Mission direction — staging, escalation, reinforcements

Probe: `test/mission-direction-probe.html` (65 pure-function checks, no WebGL).
Images in this folder: `mission-direction-hud.png` (lockdown / comms cut),
`mission-direction-hud-sweep.png` (sweep, wave inbound), `mission-direction-briefing.png`,
`mission-direction-beacon.png` (active-step marker in world).

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/dirprobe.cjs     # the maths
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/hudshot.cjs      # the HUD, real component
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/wavepath.cjs     # wave placement + budget
```

Code: decisions in `src/game/missionDirection.ts` (pure), state in `Game.ts`
(`updateMissionDirection`, `updateThreatLadder`, `deployReinforcementWave`), presentation in
`GameHud.tsx` (`ObjectiveRow`, `DialogueCard`, threat strip) and `MenuShell.tsx` (briefing chain).

## 1. What was wrong

Every mission ran as a flat checklist:

* All four or five objectives were listed at the same weight from the first second. Nothing said
  which one to do, where it was, or how far. Five simultaneous waypoints with no ordering is the
  difference between "a designed mission" and "a to-do list".
* Guard radio chatter already promised escalation — *"Shots fired! All squads respond!"*,
  *"Unit down!"* — but nothing ever arrived. Detection only incremented a counter.
* The comms props were inert. Mission 2's three jammers and mission 6's four relays were red crates
  that existed to satisfy a `destroy ×3` counter; killing them changed nothing about the fight.
* The briefing screen printed objectives as a bullet list with no order and no hints, so the
  mission's shape was invisible until you were inside it.

## 2. Objective staging (all missions)

`src/game/missionDirection.ts` derives, from the authored order:

| field | meaning |
|---|---|
| `stage` | 1-based slot in the mission's running order |
| `active` | the first unfinished slot — the one the HUD spotlights |
| `dist` | metres to the nearest live target for that slot |
| `hint` | authored `MissionDef.hints[id]` line |

Staging is *guidance, not a gate*: a player can clear a later slot first and the spotlight simply
moves to the next thing still open (`stageView` is unit-tested for exactly that case). The order is
the designer's intent, not a lock — no mission can be soft-locked by doing things out of order.

Target resolution per objective kind:

| kind | target used for the distance readout |
|---|---|
| `interact` | nearest unfinished interactable with that `objId` |
| `destroy` | nearest still-visible destroyable prop |
| `boss` | the boss, while alive |
| `eliminate` | nearest **roster** guard (reinforcements excluded) |
| `rescue` | the rescue NPC |
| `reach` | the authored `at` point (site-transformed for open-world contracts) |

HUD (`game-direction-hud*.png`):

* a `THREAT · <LEVEL>` strip under the mission title with the escalation sentence and, when it is
  running, the reinforcement countdown, live at 1 Hz;
* an `OBJECTIVES  n / m` header;
* the active slot on its own plate, accent left-border, stage number in the tick box, distance chip
  (`84m`), and its authored intel line underneath;
* later slots dimmed to 70 %, finished slots struck through;
* a toast + chirp + `n / m` tally the moment a slot flips (`OBJECTIVE SECURED · 2/4`), and
  `OBJECTIVES COMPLETE — the extraction beacon is live` when the chain is done.

The radio/dialogue card used to be pinned at `top-36`, i.e. a fixed guess at the height of the
objective list. With staging it now lives in the same flow column as the header and objectives
(`DialogueCard`), so a five-objective mission pushes it down instead of hiding the list — the
overlap that used to happen on missions 4 and 6 is gone.

The bottom-centre directive bar already picked a "next step" with its own `find(!done)`; it now
reads the same `active` flag, so the spotlight, the distance chip, the in-world marker and the
directive can never disagree about which step is current.

## 2a. In-world marker for the active step

A third `GuidanceBeacon` (`objectiveBeacon`, mission accent, 0.8 m radius, 7.5 m) sits over the
prop the active slot points at — the same fresnel column, dust and ground pool as the extraction
marker, just short and quiet. It is deliberately narrow in scope:

| active kind | marker |
|---|---|
| `interact` (terminals, cases, diamond, bullion) | yes, nearest unfinished prop |
| `destroy` (jammers, relays, crates) | yes, nearest surviving prop |
| `rescue` | yes, the hostage |
| `boss` / `eliminate` | no — a beacon on a moving person reads as a bug |
| `reach` | no — extraction already owns a beacon |

It hides below 3.2 m (you are already there), above 90 m, and whenever the prop is on another
storey (|Δy| ≥ 6 m), and its intensity falls off with distance. Verified by standing a beacon on a
stand-in prop 22 m in front of the player in the calibration range: `visible true`,
`group.position (0, 0.02, 22)`, HUD chip `22m` (screenshot `mission-direction-beacon.png`).

## 3. Escalation ladder

`threatTargetLevel()` is monotonic, computed every frame from cheap counters:

| level | condition |
|---|---|
| 0 CALM | nothing has happened |
| 1 CONTACT | first contact, or any roster kill |
| 2 SWEEP | ≥34 % of the roster down, or ≥2 alerts |
| 3 LOCKDOWN | ≥60 % down, a wounded boss in the room at ≥34 %, or the boss dead |

Each step raises a toast, and step 2+ schedules a reinforcement wave. Base cadence is 30 s at
SWEEP and 20 s at LOCKDOWN.

## 4. Reinforcement waves

* **Budget** — `round(clamp(roster × 0.35, 2, 8))`, seeded once per mission from the authored
  roster: M1 (11 guards) holds 4, M6 (25) the cap of 8. Waves are 2 at SWEEP, 3 at LOCKDOWN
  (first man of a LOCKDOWN wave is a `heavy` from mission 4 on), never more than the budget.
* **Comms network** — any mission with a `destroy` objective runs its waves 25 % faster while the
  net is up. Destroying the last jammer/relay sets `commsDown`: the queued wave is cancelled, no
  further waves are ever scheduled, and the HUD reads `COMMS NETWORK DOWN · NO REINFORCEMENTS`.
  That turns mission 2's jammers and mission 6's relays into a mechanical decision instead of a
  counter: leave them alive and the compound keeps feeding you squads.
* **Placement** — `findReinforcementPoint()` samples 22 ring points 24–38 m from the player, keeps
  only points on the player's own level (|Δy| ≤ 5 m) with open ground (`pointBlocked()` against the
  level AABBs, 0.6 m pad), and prefers ~30 m. A squad pushes in `mode: "advance"`, facing the
  player.
* **Fairness** — a 3.5 s warning (`REINFORCEMENTS INBOUND · n hostiles closing`) plus a radio line
  fires before the squad exists, the squad never lands closer than ~24 m, and a saturated compound
  (26 live hostiles) defers the wave by 6 s rather than adding more.
* **Bookkeeping** — reinforcement kills still count for the score, but not for `eliminate` progress
  or the halfway line: `coreKills` only tracks the authored roster (`reinforcements` is a
  `Set<Fighter>`), so an authored `eliminate ×N` objective can never complete early off a wave.
  Spawned guards are sequence-checked against `missionSeq` so a squad landing as the mission ends
  cannot leak into the next one.

Measured on the calibration range (real `Game`, `deployReinforcementWave()`):

```
PLACER   found 40/40 · distance 28.5–31.9 m · max |Δy| 0.00 · max sink 0.00 · blocked 0
WAVE     level 3, budget 5 → 3 guards created, budget 5 → 2, waveSize 3 → 0,
         toast "REINFORCEMENTS ON SITE", subtitle "3 hostiles pushing in from the north"
EXHAUST  budget 0 → scheduleReinforcementWave() leaves waveT at 0
COMMS    commsDown → scheduleReinforcementWave() leaves waveT at 0 with budget 6
```

## 5. Briefing chain

The launch screen no longer prints objectives as bullets: each is numbered 1..n with its intel line
underneath, and the HOSTILES tile now reads `11 ARMED` / `UP TO +4 REINFORCEMENTS`, appending
`CUT THE COMMS NET` on missions that carry jammers or relays. The briefing is where the escalation
mechanic gets taught, before the first radio call.

## 6. Intel copy

`MissionDef.hints` — one authored line per objective, mission 1–6. They are the same lines the HUD
shows under the active slot and the briefing shows under each step, so the two can never drift. The
probe asserts every objective in every mission has a hint and that no mission carries an orphan
hint key, plus that `extract` is last, every `destroy ×N` count matches its prop list, and every
`boss` objective has a boss spawn (and no boss spawn exists without one).

## 7. Limits

* **A campaign mission cannot be booted headlessly in this sandbox.** `startMission(1..6)` detaches
  the renderer within seconds on SwiftShader; the same happens on the base commit (`cc56a3c`) in a
  clean worktree, so it is the environment, not this change. Soldier GLB builds also never resolve
  in the headless profile (`Enemy.build()` is still pending after 12 s), which is why the wave test
  above asserts the decision path, placement and bookkeeping rather than a rendered squad.
* Reinforcements arrive **on foot** from the edge of the playable ring, not in a vehicle. Routing a
  van through each compound would need per-mission road/spawn authoring; the mount animation is
  ready for it if that authoring is ever done.
* The ladder never de-escalates. That is deliberate — once a compound is in lockdown it stays in
  lockdown until the mission ends.
* Per-mission *unique* set pieces beyond the comms network (mission 3's floodlights, mission 4's
  fog horn, mission 5's storm) are still colour and audio, not mechanics.
