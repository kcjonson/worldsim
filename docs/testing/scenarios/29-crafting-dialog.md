# Scenario 29: Crafting dialog

**Status:** ready  
**Last verified:** 2026-12-03

The crafting dialog shows a recipe's work time as the craft's own duration, and a material whose
only known sources need a tool no colonist holds reads as blocked with the tool's name, in the
dialog and on the station's panel. A tool on the ground or in a storage container is not fetched,
so it does not unblock the material; one a colonist holds does.

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Then
`curl.exe "http://127.0.0.1:<PORT>/api/dev/reveal?on=1"`. Bob starts with no axe, and at the Quick
Start landing he has seen trees, woody bushes, and reeds.

Read Bob's `id`, `x` and `y` from `/api/state?what=colonists` (BID, BX, BY). Pick CX,CY on open
ground a few metres from him (`/api/dev/ground?pts=<CX>,<CY>` reads `valid` and `buildableNow`
true) and `spawn?def=CraftingArea&at=<CX>,<CY>&n=1&scatter=0`.

Clicks go in through `/api/input`, at positions read from `/api/ui/tree` times `layoutScale` from
`/api/state?what=uiscale`. `camera&x=<CX>&y=<CY>&zoom=20` puts the Crafting Area at the centre of
the window.

---

## Steps

1. Click the Crafting Area, then Open Crafting Menu: the dialog lists Primitive Axe, Storage Box and Workbench, and Primitive Axe's work time reads "5 seconds".
2. Click Storage Box: its work time reads "0.9 seconds".
3. Click Workbench: its work time reads "1.8 seconds", its row in the list is dim, and under Requires "6x Wood [no Axe]" is red while "4x Stick [OK]" and "4x Plant Fiber [OK]" are green.
4. Click Add to Queue and press Esc: the panel reads "Crafting: Workbench (0/1)" and "Blocked: Missing a tool", with "Wood: Axe" listed under "Needs a tool no colonist holds:".
5. `give?material=AxePrimitive&n=1&where=loose&at=<CX-1.5>,<CY-1.5>`, then `time?speed=3` for a minute: Bob brings the Stick and Plant Fiber to the patch and leaves the axe on the ground; the panel still reads "Blocked: Missing a tool".
6. `give?material=AxePrimitive&n=1&where=colonist`: the Blocked line and its list leave the panel.
7. Click Open Crafting Menu, then Workbench: its row is no longer dim and Wood reads "6x Wood [OK]" in green.
8. Press Esc and wait: Bob cuts a tree, brings 6 Wood, and crafts; `what=stations` lists no job left at the patch.
9. `ui/lint` reads `"count":0`.
10. Exit the game (`curl.exe "http://127.0.0.1:<PORT>/api/control?action=exit"`).

---

## Pass / fail

**Pass:** each recipe's work time is its work amount over 100, in seconds; with no axe held the
Workbench reads blocked on Wood for want of an Axe in the dialog and on the panel, a loose axe
changes neither, and an axe in Bob's pack clears both and he crafts the Workbench.

**Fail:** a work time of "0 seconds"; the Workbench shown as craftable while no colonist holds an
axe; an order that waits at 0/1 with no Blocked line on the panel; a Blocked line that stays once
Bob holds an axe.
