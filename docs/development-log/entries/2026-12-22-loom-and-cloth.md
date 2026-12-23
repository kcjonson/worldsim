# 2026-12-22 - A loom that weaves cloth

## Summary

The first step of making clothes (WOR-1608, A loom that weaves cloth): the colony crafts a Loom at the Workbench, places it, and weaves Reed Cloth at it from Plant Fiber. The cloth is hauled for, woven, and stored by the rules every other craft uses.

## Details

### The Loom

`assets/world/stations/Loom`: a floor loom, 1.5 m by 1.16 m, of 18 parts placed 30 times. The heddle shafts hang on cords from the crossbar, the beater rides between the side rails, and the cloth beam sits between the front posts under the breast beam. A weaver stands at the middle of its front with the Workbench's pose, hands on the cloth. 4 Wood, 4 Stick, 6 Plant Fiber, and 2 game hours at the Workbench.

An open item with threads over beams and under a crossbar runs into the parts order rule (rule 9 of [Rotatable placed items](../../technical/rendering/rotatable-placed-items.md#5-validation)). Two parts that overlap in plan are ordered by height, and two that don't by which is nearer the viewer. So a long part that lies over one thing and under another closes a loop: the heddles stand over the web, the web lies over the cloth beam, and the cloth beam is nearer than the heddles. The first drawing had 19 such errors. The cure is to cut the long part where the other one crosses it: the warp is three strips and the cloth a fourth, and the side rails and stretchers stop at the uprights. The strips have no part outline (`outline="none"`) and draw their own side edges, so the cuts don't show.

### Reed Cloth

`assets/world/misc/ReedCloth`: a bolt of 0.4 kg, made from 4 Plant Fiber (0.4 kg) in 1 game hour. A raw material, so the Storage Box takes it.

`<item>` has a new child, `<color>`: the colour of what is made from the item (`ItemProperties::color`). Garments will read it. Anything but `#RRGGBB` is a load error that names the file.

It is in the item group `cloth`, by the `<placement><groups>` the Wood item uses for `wood`. No recipe can ask for a group yet: a recipe input names one item.

## Related Documentation

- [Clothing](../../design/game-systems/colonists/clothing/README.md)
- [Scenario 45: Colonists weave cloth](../../testing/scenarios/45-colonists-weave-cloth.md)

## Next Steps

- WOR-1617, Recipes that take any item of a group, such as any cloth. The tailoring bench needs it.
