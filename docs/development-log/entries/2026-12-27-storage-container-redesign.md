# 2026-12-27 - The storage container panel and dialog, redesigned

## Summary

A selected storage container now shows whose it is, how full it is, what's in it, and what it's calling for. Its dialog has two tabs: Configuration, one table of rules edited in place, and Contents, everything inside, one row for each stack of things that are exactly alike. A garment or tool can be opened from there into its own panel. This is WOR-1286, the storage container redesign.

The rules changed with it. A rule for Wood no longer stops the container taking the rest of Raw Materials, one item can be ruled out while its category is taken, and a category's minimum and maximum are totals over everything under it, which colonists gather for.

## Details

- `StorageLevels` in `libs/sim/ecs` is the one place that says how much room a container has, how much it's short, and what it can spare. An item's numbers and its category's hold side by side, and what's on the way counts before the two are combined, since one item uses up the category's room for every other. Only priority carries down from a category to its items.
- Owned things count like any other, in Current and toward minimums. An owned container asks nobody for anything, so it has no Calling for and no Minimum.
- Each tab has one row model, `StorageConfigDialogModel` for rules and `StorageContents` for what's inside, read again as the game runs. Rows are kept by key and updated in place, so focus, an open menu, scroll, and a half-typed number survive goods arriving.
- The panel and the Configuration tab count what's on the way with the same `StorageArrivals`, 5 times a second and at once when the contents change, so a delivery never shows both inside and on its way.
- Lists draw a garment's own art at the detail level nearest its size. There are no separate icons.
- A storage minimum or maximum selects its number on focus, so typing replaces it (WOR-1867). That's `selectAllOnFocus` and `selectAll()` in sitka v0.4.0, pinned through salal v0.49.0, and the world seed and the asset manager's turn field use it too.
- Deleted: the three-column dialog, its item selection, and the Add Rule form.
- The storage scenarios are rewritten for the new panel and dialog (WOR-1835).

Pull requests 928, 937, and 938 (design), 939, 941, 945, 947, 950, and 952. WOR-1867 and WOR-1835 are on `feat/WOR-1867-number-fields-and-scenarios`.

## Related Documentation

- [Storage container](../../design/ui/screens/storage-container.md)
- [Storage system](../../design/features/storage-system.md)

## Next Steps

- WOR-1865: Two small gaps in how a category's minimum is cut for
- WOR-1866: A colonist's work decision gets slower with every storage container, and nothing spreads decisions over frames
- WOR-1858: Garment art that reads at list size
