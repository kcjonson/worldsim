# Marks

## Summary

A mark is the player asking for a thing to be worked: a tree chopped, a bush harvested, a rock mined, an animal hunted. A build site marks what stands or lies on its ground the same way. Each kind of mark is declared once, and every harvestable names the kind that takes it with its `order` attribute ([Asset definitions](asset-definitions.md#harvestable)); a creature with the `huntable` capability ([Asset definitions](asset-definitions.md#huntable)) takes the kind that is `on="huntable"`. The work that carries out a mark of each kind is an ordinary work entry with `goal="marked"`.

## Where the files live

- `assets/config/orders/marks.xml`. Any XML file in `assets/config/orders/` is read; its root element is `<orders>`, and a `<mark>` element in it declares one kind.
- The work for each kind: `assets/config/work/orders.xml`.

## Elements

### mark

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| id | string | - | - | - | yes | The kind's id, which a harvestable's `order`, a work entry's `mark`, and a work table row's `<match cut>` name. |
| label | string | - | - | - | yes | The player's name for the order (Chop). |
| icon | string | - | - | an icon in the UI icon set | yes | The badge and button icon. |
| colour | string | - | - | a theme colour token name (mark-chop) | yes | The badge's plate colour. |
| on | string | - | - | a capability: harvestable, huntable, carryable | yes | The capability a thing needs for this kind to take it. A kind on `huntable` marks a creature, and its mark follows the creature as it moves. |
| regionOnly | boolean | - | false | true, false | no | Only a build site clearing its ground, or a part of a floor to be taken up, places this kind, on a thing that nothing harvests and that has the `on` capability, or on a crate; the player is never offered it. Its work lifts the thing and drops it at the `destination`, the ground the site picked. |

`<mark>` takes no child element.

### work goal="marked"

A work entry in `assets/config/work/` whose `goal` is `marked` names the kind it does with `mark="<id>"`, and is offered once for each mark of that kind. Its `label` and `card` are what a colonist doing it is shown as doing, and its chain names the action that does the work; `stopsWhenWithdrawn="true"` stops a cut under way when the player takes the mark off. Its source query reads the marked thing with `<from goal="marked"/>`: the thing when the colonist remembers it, or a marked creature he has seen, where it stands now. A work entry with any other goal leaves `mark` out.

## Example

```xml
<orders>
  <mark id="chop" label="Chop" icon="axe" colour="mark-chop" on="harvestable"/>
</orders>
```

```xml
<colonyWork>
  <work id="chop_marked" goal="marked" mark="chop" category="gathering" rung="committed_work" stopsWhenWithdrawn="true"
        label="Chopping {source}" card="Chopping">
    <source query="marked_thing"/>
    <chain id="cut_marked" withoutHauling="cut_and_leave"/>
  </work>
</colonyWork>
```

`withoutHauling` names the chain run instead by a colonist whom the player lets carry the goods nowhere. It goes only on work whose own chain starts by harvesting. The chain it names must start by harvesting too, end in `<drop to="ground"/>`, and name no `inbound` or `in_flight` claim, so the goods lie where they were cut for someone else to haul. Leave it out and he keeps them.

The `marked` query fact is 1 for a thing the player marked and 0 otherwise, so a query can weigh marked sources up: `cut_for_goal` has `<weigh fact="marked" by="9000"/>` beside `<weigh fact="trip_seconds" by="-1"/>`, so a marked tree wins over an unmarked one, or a loose pile of the same goods, whose trip is up to 9,000 game seconds shorter, which is 300 m of walk. `<MarkBonus><bonus>` in `assets/config/arbitration/priority-tuning.xml` is the score marked work gains within its rung (60).
