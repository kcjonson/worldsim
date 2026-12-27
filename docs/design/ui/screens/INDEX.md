# Screens

The pre-game flow runs linearly: Splash, then Main Menu, then scenario, crew, and landing, with a story scene between each. Making a different planet is part of the landing screen, and optional. The whole sequence, and the scenes, are in [Game start](../../features/game-start/README.md). In-game is a separate surface; the player reaches it either via "Continue" from the main menu or at the end of the setup flow.

## Pre-game flow (in order)

- [Splash](./splash.md) — boot sequence and loading screen; transitions to Main Menu when ready
- [Main Menu](./main-menu.md) — top-level navigation: new game, continue, load, settings, credits, exit
- [Scenario select](./scenario-select.md): choose the ship, and any easing options
- [Party selection](./party-selection.md): the crew editor
- [Landing site](./landing-site.md): land where the marker is, move it, or generate a different planet

## In-game

- [In-game](./in-game.md) — the colony HUD: world view, colonist roster, minimap, storage, task queue, command bar, and colonist dossier dialog
- [Storage container](./storage-container.md): the panel of a selected storage container, and its dialog, with Configuration and Contents tabs

## Related

- [Design language](../design-language.md)
- [Components](../design-system/components.md)
- [Game systems — equipment](../../game-systems/colonists/equipment.md)
