# Story moments

A story moment stops the game to tell the player something that matters. The first one opens play at the crash site. After that they come rarely, for the events a player will remember about a colony.

## What it is

A dialog over the paused game, with the world still visible behind it:

- a title
- an illustration, drawn live in the game's art, with the colonists it's about in it as they look right now
- a few sentences
- one button to carry on, or two or three choices

The camera moves to the place it's about before the dialog opens, and the game goes back to the speed it was running at when it closes.

## Words

- Up to 60 words, written by hand. Never generated, and never stitched together out of parts beyond a name or a place.
- Dry, warm, and brief. It can be funny about bad news.
- It says only what the colonists could know. A story moment never explains a fact about the world that nobody in the colony has worked out.
- A choice is a few words, and says what the colony will do ("Let them stay").

## When one appears

A story moment is for something that happens once, or changes what the colony is. Everything smaller is a [thought](../../game-systems/colonists/thoughts.md) or a notification.

| Moment | When | Choice |
|---|---|---|
| The crash | play begins | no |
| The first night indoors | the morning after the crew first sleeps under a roof ([Tutorial](./tutorial.md)) | no |
| Not the first | a colonist finds another wreck | no |
| A stranger | somebody arrives at the edge of the colony | let them stay, or don't |
| A death | a colonist dies | no |
| A signal, a ship | the colony can reach the outside world | the [endings](../../game-philosophy.md#endings) |

Rules that keep them welcome:

- One at a time. A second waits for the first to close, and then for a quiet stretch of play.
- Never over another dialog, and never while the player is drawing or directly controlling a colonist. It waits.
- An event that stops mattering while its moment waits is dropped.
- Every moment that has been shown can be read again from the colony's Story list.

## Definitions

A story moment is data: an id, what triggers it (the same [conditions](../../game-systems/colonists/mood.md) thoughts and behaviors use), its text, its illustration and who is in it, its choices and what each does, and whether it can happen again. Text can vary by scenario and by a condition, and the most specific version that fits is used. A mod adds one with a file. A script is optional, for a choice whose result needs logic.

## The opening

One per scenario. Its button is **Get up**. `{ship}` is the [name picked for the ship](./scenarios.md#ship-names).

**Colony ship: The {ship}**

> Four hundred people went to sleep on the *{ship}*, headed into the forbidden zone for a world nobody had claimed yet. They had all signed a form about the risks. Then every light on the ship went out at once.
>
> Five pods opened. You're down, you're in one piece, and some of the cargo even came with you.

**Mining expedition: The {ship}**

> Eighteen years out from Outpost 28-B, deep in the forbidden zone, chasing a tale of riches nobody had touched. The computers died first, then the engines.
>
> Three of you got out of the pods. The next ship is eighteen years behind you, if anyone sends one.

**Private pleasurecraft: The {ship}**

> The *{ship}* sold tickets to the one place in the galaxy nobody is supposed to go. Dinner was excellent. The lights went out somewhere after dessert, with everybody asleep.
>
> You woke up. The ship did not survive the landing, and neither did the bar. There's some luggage in the trees. Most of it is yours.

---

## Addendum: decisions

A record of how the design was settled, not part of it. Kevin, 2026-12-23, unless noted.

- "there is a narrative modal dialog open and gameplay is paused in the background. it gives a little backstory. [...] we'll re-use these narrative moments for events throughout play, this is a reusable gamplay pattern."
- 2026-11-16: "Its a novel, and we want a movie." The word limit and the rarity follow from that.
