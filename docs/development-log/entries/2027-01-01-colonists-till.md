# 2027-01-01 - Colonists till a field

## Summary

Colonists till a drawn field strip by strip, walking along with the work, and the ground stays tilled (WOR-1890). The work table has a Plant row in a Farming group under Food, and a field's panel reads how much of it is tilled.

## Details

- The work is a stretch: one open length of a strip, kept beside the worked ground until its worker no longer claims the strip, then joined to it. Ending it needs no message from whatever called them away, since the claim goes with the task.
- `<till>` advances by the game time it is handed, a half metre at a time. Each half metre is looked at as the work comes to it, so a pile dropped ahead since the last round stops them, and that half metre stays closed until the pile is gone.
- The worker moves only where the whole way is clear ground with no wall across it. Testing the far end alone would have let a long tick put them inside a trunk or past a wall. Someone who can't keep up falls behind, and out of reach of the work their chain ends.
- An end they can't get near to is kept as one they have no way to, like any refused route. Without that they would begin there, stop under 20 mm on, and be offered the same end for ever.
- A Till goal hangs under its field's goal, so the count of open work finds it by its type; the other goals are counted by their roots.
- The panel's share counts ground something lies on as still to till, so it reads 100% only once all of the field is done.
- The design's listing had `ages="false"` on the work entry. There is no such attribute, as no work gains by its goal's age.

## Related Documentation

- [Ground state and strips](../../technical/ground-state-and-strips.md)
- [Scenario 65: Till a field](../../testing/scenarios/65-till-a-field.md)

## Next Steps

- Run scenario 65, which nobody has yet
- Crops, and sowing them (step 4 of the first farm)
