# Scenario 58: Tell a colonist to wear it

**Status:** ready  
**Last verified:** 2026-12-26 (Debug), every step with injected input

The player selects one garment on the ground and picks who is to wear it ([Told to wear one thing](../../design/game-systems/colonists/clothing/dressing.md#told-to-wear-one-thing)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). X,Y is dry open ground beside the first colonist, Bob. `faults` in `/api/state?what=items` is empty after every step.

1. `/api/dev/time?speed=0`. `/api/dev/colonist?at=<X+4>,Y&n=1&name=Ana`, and dress both (`/api/dev/wear?colonist=<id>&outfit=Settler`). `/api/dev/give?material=LongCoat&n=1&where=loose&at=<X+3>,<Y+3>`, and make it Bob's (`/api/dev/owner?thing=<coat>&colonist=<Bob>`).
2. Click the coat: under "Owner:" its panel says "Worn by:" beside a menu that shows "Nobody". Open the menu: "Nobody", "Bob", and "Ana", and `/api/ui/lint` counts 0.
3. Pick Ana: the menu shows her, "Owner:" shows her at once. Click her card and open her details (the eye on the panel), Equipped: Outerwear reads "Told to wear", over "Nothing" until she has it on.
4. `/api/dev/time?speed=1`: once free she walks to the coat and puts it on, her card reading "Changing clothes" and her panel naming the coat. Her Equipped figure and Outerwear show it, and she is drawn in it (long, to the shins; the stand-in coat is the shirt's colour, so look for the hidden trousers).
5. Speed 3 for a few hours, setting both colonists' needs to 95 now and then: she keeps it on.
6. On her Equipped tab press Outerwear, then Auto: the "Told to wear" choice and mark are gone, the slot reads Auto, and she still has the coat on.
7. Paused, a second coat on the ground: pick Bob, then Nobody. At speed 1 he leaves it where it lies.
8. `/api/dev/give?material=Stick&n=5&where=loose&at=<X+3>,<Y-3>`, and an `AxePrimitive` beside it. Select each: neither has "Worn by".
9. Exit the game (`/api/control?action=exit`).
