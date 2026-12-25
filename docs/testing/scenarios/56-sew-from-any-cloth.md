# Scenario 56: Sew a shirt from any cloth

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 7, in a private copy of the game with the two files added  

A recipe takes four of any one cloth. The craft settles on a cloth it can finish with, the shirt is made of it, an order can name the cloth, and nothing stays behind in the station ([Recipes with a choice of material](../../technical/crafting-provisioning-architecture.md#6-recipes-with-a-choice-of-material)). No shipped recipe does this yet, so the test adds a mod.

---

## Preconditions

In the assets beside the exe (`build/apps/world-sim/RelWithDebInfo/assets/`) add a cloth and a recipe:

`world/materials/TealSilk/TealSilk.xml`

```xml
<AssetDefinitions>
  <AssetDef>
    <defName>TealSilk</defName>
    <label>Teal Silk</label>
    <assetType>procedural</assetType>
    <generator>
      <scriptPath>@shared/bolt.lua</scriptPath>
    </generator>
    <category>RawMaterial</category>
    <item>
      <stackSize>10</stackSize>
      <mass>0.3</mass>
      <color name="Teal">#1F7F7A</color>
    </item>
    <capabilities>
      <carryable quantity="1"/>
    </capabilities>
    <placement>
      <groups>
        <group>cloth</group>
      </groups>
    </placement>
  </AssetDef>
</AssetDefinitions>
```

`recipes/clothing/SewShirt.xml`

```xml
<RecipeDef>
  <defName>SewShirt</defName>
  <label>Shirt</label>
  <inputs>
    <input group="cloth" count="4"/>
  </inputs>
  <station>Loom</station>
  <outputs>
    <output thing="Shirt" count="1"/>
  </outputs>
  <workAmount>6000</workAmount>
  <innate>true</innate>
</RecipeDef>
```

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`), then `/api/dev/reveal?on=1` and `/api/dev/time?speed=0&set=08:00`. X,Y is dry open ground beside Bob, the first colonist.

---

## Steps

1. `/api/dev/spawn?def=Loom&at=X,Y`, `/api/dev/spawn?def=StorageBox&at=<X+4>,Y`, and `/api/dev/give?material=ReedCloth&n=3&where=storage`.
2. Click the Loom, Open Crafting Menu, Shirt: it reads `4x Any Cloth [too few]` in red, over a list that reads `Any Cloth`. Open the list: Any Cloth, Reed Cloth, Teal Silk. `/api/ui/lint` is `"count":0`.
3. Add it to the queue: the queue reads `Blocked: not enough of one cloth`. Close the dialog and `time?speed=3` for ten seconds: the three Reed Cloth stay in the box, and the Tasks list has `Haul Any Cloth (for crafting)`, `Waiting (not enough of one cloth)`.
4. `time?speed=0`, `give?material=TealSilk&n=8&where=storage`, and open the dialog: `4x Any Cloth [OK]`. `time?speed=3`: Bob sews a teal shirt. `what=items` has a Shirt with `material` `TealSilk`, the Reed Cloth is still 3, and `what=stations` has an empty `store`.
5. In the dialog choose Reed Cloth in the list: the line reads `4x Reed Cloth`, and the dialog keeps its size. Add it to the queue: it is `Shirt in Reed Cloth`. The three Reed Cloth go to the Loom and it waits, with 4 Teal Silk still in the box. `give?material=ReedCloth&n=1&where=storage`: the shirt that comes of it is `ReedCloth`.
6. `/api/dev/colonist?at=<X-2>,<Y+2>&n=1&name=Ada`, a second Loom at X,<Y+5>, and 6 of each cloth into storage, which makes 10 Teal Silk and 6 Reed Cloth. `/api/dev/craft?recipe=SewShirt&n=3&at=X,Y` and the same with `n=2` at the second Loom. Run a day at `time?speed=3`: three shirts are made, two teal and one reed, and every `store` is empty, with two of each cloth in the box and each Loom that still has a shirt queued waiting. `what=items` has `faults` empty. Two more Reed Cloth into storage make one more shirt.
7. Exit (`/api/control?action=exit`) and change `group="cloth"` in the recipe to `group="silk"`: the launch stops on an error that names `SewShirt` and `silk`. Delete the two files.

---

## Pass / fail

**Fail:** two cloths in the Loom at once; cloth brought to it while there isn't enough of any one; a magenta shirt; cloth left in the Loom with nothing queued.
