# SoldierRig – drop-in animated soldier for a shooter

`SoldierRig.ts` loads `assets/soldier.glb` (Mixamo-rigged, 49 joints, 3 mocap clips: Idle / Walk / Run)
and layers a full procedural animation system on top:

| Layer | What it does |
| --- | --- |
| Locomotion | Idle/Walk/Run blended by speed. Stride length + phase of each clip are *measured at load* (foot contact velocity) so feet never skate, and walk/run cycles stay phase-locked. Backwards + strafing via leg-yaw + spine counter-twist. |
| Aim | Spine chain + head follow camera pitch/yaw, lean (Q/E), chest "bladed" for the shouldered rifle. |
| Arms | Analytic two-bone IK to the weapon grip points, wrist-twist redistribution onto the forearm, per-finger grip curl. |
| Weapon | Low-ready / aimed / sprint poses blended, spring-driven recoil + sway. |
| Reload | Keyframed left-hand sequence: mag out → drop (physics) → pouch → insert → charging handle. |
| Legs | Crouch, landing absorption and jump-tuck through leg IK with planted ankles. |
| Reactions | Directional hit flinch (springs), death falls (back / front) with knee buckle, arm flop, head loll, weapon drop. |

## Usage

```ts
const rig = await SoldierRig.load(scene);
rig.events = { onShot, onFootstep, onReloadEvent, ... };

// every frame
rig.input.move.set(x, 0, z);   // world-space direction (0..1)
rig.input.sprint = shift; rig.input.crouch = ctrl; rig.input.ads = rmb; rig.input.lean = -1..1;
rig.aimYaw = camYaw; rig.aimPitch = camPitch; rig.aimPoint.copy(rayHitPoint);
rig.update(dt);
if (mouseDown) rig.fire();

rig.jump(); rig.reload(); rig.hit(angle); rig.die('back' | 'front'); rig.respawn();
```

## NPC presentation kit

Non-player characters (enemies, allies, bosses, hostages) are Rocketbox GLBs loaded through the same
rig, each shipping a single baked uniform. `npcKit.ts` dresses them:

```ts
// Enemy.build / RescueNPC.build do this for you
rig.dressNpc({ seed, model: characterUrl(id), role: "grunt" | "sniper" | "heavy" | "boss" | "ally" | "neutral", tint, gearColor });
rig.npcLook;   // the wardrobe that was applied (probes read this)
```

* `npcLook()` — deterministic wardrobe from the seed: height, girth, skin tone, headwear, shades,
  carrier tier, pack, armband, kneepads. Pure function, so the same guard always looks the same.
* `buildNpcKit()` — metre-authored, world-aligned bone attachments: plate carrier, cap/beanie/boonie/
  helmet, shades, earpiece, armband, kneepads, drop-leg holster, sling/daypack, heavy shoulder plates.
  Leg pieces are anchored to the knee / hip→knee axis at attach time, so they stay on the limb even
  though the Rocketbox bind pose is a mid-stride stance.
* Models with baked headwear (military/police/security/construction/firefighter/delivery) never get an
  extra hat. Open-world pedestrians do **not** use this path (they clone GLBs directly).
* Cost: 33–47 meshes per NPC, 8 materials shared across the kit, no new textures.
