# 2026-12-28 - Worked ground, and the strips a field is cut into

## Summary

The simulation can now remember ground that has been worked, as exact shapes, and cut a field into the strips colonists will work it by. Nobody tills yet and nothing is drawn: this is the first piece of tilling, WOR-1886.

## Details

- `fields::WorkedGround` belongs to `GameSimulation`, beside the fields, and knows nothing of them. Ground is kept by the axes it was worked in, so removing a field or turning its rows changes nothing.
- Those axes are the field's rows (`RowAxes`): whole millimetres along them and across, from the field's first corner. The design had the frame's own axes, where every line between strips on a turned field is slanted and rounds. Along the rows they're whole numbers, and two pieces of work share an edge exactly.
- `StripCutter` gives the open ground of one strip, 1 by 10 m, cut from only the corners about it. A test checks that a strip comes to the same corners alone or with every other strip already worked.
- What counts as done though it isn't worked: anything under 2 cm wide on average, or under 0.01 m2. Rounding leaves such crumbs, and they're never offered or kept as holes.
- `geometry::snapRounded`, which walls and assets use too, now runs on the hot points the globe's cutter uses, and no longer tries every pair of edges. Its crossings are exact. Of 180,000 random draws compared, 4 came out a millimetre different, each a crossing less than half a nanometre short of a half that the old rounding had pushed over it.
- The checksum's fields part covers the worked ground, so a recording made while the dev verb `till` is used says it won't play out the same.

## Related Documentation

- [Ground state and strips](../../technical/ground-state-and-strips.md)
- [Dev server verbs](../../testing/README.md)

## Next Steps

- WOR-1888: the look of tilled ground
- WOR-1889: strips as something to choose
