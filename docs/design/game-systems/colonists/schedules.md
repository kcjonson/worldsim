# Schedules

**Status:** Design
**Created:** 2026-12-14

---

## What it is

A schedule says what a colonist's hours are for: work, leisure, sleep, or something the player makes up, like a night block that favours hauling. It doesn't replace [work priorities](./work-priorities.md); it works through them. Every block is a set of changes to the priorities, so a leisure hour is the work table turned down hard, not a switch that throws colonists off their jobs.

The rule this spec exists to keep: **nobody drops what they're doing because the clock ticked over.** In most games with schedules, a colonist carrying a load across the map stops dead and walks off to bed when the hour changes. Here they deliver it first.

## The schedule runs on the planet's clock

A schedule is a strip of whole hours laid across the planet's day, the same clock face the HUD shows ([Game clock](../../features/game-clock.md)): 24 cells on a 24-hour day, 40 on a 40-hour day, 10 on a 10-hour day. It repeats every day. There is one clock for the whole planet, so a schedule's hours are the same wherever a colonist is. Around the first landing they line up with daylight and night, so a night shift means working in the dark, and the player can see that on the dial; far east or west of it the sun runs ahead of the clock or behind it.

Colonists' bodies don't follow the planet. They keep a 24-hour body clock, tired after about 16 waking hours and rested after about 8 of sleep. On a 24-hour day a schedule and a body line up. On a 40-hour day they don't, and the player sees it: a colonist on one 8-hour sleep block will be tired again two-thirds of the way through the day. Two sleep blocks in a long day is the answer, and it's the player's to paint. The Energy need still decides when someone has to sleep, schedule or not.

A planet whose day is longer than 72 hours, or never ends because its spin has locked to its star, has no useful day to repeat on. There the schedule repeats every 24 hours counted from the clock's midnight instead. The 72-hour cut-off is tuning, fine for now.

## Blocks

A block is a named set of priority changes over the work tree, plus changes to the curves of any needs it bends (sleep). Each schedule cell holds one block.

Shipped blocks:

| Block | What it does |
|---|---|
| **Work** | No change: the work table as the player set it. The default for every cell. |
| **Leisure** | Every work row lowered by a large amount, and the curve for recreation raised. |
| **Sleep** | Work lowered as in Leisure, and the curve for sleep raised (below). |

Players can make their own: a block is a name, a colour, and changes to any rows of the [work tree](./work-priorities.md#rows-a-nested-tree-of-work), each a raise or a lower in the same steps the priorities table uses. "Night hauling" raises Hauling two steps; "Kitchen hour" raises Cooking. Changes add to the colonist's own priorities, they don't replace them, so a colonist who has Hauling forbidden still never hauls: no block can lift a forbid, and no block can forbid.

### How much a colonist wants to sleep

The pull to sleep is a curve over the Energy need (0 exhausted, 100 fully rested), not a set of thresholds. The curve gives a weight, and the weight competes with everything else the colonist could do. Only the two ends are guaranteed:

- **At 0** the colonist falls asleep where they stand, whatever they're doing.
- **At 100** they don't sleep; there's nothing left to sleep off.

Everything between is weight, and the curve is non-linear. Without a schedule it rises steeply as Energy runs out and is close to nothing through most of the range. Roughly how it reads:

| Energy | Roughly |
|---|---|
| 1 to 10 | wins over nearly everything; they drop what they're doing and go to bed |
| 11 to 20 | likely to go to bed, unless something weighs heavily against it |
| 21 to 99 | almost no pull; they don't seek sleep |

The numbers in both tables are illustrative, a sketch of the shape; the real points are set in playtesting. Nor is the table a rule: nothing changes at 10 or 20, and a colonist at 12 deep in something they're keen on may finish it first.

**A Sleep block swaps the curve** for one that keeps the pull high across most of the range:

| Energy | Roughly, in a Sleep block |
|---|---|
| 0 to 90 | sleeping |
| 91 to 99 | little pull; they do other things, by their priorities |

So a colonist on a night shift who's even a little tired goes to bed when the block starts, and someone barely tired at all spends the block on whatever their priorities say. A colonist woken partway through a Sleep block goes back to bed while they're under 90.

Both curves are data: a curve is a list of points (Energy, weight) with the interpolation between them, and a block can carry its own curve for any need it wants to change. Tuning them is a matter of moving points, not code. Every need could take this form; sleep is the first that needs it, because the schedule has to bend it.

### Every block is weight, not a rule

No block guarantees anything. Leisure doesn't forbid work, and Sleep doesn't force sleep; each is a strong weight toward its activity, set against everything else the colonist could do. The pull toward recreation in a Leisure block is a calculation of how much the colonist needs recreation and where in the block they are, the same way sleep's is of Energy. A colonist with recreation nearly full and nothing to enjoy nearby may still pick up some work in a Leisure block; one who's run down won't.

### A block ramps in

A block doesn't arrive at full strength when the clock ticks over. Through the first 10% of its run (the cells of that block in a row), its weight ramps up non-linearly from a little to all of it: a slight lean toward the new activity at the first minute, rolling on to the full pull. Colonists drift to bed or to the fire over the start of the block, the keen ones first, rather than all turning at once. The ramp's length and shape are a curve in data, like the need curves.

## When a block changes

A block change never interrupts a colonist. It changes the priorities their next decision reads, and nothing else:

- **Short work is finished.** A haul, a cut, a meal, a delivery: whatever is in hand is completed, the load set down where it was going. Only then does the colonist choose again, under the new block.
- **Long work is put down at its next stopping point.** Work that lasts hours or days and keeps its progress (a long craft, a big build) is set down at the end of its current stretch, with its progress kept, and picked up again in the next block that favours it, by the same colonist or another. Nothing is dropped on the floor or left half-carried.
- **Needs work as always.** An urgent need interrupts work under any block, as it does without schedules ([Colonist task arbitration](../../../technical/colonist-task-arbitration.md)).
- **A direct order runs.** The player's own word outranks the schedule as it outranks the priorities table.

So a block's effect arrives over the minutes after it starts, as colonists finish up, not as everyone dropping tools at once. A schedule that turns every row down at 22:00 empties the work site by about 22:30, with every load delivered.

## Who follows a schedule

The colony has named schedules ("Day shift", "Night shift", "Kitchen"), and each colonist follows one. Changing a schedule changes it for everyone on it. A new colony starts with one schedule, "Everyone", with every colonist on it.

### The default schedule

At landing, "Everyone" is filled in as close to a human day on Earth as the planet allows: about a third of the time asleep, a stretch of leisure at the end of each waking stretch, and the rest at work, with sleep over the night at the first landing. On a 24-hour day that's Sleep 22:00 to 06:00, Work 06:00 to 20:00, and Leisure 20:00 to 22:00.

A planet whose day isn't 24 hours gets the same human rhythm scaled to fit:

- The day is split into the whole number of human days nearest its length (its hours over 24, rounded, at least one), each a cycle of sleep, work, and leisure.
- Each cycle keeps the human proportions: a third asleep, and of the waking two-thirds, about an eighth leisure and the rest work, rounded to whole hours.
- The first cycle's sleep is centred on the clock's midnight.

So a 40-hour day holds two 20-hour cycles of about 7 hours' sleep, 11 of work, and 2 of leisure, and a 10-hour day holds one short cycle of about 3, 6, and 1. A planet whose day is past the 72-hour cut-off, or never ends, schedules on 24 hours from midnight and gets the Earth day as it is.

The result is a starting point, not a rule: the player repaints it whenever they like, and a schedule that fits the planet better than a human day does is theirs to find. A colonist who joins later follows the schedule set as the colony's default.

## The schedules screen

Its own screen, with its own hotkey, beside the other management screens. Each named schedule is a row: its name, the colonists who follow it as small portraits (drag a portrait to another schedule to move them), and its strip of hour cells across the planet's day, under a band showing night and daylight at the colony for the current time of year.

The player picks a block from a palette (the shipped three and their own) and paints cells by clicking or dragging. The palette's edit button opens a block's priority changes as a short list over the work tree, with the same search as the priorities table.

The current hour is marked on every strip. Hovering a cell shows its block's changes.

The priorities table's hover shows the current block's effect on a cell ("Leisure: lowered until 06:00"), so the two screens explain each other.

## Data

- Blocks are entries in `assets/config/` (the shipped three); a player's own blocks are saved with the colony. A block's changes are row references and step amounts, so a block written for one tree still loads when mods add rows.
- A schedule is a name, a list of block references, one per hour of the planet's day (or of 24 hours, on a planet whose day is longer than 72 hours or never ends), and its followers.
- How large a step is, and how large Leisure's lowering is, are tuning in `assets/config/arbitration/` beside the priority weights.

## Related documents

- [Work priorities](./work-priorities.md): the table every block changes
- [Game clock](../../features/game-clock.md): the planet's day, the clock face, and the 24-hour body
- [Needs](./needs.md): Energy and sleep, Recreation
- [Colonist task arbitration](../../../technical/colonist-task-arbitration.md): rungs, and what interrupts work
- [Mood](./mood.md): rest and recreation against overwork
