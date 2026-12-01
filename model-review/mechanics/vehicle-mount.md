# Getting in and out of cars

Probe: `test/vehicle-probe.html` — loads the real Mercedes and the real police cruiser, runs the
actual mount animation at 60 Hz and renders the beats. Image in this folder: `vehicle-mount.png`.

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/vehprobe.cjs /tmp/vehicle.png
```

Code: `src/character/VehicleMotion.ts` (poses + sequence), `src/game/vehicles/vehicleSeats.ts`
(where the seat, wheel, floor pan and door are on a given car), then four callers —
`Game.ts` (player), `WantedSystem.ts` (police crews), `PedestrianSystem.ts` (carjack victims) and
`ContractSurveillance.ts` (the surveillance target).

## 1. The problem

Every vehicle transition used to be a cut. Pressing `F` beside a car set `activeVehicle` and hid the
body in the same frame; the cruiser crews teleported out of the car two metres to either side the
moment the player got within 30 m; a carjacked driver blinked onto the pavement. The door had a
0.28 s pulse animation, but nothing ever went through it.

## 2. There is no mocap, so the pose is solved, not played

None of the characters in this project play arbitrary GLB clips — the player is a procedurally
posed `SoldierRig`, and the police, pedestrians and mission actors are lightweight GLTF clones with
an idle/walk/run mixer. So a "getting in" clip was not an option, and baking a new one would only
have worked for one body.

Instead the motion is defined as **world-space joint targets**, and two-bone IK does the rest:

| target | where it comes from |
| --- | --- |
| hips | the seat point (door node → 0.47 m inboard, `0.365 × car height` up) |
| feet | the floor pan, 0.56 m ahead of the hips |
| hands | the wheel rim, `hip + 0.55 m` forward and `+ 0.27 m` up |
| standing body | the pavement 0.62 m outside the door skin |

`applyMountPose(bones, frame)` walks the body in from wherever it currently is — every target is
lerped from the *current* joint position by `frame.weight`, so a weight ramp is a blend, not a
snap. That is why the same call serves the enter, the exit and the seated driving pose, and why it
works unchanged on a 1.75 m soldier, a 1.82 m officer and a 1.6 m pedestrian.

## 3. The beats

`MountAnimation` samples a piecewise timeline of `(root position, hip, feet, hands, torso pitch,
weight)` and drives the door from the same clock (`doorAmountFor`).

**Getting in — 1.28 s**

| u | beat | what the body does |
| --- | --- | --- |
| 0.00–0.22 | hand on the handle | stands at the door, shoulders turned 0.5 rad in, right hand on the latch, door swings to 62° |
| 0.22–0.52 | knee up on the sill | root slides in, right foot leads onto the floor pan, hips stay up |
| 0.52–1.00 | duck and settle | torso pitches 0.34 rad, head drops under the roofline, both feet down, both hands to the wheel, door shuts behind him |

If the player pressed `F` from up to 4.8 m away, there is a walk-up phase first (`updateVehicleMount`):
the body walks/jogs to the door with normal locomotion, then the timeline starts. Nothing is ever
teleported.

**Getting out — 1.05 s** — the beats run backwards: door opens (u 0–0.09), hands leave the wheel
for the door frame, legs swing out with the hips still over the seat (u 0.20–0.55), then he pushes
up and the door shuts as he plants his feet.

## 4. Sitting at the wheel while driving

The player is no longer hidden in the car. `posePlayerSeated` rebuilds the seat anchors from the
live car transform every frame and poses the body at the wheel, and the wheel grip points **slide
round with the steering** (`sampleSeated(…, steer)`), so the shoulders follow a turn. The rifle is
hidden for the whole transition and comes back when he stands up.

Same code for the other cars on the street:

- **cruiser crews** — every cruiser spawns with a driver and a passenger seated in it. When it
  closes to 30 m the car is held still, both bodies play the exit (the passenger waits 0.38 s and
  leaves through the same door), and each `spawnOfficerAt` fires only when that body has actually
  stepped onto the pavement. Before this, two officers appeared out of nowhere next to the car.
- **carjack victims** — the ejected driver now starts in the driver's seat and climbs out before
  he bolts, instead of being spawned beside the car.
- **surveillance target** — climbs into his own car at the stop, is visible at the wheel while the
  route plays (he used to be hidden), and gets out at the park spot.

## 5. A real bug this fixed

The wrapper puts the driver's door at **−X** (that is where `door_fl` and `modelRoot.userData.driverDoor`
both live after the 180° model flip). The old exit maths put the body at `+left` — the **passenger**
side — so for as long as the game has had cars, the player has been stepping out of the door that
was not opening. `exitVehicle()` now returns `exitPointFor()`, on the same side as the animated door.

## 6. Measurements

Taken by the probe from the real GLBs (`mercedes.glb`, `police_cruiser.glb` × ModelLibrary's 1.14
scale):

| | Mercedes (2.11 × 1.48 × 5.25) | Cruiser (2.03 × 1.40 × 4.28) |
| --- | --- | --- |
| driver seat, car space | x −0.41, z 0.28 | x −0.40, z 0.26 |
| hip height while seated | 0.54 m | 0.51 m |
| hip height standing | 0.97 m | 0.95 m |
| wheel grip above hip | +0.27 m | +0.25 m |
| standing point outside the door | −1.50 m | −1.44 m |
| door hinge at full open | 62.0° | 62.0° |

Sequence checks from the same run: entry lasts 1.28 s (77 frames at 60 Hz), the hips never rise
above standing height (peak 0.97 m, seat 0.54 m), the door is fully open for 55 of those frames and
shut at u = 1, and the mid-entry frame (u 0.42) has the body at 88 % of the pose with the hips at
0.70 m — halfway between standing and the seat, which is exactly the "one knee on the sill" beat.

## 7. Known limits

- Aircraft and boats still use their own instant enter/exit; only cars and cruisers are animated.
- `setDoorsOpen` drives one hinge: the driver's door. A passenger therefore leaves through the
  driver's door, which is also what a stopped police crew does in practice.
- The Mercedes interior is a set of "photo texture" cards; with the door open you can see the card
  from behind (the pale saw-tooth panel in panels 02/03/04/06). It is a model detail predating this
  work, not a pose problem.
- Cruiser crew bodies are skinned clones driven by the same pose solver, not full rigs: they cast
  shadows and sit correctly, but have no weapon in hand and no head-look behaviour while seated.
