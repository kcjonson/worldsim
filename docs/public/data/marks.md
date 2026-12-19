# Marks

## Summary

A mark is the player asking for a thing to be worked: a tree chopped, a bush harvested, a rock mined. Each kind of mark is declared once, and every harvestable names the kind that takes it with its `order` attribute ([Asset definitions](asset-definitions.md#harvestable)). The work that carries out a mark of each kind is an ordinary work entry with `goal="marked"`.

## Where the files live

- `assets/config/orders/marks.xml`. Any XML file in `assets/config/orders/` is read; its root element is `<orders>`, and a `<mark>` element in it declares one kind.
- The work for each kind: `assets/config/work/orders.xml`.

## Elements

### mark

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| id | string | - | - | - | yes | The kind's id, which a harvestable's `order` and a work entry's `mark` name. |
| label | string | - | - | - | yes | The player's name for the order (Chop). |
| verb | string | - | empty | text with `{source}` | no | What a colonist doing it is shown as doing (Chopping {source}). |
| icon | string | - | - | an icon in the UI icon set | yes | The badge and button icon. |
| colour | string | - | empty | a theme colour name | no | The badge colour. |
| on | string | - | - | harvestable | yes | The capability a thing needs for this kind to take it. |
| action | string | - | - | an action id | yes | The action that does the work (harvest). |
| row | string | - | - | - | yes | The work-priorities row the kind's work falls under (fell_trees, foraging, mine). |

`<mark>` takes no child element.

### work goal="marked"

A work entry in `assets/config/work/` whose `goal` is `marked` names the kind it does with `mark="<id>"`, and is offered once for each mark of that kind. Its source query reads the marked thing with `<from goal="marked"/>`. A work entry with any other goal leaves `mark` out.

## Example

```xml
<orders>
  <mark id="chop" label="Chop" verb="Chopping {source}" icon="axe" colour="mark.chop"
        on="harvestable" action="harvest" row="fell_trees"/>
</orders>
```

```xml
<colonyWork>
  <work id="chop_marked" goal="marked" mark="chop" category="gathering" rung="committed_work"
        label="Chopping {source}" card="Chopping">
    <source query="marked_thing"/>
    <chain id="cut_marked"/>
  </work>
</colonyWork>
```

The `marked` query fact is 1 for a thing the player marked and 0 otherwise, so a query can weigh marked sources up: `cut_for_goal` has `<weigh fact="marked" by="300"/>`. `<MarkBonus><bonus>` in `assets/config/arbitration/priority-tuning.xml` is the score marked work gains within its rung (60).
