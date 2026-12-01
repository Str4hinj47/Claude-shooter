# Mid-mission checkpoints — dying costs seconds, not the mission

Probe: `test/mission-checkpoint-probe.html` (33 pure-function checks, no WebGL).
Figures: `mission-checkpoint-hud.png` (the resume point in the HUD), `mission-checkpoint-kia.png`
(the K.I.A. panel).

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/cpprobe.cjs    # the maths
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/cptest.cjs     # the live respawn path
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/cpshot.cjs     # HUD + K.I.A. figures
```

Code: `src/game/missionCheckpoint.ts` (types, forward-only guard, HUD copy, grace), `Game.ts`
(`captureCheckpoint`, `canRetryFromCheckpoint`, `retryFromCheckpoint`, grace in `damage()`),
`GameHud.tsx` (resume line), `PauseAndEndOverlays.tsx` (K.I.A. action).

## 1. The problem

Death was all-or-nothing. `damage()` called `onMissionEnd(mission, false, reward)`, the K.I.A. panel
offered exactly one way back in — *Retry mission* — and `respawn()` re-entered `startMission()`,
which **rebuilds the level, respawns all 25 Praetorians, replays the deployment cinematic and the
phone briefing**. In mission 6 that meant losing a fifteen-minute infiltration to one DMR round from
a watchtower, twice, before the mission was realistically winnable.

## 2. What a checkpoint is (and is not)

The checkpoint is **not** a world snapshot. Nothing is rewound:

* guards already dropped stay dead — bodies, positions, alerted state and all;
* props already wrecked stay wrecked, and a burned jammer net stays down, so the reinforcement
  waves it silenced stay silenced;
* objectives already secured stay secured;
* the mission clock, kill count and reward ledger keep running.

What is stored is four numbers and a label: where the operative stood, which way they faced, when,
and which slot created it. `MissionCheckpoint` is exactly that — there is no state to get out of
sync, and no rebuild.

| event | checkpoint |
|---|---|
| mission reaches `ready` | `Checkpoint · insertion` at the spawn point |
| a compound contract goes `travel → infiltrate` | `Checkpoint · compound entry` (replaces insertion) |
| an objective is secured | `Checkpoint · 2/4 Scrub the corporate mainframe` at the operative's feet |
| extraction is secured | **never** — the mission is over |

Checkpoints are **forward-only** (`shouldReplaceCheckpoint`): clearing a later slot before an
earlier one cannot teleport the respawn backwards, and re-securing the slot that made the checkpoint
does not re-capture it.

## 3. The respawn is in place

`retryFromCheckpoint()` never touches `startMission()`, `missionSeq`, or the mission's entity lists:

```
step out of whatever we died in   mount anim cleared, vehicles/aircraft/boat exited
clear transient combat state      ballistics, frags, mortar strikes + rings, deck smoke, flash, shake
clear comms/UI state              dialogue queue + audio, cinematic, holster, crouch, map, wheel
full kit                          stats reloaded, health/armour/stamina to max, wounds + bleed zeroed
stand back up                     rig.respawn() on the checkpoint ground height, yaw restored
2 s grace                         damage ignored, enough to break contact, not to fight from
phase = ready, pointer re-locked, CHECKPOINT toast
```

Measured on a real level (range geometry, campaign def so the practice exclusions do not apply):

```
capture   insertion → (6, 0, -9) yaw 90° → "Checkpoint · 1/3 Steal offshore ledger briefcases"
guard     re-capture at slot 0 after slot 1 → rejected, position unchanged (regressionGuard false)
death     phase dead, rig dead, checkpoint label intact
retry     accepted · phase ready · rig alive · health 105/105 · armour 100/100
          pos (6, 0, -9) · yaw 90° · grace 2.00 s · missionSeq unchanged · enemies unchanged · mag 15
grace     50 damage incoming → health 105 → 105
expiry    grace over, 20 damage → 99.1 (damage lands again)
second    die + retry again → same spot, same mission
extract   shouldReplaceCheckpoint(..., isExtract) → false
```

`missionSeq` and the enemy count being unchanged is the whole point: the compound is *the same
compound*, one second older, with the operative standing where the last objective fell.

## 4. Presentation

* HUD: a dim `◇ CHECKPOINT · 1/4 STEAL THE BLOOD STAR DIAMOND` line under the objective chain, so
  the resume point is never a surprise.
* K.I.A. panel: the checkpoint is shown as a cyan chip and the primary action becomes **Retry from
  checkpoint**; **Restart mission** stays beside it for anyone who wants a clean run (it still does
  the full `startMission` rebuild). With no checkpoint (practice range, corrupted state) the panel
  falls back to the old single "Retry mission".
* On resume: `CHECKPOINT` toast with the label for 2.8 s, plus the grace window.

## 5. Known limits

* The world is not rewound, so a player who dies *after* burning every reinforcement budget respawns
  into a compound that has no budget left to send more — that is intentional (the checkpoint is
  progress, not a reset), but it does mean repeated deaths make a compound progressively emptier.
* Enemies keep the positions and alert states they had at the moment of death. A guard camped on
  the terminal you respawn at can be waiting; the 2 s grace is the counter, and it is short by
  design.
* Free roam and the practice range keep their existing in-place auto-respawn (`practiceRespawnT`);
  checkpoints only apply to authored missions and compound contracts.
* Restarting *from* a checkpoint after a kill still shows the K.I.A. panel first — there is no
  instant self-revive hotkey, because the panel is where the salvage payout is reported.
