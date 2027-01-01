# Scenario 41: Enclosed room shade

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo): steps 1 to 11 by dev verbs, the rooms from `what=rooms` and the ratios from
screenshots at zoom 3, 0.94 to 0.95 in every shaded place and 1 outside; step 7 in a private copy of the game

A closed room is a step darker than the ground outside it, about 5%, with everything in it: the floor,
the colonists, the furniture. It darkens the moment the last wall is built and clears the moment a wall
of its loop is gone. The step is too faint to judge by eye, so the steps read `/api/state?what=rooms` and
compare one place on the screen across two screenshots. Spec:
[Enclosed Look](../../design/game-systems/world/building-construction.md#enclosed-look) and
[Enclosed shade](../../technical/building-construction-architecture.md#enclosed-shade) (WOR-743, visible finished/enclosed building state).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on
127.0.0.1:8081, or the port given with `--http-port`.

---

## Setup

`/api/dev/time?speed=0`, `/api/dev/reveal?on=1`, and a built foundation on the grass north of the river,
`/api/dev/foundation?pts=-48,-38;-28,-38;-28,-31;-48,-31&material=Wood&built=1`; wait two seconds. Frame it with
`/api/control?action=camera&x=-40&y=-34.5&zoom=3`.

To compare a place across two screenshots, take the same pixels from both (`what=camera` turns a world point
into one) and divide their red, green, and blue. The floor has a pattern, so compare a pixel or a patch with
itself and never with the floor beside it, and stay a metre from any wall.

The shade alone can be taken off and put back: set `<RoomShade>`'s `<fillAlpha>` to 0 in the
`rendering.xml` staged beside the executable (`assets/config/construction/`), then `/api/dev/view-config`; put
0.05 back the same way.

---

## Steps

Time is stopped. After each wall built and each teleport, run a second (`time?speed=1`, then `speed=0`) before reading.

1. Blueprint a closed 5 x 5 m loop, `walls?pts=-46,-37;-41,-37;-41,-32;-46,-32&material=Wood&thickness=Standard&built=0&host=0&close=1`, and finish three of its walls with `complete?id=<entity>` (ids from `what=construction`): `what=rooms` lists no room. Screenshot.
2. Finish the fourth: a "Room formed" toast shows, and `what=rooms` lists one room with `tessellated` true, `fillArea` 25, `drawn` true, and `shadeAlpha` 0.05. Screenshot.
3. The floor in the room, round (-43.5, -34.5): step 2 over step 1 is about 0.95 in each channel. The floor outside it, round (-38.5, -34.5): 1.
4. Spawn a colonist outside at (-38.5, -34.5), screenshot, teleport him inside to (-43.5, -34.5), screenshot: a flat patch of his body, inside its outline, reads about 0.95 of what it was.
5. Press R (`keydown,r` then `keyup,r`): the overlay's tint, outline, and name draw over the shaded floor. Press R again: they go, and the room still reads `drawn` true.
6. Stamp a room inside it, `walls?pts=-43,-36;-42,-36;-42,-35;-43,-35&material=Wood&thickness=Standard&built=1&host=0&close=1`: two rooms, both at 0.05; the outer `fillArea` drops to 24 and the inner reads 1.
7. `reveal?on=0`: both rooms still read `drawn` true. Take the shade off and put it back, a screenshot each: the floor in the room reads about 0.95 with it, and the floor outside 1. Teleport the colonist out to (-25, -34.5), so nobody sees into the room, and compare again: the floor is half as bright and still reads about 0.95.
8. `reveal?on=1` and `time?set=23:30`: the same comparison, in the dark, reads about 0.95 again.
9. `time?set=12:00`, so both captures of this step have the same light, and screenshot. Click the outer loop's north wall at its middle, (-43.5, -37), and press Demolish segment: when the work completes (`speed=3`) the outer room leaves `what=rooms`, the inner one stays at 0.05, and the floor between them reads about 1.05 of what it did in that screenshot.
10. Move the camera 100 m away: `drawnCount` is 0 and the inner room reads `drawn` false and `shadeAlpha` null.
11. Exit the game.

---

## Pass / fail

**Pass:** every closed room is shaded once, at 0.05, from the update its last wall is built to the one its loop
breaks; the floor and a colonist in it darken by the same step, seen or out of sight, by day and by night; the
overlay draws over the shade.

**Fail:** a loop with an unbuilt wall is shaded, an inner room is darker than the outer one, a colonist inside
stays as bright as outside, the shade stays after its room is gone, or it fades at night.
