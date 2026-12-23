# Clothing

**Status:** Design
**Created:** 2026-12-22

---

## What it is

Colonists wear real clothes. A shirt is woven, sewn, carried home, put on, taken off, and put away in somebody's own box, and it stays the same shirt the whole way: the same material, the same colour, the same owner. The player says what people should wear, as loosely or as exactly as they like, and colonists dress themselves inside that.

This doc covers what can be worn together, what a garment is made of, how colonists choose and change clothes, and how a garment is made and modded. Who owns a garment, and where it goes when it's taken off, is [Ownership](./ownership.md). How a garment is drawn on a body is [Skeleton figures](../../../technical/rendering/skeleton-figures.md). Hands, belt slots, and pack capacity are [Equipment](./equipment.md).

Rules marked *(draft)* were filled in while writing and haven't been agreed. The rest follows the decisions in the [addendum](#addendum-decisions).

## What can be worn together

A garment names the **places** it covers and the **layer** it's worn on. One place on one layer is a **spot**: body on the clothes layer is where a shirt goes, body on the over layer is where a jacket goes. A garment fills one or more spots, and two garments clash only when they share one. That's the whole rule, and there are no lists of which garment goes with which, so clothes from two mods work together without either knowing about the other.

**Places:** head, face, neck, body (arms included), hands, legs, feet, back, belt.

**Layers**, innermost first:

| Layer | Holds |
|---|---|
| Underwear | Underclothes, socks |
| Clothes | Shirts, trousers, dresses, shoes, boots, caps |
| Over | Coats, jackets, gloves, scarves, wool hats |
| Armour | Breastplates, helmets |

Back and belt have no layers *(draft)*. Each holds one thing, a pack or a tool belt, which is gear and never comes on or off for the weather.

A garment can cover several places. A dress takes body and legs on the clothes layer, so it clashes with both a shirt and trousers. Putting on something that clashes takes off whatever it clashes with.

The ten garments the game ships *(draft)*:

| Garment | Places | Layer |
|---|---|---|
| Underclothes | body, legs | Underwear |
| Shirt | body | Clothes |
| Trousers | legs | Clothes |
| Shoes, Boots | feet | Clothes |
| Long Coat | body, legs | Over |
| Padded Jacket | body | Over |
| Breastplate | body, legs | Armour |
| Helmet | head | Armour |
| Backpack | back | none |

So a padded jacket goes under a breastplate, a cap stays on under a helmet, and nobody wears two coats.

A place is something the garment states. It isn't worked out from the shape: boots reach up the shin but only cover the feet, or they'd clash with trousers.

Layers also decide what's drawn outside what. Where two garments on one layer meet, a shirt's hem and a waistband, either can lie outside: a shirt is worn tucked or loose. That belongs to how it's being worn, not to the shirt, and it's set with the starting clothes or on an outfit's entry *(draft)*.

## Outfits

An **outfit** is what the player wants someone to wear. The colony has named outfits and each colonist follows one, the way they follow a [schedule](./schedules.md). Changing an outfit changes it for everyone on it, and the player can change any entry for one colonist alone.

A new colony has one outfit, "Everyday", with everyone on it. A player who never opens the outfits screen gets sensibly dressed colonists.

### Sets

An outfit is an ordered list of **sets**. A set has a condition and a list of entries, each saying what to wear in one spot. The Everyday outfit has a single set that always applies.

A set fills only the spots it names. A logging set that names gloves puts those on and leaves the shirt, trousers, and boots alone.

When several sets apply, the order decides. Work down the list; the highest set takes its spots first, and the next fills what's left:

```
    Condition      Entries                  Hands, over   Body, over   Body, clothes
 1  Felling trees  work gloves              work gloves
 2  Below 5 °C     any gloves, any coat                   any coat
 3  Always         any shirt, trousers...                              any shirt
```

On a cold day at the trees that gives work gloves, a coat, and a shirt, without anyone having to write a "felling trees in the cold" set.

A garment that fills several spots takes all of them when it's chosen, and lower entries choose only from garments that don't clash with it. A dress picked by the first set leaves nothing for "any trousers" lower down, and trousers picked first mean a lower "shirt or dress" can only be a shirt *(draft)*.

A set can be marked **only**. The sets above it still count, the sets under it don't, and any spot that neither it nor a set above it names is left bare.

**When a set stops applying** *(draft)*, the list is worked through again without it. What it put on comes off, unless a set that still applies would accept it, and what it had replaced goes back on where nothing else fills the spot. So a colonist who swaps a cap for a logging hat has the cap on again after the logging. A spot no set has ever named is left as it is: someone who landed in a cap keeps wearing it.

### The Everyday set

What a new colony's one outfit says *(draft)*:

| Spot | Entry |
|---|---|
| Body and legs, underwear | any, if there's some to hand; nobody makes a trip for it |
| Body, clothes | a shirt or a dress |
| Legs, clothes | trousers, unless a dress has the spot |
| Feet, clothes | any footwear |
| Body, over | any coat or jacket, as needed |
| Hands, neck, and head, over | gloves, a scarf, a warm hat, as needed |

It names no armour, and nothing for the head or face on the clothes layer.

### Conditions

| Condition | Example | Needs |
|---|---|---|
| Always | the everyday set | |
| Activity | a row of the [work priorities](./work-priorities.md) tree, at any depth: Fell trees, or all of Gathering | the work tree; until that's built, the work categories the game has today |
| Sleep | nightclothes | |
| Air temperature | below 5 °C, above 28 °C | air temperature in the game ([Weather](../world/weather.md)) |
| Combat | armour on | combat, which has no design yet |

A temperature condition has some give at its edge, so a colonist isn't in and out of a coat as the day hovers around 5 °C.

### Entries, from loose to exact

An entry can say as little or as much as the player wants:

- **nothing**: this spot stays bare
- **any**: whatever fits this spot
- **a kind**: a coat
- **a garment**: a Long Coat
- **a garment with limits**: a Long Coat in wool
- **this one**: that exact coat

Kinds (coat, shirt, gloves, hat) are named on the garment, so a modded coat is already "a coat" in every outfit that asks for one.

An entry for one exact garment belongs to one colonist, since only one can wear it. It's set in that colonist's own version of the outfit, and picks from what they own and what nobody owns *(draft)*.

If nothing can fill an entry, the next set down that names the spot fills it instead. That holds under an only set too, for the spots it names: a missing garment never leaves someone undressed *(draft)*. The only ways to be bare are for the player to say "nothing", or to leave a spot out of an only set.

## What the default does about weather

Underwear and clothes stay on whatever the weather. Nobody strips down on a hot day unless a set tells them to.

The **over** layer is what comes on and off. In the Everyday set its entries are worn as needed: the coat goes on when the colonist is cold and comes off when they're too warm, judged by that colonist's own comfort band ([Needs](./needs.md#temperature)). The player can switch an entry from "as needed" to "always" *(draft)*.

Armour isn't part of the Everyday set. Someone who lands in a breastplate keeps it on, since no set names it, and takes it off to sleep *(draft)*.

Until the game has air temperature, as-needed clothes that are on stay on, and nobody goes to fetch any *(draft)*.

## Choosing and changing

Colonists pick from the clothes that satisfy the entry. Among those, two things weigh heavily: whether it's **theirs**, and how **near** it is. A garment that belongs to someone else is never picked. There's a limit on how far anyone goes for clothes; nobody crosses the map for a hat.

Later terms join the same choice as their systems arrive: warmth against the day's temperature, wear, quality, and the colonist's own taste as a small pull ([Preferences](./preferences.md)).

**Changing has to be worth the trip.** A colonist changes at the start of a real stretch of an activity, when the clothes are close by, and keeps them on until the stretch ends. One tree isn't a stretch. Small gains never cause a change, so nobody swaps between two equal shirts.

Changing happens between jobs, never in the middle of one. Each garment takes a moment to put on or take off, more for armour. If an urgent need cuts in, the colonist goes as they are and finishes dressing after.

**Told directly** *(draft)*. The player can tell a colonist to wear a particular garment, one that's theirs or shared; somebody else's has to be given to them first. It becomes theirs, and goes into a set of their own at the top of their version of the outfit, always on, where the player can see it and remove it. Going Medieval's forced items silently block later changes, and this avoids that.

**Bed.** Packs and armour come off to sleep and go back on in the morning. They wait beside the bed, a pack with its contents still in it.

## What the player sees

- **Outfits screen.** The outfits, who follows each, and the sets in order. It opens showing the plain Everyday set; adding conditions is an advanced pane behind it. The entry picker is the hard part of this screen: it has to make "a coat" one click and still reach "this exact coat". It needs a mock before it's built.
- **Gear tab.** Each place on the figure, with what's worn there by layer, the colonist seen from the front, and the Back slot holding the pack. The player can change that colonist's entries from here.
- **Reasons.** Hovering a spot says why it is as it is: "Long Coat left off: too warm", "No gloves within reach", "Wearing Work Gloves for Fell trees". RimWorld never says, and there are mods whose main job is to.

## A garment is a thing

Every garment is its own thing, on a body, in a box, or on the ground. It keeps its definition, its material, and its owner, and later its wear, wetness, and quality. Two garments never merge into a stack. Today an item in a pack or a container is a name and a count, so this is new for the engine.

Every garment has a mass in kilograms and is a one-hand thing, coats and breastplates included, so any of them can go in a pack *(draft)*. Clothing is an item category of its own.

Garments are stored in any container that takes clothing. The Storage Box takes raw materials and food today; it needs to take clothing as well.

On the ground a garment is its **front view** with nobody in it: a shirt lying flat is just the shirt seen from the front, in its own colours, at whatever turn it landed. There's no folded bundle. The game draws it from the same definition as the worn garment, so a new garment has its lying look without anyone drawing one.

With no wearer, an open collar shows the inside of the garment where it would show skin *(draft)*.

## Materials and colour

A garment asks for a kind of material, such as "any cloth", and the material it was made from decides its colour. One Shirt definition is a linen shirt or a wool one. Later the material also decides warmth, mass, and how fast it wears.

A material is the item it was cut from, Cotton Cloth for instance. The garment's main colour is the cloth's colour. Its other named colours (trim, lining) are lighter or darker shades of it, or fixed where they're something else, like a buckle *(draft)*.

There's no dyeing. If it comes later it comes as cloth: a recipe that makes Red Cotton Cloth, and a shirt made from that is red, with no change to the shirt.

Starting clothes follow the same rule *(draft)*. They're made of cloth the crew brought, in more colours than the colony can weave, so a crew still lands looking like different people.

## Making clothes

| Step | Where | From | Makes |
|---|---|---|---|
| Improvised | Crafting Area | Plant Fiber | an improvised shirt, trousers, and shoes |
| Weaving | a loom | Plant Fiber, later flax, cotton, and wool | cloth |
| Tailoring | a tailoring bench | cloth | shirts, trousers, coats, jackets, underclothes, work gloves, and nightshirts |

Plant Fiber already comes from reeds, so a colony can clothe itself from the first day, badly. Improvised clothes are garments of their own that look the part, not a worse Shirt. The improvised pieces, Work Gloves, and Nightshirt are new garments *(draft)*; without the last two, activity and sleep sets would have nothing to ask for.

Amounts stay small and carries few, since one carry stands for more than it shows. An order names the garment and can limit the material.

Leather waits for butchering, and boots and armour wait for leather and metal. Until then a colony has only the ones it landed with. How a colonist learns to make better clothes is left for later; the first version uses the rule recipes have now.

## Starting clothes

What each colonist wears at the start is chosen in the settler pane when starting a game, and they land in it, owning it. It isn't rolled at landing. Until that pane is built, today's weighted roll stands in.

## Making and modding garments

A garment is one definition, one asset with detail levels in it, sized in metres. It fits any body from any angle, so nobody draws a garment once per body and facing. RimWorld needs 16 to 32 pictures for each.

- **XML** defines every garment, and is enough alone for an ordinary one: its shapes, places, layer, kind, material, and colours.
- **SVG** is artwork laid onto the garment's surface: a pattern, a pocket, an emblem. It turns and bends with the body.
- **Lua** builds shapes the XML has no word for, like a cape or a wide-brimmed hat, the way the bed blanket is built. It runs once and is kept, never every frame.

Neither SVG nor Lua has been tried on a moving body. **Each gets a picture proof before anything is built on it**: standing, walking, sitting, at eight headings and from the front.

- SVG: a striped shirt and a chest emblem, watching the shoulder, elbow, and the edge where the art turns out of sight
- Lua: a cape and a wide-brimmed hat
- Front view with nobody in it: a shirt, a long coat, boots, and a helmet. The helmet is the odd one, since today it's a covering drawn on a head and has no shape without one

If a proof fails, this section changes before the work goes on.

### In the asset manager

The [asset manager](../../features/asset-manager/README.md) is for browsing what's on disk, and maybe editing it one day. A garment there is its files: the XML definition, each SVG, and each Lua script, shown as themselves, with any problems found in them.

Its picture, on the page and in the list, is the garment alone from the front, never on a body. That's the same drawing that lies on the ground. Today both show it on a bare person, which this replaces.

Dressing a figure in it is a later extension and no part of the base view. The Human's own page keeps its figure and outfit picker.

## First version, and what waits

**In:** places and layers; garments as things with a material and an owner; storing, wearing, and swapping; improvised clothes, the loom, and the tailoring bench; outfits with sets, with the always, activity, and sleep conditions *(draft: which conditions come first)*.

One figure can wear only one hanging skirt today, so a dress can't go under a Long Coat. That limit has to go before the game ships a dress; the Nightshirt meets it too.

**Waits:**

- Warmth, as-needed coats, and temperature conditions, for air temperature in the game ([Weather](../world/weather.md)). Clothes then widen a colonist's comfort band, by material and garment.
- Combat sets and protection, for combat.
- Wear and repair, [wetness](../world/wetness.md), and quality.
- Leather, dyed cloth, and learning better clothing.
- What clothes do for mood and work speed. A nice shirt should lift mood quietly for as long as it's worn ([Mood](./mood.md)).

Until warmth lands, clothes change how colonists look and give the colony something to make, and little else.

## Open

- The entry picker's design.
- Where a cape goes: over a coat, or on the back in place of a pack. Decide with its proof.
- How far is too far to go for clothes, and how long a stretch is long enough. Tuning.

## Related documents

- [Ownership](./ownership.md): whose garment it is, and where it goes when it comes off
- [Equipment](./equipment.md): hands, belt, and pack
- [Schedules](./schedules.md): named schedules that colonists follow, the model for outfits
- [Work priorities](./work-priorities.md): the tree of work that activity conditions name
- [Needs](./needs.md): the comfort band
- [Skeleton figures](../../../technical/rendering/skeleton-figures.md): how garments are drawn
- [Garments](../../../public/data/garments.md): the definition as the game reads it today

## Addendum: decisions

Kevin, 2026-12-22, agreed: SVG is artwork laid onto a garment, not whole garments; new shapes come from a Lua script; the places and layers above; and a first version of making, storing, wearing, and swapping, with warmth designed but waiting on air temperature.

Kevin, 2026-12-22, on outfits: "it will default to one outfit for all climate conditions, but the user can open an advanced pane and specify what types of clothing should be worn for various things. certainly tempature, but perhaps even for activities. imagine that you had a set of clothes for logging to change into, or even for combat."

Kevin, 2026-12-22, on the default: "I don't want colonists stripping down as the default scenario, even in hot weather. if we have the concept of layers, base clothes (pants and shirt) and over layers then the default could be that over layers are removable".

Kevin, 2026-12-22, on entries: they need to run from "a coat" to "only this exact coat". "this will be a UI challenge mostly, but the code will need to support it".

Kevin, 2026-12-22, on sets: "a set should only fill the places it names. so if you had a set with a hat, when that set activates it would not remove everything else. actually we can make this a property of the set 'only' or 'exclusive' sets would remove everything else". The list is ordered, and the order is the priority.

Kevin, 2026-12-22, on changing: agreed that a colonist changes only for a real stretch of work with the clothes close by, with "a strong weighted bias towards nearby (and a strong bias towards things they own)".

Kevin, 2026-12-22, agreed: improvised clothes from Plant Fiber at the Crafting Area, a loom for cloth, a tailoring bench for the rest, and leather once there's butchering.

Kevin, 2026-12-22, already settled before this doc: packs and armour come off to sleep, starting clothes are chosen in the settler pane, and the Back slot shows the worn pack.

Kevin, 2026-12-22, on colour: "for now its the raw material color. perhaps in the future you could create 'red cotton cloth' instead of just 'cotton cloth' and then the garment would be red if made from the red cloth".

Kevin, 2026-12-22, on the ground: "no folded state, just its shape lying on the ground", and "a lying flat shirt is just the front view shirt".

Kevin, 2026-12-22, on the asset manager: "the base view is just the svg assets directly in the asset editor. in the future we can have a 'display on a figure' extension." And: "the shirt shouldn't be on a body in the asset manager". And: it "primarily is a tool to browse whats on disk, and maybe edit in the future."

Kevin, 2026-12-22: how a colonist learns better clothing is left for later. [Skills](./skills.md) and [Technology discovery](./technology-discovery.md) disagree on it.

## Addendum: prior work

- **RimWorld** uses places and layers with the same clash rule, and mods add garments and layers to it freely. Its base game has no gloves or boots, trousers don't show, and players report parkas in heatwaves.
- **Going Medieval** has one head slot, so a cap and a helmet evict each other. Swapped clothes were dropped on the spot and forbidden. Seasonal outfits came in 1.0 after years of requests.
- **Project Zomboid** lists clashes in pairs, hundreds of them, in one file that mods fight over.
- **Dwarf Fortress** adds up bulk against a limit, which players can't predict, and owned rags pile up because nobody lets go of them.
- **The Sims 4** has the player build outfits and the game switch them. The common complaint is that people don't change back, or freeze before they change.
