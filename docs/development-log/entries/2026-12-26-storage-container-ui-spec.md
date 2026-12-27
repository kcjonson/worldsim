# 2026-12-26 - Storage container UI spec

## Summary

A storage container's panel is designed as a compact summary (how full, what's in it, what it calls for), and its rules as one table edited in place. Design only.

## Details

- `docs/design/ui/screens/storage-container.md` is new and covers the panel, picking one garment or tool out of a container, the Configure dialog, and a container somebody owns.
- `storage-system.md`: giving one item a rule no longer stops the container taking the rest of its category, and an item can be ruled out by name while its category is taken. The rule model has no way to say the second yet.
- The clothing screens' open question of how to select a garment inside a container is answered.

## Related Documentation

- [Storage container](../../design/ui/screens/storage-container.md)
- [Storage system](../../design/features/storage-system.md)

## Next Steps

The build: the rule model's change, the panel, the dialog, then the test scenarios that click through today's one.
