# Work Types Configuration

**Status:** Shipped

What colonists can be asked to do is XML in `assets/config/work/`: work entries, which say how a kind of work is done, and
the rows of the [work priorities](./work-priorities.md) table, which say what the player calls it. Any file in the folder
may hold either. The attributes of both are in [Queries and chains](../../../technical/queries-and-chains.md#work).

## Work entries

A `<work>` entry names the kind of goal it serves, the chain that does it, the query that finds what it takes, its rung, its
skill, and the text the player reads:

```xml
<work id="chop_marked" goal="marked" mark="chop" category="gathering" rung="committed_work" stopsWhenWithdrawn="true"
      label="Chopping {source}" card="Chopping">
  <source query="marked_thing"/>
  <chain id="cut_marked" withoutHauling="cut_and_leave"/>
</work>
```

`withoutHauling` names the chain a colonist runs when he may not carry the goods in: he leaves them where he cut them.

## Rows

`tree.xml` is the table: `<row>`s inside `<row>`s to any depth, in the order the player sees them. A row's `<match>`es say
which tasks fall under it, by the work entry and whatever else tells them apart: what the work is for, the station, the
recipe or its skill, the item carried or its category, the kind of cut.

```xml
<row id="gathering" label="Gathering">
  <row id="fell_trees" label="Fell trees" doing="felling trees">
    <match work="cut_for_goal chop_marked" cut="chop"/>
  </row>
</row>
```

A task falls under one row, the narrowest that fits it. With none, it is the row its work entry's `category` names, so every
piece of work is somewhere in the table. A label is what the player reads, so it is plain words: "Fell trees", never the id.
`doing` says it of a colonist, for a sentence such as "Colonist is felling trees" on the
[Conditions screen](./clothing/screens.md#conditions). A row without one reads "Colonist is at work: Fell trees".

A row ships once there is work behind it.

## Adding a row

A mod's file adds a row under any other by naming its `parent`, and needs no code. A kiln's supply, under Supply, Workbenches:

```xml
<colonyWork>
  <row id="supply_kiln" parent="supply_workbenches" label="Kiln">
    <match work="haul_pile carry_in pull_from_container" station="Kiln"/>
  </row>
</colonyWork>
```

A top-level `<row>` with no `parent` is a new group at the end of the table. Nothing replaces a shipped row or entry: an id
used twice is a load error, and so are two rows asking the same of a task.

## Related Documents

- [Work Priorities](./work-priorities.md): the player's table
- [Task Registry](./task-registry.md): the goals work is offered for
- [Skills](./skills.md)
- [Entity Capabilities](../world/entity-capabilities.md)
- [Task Chains](./task-chains.md)
