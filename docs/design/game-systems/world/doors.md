# Doors

**Status:** approved by Kevin, 2026-12-27. Built; its scenario hasn't been played yet, and it hasn't been timed.
**Created:** 2026-12-26
**Companions:** [Doors: technical design](../../../technical/doors.md) (storage, cost, tests, order of work), [Building and construction](./building-construction.md#doors--windows) (placing and building a door), [Wall look](./wall-look.md#doors-and-windows) (how it's drawn), [Memory](../colonists/memory.md) (who knows of it)

When a door is open and when it's closed, what the player can set it to, and what each of those stops.

## Requirements

Kevin's, with the date each was given.

1. A closed door can't be seen through. "right now it looks like closed doors can be seen through." (2026-12-26; also 2026-12-11)
2. A door is open or closed. (2026-12-11, 2026-12-26)
3. The player can set a door to stay open or to be locked closed: "'keep open' or 'lock closed'". (2026-12-11, 2026-12-26)
4. The setting changes who can see through the door and who can walk through it: "this of course impacts their visibility and transferability". (2026-12-11)
5. Doors open and close as colonists go through. This was his answer to how a colonist walking through a door in a wall with height is drawn. (2026-11-30)
6. A colonist knows of a door only once they have seen the door itself. Seeing its wall never teaches it. The same goes for raiders. (2026-12-26)

Two approved docs settle two more:

- A room with a door in its wall is a room, whatever the door is doing ([Rooms](./building-construction.md#rooms)).
- A closed leaf fills its opening. An open door leaves the opening clear from the ground to its head, so what's in it or behind it shows ([Wall look](./wall-look.md#doors-and-windows)).

The rest below was put to Kevin as recommendations, and he approved it on 2026-12-27.

## Names

| | Names | Who decides |
|---|---|---|
| **State** | open, closed | the game, from moment to moment |
| **Setting** | ordinary, always open, locked closed | the player, and it stays until changed |

A new door is ordinary. Only a built door has a state. A window has neither.

## When a door is open

| Setting | Open | Closed |
|---|---|---|
| Ordinary | someone is in the doorway, or is walking a way that goes through it and has come up to it, and for one second of game time after; or something lies in it | the rest of the time |
| Always open | always | never |
| Locked closed | only while someone is still in the doorway, or something lies in it | the rest of the time |

- Walking past a door, or working beside it, doesn't open it. Only going through does.
- Opening a door doesn't slow anybody down.
- One second is long enough that people following each other don't make a door flap, and short enough that rooms are usually shut.
- A door never closes on anybody. While any part of a body is in the doorway, it stays open, whatever its setting.
- A thing lying in a doorway blocks the door. While any of a pile or a crate reaches into the doorway, the door is in every way one set to always open, whatever its setting, a locked one included. It goes back to its setting once the thing is gone. (Kevin, 2026-12-27: "if it clips the door rect, then it must block the door and keep the door passible.")
- Doorways are kept clear. A pile or a crate lying in one, whatever the door's setting, is carried off to the nearest ground beside it, the way a building site is cleared and ahead of other work of its kind. Things set down or dropped go beside a doorway rather than in it where there's room, but nothing relies on that. (Kevin, 2026-12-27: "doorways should be kept clear as best possible, but don't count on blocking things from being dropped there, just get them cleared fast")
- When several people use a door together, or two come from opposite sides, it stays open until the last is clear. Who goes first in a narrow doorway isn't changed by this.
- While the game is paused no door moves. A setting changed during the pause takes hold when time runs again.

## What each does

| | Open | Closed, ordinary | Closed, locked |
|---|---|---|---|
| Colonists see through it | yes | no | no |
| The player sees through it | when a colonist does | no | no |
| Colonists can walk through | yes | yes, it opens for them | no |
| Colonists plan a way through | yes | yes | no |
| Colonists can reach across it, to a pile on the other side | yes | yes | no |
| It counts as a way out of a room | yes | yes | no |
| Its wall still closes off a room | yes | yes | yes |
| Drawn | opening clear, no leaf | leaf in the opening | leaf in the opening, with a very small lock on it up close |

**Drawing.** The leaf is there or it's gone, with no swing or slide. A moving leaf can be added later without changing anything else here.

**Sight.** A closed door stops sight as its wall does, from both sides. Someone standing in the doorway sees both rooms, since the door is open while they're there. When it closes behind them, the ground on the other side goes from in sight to seen before, and nothing the player has seen is lost.

**What colonists learn.** With doors shut, a colonist outside no longer learns what is in a closed room by passing its door. They learn it by going in, or by being in line with the door while it's open. A closed door can be seen, so seeing its face is enough to know of it.

**Ways through.** An ordinary door never makes a way longer or shorter by being closed. A locked one is left out of every way, as if it were wall. A colonist already walking toward a door when it's locked looks for another way at once. With none, their errand fails as it does for any place they can't get to. One the player ordered to walk there goes as near as they can and stops, with no message. (2026-12-26)

**Somebody in the doorway when it's locked.** They move out of it at once, whatever they are doing, and the door shuts behind them. Somebody walking through goes on or turns back, as they choose. Anybody else, at work there or standing under the player's control, steps out by the nearer side. Nobody else starts through. (Kevin, 2026-12-27: "they must immediately move from the doorway")

## Locked doors

- A locked door stops everyone, in both directions, until the player changes it. A lock with exceptions would need a list of who, which can come later. Raiders breaking a door down belongs to the raids work, and so does whether strangers may use an ordinary one.
- Every colonist who knows of the door knows at once that it has been locked or unlocked. It's the player's own order, and those reach everyone.
- Someone inside when their only way out is locked stays in. No warning tells the player of it. (Kevin, 2026-12-27)
- A locked door shows a very small lock on its leaf when the player is zoomed well in, and nothing farther out. An always-open door has no mark, since it's visibly open. (Kevin, 2026-12-27: "no lock mark when zoomed out, only a very small symbol when zoomed way in")

## Animals

Animals don't open doors. They go only through one set to always open, so an ordinary door is enough to keep one in or out. Animals are switched off for now.

## Building and removing

- A door can be set before it's built. The setting waits, and takes hold when the door is finished.
- A door ordered but not built has no state. Its built wall is solid until the door is finished, for sight and for walking, as now.
- A door ordered taken down keeps its setting, and still opens and closes, until the work is done. Then the wall there is solid again, as now.
- An ordinary or always-open door is taken down from its doorway, as now. A locked one is taken down from either side, since nobody can stand in it. Whoever is taking a door down from its doorway as it's locked steps out and carries on from beside it.
- When two foundations join, or a wall is split by another meeting it, each door on it keeps its setting.
- A wall that would shut someone in waits for them to leave ([Building and construction](./building-construction.md)). A locked door doesn't count as their way out.

## Setting a door

Select the door. Its panel gains one control with three choices: `Open and close`, `Keep open`, `Lock closed`. The last two are Kevin's words. It shows the current setting, and a click changes it at once: it's no job for a colonist to walk over and do.

The panel also says whether the door is open or closed now, and no longer has the `Pathable` line.

## Not part of this

Smell, sound, and warmth. None of them exists yet, and each reads the door when it is built. The [Smell](./smell.md) doc already says closed doors block most of a smell.
