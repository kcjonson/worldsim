# Scenario 09: ground tiles

**Status:** ready  
**Last verified:** 2026-12-12, steps 4 and 8 at the river now drawn as water; 2026-11-02, step 10 with reveal on 2026-11-13

The baked ground art, its disk cache, the height-contested edges between surfaces and the organic biome edges, in the game and in asset-manager. Spec: [ground-textures.md](../../technical/ground-textures.md).

---

## Steps

Build `world-sim` and `asset-manager` (RelWithDebInfo). The dev server is on 127.0.0.1:8081 (game) and 8070 (asset-manager). The bottom-left of the game reads `Position: (x, y)` and `Biome:`, so you can tell where a camera jump landed. A camera jump is `curl.exe "http://127.0.0.1:8081/api/control?action=camera&x=<x>&y=<y>&zoom=<z>"`; zoom 3 is the default (24 px/m), 20 is 160 px/m, 0.5 is 4 px/m. Wait a second or two after a jump into new chunks, and a few seconds for the far ones (steps 10 to 12). Steps 4 to 16 run with reveal on (step 2, and again after step 3's relaunch).

1. Delete `%LOCALAPPDATA%\kcjonson\world-sim\cache\ground\`, the ground bake cache the game and asset-manager share, and launch `world-sim.exe` with `--background --no-settings` and no other flags: the splash's last boot line counts `Baking ground tiles N/72` for about 21 s and ends on `Ground tiles baked`; the log has a `no bake of <def> under its current key` line for each def, and its `GroundTileBank:` line says `0 from the cache, 9 baked, 0 error(s)`. The cache folder now holds nine `<def>-<hash>-<key>.gtile` files, and nothing appears beside the exe under `build\apps\world-sim\RelWithDebInfo\cache\`.
2. Click Enter Expedition, then Quick Start: the game loads at the river landing, `Biome: TemperateDeciduousForest`. Then `curl.exe "http://127.0.0.1:8081/api/dev/reveal?on=1"`: the cover is off, so ground away from the colonists (steps 4 to 16) shows as drawn, not black or dimmed. A launch starts with it off, so repeat it after each one.
3. `curl.exe "http://127.0.0.1:8081/api/control?action=exit"`, launch again, and wait on the splash: the boot line is done almost at once, and the log says `9 from the cache, 0 baked` with a wall clock under 100 ms. Click through to the game again and turn reveal on again (step 2).
4. `curl.exe "http://127.0.0.1:8081/api/control?action=camera&x=40&y=-40&zoom=3"`: grass, a mud river bank beside blue water, brown dirt patches; no faint lines on any 1 m tile edge.
5. Hold D for a second, then A: the ground scrolls with no line flicker at tile edges and no shimmer in the grass.
6. `curl.exe "http://127.0.0.1:8081/api/control?action=camera&x=-45&y=-55&zoom=20"`: grass with clover leaves, blades in several shades and dark soil peeks between the trees; look for a repeating 1 m or 4 m motif and find none. Zoom 8, then 3: still none.
7. Grass over Dirt, `...camera&x=-19&y=-35&zoom=20`: a dirt patch with pebbles in it, ringed by grass; the tufts break over its edge.
8. Mud at a river, `...camera&x=15&y=-6&zoom=8`: the river bank is dark mud with pebbles between the grass and the blue water, and the grass darkens toward it; any puddles stay inside the mud.
9. Inside the grass family, `...camera&x=58&y=-14&zoom=8`: darker tall-grass patches in the green; their edges are a soft change of sward, never a line or a dissolve.
10. Grass over Sand, `...camera&x=-14848&y=104687&zoom=8` (`Biome: TemperateGrassland`, at the edge of the SemiDesert to its south): the sand edge is ragged, with tufts over the sand.
11. Sand over Rock, `...camera&x=-14775&y=104655&zoom=20`: a grey outcrop in the sand; the sand reaches into its joints and hollows as ragged lobes, with no horizontal streaks.
12. Snow over Rock, `...camera&x=-700000&y=-1800000&zoom=3` (`Biome: AlpineTundra`): white snow patches on grey stone; then `...camera&x=-700004&y=-1800004&zoom=20`: a crisp ragged edge with stone showing through the snow's rim, snow lying in the stone's low spots, no foggy halo.
13. Zoom pass, at each of steps 7 to 12: set zoom 20, 3, 1.5 and 0.5 in turn (`...camera&zoom=<z>`, or scroll). Each edge stays a soft ramp at every zoom, with no crisp line at 0.5.
14. At zoom 0.5 on the Grass over Sand view (`...camera&x=-14848&y=104687&zoom=0.5`), tap D and A a few times so the edge stays in frame: no shimmering line along it.
15. Biome edges, `...camera&x=-14848&y=104687&zoom=3`: the grass and sand boundary has bays, headlands and islands; no 16 m stair steps and no long straight runs.
16. Forest floor, `curl.exe "http://127.0.0.1:8081/api/control?action=camera&x=-164&y=-144&zoom=3"`: a glade of bright grass with a few scattered trees; where the trees close in the ground turns darker and browner over a few meters, along an irregular edge, darkest where the trees stand thickest, with no disc under any one tree. At zoom 1.5 the small gaps inside the stands read greener, mud and sand at the river banks keep their color, and nothing lines up with a chunk border (the Chunk readout changes across one).
17. Exit the game (`curl.exe "http://127.0.0.1:8081/api/control?action=exit"`), launch `asset-manager`: the tree has a Ground category listing all 9 surfaces (Ground_Dirt, Ground_Grass, Ground_GrassMeadow, Ground_GrassShort, Ground_GrassTall, Ground_Mud, Ground_Rock, Ground_Sand, Ground_Snow), each with a tile thumbnail.
18. Select Ground_Rock and pick Bake: it shows at once, from the bake the game stored in step 1, and the log's `Ground bake Ground_Rock` line says `from the cache`. The pane shows the mips row, the heights strip (black and white, one texel a pixel), the zoom strip and a metrics table; Next Variant steps through the 8.
