# Conditions

Part of [Clothing](./README.md). What an outfit is, is in [Outfits](./outfits.md).

**Conditions trigger outfits.** A condition is something that's so right now: it's raining, they're asleep, they're fighting, they're logging. They all work the same way, and weather is only one kind. The player says which outfits, one or several, each one triggers. With several, colonists may mix pieces from them.

The list is open, and it will get very long: radiation, germs, electromagnetic storms, and whatever a mod adds. So each condition is a definition in data that says what sets it off, and nothing in the choosing, the ownership rules, or the screens knows one condition from another. Adding one never means changing those. A condition triggers an outfit, and the outfit names the clothes.

**A condition is never a number to the player.** It's a plain statement: the colonist is cold, the colonist is hot, the colonist is exposed to radiation. How cold, or how much radiation, travels with it behind the scenes and decides [which garment is enough](./dressing.md#enough-and-not-much-more).

The first ones:

| Condition | Example | Needs |
|---|---|---|
| Always | a uniform, worn all the time; it goes to the bottom of the list when it's added | |
| Activity | a row of the [work priorities](../work-priorities.md) tree, at any depth: Fell trees, or all of Gathering | the work tree |
| Sleep | nightclothes | |
| Time | between two hours of the day | |
| Weather | rain, snow | weather in the game ([Weather](../../world/weather.md)) |
| Too cold, too hot | the colonist's own "I'm cold" or "I'm hot" | air temperature in the game |
| Combat | armour on | combat, which has no design yet |

**Too cold and too hot** are the same ["I'm cold" and "I'm hot"](./dressing.md#a-change-of-mind-lasts) that colonists already have by themselves, with the same timer. There's no temperature to set. Each colonist gets there by their own comfort band, so a cook in a warm kitchen is never asked into a parka, whatever the weather outside. When the moment is over they don't undo it: what they put on stays on until something else gives them a reason to change.

While a condition holds, everything in its outfits weighs more in the colonist's choice. That's the whole effect. It doesn't order anyone into anything: a colonist with no work gloves within reach fells trees without them, and one who's freezing can keep a coat on that the outfit doesn't name. When the condition ends the weight goes with it.

Clothes that went on for a condition come off when it ends, or when it stops asking for them: the player deletes it, unticks the type in its outfit, or has this colonist opt out. They come off for whatever else the colonist can get. With nothing else to wear they stay on, so nobody goes barefoot after work. Nobody takes off warmth they need for that, and what went on for too cold or too hot stays. So does what they already had on when the condition began.

Some garments aren't [everyday clothes](./garments.md#everyday-clothes), a nightshirt or a hazmat suit for example. Colonists don't pick those by themselves while there's something else to wear, and don't stay in them once nothing asks for them. Overalls are everyday clothes, so somebody on Auto may choose them by themselves, and then they stay on after work. A player who doesn't want that sets the slot.

**The player's conditions are an ordered list.** Several can hold at once, and where two ask for different things in the same slot, the higher one counts for more. With "I'm cold" above Combat, someone cold in a fight goes for a sweater over a breastplate. Where they don't meet, both count: felling trees in the cold brings gloves from one and a coat from the other.

**A colonist's own slot comes first.** If Bo's hands are limited to mittens and Logging asks for work gloves, Bo wears mittens. What was set on the person is more specific than what was set for everyone. The same goes for a garment they were [told to wear](./dressing.md#told-to-wear-one-thing).

**So does an outfit assigned to them.** The player can assign a colonist an [outfit](./outfits.md) outright, and they wear it whatever conditions hold. It fills the slots it names; the others stay as they were, on Auto and open to conditions. A slot the player sets by hand after that comes before the outfit.

A colonist changes for a real stretch of an activity, not for one tree.

## For one colonist

The player can also say which outfits a condition triggers for one colonist alone, from that colonist's details or from the conditions screen. The outfits are the same shared ones.

One colonist's setup, their slots and their conditions, can be copied to others, so five guards are set up once.

## Decisions

Kevin, 2026-12-23: "the player may specify one or many sets to be worn in a given condition. this is not a condition for a set, but a condition that triggers a colonist now having a preference to wear that set (once again, just changing the weighting calc, no absolutes)". In short: "conditions trigger outfits."

Kevin, 2026-12-23, asked whether a colonist wears one whole outfit when a condition has two, or may mix pieces, like a red shirt with blue trousers: "they can mix".

Kevin, 2026-12-23, on what counts: "weather is just one type of condition". "sleeping is another", "combat is another", "logging is another". And: "there will be MANY more conditions in the future, radiation, germs, electromagnetic storms, it can be a HUGE list."

Kevin, 2026-12-23, on going by the weather alone: "what about a crafter or a cook that never goes outside? they wouldn't want to be in a snow parka". On what triggers it instead: "its when a colonist hits that effect. 'im cold' 'im hot'".

Kevin, 2026-12-23, on two conditions at once: "its an ordered list." On amounts: "the effects are not numerical", "behind the scenes when the event is triggered the data payload has the amount", and "their search behavior for an item should try and find something that meets that reqirement + a margin but not excessively more".

Kevin, 2026-12-23, on the Equipped tab: "you should be able to hard assign an outfit."

Decided while building, not by Kevin, 2026-12-23: a garment that went on while a condition asked for it comes off after it, even an ordinary shirt, and a garment's own definition says when it isn't everyday wear.

Kevin, 2026-12-23, on one colonist: "a player can specify set management for a specific colonist. this can be accessed through both the colonist details and/or the set management screen".
