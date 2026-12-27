# Doors

**Status:** draft, waiting for Kevin's approval. Nothing here is built: today every door is drawn shut, and everyone walks and sees straight through it.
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
6. A colonist knows of a door only once he has seen the door itself. Seeing its wall never teaches it. The same goes for raiders. (2026-12-26)

Two approved docs settle two more:

- A room with a door in its wall is a room, whatever the door is doing ([Rooms](./building-construction.md#rooms)).
- A closed leaf fills its opening. An open door leaves the opening clear from the ground to its head, so what's in it or behind it shows ([Wall look](./wall-look.md#doors-and-windows)).

Everything below that isn't one of those is proposed, and what the player would notice is asked in [Open questions](#open-questions).

## Names

| | Names | Who decides |
|---|---|---|
| **State** | open, closed | the game, from moment to moment |
| **Setting** | ordinary, always open, locked closed | the player, and it stays until changed |

A new door is ordinary. Only a built door has a state. A window has neither.

## When a door is open

| Setting | Open | Closed |
|---|---|---|
| Ordinary | someone is in the doorway, or is walking a way that goes through it and has come up to it, and for a short time after | the rest of the time |
| Always open | always | never |
| Locked closed | only while someone is still in the doorway | the rest of the time |

- Walking past a door, or working beside it, doesn't open it. Only going through does.
- A door never closes on anybody. While any part of a body is in the doorway, it stays open, whatever its setting.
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
| Drawn | opening clear, no leaf | leaf in the opening | leaf in the opening, with a mark (question 9) |

**Sight.** A closed door stops sight as its wall does, from both sides. Someone standing in the doorway sees both rooms, since the door is open while he's there. When it closes behind him, the ground on the other side goes from in sight to seen before, and nothing the player has seen is lost.

**What colonists learn.** With doors shut, a colonist outside no longer learns what is in a closed room by passing its door. He learns it by going in, or by being in line with the door while it's open. A closed door can be seen, so seeing its face is enough to know of it.

**Ways through.** An ordinary door never makes a way longer or shorter by being closed. A locked one is left out of every way, as if it were wall. A colonist already walking toward a door when it's locked looks for another way at once. With none, his errand fails as it does for any place he can't get to.

**Somebody in the doorway when it's locked.** The door stays open until he has stepped out of it, on whichever side he chooses, and nobody else starts through.

## Building and removing

- A door ordered but not built has no state. Its built wall is solid until the door is finished, for sight and for walking, as now.
- A door ordered taken down keeps its setting, and still opens and closes, until the work is done. Then the wall there is solid again, as now.
- An ordinary or always-open door is taken down from its doorway, as now. A locked one is taken down from either side, since nobody can stand in it.
- When two foundations join, or a wall is split by another meeting it, each door on it keeps its setting.
- A wall that would shut someone in waits for him to leave ([Building and construction](./building-construction.md)). A locked door doesn't count as his way out.

## Setting a door

Select the door. Its panel gains one control with three choices: `Open and close`, `Keep open`, `Lock closed`. The last two are Kevin's words. It shows the current setting, and a click changes it at once: it's no job for a colonist to walk over and do.

The panel also says whether the door is open or closed now, and no longer has the `Pathable` line.

## Open questions

Each has a recommendation, which the text above follows where it had to pick one.

1. **Does a locked door stop everyone, or can some people pass?** Recommended: everyone, in both directions, until the player changes it. A lock with exceptions needs a list of who, which can come later. Raiders breaking a door down belongs to the raids work, and so does whether strangers may use an ordinary one.
2. **What if someone is inside when the player locks the only door?** Recommended: he stays in, and a warning naming him stays up until he has a way out or the player dismisses it. Letting him out anyway would make the lock mean less than it says, and saying nothing could starve him.
3. **Do colonists know at once that a door has been locked or unlocked?** Recommended: yes, all of them, for a door they already know of. It's the player's own order, and those reach everyone now. Otherwise they'd walk across the colony to a door the player has just locked.
4. **How long does a door stay open behind someone?** Recommended: one second of game time. Long enough that people following each other don't make it flap, short enough that rooms are usually shut.
5. **Does opening a door slow a colonist down?** Recommended: no. It would tax every trip in a base with many rooms, and nothing yet gives the player a way to answer that.
6. **Can animals open doors?** Recommended: no. They go only through a door set to always open. Then an ordinary door is enough to keep one in or out. Animals are switched off for now, so this can wait.
7. **Do smell, sound, and warmth follow the door in this work?** Recommended: no. None of them exists yet, and each reads the door when it is built. The smell doc already says closed doors block most of it.
8. **How does a door open?** Recommended: the leaf is there or it's gone, with no swing or slide. That is all the approved wall look asks for, and a moving leaf can be added later without changing anything else here.
9. **Should a locked door be marked in the world?** Recommended: yes, a small lock on the leaf, so the player can see why nobody goes in without selecting every door. An always-open door needs none, since it's visibly open.
10. **Can the player set a door before it's built?** Recommended: yes. The setting waits, and takes hold when the door is finished. Otherwise he has to come back for a store room he meant to lock.
11. **Does something lying in the doorway hold the door open?** Recommended: no, only people and animals do. A dropped pile would otherwise leave a room open to view with no sign of why.
