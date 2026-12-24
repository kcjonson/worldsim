# Clothing slots

Part of [Clothing](./README.md). What goes where on a body, and how types of clothing are named and nested.

## The slots

Each slot holds one garment, and each garment says which slot it goes in, or which ones if it fills several. Two garments clash only when they share a slot. That's the whole rule, and there are no lists of which garment goes with which, so clothes from two mods work together without either knowing about the other. Putting on something that clashes takes off whatever it clashes with.

| Slot | What could go there |
|---|---|
| Head | caps, wool hats, helmets |
| Eyes | goggles, glasses |
| Face | masks |
| Neck | scarves |
| Tops | t-shirts, long sleeve shirts, dress shirts |
| Midlayer | sweaters, waistcoats, bulletproof vests, breastplates |
| Outerwear | coats, jackets, bulletproof coats |
| Hands | gloves, gauntlets |
| Belt | plain belts, tool belts, holsters |
| Bottoms | trousers, shorts |
| Footwear | shoes, boots |
| Underwear | underclothes, one garment for the whole body |

**Armour isn't a slot.** Any slot can hold armour: a helmet on the head, gauntlets on the hands, a breastplate as a midlayer with a coat over it.

Underwear is one slot for the whole body, socks included. There are no separate top, bottom, or sock slots under the clothes.

A dress fills Tops and Bottoms, so it clashes with both a shirt and trousers.

A belt is a slot like any other, and there can be many types of belt. What hangs on a belt isn't clothing: how many tools it holds comes from the belt worn ([Equipment](../equipment.md)).

A backpack is gear, not clothing. It goes on the back, a place of its own, one at a time.

A slot is something the garment states. It isn't worked out from the shape: boots reach up the shin but go in Footwear, or they'd clash with trousers.

Clothes are drawn from the inside out: underwear, then tops and bottoms, then footwear, the midlayer, the belt, outerwear, hands, neck, face, eyes, and the head last. So shirts are always tucked into the waistband, boots go over trousers, a belt shows on a sweater and not on a coat, gloves cover the ends of sleeves, and a scarf lies on the coat's collar. A backpack goes over all of it.

A garment in several slots says which comes first, and is drawn there. A coat hides a breastplate under it, shoulder plates included.

## The shipped garments

| Garment | Slot |
|---|---|
| Underclothes | Underwear |
| Shirt | Tops |
| Trousers | Bottoms |
| Shoes, Boots | Footwear |
| Long Coat, Padded Jacket | Outerwear |
| Helmet | Head |
| Breastplate | Midlayer |
| Backpack | none, it's gear |

## The tree of types

Types of clothing are a nested tree of checkboxes, from broad to narrow:

```
Nothing
All outerwear
  Coats
    Bulletproof Coat
      Red Bulletproof Coat
```

The ticked types are an "or": wearing any one of them is what the slot asks for, on a colonist and in an outfit alike.

**Nothing** is one of the choices, at the top of every slot's list:

| Ticked | Means |
|---|---|
| Heavy Coat | they wear the heavy coat, however hot it gets |
| Heavy Coat and Nothing | the heavy coat or bare: they take it off when they're too hot, and don't go looking for one until something like the cold gives them a reason |
| every hat but the Straw Hat, and Nothing | any hat but that one, or no hat |
| only Nothing | the slot stays bare |
| no box at all | no say: the slot is on Auto, or the outfit leaves it alone |

A slot taken off Auto starts with everything ticked, Nothing included. In Underwear, Tops, Bottoms, and Footwear, Nothing starts unticked, since those don't just come off.

Ticking a branch ticks everything under it, and the player can open it and untick some. Ticking everything under a branch one at a time ticks the branch. A ticked branch also takes in types added to it later. The tree goes as deep as the clothes do and comes from their definitions: each garment names the branches it's under, nobody keeps a list of them, and a mod's coat turns up under Coats by itself. A garment that fills two slots is in both trees. It's always types, never the actual garments in the colony, and there's no separate setting for material or colour: a red one is in the tree only when it's a type of its own.

## Open

- Where a cape goes. The [proof](./garment-proofs.md) hung it from the shoulders close against the back, which leaves no room for a pack, so the likely answer is on the back in place of one.

## Decisions

Kevin, 2026-12-23: "in the list we need to have a 'nothing' option. so it would be heavy coat or nothing. and they would take it off. but if it was just heavy coat, they would not".

Kevin, 2026-12-23, on the checkboxes: "what those controls are is an 'or' for that slot".

Kevin, 2026-12-23, on the belt: "belt is just a slot in the equipped list. they can have many types of belts."

Kevin, 2026-12-23, on the slots: "surely there are common terms for these slots". On the names: "'wear' doesn't need to appear on all of them", "Shoes should be footwear", "eyes and face are different slots", "scarves are just neck", "armor is too generic, all these slots could be armor", and "gloves is hands, might not be gloves". On a slot between Tops and Outerwear, proposed as "Vest": "I'd call that a midlayer? maybe?" On the eleven that came out of it: "underclothes are whole body essentially. I think this is the correct level of complexity".

Kevin, 2026-12-23, on types: "its always by types for that slot", "its a nested tree 'all upperwear' 'coats' 'bulletproof coat' 'red bulletproof coat' or something like that", and then "I meant all outerwear".

Kevin, 2026-12-23, on limiting an entry by material and colour, from the mock of the outfits screen: "no on material and color. too complicated."

## Other games

Slots or categories in 27 games, looked up 2026-12-23. Mostly from wikis and data sites, not the games' own screens; weapon slots and most jewellery are left out. A star marks the less certain ones.

| Game | Slots or categories |
|---|---|
| RimWorld | layers Skin, Middle, Outer, Belt, Headgear, Eyes; each item also covers body parts |
| Going Medieval | not confirmed |
| Dwarf Fortress | Bodywear, Headwear, Legwear, Handwear, Footwear; layers Under, Armor, Over, Cover |
| Kenshi | Head, Shirt, Armour, Legs, Feet, Belt, Backpack |
| Medieval Dynasty* | Hat, Hood, Shirt, Gloves, Pants, Shoes |
| Bellwright | Head, Torso, Legs, Hands, Feet |
| Clanfolk | Hat, Shirt, Bottoms, Tunic, Cloak |
| Project Zomboid (build 41) | about 70, among them Hat, Eyes, Mask, Neck, Tshirt, Shirt, Sweater, Jacket, TorsoExtraVest, Hands, Pants, Socks, Shoes |
| DayZ | Vest, Top, Belt, Legs, Back, Head, Face, Eyes, Gloves, Feet, Armband |
| The Long Dark* | Head, Outer torso, Inner torso, Hands, Outer legs, Inner legs, Socks, Boots, Accessory |
| SCUM* | Headgear, Face, Neck, Gloves, Tops, Underwear and Pants, Chest Armor, Footwear |
| 7 Days to Die | Head, Chest, Hands, Feet; before 1.0 also Eyes, Face, Legs, Back |
| Rust | Head, Chest, and Legs with two layers each; Hands, Feet |
| Valheim | Helmet, Chest, Legs, Shoulder, Utility, Trinket |
| Kingdom Come: Deliverance 2 | Head, Coif, Hat and hood, Neck, Shirt, Gambeson, Mail, Plate, Coat, Arms, Hands, Legs, Feet, Jewellery, Belt |
| Fallout 4* | Body, Hat, Eyes, Mouth, Hands; armour on the chest and each arm and leg |
| Cyberpunk 2077 | Head, Face, Outer Torso, Inner Torso, Legs, Feet, Special |
| Red Dead Redemption 2 | Hats, Coats, Shirts, Vests, Pants, Gloves, Neckwear, Masks, Bandanas, Chaps, Boots |
| Baldur's Gate 3 | Headgear, Cloak, Clothing or Armour, Gloves, Footwear, Underwear, and camp clothes |
| Starfield | Hats, Masks, Outfits; Spacesuit, Space Helmet, Pack |
| The Sims 4 | Hats, Head Accessories, Tops, Outfits, Bottoms, Accessories, Shoes |
| The Sims 3* | Tops, Bottoms, Complete outfits, Shoes, Accessories |
| Animal Crossing: New Horizons | Tops, Bottoms, Dress-Up, Headwear, Accessories, Socks, Shoes, Bags |
| inZOI | Tops, Outerwear, Sets, Bottoms, Socks, Shoes, Underwear, Hats, Eyewear |
| Stardew Valley | Hat, Shirt, Pants, Shoes, two Rings |
| Infinity Nikki | Dresses, Outerwear, Tops, Bottoms, Socks, Shoes, Headwear, Neckwear, Gloves, and more |
| Grand Theft Auto Online | Tops, Pants, Shoes, Hats, Accessories, Glasses, Outfits, Masks |

Most share slots between clothes and armour, and give a hat and a helmet the same one. RimWorld, DayZ, and Project Zomboid let body armour go under a coat or jacket.
