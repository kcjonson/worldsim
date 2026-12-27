# Work priorities

**Status:** Design
**Created:** 2024-12-04
**Rewritten:** 2026-12-14

---

## What it is

The player tells each colonist what work to favour, the way a colony leader would: "you're the cook, keep the stoves going, help with the harvest when you can." A priority is advice, not a rule. It changes which work a colonist reaches for when there's a choice, it never makes them walk past a critical need, and it never stops them finishing a job they're committed to. The one hard setting is **forbid**, which turns that work off for that colonist completely.

Recreation sits in the same table as the work, as its own category, so the player can weigh play against work for each colonist, up to a colonist who barely works at all.

Colonists also have their own likes and dislikes for kinds of work, from their backstory and from what happens to them. Those are the colonist's [preferences](./preferences.md), a separate system that also covers food, materials, animals, and rooms; this table shows work preferences but doesn't set them. In this doc "priority" is always the player's setting and "preference" is always the colonist's own.

## The table

One screen, opened with **P** (W pans the camera), the bottom bar's Work button, Priorities in a selected colonist's panel, or Work Priorities in the dossier. Colonists are the columns and work is the rows, so the work list can grow without limit (mods add rows, the colony's stations add rows) while the colony stays a handful of columns wide.

```
 Simple | Detailed   [ ] Show all work   [search......]  [filter v]

                                 open   done/day   Everyone   Ana   Bo    Cy
 v Cooking                        14      6.5 h    ~          on    ~     on
   v Meals                        10      5.0 h    ~          on    ~     on
       Cook simple meals           8      4.0 h    on         on    on    on
       Cook fine meals             2      1.0 h    ~          on    X     on
     Butchering                    3      1.5 h    on         on    on    on
     Animal feed                   1      0.5 h    on         on    on    on
 > Animals                         6      2.0 h    on         on    on    on
 > Research                        2      3.5 h    on         on    on    on
 > Hauling                        22      9.0 h    on         on    on    on

 ~ mixed: the rows or colonists under it differ
```

### Rows: a nested tree of work

The rows are a tree: categories, then subcategories, then the work itself, with at least two levels of category and a third where a category needs it. Every row has a setting per colonist.

Rows are organised by the work itself. Making something sits under the craft it is: meals and animal feed are cooked, so both are under Cooking; a smith's work is under Crafting. Moving things is Hauling, all of it, split by where the things are going:

- **Stock**: into storage, whatever it is, cooked meals and books included.
- **Supply**: to where work needs them: build sites, stoves, workbenches, feed troughs, study benches.

So a cook is Cooking set high plus Hauling, Supply, Stoves set high, and a bookworm is Research high plus Stock, Books high. The sim already knows where every haul is going: every piece of colony work is offered under a root goal (a craft at a station, a build site, a storage container), and the haul's own label already reads it (`Fetching {item} for crafting`, `Stocking {item} into storage`). So the row a haul falls under is decided by data it already carries: its root goal picks Stock or Supply, and the goal's station, site, or the item carried picks the row under it.

Each row appears once. Search finds a row by its label wherever it is in the tree, so typing "stove" lists Supply, Stoves, and typing "cook" lists Cooking and both kinds of meals.

A draft of the tree, to be refined as work lands:

```
Emergency
  Rescue, Firefight
Medical
  Doctoring, Surgery, Patient care
Hunting
Food
  Farming
    Sow, Tend crops, Harvest crops
  Foraging
  Fishing
Cooking
  Meals
    Cook simple meals, Cook fine meals
  Butchering
  Preserving
  Animal feed
Animals
  Tend, Feed, Train
Crafting
  Woodworking, Smithing, Tailoring, Masonry, Electronics
    (each: its crafts)
Construction
  Build
    Clear site, Raise structures, Install furniture
  Deconstruct
  Repair
Gathering
  Fell trees, Mine, Gather plants, Clear areas
Research
  Study at bench
Hauling
  Stock
    Food, Materials, Books, ...     (by what's carried)
  Supply
    Build sites
    Stoves
    Workbenches                    (a row per kind of station)
    Feed troughs
    Study benches
  Clear loose items
Cleaning
  Indoors, Outdoors
Recreation
  Socialize
  Enjoy nature
```

The tree is data. Categories and subcategories are entries in `assets/config/work/`, and each row names what it matches: a work entry, and optionally the root goal kind, the station or recipe tag of the goal, and the kind of item carried. Mods add rows by adding entries. A task that matches no row falls under its work entry's category, so nothing a mod adds is ever left uncontrollable.

### Columns: colonists

A column per colonist, headed by their portrait and name. The row labels and the column headers stay pinned while the table scrolls both ways. The row's numbers stay with its label, since what a player compares most is a row's status and the cells he would change to fix it. Clicking a header opens that colonist's dossier. A header's menu copies that colonist's whole column to another colonist, or to Everyone, which gives it to every colonist and to those who join later. Everyone's own header has no menu: a cell there may show `~`, or hide a default that differs from it, so a copy of the column wouldn't be what the player sees. Setting a cell there already gives it to all.

The header carries no role label ("Cook", "Hauler"). Roles are informal: a colonist is the cook because of how the player set them up, and the table doesn't name it.

The first column is **Everyone**. Setting a cell there sets that row for every colonist, overriding what each had; it shows a mixed marker where colonists differ. It also holds the colony's defaults: a colonist who joins later starts with what the player set in Everyone itself, and with on in a row he never set there. Nothing else changes that, not what the colonists have come to share and not who has left or died. With a chopper, a hauler, and a crafter set up one by one, all three have Construction off, and a fourth joins with it on.

A cell still shows what the colonists share, so it can differ from what a newcomer would get. Its [hover](#hovering-a-cell) says so then. To make what they share the default, set it in Everyone. With no colonists left the cells show the defaults themselves.

### Cells

**Simple mode** (the default): each cell is on or off. Off is forbid.

**Detailed mode**: each cell is X (forbid) or 1 to 9, 1 first. A simple-mode "on" is a middle value.

Both modes edit one set of values; the mode is a view. Going back to simple keeps every detailed value and shows anything that isn't forbidden as on. Only a cell the player clicks in simple mode is set to the default on value. The numbers the player sees are a coarse view of a much finer value the sim keeps (see [Data](#data)).

A **parent row's cell** sets every row under it. A child can then be set on its own, which overrides the parent for that child alone, and the parent's cell shows a mixed marker for that colonist. Once every row under a parent is set alike, the parent is too. Setting the parent again clears the overrides under it. Everyone's column goes by the same rules. Forbid on a parent forbids the branch. So making a cook is one click on Cooking and a few on Food.

Each cell also shows, where they apply:

- the colonist's **skill** in that row's work, small and muted, behind the setting. A row whose work has no skill shows none. It is the skill the work is scored with, and the colonist's best where the row's work takes more than one.
- the colonist's **like or dislike** for it (see [Preferences](./preferences.md)), a small mark beside the setting. A like that comes from a parent row shows on the parent, not repeated on every child.
- a cell for work the colonist **can't do** (no one-hand use from an injury, a work entry's skill they lack) is dimmed, and its hover says why. It can still be set, and it takes effect once they can. Work that takes a tool they neither have nor could get counts. They could get one off the ground, where they have seen it, or out of storage; one another colonist holds is that colonist's, and one others are getting each there is of is as good as gone. A row with some work in it that takes no tool isn't dimmed.

### Hovering a cell

The hover is the detail behind one colonist and one row:

- when they last did this work ("now", "3 days ago", "never")
- tools: the tool the work needs, and that they have one, that they could get one, or that they have none. One they only carry as goods isn't one they have. It says nothing of where one lies, or that somebody else has one
- each skill the row's work is scored with, by name, and their level in it
- on a row that isn't moving, what keeps them from it, in the words of the [status](#why-a-row-isnt-moving)'s hover. On a group it names the lowest rows that reason is of, as a status does ("Fell trees: has no Axe"), except that one allowed none of the group is "Not allowed". Nothing is said to somebody who could do some of the group's work, or who could do the row's and is at nothing else
- their work speed for it, and what it's made of: skill, tools, clothing, health, mood, preferences. This needs a work speed model, which doesn't exist yet; until it does, the hover shows the parts that do (skill, tools).
- their like or dislike, and where it came from when the bio knows ("found she loved it while cooking for the wedding")

A group's hover says what is so of all the work in it and leaves out the rest: the tool or the skill only when all of it takes that one. What there is nothing to say about has no line.

An Everyone cell has a hover only where it shows something else than a newcomer would get, and it says what he would: "Everyone: Construction", "A newcomer", "Starts with it on" (or "off", "at 3" in Detailed, and "Starts with a mix" for a group whose rows differ). It compares what the two cells would show, so in Simple two numbers are the same on.

The dimmed cell, the hover's lines, the colonist's header, and the row's status say the same of a tool: "has none", "has no Axe", and "missing Axe" go together.

### Row headings: demand and supply

Every row, category or leaf, shows the colony's side of that work, demand beside supply:

- **open**: how many tasks of it the colony knows about right now. A count of tasks, not hours: what a task will take depends on who does it, with what, in what mood, so a projected-hours figure would be a guess dressed up as a number. Only work the colonists know of counts (see [Discovery gating](#interaction-with-the-sim)). A marked thing, a craft job at a station, a structure to raise or take down, and a thing to place are one each; so is each kind of goods a station, a site, or a storage container is to be brought, and each it's short of that would have to be cut. What only a category of a storage container is short of, past its items' own minimums, is one task whatever it could be cut from, in the row of something somebody is allowed to cut, has seen, and has or could get the tool for, or failing that something somebody is allowed. A cut open for an item's own minimum counts as that task too, where somebody is on it or could do it and the item's own maximum leaves room for the rest. Goods lying loose or in storage count toward one place that wants them, not every one that would take them, and never toward one nobody can stand at. That place is the one that would get them first: a craft or a site, then a storage container short of its [minimum](../../features/storage-system.md#container-configuration), then the rest by level. Goods somebody is carrying in are part of the work he got them by: a feller bringing in what he cut is still on that one cut, not on a haul as well. A row counts whoever is forbidden it.
- **done/day**: colonist-hours spent on it over the last game day, the walk there and back included. History is measured, so hours are honest here.
- a small **sparkline** of the open count over the last five game days, so a backlog growing week on week shows before it bites.
- **allowed**: how many colonists aren't forbidden from it. A category counts those allowed anything under it. Its own cell counts only where some of its work has no row of its own, such as a craft whose skill has none.
- **idle**: how many of those are idle right now.
- a **status** when open work isn't moving, naming the reason.

The table's header shows the colony's idle count.

The numbers follow the game while the table is open, a game minute behind at most, or a second of the player's own at the faster speeds.

**Idle** means out of work: a colonist who found no work they're allowed to do, and stands idle or wanders for want of it. A colonist with nothing to do nearly always wanders, so **a colonist whose card reads "Wandering" because there was no work for them counts as idle**. These don't:

- one the player has drafted, though their card reads "Idle" while they stand with no order; they're waiting on the player, not on work
- one meeting a need, or doing anything else for one, such as picking the food for their own next meal
- one with a need they can't meet, who has a worse problem than no work. A need the player forbids them to meet (Recreation) isn't one of these: they aren't looking to meet it, so with no work they're idle
- one walking to work, waiting at a station for inputs, or asleep

So the count is not how many cards read "Idle". The hover on it should name the colonists counted, so the player can check it against what they see.

### Why a row isn't moving

Work silently not getting done is the commonest complaint about priorities in every game in this space, and the table has to answer it. A row with open tasks that nobody has worked for two game hours gets a status naming why, the first of these that applies, from what the colonists allowed it know and what the sim records when one passes on an option:

- **nobody allowed**: every colonist has it forbidden. Shown loudly: a row with open work and no one allowed is a mistake the player wants to see at once.
- **missing tool or input**: the colony hasn't got what the work needs, naming it. A tool is missing while no allowed colonist holds one or could go and get one, from the ground or from storage. One somebody else holds is his, whether he may do that work or not, and one somebody else is on his way to, or is carrying in, is missing for whoever is left without. An input in storage or on its way isn't missing, even when it's the last of a container's minimum or nobody may haul it: the work is not ready yet, and it's the hauling row that says nobody is allowed.
- **not ready yet**: it waits on other work or on time: ground to clear first, inputs to be carried in, the door in a wall that is to come down, fruit to ripen.
- **no room**: a colonist with nothing else to do could get to it, and can't take on any of what it gives: their hands or pack are full, they have nowhere to put the tool it takes, or the place it's for is full.
- **nobody allowed has seen it**: only colonists who may not do it know where it is. What a storage container holds everybody knows. Goods another colonist has taken, or has seen gone, are no open work, though whoever remembers them still believes they are there.
- **nobody can reach it**: no allowed colonist who has seen it has a route, to it or to the tool it takes, or one within the distance they go for work, or there is nowhere to stand to work at it.
- **everyone's busy**: allowed colonists are all on work they rank higher. This one is quiet; it's the table working as set, and the hover lists what they're doing instead. With somebody allowed the row idle, it reads "those who could are busy": he isn't, and he can't do it.

A row with several tasks says everyone's busy as soon as one of them could be done, and nobody allowed only when that is so of every one: with felling forbidden and the mining out of reach, Gathering says nobody can reach it. A group whose open work nobody may do, with other work under it that somebody may, names the lowest rows it is in, "Fell trees, Mine: not allowed", so it never says nobody beside an Allowed of ten.

What a colonist wasn't offered says he can't get to it only from a decision made with the rows he is allowed now. Until he has made one, after the player lets him do something or as he joins, nobody knows, so the row he could take up has no status, and his line in the hover says he hasn't looked yet.

Nobody allowed is red, a group's names of the rows with it. What the player can act on (a missing tool or input, no room, unseen, unreachable) is orange. Not ready yet is quiet with everyone's busy: the row it waits on carries the trouble.

The hover on a status lists the colonists and the reason for each. A colonist's own column header, when they're idle, says why the same way: "idle: no work open", "idle: has no Axe" when a tool is all they lack for every bit of open work they are allowed, and otherwise "idle: nothing allowed within reach". When they aren't idle it says what they're doing.

### Search and filter

The search field matches row labels at any depth and keeps the path to each match open. Spaces round the text don't count, and several together are one. It finds a row that is hidden for having nothing going on, and once it is cleared the folds are as the player left them. Escape clears it first, and closes the table after that. While it has the keyboard, P and the digits are letters like any other.

Rows with no open work and none done in the last few game days are hidden by default, with a **Show all work** checkbox that lists the whole tree. Nesting, search, and browsing the tree are what keep it readable; the checkbox is there so a player can set up a row before its work exists. The few days are the sparkline's five. Always listed, whatever they hold:

- the top rows, so on a first day the table is the six kinds of work there are, each one click to turn off, and not an empty box
- a row anyone has set to something else than the default, Everyone included, so no setting is out of sight
- the rows above one that is listed

Work that turns up while the table is open adds its row. None goes until the table is opened again, or the player unticks Show all work, searches, or filters, so a row doesn't vanish under the pointer. Nor is one pushed away from it: as rows join, the table scrolls so that the one under the pointer stays where it is, or the first in view with the pointer elsewhere. A table with too few rows to scroll keeps empty room under them for the one under the pointer, or the one whose levels are open. That room stays while the pointer is anywhere in the table, the room itself and the scrollbar included, or a row's levels are open; it goes as the player scrolls up, and all of it as the pointer leaves the table, which then scrolls back to where its rows fill it. What the player changes himself (Show all work, a fold, a search, a filter) moves the rows as it does.

Filters, checked in one menu:

- rows with open work now
- rows where any colonist differs from the default, or where Everyone was set to something else for newcomers
- one colonist or a few, which narrows the columns

Together they narrow: a row has to match the search and each filter checked, and with only some colonists shown, "differs" is of those, and not of what newcomers get. Everyone's column stays, and is still the whole colony's. A search or a filter looks through every row there is, so Show all work makes no difference to it. A filter of rows opens the path to what it finds as a search does, and leaves the folds as they were once it is off; one of colonists alone touches neither the rows nor the folds. The menu stays open as a colonist joins or dies, with its list brought up to date. The button says what is filtered for while its menu is shut. Each opening of the table starts with neither. When nothing matches, the table says "Nothing found".

## Interaction with the sim

Selection is a `(tier, score)` key ([Colonist task arbitration](../../../technical/colonist-task-arbitration.md)). Work priorities sit inside that, they don't replace it:

- **Forbid** removes every option the row matches from that colonist's selection, at every work rung. Needs that aren't rows of the table (eating, drinking, sleep) aren't touched by it, and neither is what a colonist does for them: with every row off they still pick a bush's worth of berries to carry for their own next meal, and none for the colony. A need that is a row (Recreation) goes the way work does: forbidden, it's never offered, however low it falls. They finish what they are already at, two game hours at most, and don't start it if they are still on the way. A direct order from the player to a forbidden kind of work still runs: the player's own word outranks their standing instructions. Any row can be forbidden, Emergency and Recreation included: the table has no hard limits. Forbidding Emergency or Recreation is usually a bad idea, and the table doesn't stop the player; there may be a colonist (a robot, say) or a device for whom it's exactly right.
- **Cutting with the hauling forbidden** leaves the goods where they were cut: a colonist who fells but doesn't haul goes from tree to tree with empty hands, and stops once what is stored and lying about covers what is wanted. Goods he is already carrying when it is forbidden he sets down, unless he is delivering them.
- **A priority** is a score term inside the rung the option is already on (`committed_work`, `opportunistic_work`). It never moves an option to another rung, so a priority can't make a colonist leave a committed build for an opportunistic harvest, and can't hold off an urgent need. Within a rung it's strong: one step of priority outweighs a moderate difference in distance, so the cook walks across the base to the stove instead of hauling the pile beside them. The weight per step is tuning in `assets/config/arbitration/`, the same for every rung, and is settled in playtesting. The starting default is 60 score points per displayed step: distance is worth 5 points a metre (300 at the door, nothing past 60 m), so one step outweighs 12 m, and priority 1 against 5 outweighs 48 m.
- **Installing a placed item goes first** (`goesFirst` in its work entry): before all other `committed_work` at the same priority or a worse one, whatever the distances. Work set to a better number than Install furniture is weighed against it by score, until the item is in the colonist's arms; then it goes to its spot. Stocking storage can't be put above installing by number, since it is on `opportunistic_work`, a lower rung; to have a colonist stock instead, forbid them Install furniture.
- **A preference** (the colonist's like or dislike) is a smaller term in the same place ([Preferences](./preferences.md)), so two rows the player set equal are broken by what the colonist enjoys. It scales with the preference's strength, up to 30 points (6 m) by default, half a step of priority, so it never outweighs one.
- **The table's order** (not built) adds a tiny amount, so that near ties go to the higher row (Kevin, 2026-12-26). It is a term in the same place: each top-level row is worth 3 points (0.6 m) more than the one below it, and the rows under one share out its 3 points in their own order. The whole table never spans more than 45 points, however many rows mods add, so it stays under one step of priority. Both numbers are tuning, beside the points per step.
- Discovery gating holds: the table never offers work the colonists haven't found, and its counts only count what they know.

## Recreation

Recreation is a top-level category of the table, with Socialize, Enjoy nature, and whatever later kinds of play the game adds as its rows. Its cells take the same settings as work, but they act on the recreation need's curve rather than on work: the higher a colonist's Recreation priority, the more readily they go and recreate while the need is still fairly full, the way a [Leisure block](./schedules.md#blocks) does for an hour. Its rows steer which kind: Socialize high and Enjoy nature low makes a colonist who seeks company.

The number moves the level they go at, 8 points of the need a step (`<seekPerStep>`). The default (on, 5) is the need's own seek level:

| Number | 1 | 2 | 3 | 4 | 5 | 6 | 7, 8, 9 |
|---|---|---|---|---|---|---|---|
| Goes below | 62 | 54 | 46 | 38 | 30 | 22 | 20 |

- 20 is where Recreation turns urgent, and it stays the floor: the numbers never move the urgent and critical levels, or what the need does there. So from 7 on they go only when the need pulls them. No number raises the level past halfway from the need's own to full, which matters only to a mod's need sought nearly full: at 100 they would go again as soon as it drains at all.
- Above its urgent level a need is an ordinary one at any number. It comes before work nobody ordered (stocking, tidying) and after work that is (a craft, a build, and the carrying for them). A colonist at 1 goes at 62 once they're free of that work, and doesn't drop it to go. Between two crafts of one order there is a moment with nothing on offer, up to a second, and a colonist past their level may set off in it and turn back; that is so at any number, and for any ordinary need.
- Two game hours of enjoying nature give back about 9 points net, so a colonist who goes at 62 comes back at 70 or so, and it's most of a waking day before they go again. The number decides how full the need is kept; what it takes to keep it there is much the same at any.
- They see it through once they've started: having passed the level, a change of the number, or forbidding it doesn't end it.
- One asleep goes by the need's own seek level, whatever the number: they aren't woken to play above it, and what else would wake them (a thirst, say) wakes them as it would with nothing set.
- A number for one kind of recreation moves the level for that kind, and is a score term between the kinds, 60 points a step as for work. A kind the table doesn't list counts as on. Between kinds only: the favourite scores as it would with nothing set and the others less, so Recreation at 1 doesn't put play ahead of a meal, a drink, or bed when those are wanted too.
- What the colonist feels doesn't move with it. Being bored, the mood it costs, and the colour of the bar in the dossier go by the need's own levels: the number is when the player sends them, not when they mind.

Forbidding it means they never go to recreate at all; for a colonist whose need still drains, that ends in a low-mood behavior (wandering off alone among them, which an urgent need they could meet would hold off), and for one with no such need (a robot), or whose need something else meets, it costs nothing.

**Some colonists insist.** A trait or a strong preference adds its own pull toward Recreation, or one of its rows, that the player's setting doesn't take away: a layabout who keeps drifting off to their afternoons however low the player sets it. Nothing is locked, and the player can still forbid it, but the colonist resents it, with a bad thought that grows the longer it lasts. The cell's hover names the trait ("Idle by nature").

## Schedules

Time of day is its own spec, [Schedules](./schedules.md), and it works through these priorities rather than beside them. A schedule block, such as a leisure hour, lowers the priority of every work row by a large amount for its duration; it doesn't switch work off. A colonist mid-task finishes it first, a haul included: nobody drops what they're carrying, or walks off a half-done job, because the clock ticked over. They stop taking new work once nothing they're in the middle of is left, and then the leisure the block is for outranks what's left.

## Who does a particular order

This table is standing instructions per kind of work. Naming who does one craft order, or works at one station or in one room, is set on the order, the station, or the room ([Skills](./skills.md), "Assignment"), not here.

## Defaults

A new colonist starts with what the player set in the Everyone column; where he never set it, every row is on, at the middle value. The colonists a game starts with join before anything is set, so all their rows are on. Their preferences already lean them toward what their backstory says they enjoy, so a former farmer drifts to the fields without the player setting anything; the player's settings start neutral.

A row added later (a new station, a mod) takes its parent's setting for each colonist.

## Data

The value behind a cell is a fine-grained priority the sim keeps per colonist per row (a float, or an int on a much wider range than 1 to 9), plus a forbid flag. The 1 to 9 the player sees, and simple mode's on, are mappings onto it set in data. The sim only stores rows the player has set; every other row reads its nearest set ancestor, so a colonist's priorities are small however big the tree grows.

## Related documents

- [Needs](./needs.md): Recreation, the need the Recreation rows act on
- [Schedules](./schedules.md): blocks of hours that raise or lower these priorities
- [Preferences](./preferences.md): the colonist's own likes and dislikes, of work and everything else
- [Priority Config](./priority-config.md): the score terms priorities and preferences add
- [Work Types Config](./work-types-config.md): the work entries and the table's rows as XML
- [Colonist task arbitration](../../../technical/colonist-task-arbitration.md): the rungs priorities sit inside
- [Queries and chains](../../../technical/queries-and-chains.md): work entries, root goals
- [Skills](./skills.md): the skill a cell shows
- [In-game screens](../../ui/screens/in-game.md): the dossier's Work Priorities button
