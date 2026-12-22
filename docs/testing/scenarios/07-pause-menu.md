# Scenario 07: In-game pause menu

**Status:** ready  
**Last verified:** 2026-12-22 (steps 9 to 14, after Quick Start straight from the launch); 1 to 4 as of 2026-11-17, 5 to 8 as of 2026-10-31, unchanged

Escape and the top bar's Menu button open the pause menu over the game, which pauses the sim until it closes. Escape first takes back whatever is open, in hand, or selected.

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. `/api/state?what=time` reads `speed` and `paused`, and its `simulationSeconds` stands still while paused.

1. Press Escape: a dialog titled Menu, kicker PAUSED, over the dimmed world; `paused` is `true`; Resume has focus (`/api/ui/tree`).
2. Look at the rows: Resume, Settings, Main Menu and Quit Game lit, Save and Load dimmed. Click Save: nothing happens.
3. Click Settings: the Settings scene shows (`/api/state?what=scene` lists `settings` over `game`). Press Escape: the game is back with the menu still open, `paused` still `true`.
4. Press Space: the dialog closes; `paused` is `false`.
5. Press 3, then Escape twice: the menu opens, then closes; `speed` is 3, not paused.
6. Press Space to pause, then Escape twice: the menu opens, then closes; `paused` stays `true`. Space again: `paused` is `false`.
7. Click the top bar's pause button (`top_bar_pause`): `paused` is `true`, and nothing has focus (`/api/ui/tree`). Space: `paused` is `false`.
8. Click the top bar's Menu button (`top_bar_menu`): the menu opens. Click Main Menu: the main menu scene shows.
9. Quick Start back in. Click a tree: its panel opens. Press Escape: the panel closes, the tree's outline goes, and no menu opens. Press Escape again: the menu opens. Escape closes it.
10. Click a colonist, then his panel's eye button: his dossier opens. Press Escape: the dossier closes and he is still selected. Press it again: his panel closes.
11. Click a colonist and press Draft on his panel. Press Escape: Draft is offered again (he is his own again) and he is still selected. Press it again: his panel closes.
12. Click a tree, then pick Build and Wall. Press Escape: `tool` in `/api/state?what=drawing` is `none`, with the tree still selected. Press it again: the tree's panel closes.
13. Click a colonist and press T: his task list opens over his panel. Press Escape: the list closes and he is still selected. Press it again: his panel closes.
14. Click the Tasks header, then the Storage header, under the minimap: both open. Click a tree, then pick Build and Wall. Press Escape: the tool ends, with both panels open and the tree selected. Again: the tree's panel closes. Again: Tasks folds. Again: Storage folds. No menu has opened.
15. Escape, then click Quit Game: the window closes and the process exits.
