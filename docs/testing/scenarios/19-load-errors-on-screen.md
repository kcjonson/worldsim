# Scenario 19: Load errors on screen

**Status:** ready  
**Last verified:** 2026-12-25, steps 1 to 55, on the round planet

A broken config file stops the game load with the error that names it on screen, so a modder sees what is wrong without the log. A structural fault in a creature folder (a file of the wrong kind, an unreadable file) stops it at the asset check, on the splash or, after a `--scene` jump, on the loading scene; a missing kind, a bad value, or a broken behavior library entry stops it at the config load, on the loading scene. Spec: [config-loading.md](../../technical/config-loading.md#where-load-errors-surface).

---

## Steps

Edit only the staged copies beside the exe, the human's folder `build/apps/world-sim/RelWithDebInfo/assets/world/creatures/Human/` the config folder `build/apps/world-sim/RelWithDebInfo/assets/config/`, and for steps 53 to 55 the oak's folder `build/apps/world-sim/RelWithDebInfo/assets/world/flora/OakTree/`, never the source folders `assets/world/creatures/Human/`, `assets/config/` and `assets/world/flora/OakTree/`. "The staged `eating.xml`" is `config/behaviors/human/eating.xml` in the staged folder, "the source `eating.xml`" the one in the source folder, and likewise for every other file. Launch from the repo root, `build/apps/world-sim/RelWithDebInfo/world-sim --background --no-settings --http-port <PORT>`: the game load reads the copies staged beside the exe. Step 4 loading cleanly means it read the source tree's, which a launch from there would find. `/api/state?what=scene` reads the top scene's `failed` and `errors`.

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
14. `/api/control?action=exit`, then copy the source `config/behaviors` folder over the staged one.
15. Write a staged `herd.xml` in the human's folder holding `<Herd/>`.
16. Launch as in step 2, with `--scene=game` added: the asset check stops the load, the loading scene shows the "Loading failed" panel, `/api/state?what=scene` names `gameloading` with `failed` true, and `errors` holds exactly one message, `Human: [creatures] herd.xml: the root element <Herd> is not one a creature folder holds (<Mood>, <Memory>, <Traits>, <Attributes>, <creature>, <behavior>) (creatures/Human)`.
17. `/api/control?action=exit`, then launch as in step 2: the splash shows the same "Loading failed" panel with the same one message, and `/api/state?what=scene` names `splash` with `failed` true.
18. `/api/control?action=exit`, then delete the staged `herd.xml`.
19. Delete the staged `memory.xml`.
20. Launch as in step 16: the asset check passes and the config load fails; the loading scene's panel shows, and `errors` holds, exactly one message, `[creatures] creatures/Human: no file has a <Memory> root`.
21. `/api/control?action=exit`, then copy the source `memory.xml` back to the staged folder.
22. In the staged `mood.xml`, delete the `</Mood>` closing tag.
23. Launch as in step 16: the asset check stops the load; the loading scene's panel shows, and `errors` holds, exactly one message, `Human: [creatures] mood.xml: not readable XML: Start-end tags mismatch (creatures/Human)`.
24. `/api/control?action=exit`, then copy the source `mood.xml` over the staged `mood.xml`.
25. In the staged folder `config/behaviors/human/`, write a `sample.xml` holding `<behavior id="sample"><idle chain="go"/><chain id="go"><go query="nowhere"/></chain></behavior>`, and a staged `config/actions/stray.xml` holding `<Actions/>`.
26. Launch as in step 16: the asset check passes and the config load fails; the loading scene's panel shows, and `errors` holds, exactly one message, `[actions] stray.xml: the root element is not <actions>`. The broken reference in `sample.xml` is left out of it: references are resolved only once every file reads clean.
27. `/api/control?action=exit`, then delete the staged `stray.xml`.
28. Launch as in step 16: the loading scene's panel shows, and `errors` holds, exactly one message, `[behaviors] human/sample.xml: <chain id="go"> step 1 <go> query "nowhere" names no query`.
29. `/api/control?action=exit`. In the staged `sample.xml`, add `script="go.lua"` to the `<chain>`.
30. Launch as in step 16: exactly one message, `[behaviors] human/sample.xml: <chain id="go"> script must be left out; it is reserved for a Lua hook that runs nothing yet, got "go.lua"`.
31. `/api/control?action=exit`, then delete the staged `sample.xml`; the shipped behavior files stay in the folder.
32. In the staged `Human.xml`, change the `<creature>` block's `mood="true"` to `mood="maybe"`.
33. Launch as in step 16: the asset check passes (the asset registry reads nothing of the `<creature>` block) and the config load fails with exactly one message, `[creatures] Human/Human.xml: <creature> mood must be true or false, got "maybe"`.
34. `/api/control?action=exit`, then copy the source `Human.xml` over the staged `Human.xml`.
35. In the staged `Human.xml`, delete the row `<moodCost need="hunger" cost="25"/>`.
36. Launch as in step 16: exactly one message, `[creatures] Human/Human.xml: <creature> need "hunger" has no <moodCost>; a creature with mood gives every need a cost`.
37. `/api/control?action=exit`, then copy the source `Human.xml` over the staged `Human.xml`.
38. In the staged `Human.xml`, delete the rows `<behavior id="human/eating"/>` and `<moodCost need="hunger" cost="25"/>`.
39. Launch as in step 16: no message; the game scene loads, `/api/state?what=scene` names `game`, and each colonist's `needs` in `/api/state?what=colonists` holds no `hunger` (no need is required of a creature).
40. `/api/control?action=exit`, then copy the source `Human.xml` over the staged `Human.xml`.
41. In the staged `config/thoughts/needs.xml`, change the first `need="hunger"` to `need="Hunger"`.
42. Launch as in step 16: exactly one message, `[thoughts] needs.xml: thought 'getting_peckish' source 1: no need is called 'Hunger'; a need is named by its id (for example hunger)`.
43. `/api/control?action=exit`, then copy the source `config/thoughts/needs.xml` over the staged one.
44. Write a staged `config/arbitration/rungs.xml` holding `<arbitration/>`.
45. Launch as in step 16: exactly one message, `[arbitration] arbitration: 2 files; one file declares the ladder and the bonuses (priority-tuning.xml, rungs.xml)`.
46. `/api/control?action=exit`, then delete the staged `rungs.xml`.
47. Write a staged `config/actions/extra.xml` holding `<actions><action id="bash" seconds="1" interruptable="false"><damage amount="2"/></action></actions>`.
48. Launch as in step 16: exactly one message, `[actions] extra.xml: <action id="bash"> effect 1 <damage> lowers a condition, which nothing in the sim has`.
49. `/api/control?action=exit`, then delete the staged `extra.xml`.
50. `diff -r assets/world/creatures/Human build/apps/world-sim/RelWithDebInfo/assets/world/creatures/Human` and `diff -r assets/config build/apps/world-sim/RelWithDebInfo/assets/config` print nothing.
51. Launch as in step 16: the game scene loads, and `/api/state?what=scene` names `game`.
52. `/api/control?action=exit`.
53. In the staged `assets/world/flora/OakTree/OakTree.xml` beside the exe, delete the `</AssetDefinitions>` closing tag.
54. Launch as in step 2: the splash's "Loading failed" panel names the file from the asset root, `flora/OakTree/OakTree.xml: XML parse error: Start-end tags mismatch`, and `errors` holds exactly that.
55. `/api/control?action=exit`, then copy the source `OakTree.xml` over the staged one; `diff -r assets/world/flora/OakTree build/apps/world-sim/RelWithDebInfo/assets/world/flora/OakTree` prints nothing.
