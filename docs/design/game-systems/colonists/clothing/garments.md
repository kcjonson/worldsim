# Garments

Part of [Clothing](./README.md). What a garment is, what it's made of, and where it comes from.

## A garment is a thing

Every garment is its own thing, on a body, in a box, or on the ground. It keeps its definition, its material, and its owner, and later its wear, wetness, and quality. Two garments never merge into a stack.

Every garment has a mass in kilograms and is a one-hand thing, coats and breastplates included, so any of them can go in a pack. Clothing is an item category of its own.

Garments are stored in any container that takes clothing. The Storage Box is one.

On the ground a garment is its **front view** with nobody in it: a shirt lying flat is just the shirt seen from the front, in its own colours, at whatever turn it landed. There's no folded bundle. The game puts it together from the same drawings the worn garment uses, with the arms held out a little so it reads as a shirt, so nobody draws a separate lying-down picture.

With no wearer, an open collar shows the inside of the back, in a darker shade, where it would show skin. A tailcoat's tails show below its front the same way.

## In a list

A list, such as a [storage container's contents](../../../ui/screens/storage-container.md#contents), shows a garment's own art: the same front view, in the colours of the material it's made of. At the height of a line of text, at 100% scale, a coat keeps its lapels and belt and leaves out its buttons and stitching. A screen or interface at a higher scale has more pixels in the same space, so the picture is drawn finer, buttons included. There's no separate icon to draw.

## What it protects against

Every garment has a number for each effect it protects against: warmth, and later radiation, germs, and the rest. An effect it says nothing about is one it doesn't help with. The numbers are data in its definition, so a mod can add an effect and garments for it, and the material it's made from shifts them: a wool coat is warmer than a linen one. Colonists use them to find what's [enough, and not much more](./dressing.md#enough-and-not-much-more).

## Everyday clothes

Most garments are everyday clothes: a colonist may pick them by themselves. A few aren't, such as a nightshirt or a hazmat suit, and the garment says so itself. Those are for when a condition or the player asks for them, or when there's nothing better. Overalls are everyday clothes; a mod can say its own aren't.

## Materials and colour

A garment asks for a kind of material, such as "any cloth", and the material it was made from decides its colour. One Shirt definition is a shirt of Reed Cloth or of Material One. Later the material also decides warmth, mass, and how fast it wears.

A material is the item it was cut from, Cotton Cloth for instance. The garment's main colour is the cloth's colour. Its other named colours (trim, lining) are lighter or darker shades of it, or fixed where they're something else, like a buckle.

There's no dyeing. If it comes later it comes as cloth: a recipe that makes Red Cotton Cloth, and a shirt made from that is red, with no change to the shirt.

Starting clothes follow the same rule. Everyone lands in the same clothes, a shirt of Material One and trousers and shoes of Material Two. The two are stand-ins, there to show that two materials look different.

## Making clothes

| Step | Where | From | Makes |
|---|---|---|---|
| Improvised | Crafting Area | Plant Fiber | an improvised shirt, trousers, and shoes |
| Weaving | the Loom, made at the Workbench | Plant Fiber, later flax, cotton, and wool | cloth: Reed Cloth from Plant Fiber |
| Tailoring | a tailoring bench | cloth | shirts, trousers, coats, jackets, underclothes, work gloves, and nightshirts |

Plant Fiber already comes from reeds, so a colony can clothe itself from the first day, badly. Improvised clothes are garments of their own that look the part, not a worse Shirt. The improvised pieces, Work Gloves, and Nightshirt are new garments; the last two give felling and sleep something to wear. Lighter clothes, a t-shirt and shorts, come with warmth.

Amounts stay small and carries few, since one carry stands for more than it shows. An order names the garment and can limit the material.

Leather waits for butchering, and boots and armour wait for leather and metal. Until then a colony has only the ones it landed with. How a colonist learns to make better clothes is left for later; the first version uses the rule recipes have now.

## Starting clothes

What each colonist wears at the start is chosen in the settler pane when starting a game, and they land in it, owning it. It isn't rolled at landing. Until that pane is built, everyone lands in the same clothes.

## Decisions

Kevin, 2026-12-25, on materials and starting clothes: "To accomplish the technical goals you only need "material one" and maybe "material two" to prove they look unique", and "Everyone lands in the same clothes".

Kevin, 2026-12-22, on colour: "for now its the raw material color. perhaps in the future you could create 'red cotton cloth' instead of just 'cotton cloth' and then the garment would be red if made from the red cloth".

Kevin, 2026-12-22, on the ground: "no folded state, just its shape lying on the ground", and "a lying flat shirt is just the front view shirt".

Kevin, 2026-12-22, agreed: improvised clothes from Plant Fiber at the Crafting Area, a loom for cloth, a tailoring bench for the rest, and leather once there's butchering.

Kevin, 2026-12-22: how a colonist learns better clothing is left for later. [Skills](../skills.md) and [Technology discovery](../technology-discovery.md) disagree on it.
