# NPC presentation kit (2026-11 pass)

Before this pass every non-player character was a **single baked GLB**. The Rocketbox character models
in `public/characters/` carry one uniform, one face, one silhouette; the only procedural gear the rig
added was the player's tactical loadout, and on Rocketbox proportions two pieces of it landed in the
wrong place (the thigh holster floated ~10 cm off the leg as a pair of pale boxes, and the headset ear
cups sat on top of the baked peaked cap like a pair of goggles). A squad of twelve guards therefore
read as one model photocopied twelve times, and a boss read as a slightly taller copy of a grunt.

![before](npc-before.png)

*Before: stock GLB + the player's gear config. Note the pale boxes floating at the hips and the cups on
the cap.*

![after](npc-after.png)

*After: same four characters, same mission dress (GLASS VAULT: obsidian + red), same camera.*

## 1. What shipped

| Piece | Where | What it does |
| --- | --- | --- |
| `npcKit.ts` — `buildNpcKit()` | `src/character/npcKit.ts` | Inexpensive bone-attached kit: plate carrier (front/back panels, cummerbund, shoulder straps, mag bank, admin pouch, radio + whip antenna, back drag handle + faction patch), headwear (`cap`, `beanie`, `boonie`, `helmet`), wraparound shades, earpiece + boom mic, hip armband, kneepads, drop-leg holster, sling bag or daypack, heavy-role shoulder plates. |
| `npcKit.ts` — `npcLook()` | same | Turns a spawn seed into a deterministic wardrobe (see §3). Same seed → same guard, across restarts. |
| `SoldierRig.dressNpc()` / `applyNpcLook()` | `src/character/SoldierRig.ts` | Builds/attaches the kit, applies per-NPC skin-tone and girth variation, exposes `rig.npcLook` for probes. |
| Enemy / Ally / boss / hostage wiring | `src/game/Enemy.ts` (`Enemy.build`, `RescueNPC.build`) | Seeds from spawn position + mission id, role mapping (grunt / sniper / heavy / boss / neutral), passes the mission tint and gear colour. |
| Weapon hardware finish | `src/character/rifle.ts` (`tintWeapon`) | `WeaponHardware` used to stay chrome no matter the finish, which is why NPC rifles read as plastic toys; it now follows the finish palette (`hardware` per finish). |
| M3 weapon finish | `src/game/story.ts` | DEAD DROP carried the `arctic` (near-white) finish on both grunts and boss — a bright white rifle on a night op. Now `obsidian`; the boss keeps his accent through the NVG and kit trim. |
| Rocketbox gear fix | `SoldierRig.buildEquipment` / `setAppearance` | The Rocketbox path no longer draws the player's holster or headset cups (the kit supplies both, sized to the model). |

![squad](npc-squad.png)

*Real `Enemy.build` output for DEAD DROP: three syndicate guards on the construction-worker model, each
with a different build, carrier and kneepad set, all carrying the mission's cyan accent.*

## 2. Fit: measured, not guessed

The kit is authored in **metres in a world-aligned frame** (+Y up, +Z forward, character's right = −X),
the same convention `equipment.ts` uses, so a single template drops onto every Rocketbox skeleton. The
numbers come from raycasts against the shipped GLBs at bind pose:

| Measure | Value | Used for |
| --- | --- | --- |
| chest front / back plane | z = +0.16 / −0.14 | carrier panels (`front = 0.162`, `back = −0.152`) |
| shoulder span | ±0.21 at y = 1.40 | shoulder straps at x = ±0.074 |
| spine / head bone height | 1.31 / 1.58 | torso and head group origins |
| face plane | z = +0.14 | shades at z = 0.146 |
| head top | +0.21 above the head bone | crown heights (`headTop − 0.055` …) |
| hip / knee / ankle | 0.84 / 0.45 / 0.10 | leg gear anchoring |

Leg pieces are **anchored to joints at attach time**, not to absolute offsets: kneepads mount on the
knee bone offset 6.2 cm along the body-forward axis, and the drop-leg holster is placed 34 % of the way
from hip to knee, 8.8 cm outboard. That matters because the Rocketbox bind pose is a mid-stride stance —
an absolute `y = −0.4` offset puts the pad at the ankle on one leg and on the shin on the other.

Two bugs found this way and fixed before shipping:

* every panel was authored ~2 cm inside the chest, so the carrier existed but was swallowed by the
  body (nothing visible in the first three render iterations);
* the first leg implementation reused the equipment module's flipped leg frame, which pointed the
  pads sideways into empty space.

## 3. Identity variation

`npcLook()` hashes `(seed, salt)` with a splitmix-style integer hash, so the wardrobe is stable and
cheap (no allocation, no RNG state).

| Trait | Range / options | Notes |
| --- | --- | --- |
| height | 0.965 – 1.04 × | stacks with the existing `setHeightScale` |
| girth | 0.95 – 1.07 × on X/Z only | applied once, re-entrant (`npcBuildApplied`) |
| skin | 0.90 – 1.06 brightness, ±5 % warm/cool | multiplies the head albedo, cancelled on re-dress |
| headwear | none / cap / beanie / boonie | only on models with a bare head — military, police, security, construction, firefighter and delivery ship baked helmet/cap/hard-hat geometry |
| shades | 40 % grunts, 100 % snipers, 10 % heavies | added over bare faces |
| carrier | none / light / heavy | uniformed factions always get one; plain-clothes enforcers 62 % |
| pack | none / sling / daypack | daypack only on uniformed |
| armband | 72 % | mission accent colour — the fastest read on "which faction is this" |
| kneepads | 60 % of uniformed | plus holster whenever a carrier is worn |
| role overrides | heavy: plates + heavy carrier + 1.07 girth; sniper: boonie + shades + slimmer; boss: light carrier, taller, no armband; neutral (hostage): no carrier, no markings | |

## 4. Cost

| Kit | meshes | materials |
| --- | --- | --- |
| grunt, light carrier | 33 | 8 (shared across the whole kit) |
| heavy (daypack + pads + plates) | 47 | 8 |
| plain-clothes guard (cap + shades + sling) | 40 | 8 |
| sniper | 42 | 8 |
| boss | 38 | 8 |

Worst case in a mission is ~15 NPCs × 45 ≈ 680 small meshes on top of a level that already draws
thousands; there is no new texture, no new draw-call state (all kit meshes share the 8 instance
materials), and geometry is disposed with the rig (`SoldierRig.dispose` walks the root, and the kit
groups live under bones).

## 5. Verification

* `test/npc-kit-probe.html` + `/tmp/npckittest.cjs` — **24 checks / 0 failures**: determinism, variation
  spread, role rules, baked-headwear suppression, mesh budget, live attachment on a `SoldierRig`,
  re-dress stability (no scale creep), height sanity, `Enemy`/`Ally`/hostage/boss wiring through
  `Enemy.build`, and "same seed → same wardrobe" on two independent rigs.
* `test/npc-enemy-probe.html` (`/tmp/enemyprobe.cjs`) — builds real `Enemy` instances for a mission and
  asserts the rig comes back Rocketbox with an `npcLook`; also the source of the squad figure.
* Existing regressions: `cpprobe` 33/0, `dirprobe` 65/0, `hazprobe` 489/0, `holdprobe` 48/0,
  `holdtest` 20/0, `bootcheck` no errors, `npx tsc --noEmit` clean, `npx vite build` clean.
* Visual passes: `test/npc-studio.html` (row, turn-around, rear, bind-pose fit) across
  military/police/security/business/civilian/construction/delivery/sports/firefighter × missions 3/4/6.

![boss](npc-boss.png)

*BLACK LEDGER boss: suit, coyote carrier sized to the model, shades, gold accent on the pouches.*

## 6. Known limits

1. **Pedestrians are not covered.** The open-world crowd (`src/game/city/PedestrianSystem.ts`) clones
   GLBs directly rather than going through `SoldierRig`, and there are dozens of them — per-ped kits
   would add thousands of meshes. They keep their district-based role mix and height variation only.
2. **No LOD.** The kit is built at full detail for every NPC; a distance-based swap (carrier only near,
   trim only far) is the obvious next optimisation.
3. **Kit does not follow a fat suit.** Girth variation scales the carrier by 50 % of the body's X/Z
   delta, so an extreme build can still show a millimetre of clipping at the armpit.
4. **The boss has no coat.** A long-coat silhouette was built and cut: with the carrier on it read as an
   apron in every camera angle tested.
5. **Bind-pose assumption.** Authored metres assume the Rocketbox skeleton; the player's Mixamo
   `soldier.glb` and the CC0 fighters are untouched by design.
