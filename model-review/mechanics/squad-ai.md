# Squad AI — cover, fire and movement, morale, frags

Probe: `test/npc-probe.html` (runs a three-man advance twice — legacy brain and new brain — on
identical seeded geometry, then a camper scenario, then draws the map and job timeline).
Image in this folder: `squad-ai.png`.

```
LD_LIBRARY_PATH=/tmp/al2023/lib:/tmp/swift node /tmp/npcprobe.cjs /tmp/squad.png
```

Everything lives in `src/game/Enemy.ts` (`Fighter`) apart from the grenade physics, which is
`src/game/combat/Grenades.ts`; `Game.ts` supplies the field, the blast damage and the HUD warning.
The ally (`Ally`) and bosses are excluded from the retreat rules.

## 1. They look for cover now

Every attacking guard other than a perched sniper can run a cover search (`findCover`). It queries
the level's spatial AABB grid within 15 m and, for each box tall enough to hide a man (1.05–9 m):

1. pick the face of the box that points at the player,
2. stand 0.62 m behind that face, so the wall is between him and the player,
3. throw away the spot unless a chest-height ray from the player's eye is **blocked** — i.e. it is
   real cover,
4. throw it away again unless at least one of the two shoulders has a **clear** ray back to the
   player — cover he can shoot from, not just hide behind,
5. score it by travel distance, how close the range is to the range he wants to fight at, whether
   it also hides his head when crouched, and a −15 penalty if a squadmate already owns that spot.

Which shoulder clears is stored (`coverPeekSign`), so he peeks the right way round the wall.

The spot is dropped again when the player can see into it, when the player closes inside 4.5 m, when
he has strayed more than 17 m from it, or when it has served its purpose (see bounding, below).

## 2. Peeking is how they shoot from it

Behind cover he crouches and waits; every 1.1–2.4 s he leans out along the wall face for 0.65–1.05 s
with the burst timer primed to 0.2 s ("lean out ready to shoot, not to look around"). If the lean
has not yet produced a sight picture he keeps leaning up to 1.9 s, then snaps back and tries the
other shoulder next time. Firing is gated on real line of sight from his eye, so he never sprays
into his own wall.

Peeks are cheap — the probe records 581 of them across three men in 26 s.

## 3. Squads take jobs instead of stacking

Every 5.5–7.7 s (jittered per man) each attacker sorts every alerted squadmate within 34 m by
distance to the player: **nearest pins**, the rest alternate **flank** and **assault**.

* **Pin** — takes cover, holds it, and keeps firing the last known position whenever he leans out,
  even with no sight of the player. Rounds cracking into the player's cover are the point.
* **Flank** — steers to a shoulder point ±66° around the player at 12–16 m, refreshed every
  3.6–5.4 s, instead of joining the pinner's line of fire.
* **Assault** — closes to his preferred range as before.

Jobs stick: a change has to be confirmed by two consecutive evaluations, and a lone enemy always
fights (never pins an empty room). Bosses stay assault; snipers pin from the perch.

## 4. Bounding, not camping

Holding an angle is a bound in a movement plan, not a lifestyle. After 5.5–9.5 s in cover a healthy
man leaves it and pushes for 3.5–5.5 s before looking for the next hole. Without this the squad
simply disappeared into walls and the firefight went quiet.

## 5. Morale

`morale = clamp(hp/maxHp · 1.25 − suppression · 0.3, 0.12, 1)` feeds the shot cone: a hurt, rattled
man is up to 40% wider on the trigger (`onShoot`), on top of the existing suppression cone.

Below 22% hp a non-boss man is **broken**: he stops pushing, prefers cover *further* from the player
(+0.55 × range in the cover score), gives up his hole after 2.5 s for one further back, sprints
away rather than at you, and radios `under_fire` the first time it happens. The probe's wounded man
(hp 15) spends the rest of the fight tucked behind a wall at 14 m instead of walking into the
player's arc.

## 6. Cover fire actually suppresses

The pinner's rounds used to vanish into the wall with no effect on the player. Now any enemy round
whose impact lands within 3.6 m of the player's chest raises suppression — the same near-miss path
a whizzing round uses (screen shake, sway, flinch). Pinning fire is now a real mechanic: it keeps
the player's own aim unsteady while the flanker closes.

## 7. Frags, for the player who will not move

A pinner who cannot finish the job now has a frag (`src/game/combat/Grenades.ts`, wired through the
new `host.throwGrenade`). The rule is deliberately narrow, so it is a punctuation mark rather than
a rain of explosives:

* only a **pin**-role man, a **heavy**, or a boss carries one (heavies and bosses carry two, snipers
  none);
* the player has to have **sat inside a 3.5 m circle for 5 s** and be out of the thrower's sight at
  7–30 m — i.e. he is camping an angle nobody can shoot into;
* 9–13 s cooldown afterwards, and the throw goes on the squad radio (`under_fire`).

The grenade is real physics, not a scripted explosion: `throwAt` solves a ballistic arc for the
target point (with ~1.8 m of scatter), the body falls under 9.81 m/s², bounces off whatever ground
height is under it with 0.34 restitution and 0.66 friction, and the 2.35 s fuse runs from the
throw. Blast radius 6.2 m, 92 damage at the centre falling off as `(1 − d/r)^1.35` — through the
normal `damage(..., "blast")` path, so armour, wounds and the blast damage type all apply — plus a
suppression spike and a Jolt impulse on nearby debris.

The HUD shows `GRENADE INCOMING · 8m` with a bearing pip while one is live, turning red and pulsing
inside 6.5 m: you get roughly two seconds to leave. That is the whole point — cover stops being a
place to live.

Measured (camper scenario, player crouched out of sight behind his wall for 14 s):

```
legacy  0 frags thrown, never flushed out
now     1 frag, thrown at t=5.0 s, detonated 3.2 m from him (well inside the 6.2 m lethal radius)
```

## 8. Steadiness

A man who has stopped to plant his feet is 16% tighter than one at a run, and one running is 18%
wider. Combined with the peek cadence this rewards the AI for shooting from a braced position, and
means the player can read a sprinting enemy as the less dangerous one.

## 9. Measured

Three seeded 26 s trials per brain, same arena, same RNG stream, three attackers advancing on a
player entrenched behind a wall who fires a burst every 2.4 s (`squad-ai.png`):

| | legacy | now |
|---|---|---|
| in the player's line of fire | 84% of the time | **58%** |
| tucked behind cover | 0% | **30%** |
| crouched | 12% | 23% |
| covered peeks | 0 | 581 |
| rounds fired | 95 | 83 |
| hits taken by the player | 36 | **19** |
| mean engagement range | 14.0 m | 17.0 m |
| frags thrown at a camping player | 0 | 1 (t = 5.0 s) |

The squad gives up a little volume of fire and half of its hits, in exchange for spending a third of
the fight behind cover. Fights get longer and less lethal: the player has to move and flank rather
than out-DPS a firing line, and a wounded enemy is a problem he can leave behind rather than one
that keeps walking at him.

Job timeline from the same run (bottom half of the figure): one man pins for the whole fight, one
works the flank, one assaults — and the two healthy men keep bounding between cover while the
wounded one stays put.

## 10. What you see in play

* Guards break off the advance, run to a wall, drop behind it, and lean out in bursts rather than
  standing in the open trading shots.
* A squad splits up: one man keeps your head down from cover, another appears on your flank.
* Rounds start cracking into the wall next to your head and your aim goes to pieces — that is the
  pinner doing his job.
* Shoot a man down to a fifth of his health and he stops coming, hides, and calls for help.
* Camp the same corner and someone lobs a frag over the wall with a shout — `GRENADE INCOMING`, move.
