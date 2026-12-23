# 2026-12-23 - Game start spec: scenarios, crew, story scenes, landing, and tutorial

## Summary

The start of the game is now designed as one story, from New Game to the first night indoors. It covers three ships and a custom option, a full crew editor, three story scenes in custom art with a narrator, a landing whose information depends on the ship and crew, the crash site, a reusable story panel, and a tutorial. Design only, apart from the list of ship names; nothing reads it yet.

## Details

- `docs/design/features/game-start/` replaces `game-start-experience.md`: an overview and a doc for each part. Each doc ends with an addendum of what was decided and what was turned down.
- `docs/design/backstory.md` settles the forbidden zone as the setting for all three ships. The settings considered before it moved to an addendum in `game-overview.md`.
- `assets/config/scenarios/ship-names.xml` holds eight names for each of the three ships. A new game picks one at random, and the opening texts take it as `{ship}`.
- `scenario-select.md` and `party-selection.md` are rewritten for the new screens. Their old mocks are gone, and new ones are still to be drawn.
- `landing-site.md` now covers planet settings and site picking as the one screen they already are in the game, and `world-generation.md` is folded into it. The change from the built screen is that it opens on the default planet with a site picked.
- Smaller updates where a system is touched: farming, mood, needs, skills, attributes, memory, and the in-game screen's lesson panel.

## Related Documentation

- [Game start](../../design/features/game-start/README.md)
- [Backstory](../../design/backstory.md)

## Next Steps

Mocks for the scenario and crew screens, then technical specs for the scene player and the crash site.
