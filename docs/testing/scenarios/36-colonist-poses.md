# Scenario 36: Colonist poses

**Status:** ready  
**Last verified:** 2026-12-19 (steps 1 to 8; step 4's arm was hidden under a tree's canopy)

A colonist is drawn doing what he is doing: he walks with a stride, swings an arm while he works,
and lies down with his eyes closed to sleep. Spec:
[creature-motion.md](../../technical/vector-graphics/creature-motion.md).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Bob's id
is in `/api/state?what=colonists`. Zoom in on him for each look:
`/api/control?action=camera&anchor=entity:<id>&zoom=14`, then `/api/ui/screenshot`.

Steps 1 and 2 are the asset manager (`asset-manager --background`, port 8070).

---

## Steps

1. Asset manager: search `Human`, pick `Human_down`. The preview has a row of clips: walk, work, sleep. The colonist's outline is thin and smooth, and his face has brows, eyes with a glint, a nose, a mouth, and ears.
2. Pick each clip, on `Human_down`, `Human_left` and `Human_up`. Walk lifts the feet (down, up) or strides (left); work swings one arm; sleep lies him on his side of the screen with his eyes shut. No part comes away from the body.
3. Game: Bob walks to a berry bush at the start. While `movement.active` is true he strides, in the facing he walks.
4. When `action` is `harvest` and `nav.taskState` is `Arrived`, one arm swings at the bush. Two screenshots a quarter second apart differ at the arm.
5. `/api/dev/need?colonist=<id>&need=energy&value=3`. Within a few seconds `action` is `human/sleep`. He lies on the ground, face up, eyes closed.
6. `/api/dev/select?colonist=<id>`. The yellow outline lies with him, around the body as drawn, not standing upright over it.
7. Set energy to 100, run `/api/dev/time?speed=3` until he wakes, then `speed=1`. He stands again.
8. `/api/dev/spawn?def=StrawBed&at=<x>,<y>` on open ground, teleport him beside its front edge, set energy to 3. He lies on the mattress with his head on the pillow, eyes closed. A click on his body in the bed selects him (his roster card lights and his head is outlined); a click on the ground in front of the bed, where he stood, does not. He lies along the middle of the mattress top, not toward its front edge. With the bed spawned at `turn=90` he lies along it, turned with it, drawn over the bed and not hidden under it.
