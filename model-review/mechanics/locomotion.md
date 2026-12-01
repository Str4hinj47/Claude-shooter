# Locomotion & response pass

Everything below is measured with `test/loco-probe.html` (physics only, no render) and
`test/turn-probe.html` (five rigs frozen at successive moments of the same turn — screenshot in
`turn_sequence.png`). Both drive a real `SoldierRig`, not a mock.

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/locoprobe.cjs /tmp/loco.png
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/turnprobe.cjs /tmp/turn.png
```

## 1. Turn, don't drift

The complaint: swinging the camera while running made the character keep his heading and slide
sideways. Three things caused it, all now fixed.

| Cause | Fix |
|---|---|
| Velocity was damped straight at the camera-relative input vector, so a camera swing rotated the velocity within one frame while the body still had to catch up. | The velocity heading is now swung toward the request at a capped rate (9.0 rad/s walking, 6.0 rad/s sprinting) — a walk pivots tight, a sprint carves a ~2 m arc. |
| The body chased the *stick* direction, not the direction he was actually travelling, so mid-turn he moonwalked. | Body yaw targets the travel direction while free-running, with a fast pivot rate (28 walking, 24 sprinting) that beats the velocity swing. Aiming/ADS still strafes. |
| Full pace through a hard turn read as orbiting. | Hard turns scrub speed (up to −45 % at 126°+), and the body leans into the arc through the existing `turnLeanS` bank. |

Measured, sprinting at 7.6 m/s then a 90° camera snap with W held:

```
slip body<->travel, worst during the snap   11.6°   (was ~90° for ~0.2 s)
slip held during a 92°/s camera pan          3.1°
speed through the snap                       7.6 → 7.6 m/s (no stall)
180° reversal while sprinting                completes in 0.52 s, dips to 4.3 m/s
```

## 2. Push-off has weight, stopping does not

Free-run acceleration and braking are now separate rates (9.0 rad/s-sprint / 12.5 walk up,
21 down) instead of one 24. Standing start to 90 % of run speed is 0.267 s; releasing the stick
still plants him immediately. Aiming and NPC locomotion keep the old snappy rate.

## 3. Jump forgiveness

| Mechanic | Behaviour |
|---|---|
| Coyote time | 120 ms after the ground drops away a jump still fires (`coyoteVy 5.95` measured 1 frame after stepping off). |
| Jump buffer | A press up to 160 ms before touchdown is remembered and fires on the frame the feet land (`bufferedJump: true`). |

These matter more than they sound: the levels are full of kerbs, parapets and fence lines, and
the air-vault (`tryVaultObstacle`) only engages while airborne — a dropped input used to mean a
failed hop over a wall.

## 4. Hard landings cost momentum

Impact above 6.6 m/s now sets a short recovery (60–360 ms, scaled by impact): sprint stays locked
out, speed is cut to 45 %, the knees stay folded through the existing `sLand` spring, and the
camera takes a small trauma hit so the weight is felt, not just heard. Measured drop from 4 m:
1.79 m/s at 150 ms after touchdown, back to 7.54 m/s once recovered.

## 5. On-foot camera

* **Turn sway** — while the body pivots, the camera trails 1–2° behind (capped at ±1.8°), so the
  turn is visible in frame instead of the world sliding under a locked lens. Suppressed while aiming.
* **Speed pull-back** — the rig eases out 0.34 m and 0.05 m of shoulder as he tops out, which sells
  travel without leaning on FOV alone (the sprint FOV kick is unchanged).
* **Footstep bob** — 2 cm of vertical bob at twice the stride rate, phase-locked to `rig.stridePhase`,
  scaled by speed. Enough to give weight; far below anything that reads as motion sickness.

## Verified

`npx tsc --noEmit` clean · `npx vite build` ✓ · launcher boots with no console errors · goals:
no sideways slide at any camera speed, standing starts that take a beat, jumps that never eat an
input.
