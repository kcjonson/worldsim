# Scenario 15: Builder work spots

**Status:** draft  
**Last verified:** 2026-12-25 on the round planet, Setup and steps 1 to 3 (time stopped and started with `time?speed=0` and `speed=1`). 2026-12-14, regression pass over the finished behavior migration (WOR-1406). 2026-12-13: Setup and steps 1 to 3, in full, at these points (the foundation at -48,0 to -44,5, the colonists at x -50) on main, game time stopped and started with `time?speed=0` and `time?speed=1`. 2026-12-04, steps 1 to 3 on 4 m x 5 m footprints at the landing (-16, -24) to (-12, -19) and its neighbours in place of the Setup's, five colonists, game time stopped with `time?speed=0` in place of pausing (three built from three points just inside the edge, the others read the build Reserved; one removed, a waiting colonist took his spot). 2026-11-20

A foundation has 1 builder spot plus 1 per 10 m2 of area; each builder stands at its own spot just
inside the edge, and the colonists past the last spot do other work. When a builder is removed, a
waiting colonist takes the spot.

---

## Preconditions

Fresh launch (Quick Start). Full launch and environment setup in [../README.md](../README.md).

---

## Setup

Spawn four more colonists first (`/api/dev/colonist?at=-30,30&n=4`): a dev `colonist` spawn only applies while time runs (at speed 0 it queues silently, the reply still says ok, and it lands on resume), so let time run a moment, then stop it (`/api/dev/time?speed=0`; other dev verbs still run) so nobody wanders off while you set up, and
read every dev reply (a teleport or give that did nothing answers a 400 with the reason). Use the open ground near the landing, which the colonists have meshed (the
foundation verb refuses ground they have not): corners `FX0,FY0` = -28,20 and `FX1,FY1` = -24,25, 4 x 5 m.

Then teleport the five onto the west
side of the site, one each at `-30,20` to `-30,24` (`/api/dev/teleport?colonist=<id>&to=-30,<y>`, ids from
`what=colonists`), and give each an axe at its own spot
(`/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=-30,<y>`; clearing a site needs
one).

---

## Steps

1. Blueprint the foundation (`/api/dev/foundation?pts=<FX0>,<FY0>;<FX1>,<FY0>;<FX1>,<FY1>;<FX0>,<FY1>&material=Wood&built=0`), give the site its wood (`/api/dev/give?material=Wood&n=40&where=site`), and start time (`/api/dev/time?speed=1`): `what=construction` shows `phase` `Clearing` at first (for longer if a tree stands on the footprint), then `UnderConstruction`.

2. Poll `what=colonists` about twice a second: three colonists reach `action` `build`, each at a different point just inside the foundation's edge (x, y); the other two are not building. A builder is any colonist whose `action` is `build`; note their ids.

3. Within a few seconds of three building (the whole build is 10800 work, about five and a half real minutes for three builders at speed 1), stop time (`time?speed=0`), then remove one builder (`/api/dev/kill?colonist=<id>`) and start it again (`time?speed=1`): within a few seconds one of the waiting colonists shows `build` at a point just inside the edge, near the freed one and distinct from the other two, so there are three builders again, never four, until the foundation is `Complete`.

---

## Expected state

```
GET /api/state?what=colonists
  -> exactly three have action build while the foundation is UnderConstruction
  -> their x, y are three distinct points, each just inside the foundation's edge
```

---

## Pass / fail

**Pass:** never more than three builders, each at its own point just inside the edge; when a
builder is removed, a waiting colonist takes the spot within a few seconds.

**Fail:** a fourth colonist joins, two builders share a point or stand more than about 1 m inside the edge,
or the spot stays empty after its builder is removed while someone is idle.
