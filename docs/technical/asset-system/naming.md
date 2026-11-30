# Naming things

How a definition's display name and its `defName` are chosen, and how its files are named. The rules are written for a library of many thousands of definitions: the kind of a thing comes from where it lives, not from its name, and display text is data of its own.

## Display name

The display name is what the player reads: in the build menu, the info panel, the crafting and storage dialogs, toasts, and task rows.

- The name a person would call the thing.
- Words in Title Case, separated by spaces.
- Singular.
- A specific noun. A qualifier only where it tells two real things apart: Storage Box, Stone Axe.
- No placeholder qualifiers: no Basic, Simple, Generic, Spot, numbers, or version suffixes.
- Read as English does, qualifier first and head noun last: Oak Tree, Pine Tree, Stone Axe. The kind of thing is in the name only where a person would say it (Oak Tree, Oak Log, Berry Bush).

A def writes its display name as `<label>`, and a recipe writes its own `<label>`, the text of what it makes. Toasts and the build menu read the label. The crafting and storage dialogs title themselves from the `defName` by putting a space before each capital after the first, so the label must be exactly that text: write `<label>` on every def, and keep it equal to the `defName` spaced out.

## Id and name

An asset's id is its folder and its name, one folder deep: `flora/OakTree`, `storage/StorageBox`, `storage/Shelf`, `stations/CraftingArea`. The folder is the namespace and says what kind of thing it is, so no name carries a type prefix. It is the id rule the behavior library uses ([Queries and chains, Ids](../queries-and-chains.md#ids)).

- The name, the id's last part, is the display name with the spaces removed, nothing added and nothing dropped, so each can be derived from the other: Storage Box is `StorageBox`, Big Rock is `BigRock`. The definition declares only the name, as its `<defName>`; its folder supplies the namespace.
- Folder names are lowercase, as they are on disk under `assets/world` (`flora`, `storage`, `stations`). Names are PascalCase, letters and digits only.
- A name is unique within its folder and its registry. The same name may appear in another registry: a recipe takes the name of what it makes, so the recipe that makes a Storage Box is `StorageBox` in the recipe registry. A second recipe for the same product adds what differs, as a person would say it: Charcoal From Bone, `CharcoalFromBone` (every word capitalised, short ones too, so the label and the name derive from each other).
- Grouping and sorting in a list come from folders and category data, never from a shared part of the name.

| Display name | Id |
|---|---|
| Storage Box | `storage/StorageBox` |
| Shelf | `storage/Shelf` |
| Crafting Area | `stations/CraftingArea` |
| Big Rock | `misc/BigRock` |

## Files and folders

An asset's folder and its XML take the `defName`: `assets/world/storage/StorageBox/StorageBox.xml`; a recipe's file takes its `defName` too (`assets/recipes/furniture/StorageBox.xml`). Files inside an asset's folder are lowercase words joined by hyphens, named for what they draw or do, never for the item again: a parts item's drawings are named for the part and the face or top they cover (`body-front.svg`, `lid-top.svg`, `frame-top.svg`), and a drawing used by several faces takes the name they share (`body-end.svg` for the left and right ends). An area drawing is named for its area (`front-use.svg`, `clear.svg`), a script for its job (`parts.lua`).

## Test assets

A def made for testing is named `Test...` (`TestPartsBox`, `TestTallBox`) and is never shown to a player: it has no recipe and no `<placement>`, so it is in no build menu and the world never places it; only the dev verbs spawn it.

## Units

A quantity in a name, a field, or an element is named for what it measures in SI units: mass in kilograms (`<mass>`, `massKg`), never "weight"; lengths in metres (`marginMeters`, `distanceMeters`).
