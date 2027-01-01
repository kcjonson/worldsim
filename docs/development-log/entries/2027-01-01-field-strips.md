# 2027-01-01 - Strips a colonist can choose and claim

## Summary

The simulation now keeps the open strips of every drawn field, and a colonist can choose one, claim it, and keep it (WOR-1889). Nobody is given tilling yet, so a player sees nothing new.

## Details

- The clearing's round, which already went over a field tile by tile, also tells what ground is taken there and by what. `StripSystem` cuts the field into strips round that, a fixed number an update, and cuts again only what changed.
- A strip is known by its field, rows, band, and segment, never by its place in a list, so a claim holds however the strip is cut.
- A decision ranks strips by the walk over what there is to do on them, with a small lean towards storage, and asks the one he holds first.
- A field behind walls (WOR-1966): joined ground reads walls as open, so each refused route used to rule out one strip end of about 1,100 a hectare. Now one walk over the ground after a refusal tells all the ends he has no way to. The first design drew a shape round the closed ground, which would have shut the open strips in the notch of an L too.
- The first version made the clearing's round 2.2 times as dear, 0.28 ms an update where it had been 0.13, because it built and compared every plant's outline again each time. A tile now keeps what it read, with the versions of everything that was read from, and reads again only when one moved (WOR-1970): 0.013 ms. What has no version is read every time. A test makes 400 random changes and compares with a fresh clearing after each.
- Both costs of a large field are spread over updates by count, never by time (WOR-1969): the ground at strips' ends is asked about 200 ends an update, and the walk for what walls shut out goes 2,000 steps an update. What either has found stands only while what it read has not changed.
- Only large fields showed some faults: one over 20 m crashed until the review found it. The tests now have one of 100 by 100 m and one of 200 by 3 m.

## Related Documentation

- [Ground state and strips](../../technical/ground-state-and-strips.md)
- [Fields architecture](../../technical/fields-architecture.md)

## Next Steps

- WOR-1888: the look of tilled ground
- WOR-1890: colonists till a field
