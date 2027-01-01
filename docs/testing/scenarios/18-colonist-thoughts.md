# Scenario 18: Colonist thoughts

**Status:** ready  
**Last verified:** 2026-12-25, steps 1 to 23, "A mod's need" 1 to 8 and 10, 11, "Entering by a dev switch" and "Pruning", on the round planet; the developer client steps (24 to 35, and 9 of "A mod's need") were not run

A colonist's thoughts show in the info panel's and the dossier's Log tabs, and the held ones with a mood
effect in the dossier's mood breakdown. Spec: [thoughts.md](../../design/game-systems/colonists/thoughts.md#where-it-shows-in-the-ui).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. Bob's id is in `/api/state?what=colonists`. Give thoughts with `/api/dev/thought?colonist=<id>&type=<type>`.

1. Pause (`/api/dev/time?speed=0`): the HUD clock stops.
2. Give Bob `slept_on_ground`: ok.
3. Give Bob `bottled_up` three times: each answers ok.
4. Give Bob `very_hungry`: ok.
5. Give Bob `ate_good_meal`: ok.
6. Click Bob's card: the info panel shows him.
7. Press the panel's LOG tab: Notable is picked, with one block per thought that has a mood effect, newest first, and none for very hungry.
8. Pick All: a very hungry block appears, with a feeling and no mood part.
9. Read the bottled up block: "Bottled up x3. Resigned. -6 mood, 1 day".
10. Read any block's first line: a "Day N, hh:mm" date.
11. Move the clock on to 07:00 (`/api/dev/time?set=07:00`), an hour or so past the landing: the HUD reads 07:00, and every block keeps its date.
12. Press the panel's eye button: the dossier opens on Bio.
13. Read the dossier's bounds in `/api/ui/tree`: note its width and height.
14. Press the dossier's LOG tab: Notable is picked, over the blocks step 7 showed.
15. Give Bob `very_hungry` 60 times: each answers ok.
16. Pick All: 50 blocks, and a "Show older" button under them.
17. Press "Show older": every thought shows, and the button is gone.
18. Open the NEEDS tab: the dialog keeps the size it opened at.
19. Set Bob's Hunger to 20 (`/api/dev/need?colonist=<id>&need=Hunger&value=20`) and run a second (`time?speed=1`, then `speed=0`): the breakdown shows a "Hunger" row of about -13.3.
20. Read the breakdown's need rows: one per need that is costing something, its label and cost, largest first, and no row for a need that costs nothing.
21. Read the breakdown's thought rows: one per held thought, its amount and time left (about an hour and a quarter under its length, the clock having moved to 07:00 at step 11 and hardly run since: "23 hours left" for a 1-day thought), largest amount first.
22. Read the Target row: 100 plus the need rows (or 0, when "Needs take mood to 0 at most" shows under them) plus the thought rows (-10, -6 and +5 for the scripted thoughts), within 0.1 for each row, or that sum on the "Clamped" note under it.
23. Close the dossier and open it on Bob again: it opens at the width and height step 13 noted, long log and all.
24. Open the developer client (`build/developer-client/index.html`, as a `file://` page) and its Dev Tools tab. The client talks to http://localhost:8081, so the tab steps apply to this game on its default port. That page is the built client; `apps/developer-client/index.html` is its source and does not open as a file. A Windows build makes it only when configured with `-DBUILD_DEVELOPER_CLIENT=ON`; `npm run build` in `apps/developer-client` makes the same page at `apps/developer-client/dist/index.html`.
25. Press Refresh: the colonist list and the thought types fill in.
26. Pick Bob in the colonist list: Give thought and Set attribute turn on.
27. Pick `Idle musing` in the thought list: it shows as picked.
28. Press Give thought: the feedback line reads `thought -> ` with `"created":true`.
29. In the panel's LOG tab pick All: an idle musing block is the newest.
30. Pick `strength` in the attribute list and set the value to 20: both show as picked.
31. Press Set attribute: the feedback line reads ok.
32. Read `/api/state?what=colonists`: Bob's `attributes.strength` is 20.
33. Open the need list: it lists Bob's needs by id as the state view's `needs` names them, `hunger` first and `temperature` last.
34. Pick `thirst`, set the value to 30, and press Set need: the feedback line reads ok, and Bob's `needs.thirst` is 30.
35. `/api/ui/lint` on each tab: `"count":0`.

### A mod's need

A separate run: a mod's behavior folder brings a need, and a creature file adds it to humans. Write only the staged copies beside the exe, as scenario 19 says.

1. Exit the game: `curl "http://127.0.0.1:8081/api/control?action=exit"` answers `"shutdown":"complete"`.
2. Write `build/apps/world-sim/RelWithDebInfo/assets/config/behaviors/stargazers/stargazing.xml` holding `<behavior id="stargazing" label="Stargazing"><need id="wonder" label="Wonder" seek="40" urgent="20" critical="5"><drains perGameMinute="0.02"/></need></behavior>`.
3. Write `build/apps/world-sim/RelWithDebInfo/assets/world/creatures/Human/stargazers.xml` holding `<creature><behavior id="stargazers/stargazing"/><moodCost need="wonder" cost="12"/></creature>`. It stands in for a mod's own folder: the loader reads no `<creature for="Human">` file there.
4. Launch `world-sim --scene=game --background --no-settings`: the game scene loads, and `/api/state?what=scene` names `game`.
5. Pause (`/api/dev/time?speed=0`), then read Bob in `/api/state?what=colonists`: `needs` lists the shipped eight and then `"wonder":100`.
6. Set Bob's Wonder to 0 (`/api/dev/need?colonist=<id>&need=wonder&value=0`): ok, and a "Wonder set" toast. Run a second (`time?speed=1`, then `speed=0`).
7. Click Bob's card: the info panel's needs list ends with a Wonder bar, empty.
8. Open the dossier's NEEDS tab: Wonder is under "Comfort" with Temperature, dimmed, since nothing meets it; the breakdown shows a "Wonder" row of -12.
9. In the developer client's Dev Tools tab press Refresh and pick Bob: the need list ends with `wonder`.
10. `/api/ui/lint` on the dossier: `"count":0`.
11. Exit the game and delete the two staged files: the staged config and human's folder match the source again.

### Entering by a dev switch

A fresh launch at the splash, `world-sim --background --no-settings`, port 8081.

1. `/api/control?action=scene&scene=game` while the splash shows: ok.
2. `/api/state?what=scene`: it names `gameloading`.
3. `/api/state?what=colonists` while it loads: a 404 naming no state provider.
4. `/api/state?what=scene`: the game still answers.
5. Once `/api/state?what=scene` names `game`: `/api/state?what=colonists` lists Bob with a `mood.band` name.
6. `/api/control?action=reload`: the loading scene shows, and a Quick Start world loads after it.

### Pruning

A separate run on a fresh launch with a small record: a limit of 60 prunes at 54 thoughts (0.9) and stops at 48 (0.8), and a thought is recent for 12 game hours (`recentDays="0.5"`). `ID` is Bob's id from `/api/state?what=colonists`, and giving a thought means `curl "http://127.0.0.1:8081/api/dev/thought?colonist=ID&type=<type>"`. Bob may have an idle musing of his own in a 20-hour skip, none or one in each skip, so the steps fill the record to a size rather than by a fixed count of thoughts.

1. Exit the game: `curl "http://127.0.0.1:8081/api/control?action=exit"` answers `"shutdown":"complete"`.
2. Write `build/apps/world-sim/RelWithDebInfo/assets/config/thoughts/mods/prune-test.xml` holding `<thoughts><tuning maxLineLength="73" maxSubjectNameLength="16" whileCheckMinutes="15"><kept limit="60" pruneStartsAt="0.9" pruneStopsAt="0.8" recentDays="0.5" trivialWeight="1" normalWeight="3"/></tuning></thoughts>`.
3. Launch `world-sim --scene=game --background --no-settings`: the game starts.
4. Pause (`/api/dev/time?speed=0`): the HUD clock stops.
5. Read Bob in `/api/state?what=colonists`: he has no `thoughts` field, which a colonist only has once he has had a thought.
6. Give Bob `accident_in_public`, `idle_musing`, and `very_hungry`: each answers ok, and `thoughts.recorded` is 3.
7. Run `for i in $(seq 40); do curl -s "http://127.0.0.1:8081/api/dev/time?skip=1h"; curl -s "http://127.0.0.1:8081/api/dev/thought?colonist=ID&type=very_hungry"; done`: `thoughts.recorded` is 43.
8. Skip 20 hours (`/api/dev/time?skip=20h`) and run a second (`time?speed=1`, then `speed=0`): the HUD clock moves on 20 hours.
9. Give Bob `slept_on_ground`: `thoughts.recorded` is 44, or 45 with an idle musing from the skip.
10. Skip 20 hours again and run a second: the HUD clock moves on 20 hours.
11. Give Bob `quenched` one at a time until `thoughts.recorded` is 53 (nine times with no idle musing, one fewer for each): each answers ok, and the count climbs by one each time, below the start size.
12. Give Bob `quenched` once more: `thoughts.recorded` is 48 and `merged` is 1.
13. Open Bob's info panel LOG tab and pick All: the oldest run of very hungry is one entry, "Very hungry x7. Annoyed." under a range of six hours such as "Day 1, 07:07 to Day 1, 13:07".
14. Scroll the same list: the accident, the first very hungry, every idle musing, slept on the ground, and every quenched given are all there, with 33 other very hungry blocks.
15. Run a second and open the dossier's NEEDS tab: the breakdown has the slept on the ground row, and Target matches `mood.target`.
16. Exit the game and delete `prune-test.xml`: the staged config folder matches the source again.
