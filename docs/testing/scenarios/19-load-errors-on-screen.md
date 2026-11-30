# Scenario 19: Load errors on screen

**Status:** ready  
**Last verified:** 2026-11-29

A broken config file stops the game load with the error that names it on screen, so a modder sees what is wrong without the log. A structural fault in a creature folder (a file of the wrong kind, an unreadable file) stops it at the asset check, on the splash or, after a `--scene` jump, on the loading scene; a missing kind, a bad value, or a broken behavior library entry stops it at the config load, on the loading scene. Spec: [config-loading.md](../../technical/config-loading.md#where-load-errors-surface).

---

## Steps

Edit only the staged copies beside the exe, the human's folder `build/apps/world-sim/RelWithDebInfo/assets/world/creatures/Human/` and the config folder `build/apps/world-sim/RelWithDebInfo/assets/config/`, never the source folders `assets/world/creatures/Human/` and `assets/config/`. "The staged `eating.xml`" is `config/behaviors/human/eating.xml` in the staged folder, "the source `eating.xml`" the one in the source folder, and likewise for every other file. Launch `world-sim --background --no-settings --http-port <PORT>` (RelWithDebInfo) from `build/apps/world-sim/RelWithDebInfo/`: the game load reads `assets/config` and the human's folder from the working directory, so a launch from anywhere else reads another copy and loads cleanly. `/api/state?what=scene` reads the top scene's `failed` and `errors`.

1. In the staged `eating.xml`, set the hunger need's `seek` to `"abc"`.
2. Launch the game.
3. Wait for the splash to finish: Enter Expedition is enabled.
4. Click Enter Expedition, then Quick Start: the loading scene shows a "Loading failed" panel in place of the bar.
5. Read the panel: `[behaviors] human/eating.xml: <need id="hunger"> seek must be a number, got "abc"` in red.
6. Read under it: "Full log:" and a path under `%TEMP%\world-sim\logs\`, which exists.
7. `/api/state?what=scene`: `failed` is true and `errors` holds the same message.
8. `/api/ui/lint`: `"count":0`.
9. Press Esc: the main menu.
10. Set the hunger need's `urgent` and `critical` to `"xyz"` too.
11. Set the `urgent` of the thirst need (`common/drinking_at_water.xml`), the energy need (`human/sleeping.xml`), the bladder and digestion needs (`human/relieving.xml`), the hygiene need (`human/washing.xml`), the recreation need (`human/enjoying_nature.xml`), and the temperature need (`human/temperature.xml`) to `"xyz"`.
12. Click Quick Start again: five messages, then "and 5 more", the messages scrolling inside the panel if they don't all fit.
13. `/api/ui/lint`: `"count":0`.
14. `/api/control?action=scene&scene=game`: the loading scene shows the same "Loading failed" panel.
15. `/api/state?what=scene`: it names `gameloading`, with `failed` true.
16. `/api/control?action=exit`.
17. Copy the source `config/behaviors` folder over the staged one.
18. Write a staged `herd.xml` in the human's folder holding `<Herd/>`.
19. Launch as in step 2, with `--scene=game` added: the asset check stops the load, and the loading scene shows the "Loading failed" panel with `Human: [creatures] herd.xml: the root element <Herd> is not one a creature folder holds (<Mood>, <Memory>, <Traits>, <Attributes>, <creature>, <behavior>)`.
20. `/api/state?what=scene`: it names `gameloading`, `failed` is true, and `errors` holds exactly that one message.
21. `/api/control?action=exit`.
22. Launch as in step 2: the splash shows the same "Loading failed" panel with the same one message, and `/api/state?what=scene` names `splash` with `failed` true.
23. `/api/control?action=exit`, then delete the staged `herd.xml`.
24. Write a staged `needs.xml` in the human's folder holding `<Needs><Need name="Hunger" seek="50" urgent="25" critical="10" cost="25"/></Needs>`, the file a human's needs once came from.
25. Launch as in step 19: the asset check stops the load with exactly one message, `Human: [creatures] needs.xml: the root element <Needs> is not one a creature folder holds (<Mood>, <Memory>, <Traits>, <Attributes>, <creature>, <behavior>)`.
26. `/api/control?action=exit`, then delete the staged `needs.xml`.
27. Delete the staged `memory.xml`.
28. Launch as in step 19: the asset check passes and the config load fails; the loading scene's panel shows, and `errors` holds, exactly one message, `[creatures] creatures/Human: no file has a <Memory> root`.
29. `/api/control?action=exit`, then copy the source `memory.xml` back to the staged folder.
30. In the staged `mood.xml`, delete the `</Mood>` closing tag.
31. Launch as in step 19: the asset check stops the load; the loading scene's panel shows, and `errors` holds, exactly one message, `Human: [creatures] mood.xml: not readable XML: Start-end tags mismatch`.
32. `/api/control?action=exit`, then copy the source `mood.xml` over the staged `mood.xml`.
33. In the staged folder `config/behaviors/human/`, write a `sample.xml` holding `<behavior id="sample"><idle chain="go"/><chain id="go"><go query="nowhere"/></chain></behavior>`, and a staged `config/actions/stray.xml` holding `<Actions/>`.
34. Launch as in step 19: the asset check passes and the config load fails; the loading scene's panel shows, and `errors` holds, exactly one message, `[actions] stray.xml: the root element is not <actions>`. The broken reference in `sample.xml` is left out of it: references are resolved only once every file reads clean.
35. `/api/control?action=exit`, then delete the staged `stray.xml`.
36. Launch as in step 19: the loading scene's panel shows, and `errors` holds, exactly one message, `[behaviors] human/sample.xml: <chain id="go"> step 1 <go> query "nowhere" names no query`.
37. `/api/control?action=exit`. In the staged `sample.xml`, add `script="go.lua"` to the `<chain>`.
38. Launch as in step 19: exactly one message, `[behaviors] human/sample.xml: <chain id="go"> script must be left out; it is reserved for a Lua hook that runs nothing yet, got "go.lua"`.
39. `/api/control?action=exit`, then delete the staged `sample.xml`; the shipped behavior files stay in the folder.
40. In the staged `Human.xml`, change the `<creature>` block's `mood="true"` to `mood="maybe"`.
41. Launch as in step 19: the asset check passes (the asset registry reads nothing of the `<creature>` block) and the config load fails with exactly one message, `[creatures] Human/Human.xml: <creature> mood must be true or false, got "maybe"`.
42. `/api/control?action=exit`, then copy the source `Human.xml` over the staged `Human.xml`.
43. In the staged `Human.xml`, delete the row `<moodCost need="hunger" cost="25"/>`.
44. Launch as in step 19: exactly one message, `[creatures] Human/Human.xml: <creature> need "hunger" has no <moodCost>; a creature with mood gives every need a cost`.
45. `/api/control?action=exit`, then copy the source `Human.xml` over the staged `Human.xml`.
46. In the staged `Human.xml`, delete the rows `<behavior id="human/washing"/>` and `<moodCost need="hygiene" cost="15"/>`.
47. Launch as in step 19: exactly one message, `[creatures] Human: has no need "hygiene", which the sim tracks for every colonist`.
48. `/api/control?action=exit`, then copy the source `Human.xml` over the staged `Human.xml`.
49. In the staged `config/thoughts/needs.xml`, change the first `need="hunger"` to `need="Hunger"`.
50. Launch as in step 19: exactly one message, `[thoughts] needs.xml: thought 'getting_peckish' source 1: no need is called 'Hunger'`.
51. `/api/control?action=exit`, then copy the source `config/thoughts/needs.xml` over the staged one.
52. Write a staged `config/arbitration/rungs.xml` holding `<arbitration/>`.
53. Launch as in step 19: exactly one message, `[arbitration] arbitration: 2 files; one file declares the ladder and the bonuses (priority-tuning.xml, rungs.xml)`.
54. `/api/control?action=exit`, then delete the staged `rungs.xml`.
55. Write a staged `config/actions/extra.xml` holding `<actions><action id="bash" seconds="1" interruptable="false"><damage amount="2"/></action></actions>`.
56. Launch as in step 19: exactly one message, `[actions] extra.xml: <action id="bash"> effect 1 <damage> lowers a condition, which nothing in the sim has`.
57. `/api/control?action=exit`, then delete the staged `extra.xml`.
58. `diff -r assets/world/creatures/Human build/apps/world-sim/RelWithDebInfo/assets/world/creatures/Human` and `diff -r assets/config build/apps/world-sim/RelWithDebInfo/assets/config` print nothing.
59. Launch as in step 19: the game scene loads, and `/api/state?what=scene` names `game`.
60. `/api/control?action=exit`.
