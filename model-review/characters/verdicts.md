# Character realism sweep — third asset class

Evidence: per-archetype captures staged with `--stage-npcs <kind>[:variant]`, camera 3.3 m from the
subject at eye height on Westgate Central Boulevard (`-104,7.84,-95 -> -104,7.24,-101`).
Captures live in this folder; the harness is committed (see below).

## Headline finding: 6 of 9 archetypes were not rendering at all

`WorldRenderer::buildSkinnedWithVariants` built the skinned mesh from `variants[0]`. But main.cpp
runs `stripRedundantVariantGeom()` over every recolour variant, which clears `vertices` and
`indices` to save memory — so the mesh had submeshes with **zero geometry** and every archetype
that owns variants drew nothing:

`Business`, `Civilian`, `Construction`, `Sports`, `Delivery`, `Firefighter` — invisible.
`Police`, `Security`, `Military` — no variants, so they were the only pedestrians in the city.

That is why every earlier capture reported `chars=0` or showed only lone figures: the crowd was
missing, not thin. Fixed by taking geometry from the base model and appending variants 1..n as
texture bind groups (variant 0 already supplies the base textures), which keeps `variantIdx N`
pointing at variant N.

## Per-archetype verdicts (after the fix)

| # | Archetype | Verdict | Notes |
|---|-----------|---------|-------|
| 0 | Civilian | Realistic | Dark jacket, jeans, believable palette spread across 6 variants. |
| 1 | Police | Realistic | Navy uniform, peaked cap, badge, duty belt reads correctly. |
| 2 | Security | Realistic | Black suit, tie, cap, chest badge. |
| 3 | Military | Realistic-ish | ACU camo, helmet, vest straps, gloves. Camo pattern is coarse for the poly count but reads. |
| 4 | Construction | Realistic | Hi-vis yellow hard hat, plaid shirt, tool belt. |
| 5 | Sports | Realistic-ish | Shirtless jogger with shorts — correct for the beach/jog archetype, but only one look. |
| 6 | Delivery | Realistic | Red plaid flannel, jeans. |
| 7 | Firefighter | Realistic | Yellow helmet, navy turnout coat with reflective banding. |
| 8 | Business | Realistic | Dark jacket, maroon shirt — this is the protagonist model, so it should stay the best-dressed one. |

## Remaining in-engine gaps (same across all archetypes)

- **Hands are mittens.** No fingers, and the idle pose hides them (hands clasped at the belt), which
  is why it reads acceptably on the street but not in a close-up.
- **Faces are flat texture masks** with no geometric nose/brow, so at 1 m they look waxy. Fine at
  5 m+, which is the distance NPCs are normally seen.
- **Footwear is a slab.** No sole/heel split, no laces.
- **Skirt/cloth has no secondary motion**; the coat hems and flannel tails are rigid.
- No LOD: one mesh per archetype regardless of distance, and no facial animation.

None of these are fixable without better source models (rigged hands with fingers, sculpted heads).
The 9 archetypes as they stand are mid-tier game characters — a large step above the previous
state, where two thirds of them did not exist on screen.

## Review harness (committed)

- `--stage-npcs "civilian:0,police:0,..."` stages idle NPCs on a line in front of the `--cam`
  position, facing the camera, flags them `reviewStaged` so the 168 m cull does not drop them, and
  re-stages every frame because session start rebuilds the NPC list.
- `WESTGATE_CHAR_STATS=1` prints model-load results per archetype.
- Capture helper must **not** delete `build/assets/characters` (the old helper did, which is why
  every earlier character shot came out empty even after the assets existed).
