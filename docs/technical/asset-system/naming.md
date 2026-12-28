# Naming things

How a definition's display name and its `defName` are chosen, and how its files are named. The kind of a thing comes from where it lives, not from its name, and display text is data of its own.

## Display name

The display name is what the player reads: in the Production menu, the info panel, the crafting and storage dialogs, toasts, and task rows.

- The name a person would call the thing.
- Every word capitalised, short ones too (Charcoal From Bone), and the words separated by spaces.
- Singular.
  Produce is the exception: a thing that stands for an unknown count of the real item takes the plural or mass noun (Berries, Potatoes), since it is measured by mass.
- A specific noun. A qualifier only where it tells two real things apart: Storage Box, Big Rock.
- No placeholder qualifiers: no Basic, Simple, Generic, numbers, or version suffixes.
- Read as English does, qualifier first and head noun last. The kind of thing is in the name only where a person would say it (Storage Box, Berry Bush).

A def writes its display name as `<label>`; a def with no `<label>` shows its `defName`. A recipe writes its own `<label>`, the display name of what it makes.

A `<label>` names the one def in Title Case (Red Maple); a `<noun one other>` is the lowercase common word a count uses for it and every def like it (`3 trees`), so it is shared, never the label lowered. A plant that gives food is the exception: its noun is its own name (`12 berry bushes`), so a count of what a field will clear says what food goes with it.

## defName

A def's `defName` is its key in its registry: unique among every definition in that registry, whatever folder it is in, and every reference to it (a recipe's `thing=` and `<station>`, a dev verb's `def=`, code) uses it as written. A second def with a name already loaded replaces the first, so give every def a name of its own.

- The `defName` is the display name with the spaces removed, nothing added and nothing dropped, so each can be derived from the other: letters and digits only, PascalCase.
- The asset's folder says what kind of thing it is (`storage`, `stations`, `misc`), so the name carries no type prefix.
- The same name may be used in another registry: a recipe takes the name of what it makes, so the recipe that makes a Storage Box is `StorageBox` in the recipe registry. A second recipe for the same product adds what differs, as a person would say it: Charcoal From Bone, `CharcoalFromBone`.
- Grouping and sorting in a list come from folders and category data, never from a shared part of the name.

| Display name | defName |
|---|---|
| Storage Box | `StorageBox` |
| Shelf | `Shelf` |
| Crafting Area | `CraftingArea` |
| Workbench | `Workbench` |
| Big Rock | `BigRock` |

## Files and folders

An asset's folder and its XML take the `defName`: `assets/world/storage/StorageBox/StorageBox.xml`; a recipe's file takes its `defName` too (`assets/recipes/furniture/StorageBox.xml`). Folder names above an asset's own folder are lowercase (`flora`, `storage`, `stations`). Files inside an asset's folder are lowercase words joined by hyphens, named for what they draw or do, never for the item again: a parts item's drawings are named for the part and the face or top they cover (`body-front.svg`, `lid-top.svg`, `frame-top.svg`), and a drawing used by several faces takes the name they share (`body-end.svg` for the left and right ends). An area drawing is named for its area (`front-use.svg`, `clear.svg`), a script for its job (`parts.lua`).

An SVG's own mark is a group with the id `mark-<kind>`, the kind as marks.xml names it (`mark-chop`).

## Test assets

A def made for testing is named `Test...` (`TestPartsBox`, `TestTallBox`) and is never shown to a player: it has no recipe and no `<placement>`, so it is in no menu and the world never places it; only the dev verbs spawn it.

## Units

A quantity in a name, a field, or an element is named for what it measures in SI units: mass in kilograms (`<mass>`, `massKg`), never "weight"; lengths in metres (`marginMeters`, `distanceMeters`).
