# Conditions

Part of [Clothing](./README.md). What an outfit is, is in [Outfits](./outfits.md).

**Conditions trigger outfits.** A condition is something that's so right now: it's raining, they're asleep, they're fighting, they're logging. They all work the same way, and weather is only one kind. The player says which outfits, one or several, each one triggers.

The list is open, and it will get very long: radiation, germs, electromagnetic storms, and whatever a mod adds. So each condition is a definition in data that says what sets it off, and nothing in the choosing, the ownership rules, or the screens knows one condition from another. Adding one never means changing those. Garments don't know about conditions either: a condition triggers an outfit, and the outfit names the clothes.

The first ones:

| Condition | Example | Needs |
|---|---|---|
| Activity | a row of the [work priorities](../work-priorities.md) tree, at any depth: Fell trees, or all of Gathering | the work tree |
| Sleep | nightclothes | |
| Time | between two hours of the day | |
| Weather | rain, snow | weather in the game ([Weather](../../world/weather.md)) |
| Temperature | the air around them is below 5 °C, or above 28 °C | air temperature in the game |
| Combat | armour on | combat, which has no design yet |

**Temperature** is the air where the colonist is, with heating and shelter counted. A cook who never leaves a warm kitchen isn't asked into a parka, whatever the weather outside. What they're wearing isn't counted, or putting a coat on would end the reason for wearing it. It uses the same timer as "I'm cold" and "I'm hot" ([Dressing](./dressing.md#a-change-of-mind-lasts)), so a trip through a doorway doesn't flick it on and off.

While a condition holds, everything in its outfits weighs more in the colonist's choice. That's the whole effect. It doesn't order anyone into anything: a colonist with no work gloves within reach fells trees without them, and one who's freezing can keep a coat on that the outfit doesn't name. When the condition ends the weight goes with it.

Several conditions can hold at once, and each adds its own weight. There's no order between them. On a cold day at the trees, gloves from Logging and a coat from Winter both weigh more, and the colonist wears both.

A colonist changes for a real stretch of an activity, not for one tree.

## For one colonist

The player can also say which outfits a condition triggers for one colonist alone, from that colonist's details or from the conditions screen. The outfits are the same shared ones.

## Decisions

Kevin, 2026-12-23: "the player may specify one or many sets to be worn in a given condition. this is not a condition for a set, but a condition that triggers a colonist now having a preference to wear that set (once again, just changing the weighting calc, no absolutes)". In short: "conditions trigger outfits."

Kevin, 2026-12-23, on what counts: "weather is just one type of condition". "sleeping is another", "combat is another", "logging is another". And: "there will be MANY more conditions in the future, radiation, germs, electromagnetic storms, it can be a HUGE list."

Kevin, 2026-12-23, on going by the weather alone: "what about a crafter or a cook that never goes outside? they wouldn't want to be in a snow parka".

Kevin, 2026-12-23, on one colonist: "a player can specify set management for a specific colonist. this can be accessed through both the colonist details and/or the set management screen".
