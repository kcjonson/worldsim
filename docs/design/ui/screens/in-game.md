# In-game

![In-game HUD](../mocks/in-game.png)

HUD anatomy:

![In-game HUD regions](../mocks/in-game-anatomy.svg)

The colony management HUD. Everything the player reads and does during a session lives here: the world view, colonist roster, selected-entity panel, minimap, storage readout, task queue, and command bar. A modal dossier dialog covers the screen when the player presses the eye button in a colonist's panel.

Reached from [Main Menu](./main-menu.md) via "Continue," or from [Landing site](./landing-site.md) after "Begin Descent." The "Menu" button in the HUD top-right returns to [Main Menu](./main-menu.md).

---

## Layout overview

The HUD is an absolute-positioned overlay on top of the faux 2D world canvas. Every panel is independently positioned; nothing uses a layout grid at the screen level.

```
[TOP BAR]                              52px, full width
[ROSTER]          ← 224px wide, top: 64px, left     (stacks vertically, scrolls above the info panel)
[INFO PANEL]      ← 320px wide, bottom-left corner
                  [MINIMAP]            232px wide, top-right column
                  [STORAGE]            "
                  [TASKS]              "
[ZOOM]            ← 34px, bottom-right
[TOASTS]          ← 280px, bottom-right above zoom
[COMMAND BAR]     ← centered, bottom
```

---

## World view

The background beneath all HUD panels is a simulated 2D tile view. In the prototype this is a set of absolutely positioned CSS divs that establish terrain regions, a river strip, scattered tree/bush sprites, the crashed ship, and the selected colonist indicator. A tile grid overlay (48×48px cells, `--line-hairline` at 40% opacity) subdivides the world. A vignette radial gradient darkens the edges.

The selected colonist shows as a white dot with an amber pulsing ring (scale oscillates between 1.0 and 1.15 over 2s) and a name label below in mono.

The crashed ship is rendered as a `rocket` icon (26px, amber) with an amber radial glow, rotated −24°, positioned at roughly 44% left / 50% top.

---

## Top bar

52px tall, full width, `--z-panel`, semi-transparent (`--bg-base` fading to ~86% transparent at the bottom edge, backdrop-filter blur 6px), hairline bottom border.

Three-column grid: `1fr auto 1fr`.

**Left — colony identity**

- `◈` glyph (20px, amber, amber glow)
- Colony name: "Hollow Reach" (Chakra Petch, 600, `--fs-md`, `--text-bright`)
- Sub-line: "3 survivors" (mono, `--fs-2xs`, `--text-faint`)

**Center — clock + speed controls**

The clock displays:
- Day number: "Day 14" (Chakra Petch, 600, `--fs-md`, `--text-bright`)
- Time: "09:42" (mono, `--fs-md`, `--data-bright`): hours and minutes since midnight on the planet's one clock, past 23 on a day longer than 24 hours ("31:05" on a 40-hour day)
- Day dial: a small sun arc beside the time, 30 by 18 px, for the sun at the centre of the view. A thin arc over a horizon line; the sun is a dot, left to right from morning to evening by its hour angle and up and down by its height, amber while it is up, the data colour in twilight, and faint at night. Through a polar day it stays over the line, through a polar night under it. No season is shown ([Game clock](../../features/game-clock.md#the-clock-face))

Below (or beside) the clock sits a speed control strip: four `<button>` elements inside an inset pill container. Speeds in order: pause, play, fast, very fast. The active speed button is amber-filled with amber glow; others are `--text-dim` on `--bg-inset`.

**Right — alerts + menu**

- Alert button: amber alert icon (16px), small crit-red badge with count "1" (9px mono, positioned top-right of button). Color: `--status-warn` normally, badge background `--status-crit`.
- "Menu" button: `Button` variant `secondary`, size `sm`, icon `menu`. Navigates to `go("menu")`.

---

## Colonist roster (left strip)

Positioned 64px from the top, 12px from the left, `--z-panel`, 224px wide. A vertical stack of colonist cards with `var(--space-2)` gap, one for every colonist.

The roster is as tall as its cards until it reaches the room kept for a colonist's info panel (380px at the bottom of the window), then its cards scroll, with the kit's scrollbar in a 10px strip beside them. The room is kept whether or not anyone is selected, so selecting and deselecting move nothing in the roster, and the second press of a double-click lands on the same card. At 100% that is about 8 cards at 1280x720 and 10 at 1920x1080. A panel taller than that room, or the task list over it, takes more from the roster, down to two cards.

- The wheel over the cards, their gaps, or the scrollbar is the roster's, at its ends too, and never zooms the camera. Beside the roster, and in the empty room under it, the wheel and clicks are the world's.
- Selecting a colonist anywhere else (in the world, say) scrolls their card wholly into view, by the least that does it. Clicking a card scrolls nothing, even one the roster's end cuts through.
- A colonist joining, leaving or dying leaves the cards in view where they are. The rest keep their order, and a newcomer goes last.

Each card is a `<button>` with a 2px amber left border when active (transparent otherwise), `--bg-panel` base → `--bg-panel-raised` when active.

Card interior — horizontal flex:
- `Avatar` (30px, mood-tinted, selected ring when card is active)
- Info column (flex: 1):
  - Name row: first name left (Chakra Petch, sm, `--text-bright`), mood percentage right (mono, 2xs, color from `moodColor()`)
  - `Meter` (inline, tone `accent`, size `sm`): label = current task, `valueText` = task progress %. This meter shows inline with the label and value on one row.

**Single click** — selects the colonist, updating the Info Panel.

**Double-click** — selects the colonist and centers the camera on them.

`moodColor()`: crit (< 0.3), warn (0.3–0.54), ok (≥ 0.55).

---

## Info panel (bottom-left)

320px wide, 12px from bottom and left, `--z-raised`. A `Panel` (accent `accent`, corners, flush) showing the selected colonist's compact dossier plus four quick tabs.

### Header

Flex row:
- `Avatar` (52px, mood-tinted)
- Text column: full name (Chakra Petch, `--fs-md`, 600), then two inline `Meter` rows: Mood (tone `auto`), current task (tone `accent`)
- Icon buttons: eye icon (opens full dossier dialog), close icon

### Tabs

Four `Tabs`: Needs (heart), Bio (user), Gear (box), Log (list). Default: Needs.

### Needs tab

A list of need rows. Each row: icon (13px, `--text-dim`) + `Meter` (label = need name, tone `auto`, size `sm`, value 0–1, percentage valueText). Mock needs: Food, Rest, Water, Recreation.

### Bio tab

A short italic paragraph (`--fs-sm`, loose line height, `--text`). Mock text for Mara: "Flight engineer, 34. Steady hands, sleeps poorly. Took the expedition to outrun a debt she won't discuss."

### Gear tab (compact HUD variant)

A compact read-out, not the full paper-doll. Shows:

- Armed status: current item (icon + name); if present, a hint in `--text-faint` shows hand class (2H / 1H / •) and "both hands" or "one hand." If nothing held: "Unarmed."
- Belt row (if any belt slots filled): "BELT" label + icon chips for each filled slot.
- Carry `Meter` (tone `data`, size `sm`): label "Carry," value = `totalCarryKg / CARRY_CAP_KG`, valueText = "X.X / 35 kg." The weight is the Inventory tab's: everything in the hands, on the belt, and in the pack, tools too.
- Pack chips: a wrapping flex row of small chip elements (icon + optional quantity badge) for each item stack in the pack. Chip tooltip = "name · count · kg."

This is a read-only summary. The [Equipped](#equipped-tab) and [Inventory](#inventory-tab) tabs of the details dialog have it in full.

### Log tab

The colonist's thoughts, the same list as the dossier's [Log tab](#log-tab-1): the Notable / All control, the blocks newest first, and "Show older". The list is at most 240px tall and scrolls inside the panel. It is built only while the tab is shown.

### Actions row

Below the tab body, a hairline top border, then three small buttons: Draft (data tone, icon `bolt`), Go to (secondary, icon `crosshair`), Priorities (ghost, icon `list`), which opens the [work table](../../game-systems/colonists/work-priorities.md) at his column.

---

## Right stack

232px wide, positioned 60px from top and 12px from right, `--z-panel`. Three panels stacked with `var(--space-2)` gap: minimap, storage, tasks. Storage and tasks have a collapse toggle in their panel header.

### Minimap (Region panel)

Panel: title "Region," accent `data`, corners, compact, flush.

The map body is an inline SVG (`viewBox="0 0 100 64"`, `preserveAspectRatio="xMidYMid slice"`) that shows a stylized top-down terrain sketch: land blobs, a water region, a river path, a faint grid, and several map markers.

SVG content:
- Background fill `#0c130e`
- Two land ellipses (dark greens)
- Water polygon (blue-gray)
- River path (stroke only, blue-gray, `opacity 0.7`)
- Grid lines (`--line-hairline` 22% opacity)
- Crashed ship indicator: amber rotated rectangle at ~42% x / 30% y
- Resource markers: three green circles (trees or resource nodes)
- Colonist dots: three white circles for on-map colonists
- Current view box: amber hairline rectangle showing the camera viewport

The viewport box (`rect x=36 y=22 width=26 height=20, stroke --accent-bright, strokeWidth 0.8`) indicates where the 2D world camera is currently pointing.

**Coordinate label** — absolute bottom-left of the map body, mono, `--data-bright`: "14.2°N · 9.8°W."

**Off-map colonist markers** — any colonist outside the current map view gets an arrow + distance label projected onto the minimap's inner perimeter. The projection formula:

1. Convert the colonist's `bearing` (0 = north, clockwise degrees) to a unit vector: `dx = sin(bearing), dy = -cos(bearing)`.
2. Scale to reach the inset perimeter: `half = 0.5 - 0.12 = 0.38`; `scale = half / max(|dx|, |dy|)`; position = `(0.5 + dx·scale, 0.5 + dy·scale)` in unit space, then multiply by 100 for percentage.
3. Place a `chevronUp` icon (12px, amber, amber glow drop-shadow) at that point, rotated by `bearing` degrees so it points outward. A distance label (`--fs-2xs` = 9px, mono, amber) appears below the arrow.

Mock off-map colonists: Dex at bearing 40°, 180m; Joon at bearing 118°, 95m; Vale at bearing 318°, 240m.

### Storage panel

Panel: title "Storage," accent `data`, corners, compact. Collapse toggle (chevronUp/Down) in header actions.

When open: a list of resource rows. Each row: icon (14px, `--text-dim`), name (flex: 1, `--fs-sm`), count (mono, `--fs-sm`, bold, `--text-bright`). Hover highlights the row with `--bg-hover`.

Mock resources: Wood 142, Stone 88, Food 36, Metal Scrap 21, Plant Fiber 54.

### Tasks panel

A collapsible header button, "Tasks (N)" with a chevron, N the number of rows. Expanded, a box under it whose rows scroll (320px with the header, less where the lists down the right end would otherwise cover the zoom buttons). One row per goal with something to do (a storage container to stock, a cut, a craft, a build site, a placement), and per storage container short of a minimum, whether or not anybody can do anything about it. A rule with no minimum takes what turns up: with nothing for it to take it is no row, or every container would be one. Rows are sorted by kind (cut, craft, haul, build, place), then nearest the camera first.

Each row is two lines, both wrapping to the row's width:
- Line 1: the goal ("Haul Wood", "Cut for Wood (for crafting)", "Haul Stone (for building)", "Build structure"), with its position and distance at the right (`(10, 15)  5m`).
- Line 2: "status - detail", in `--status-ok`, or `--text-dim` while the goal is held up.

**Statuses:**
- `Working` — someone's current task serves it; the detail names them.
- `Unassigned` — nobody works it, within 50m of the camera.
- `Available` — nobody works it, further than that; the detail starts "far".
- `Waiting (all known sources claimed)` — a colonist knows a source, but another colonist holds every one known; not shown while any colonist found one free (even if his own load keeps him from it) or regrowing.
- `Waiting (no known source)` — more is needed than is on its way, and no source of it is known; the detail names whoever is bringing part of it.
- `Waiting (nobody allowed has seen it)`, `(nobody allowed)`, `(nobody can reach it)`, `(no room)`, `(not ready yet)`, `(those who could are busy)`, `(everyone's busy)` — a storage container is short of a minimum the player set, and nobody was offered the work: the reason the [work table](../../game-systems/colonists/work-priorities.md) gives for it. It never says where the goods are. Short of several things, each is judged by itself: the status is the first one's reason, those there are goods for before those nobody knows of, and the detail gives the others theirs.
- `Blocked` — a craft waiting on its materials; the detail reads "2/5 materials".
- `Blocked: needs a tool` — a cut for a storage container, a craft, or a build site, when no colonist who knows a source holds the tool it takes or could go and get one; the detail starts with the tool ("Axe; needs 10"). A craft's or a build site's is left out while its haul of the same item serves instead: more of it is known, loose or stored, or all that is still needed is on its way. A storage container's asks only for what the known goods don't make up, and is left out when they make up all of it.
- A build site reads `Blocked: needs a tool` (the detail names the tool) while something stands on it that nobody has the tool to clear and nobody is delivering, else `Needs materials` (the detail names whoever delivers), `Building` ("Mara (40%)"), or `Ready to build` ("40%").

**Detail**, its parts joined with "; ":
- The workers: one or two names, more as the first two then "+N" ("Mara, Idris +2").
- For a cut or haul of one item, what is on its way (what the colonists' claims count as coming) and what its storage container, craft, or site still needs beyond that: 12 short with 4 coming reads "needs 8, 4 on the way", either part left out at zero. A haul into a storage container shows only "4 on the way", since a storage container's free room is no shortfall; one that waits shows what its minimum still lacks ("needs 60"), by item where it takes several things ("needs 60 Wood, 8 Stick"). Its cut asks for what is short beyond the goods the colony knows of.
- While nobody works it, the colonists whose last decision offered them work toward it: "known to Rin, Joon".
- For a storage container, what it is short of that nobody was offered and the status doesn't speak of, with the reason: "needs 10 Wood: no known source". So work on one of its items doesn't hide that another waits.

So a row can read "Haul Wood / Working - Idris; 4 on the way" or "Cut for Wood / Unassigned - needs 30; known to Rin".

---

## Zoom controls

Three stacked square buttons (34×34px each, `--bg-panel`, `--line-edge` border) anchored bottom-right (above the right edge of the toasts column). Icons: plus, home (reset zoom), minus. Hover turns border amber and icon amber-bright.

---

## Notification toasts

280px wide, bottom-right, 64px from the bottom, `--z-toast`. A vertical stack (gap `var(--space-2)`) of toast cards that slide in from the right.

Each toast: flex row with a 3px accent left border (tint by severity: info = `--status-info`, warn = `--status-warn`, crit = `--status-crit`), an icon (matching severity color), a text column (title in Chakra Petch + body in `--fs-xs`), and a close button.

Closing a toast removes it from the displayed list (tracks dismissed indices in local state).

Slide-in animation: `opacity 0 + translateX(16px)` → normal, `--dur`.

Mock notifications:
- "Construction complete" / "Foundation in Sector 4 is finished." (info)
- "Idris is hungry" / "Food need is low. No prepared meals available." (warn)
- "Storm front inbound" / "Seasonal storm in ~2 days. Secure loose cargo." (crit)

---

## Lesson panel

360px wide, centered under the top bar, 12px below it, `--z-panel`. Shown while a [tutorial](../../features/game-start/tutorial.md) lesson is running: title (Chakra Petch), one or two sentences (`--fs-sm`), the goal and its count (mono), and Skip and Skip all as quiet text buttons. It hugs its content's height and covers nothing else. The control or thing the lesson is about has a pulsing amber outline.

---

## Command bar

Centered, bottom, 12px from the bottom edge, `--z-panel`. A horizontal pill (`--bg-base`, `--line-edge` border, `--shadow-pop`, `--radius-md`, padding `var(--space-2)`).

Four command category buttons, each with an icon + label + chevron-up caret. Clicking a category button toggles its popup menu (clicking again or clicking another category collapses it). Only one menu is open at a time.

**Categories:**
- Orders (bolt): Chop, Harvest, Mine, Hunt, Haul, Cancel ([Colony orders](../../game-systems/world/colony-orders.md); Haul has its own spec)
- Zones (layers): Stockpile, Field, Dumping, Fields list
- Build (hammer): Foundation, Wall, Door, Floor
- Production (box): Campfire, Crafting Area, Shelf

Beside them, with no menu: Work, the [work priorities](../../game-systems/colonists/work-priorities.md), and Conditions, [what sets off a change of clothes](../../game-systems/colonists/clothing/screens.md#conditions). Each opens a dialog.

**Active state** — the button background goes to `--bg-active`, label to `--accent-bright`.

**Popup menu** — floats 8px above the button, left-aligned, `--bg-panel-raised`, `--line-edge` border, `--shadow-pop`. Each item row: icon (14px) + label. Hover: `--bg-active`, `--accent-bright`. Enters with `menuRise` (opacity + translateY(6px) → normal, `--dur-fast`).

**Keyboard hint** — right of the category buttons, a divider then small text showing a `KeyCap` shortcut: `Space` pause.

---

## Colonist details dialog

![Colonist dossier](../mocks/in-game-dossier.png)

![The prototype's Gear tab, now Equipped and Inventory](../mocks/in-game-dossier-gear.png)

Dossier anatomy:

![Colonist dossier regions](../mocks/colonist-dossier-anatomy.svg)

Opened by the info panel's eye button. A `Dialog` (size `lg`, modal) using the design-system Dialog primitive.

> **Implementation status (in-game C++ dossier).** The dialog shell, persistent header, kicker/footer, tab bar, and the Bio / Health / Memory / Tasks tab layouts are built and match the prototype at the element level. Remaining gaps are tracked in Specboard under WOR-674, In-game dossier fidelity (remaining tabs and footer):
> - **Skills, Social: placeholders.** Rendered as honest "not yet simulated" empty states; no backing systems exist yet (no skills or relationships systems).
> - **Bio traits** render as plain text, not `Badge` chips. **Tasks** current-task panel is simpler than the prototype (no progress bar / type / distance breakdown). **Memory** entity rows show map coordinates, not distance-from-colonist, and "Threats" is a placeholder category.
> - **Footer:** Close works, and **Work Priorities** opens the [work table](../../game-systems/colonists/work-priorities.md) at his column; **Draft** is visual-only (no backing system).
> - Size: the dialog is the prototype's 760 ui px wide, and as tall as its tallest tab needs for that colonist (Inventory, Tasks, and Log aside, see [Tabs](#tabs-9)), measured when it opens and held until it closes, so switching tabs, new data, or pressing the eye button again for the same or another colonist never resizes it; a tab that later outgrows it scrolls. The interface scales to the window ([Interface scaling](../ui-scale-setting.md)). Its height is capped at 88% of the canvas (width 92%) and the tab area scrolls in what's left, so it fits the smallest canvas. So the Bio tab sits in more room than the mock's, which sized each tab on its own.
> - Not yet stress-tested for text overflow with a **data-rich colonist** (long backstory, many known entities/tasks); only placeholder data has been exercised.

### Header area

Avatar (72px, mood-tinted) beside a 2×2 `Stat` grid: Role, Origin, Age (unit "yrs"), Mood (percentage, tone crit if < 0.4, else ok). Dialog kicker: "Personnel File · {role}". Dialog title: colonist name.

### Tabs (9)

Bio (user), Needs (heart), Skills (hammer), Social (users), Equipped (box), Inventory, Memory (eye), Tasks (list), Log (clock). The icons are the prototype's; in the game the tabs are labels alone.

The tab set mirrors the real colonist systems (see the data notes in the prototype's `mock.ts`). Needs is the prototype's Health tab, since in-engine health *is* the needs + mood system.

The dialog's height is set by the tabs whose content is bounded: Bio, Needs, Skills, Social, Equipped, and Memory, whose categories show at most three rows each. A tab whose content is a list that grows with the colonist (Inventory's stacks and owned things, Tasks' known work, Log's thoughts) doesn't count; it fills the tab area the others set and scrolls there. So a colonist with a long log or a lot of known work opens the dialog no taller than one with none, and switching to those tabs never resizes it.

#### Bio tab

Backstory paragraph (`--fs-md`, `--lh-loose`). `Divider` "Traits." Trait `Badge` chips (same tone logic as party selection). Current task note: hammer icon + "Currently: {task}" in amber.

#### Needs tab

![Needs tab](../mocks/in-game-dossier-health.png)

The colonist's Needs + Mood system. A full-width `Meter` for Mood (tone `auto`) at the top, captioned that mood eases toward a target made of the needs and the thoughts the colonist holds. Then the colonist's needs, every need of its creature's list (a mod's included), in a 2-column grid; each row is an icon (14px, `--text-dim`) + `Meter` (size `sm`) colored against that need's *own* thresholds: `crit` below its critical threshold, `warn` below its seek threshold, else `ok`.

Two groups: **Needs**, every need the colonist acts on (Hunger, Thirst, Energy, Bladder, Digestion, Hygiene, Recreation), and **Comfort**, the needs it only tracks (Temperature), rendered slightly dimmed, with a note that colonists don't act on them. Which group a need is in comes from the colonist's behaviors: a need some behavior meets is acted on.

Beside the needs, a **Mood breakdown** divider over the parts of the mood target, the same contributions the target is summed from:

- One row per need that is costing something, the largest cost first: the need's label and its cost at the right (mono, "-12.5"). A need that costs nothing is not listed.
- When the need rows come to 100 or more, a muted line under them in the small print: "Needs take mood to 0 at most". The needs score has a floor of 0, so past it the need rows no longer subtract from 100; the needs part is 0.
- One row per held thought with a mood effect, the largest amount first by absolute value and equal amounts by newest arrival: the event's label (" x3" after a stack), its time left under it in the small print, and its amount at the right ("-10", a stack's whole amount). Time left is in its largest unit, rounded to the nearest and never 0: minutes under an hour, hours under two days, then days ("12 min left", "22 hours left", "2 days left"); one held by a condition reads "while soaked". With none, the small print reads "No thought is moving this colonist's mood."
- Target: the target as a percentage, to one decimal like the rows ("65.5%", "72%").

Every amount is shown to one decimal. The needs part is 100 plus the need rows, or 0 when the floor line shows; the needs part plus the thought rows gives the target within rounding. When that sum is past 0 or 100 the target is clamped: the Target row reads the clamped value and a muted note under it gives the sum, "Clamped: the parts add to 112%". The note shows only when the target itself is clamped, never for the needs' floor.

The value on the meter eases toward the target, so the two differ while mood moves.

A **Body & Ailments** divider closes the tab over a dashed empty-state panel ("No injuries or ailments / Wounds, illness, and treatment arrive with the medical update") — the injury/medical system isn't built yet.

#### Skills tab

2-column grid. Each cell: icon (14px, `--text-dim`), skill name (flex, `--fs-sm`), fixed-width `Meter` (120px, tone `accent`, value = level/20, valueText = level). Scale 0–20.

Skills per colonist match the `COLONISTS` mock data (same as party selection screen).

#### Social tab

A list of relationship rows. Each row: `Avatar` (36px) + name/relationship text column + a `Badge` with the relationship score.

Mock relationships (Mara's perspective):
- Idris Okonkwo — "Crewmate · Respected" — Badge `ok` "+24"
- Rin Calloway — "Crewmate · Acquaintance" — Badge `default` "+6"

Trailing muted note: "Relationships deepen as the colony shares meals, work, and close calls."

#### Equipped tab

What it's for is in [Clothing screens](../../game-systems/colonists/clothing/screens.md#colonist-details-equipped-tab). The outfit they're assigned is at the top. Under it, from the left: a column of six slots, the colonist from the front in what they wear, the other six slots, and the sidebar for the selected one. "Copy to..." is at the bottom and lists the other colonists to tick. The button beside it, "Ana's conditions" for Ana, opens the Conditions screen on hers; a long name is cut and the pointer resting on it shows it whole.

- A slot has its name, how it's set at the right (Auto is dim), and what's in it with what that's made of. What doesn't fit ends in "...". A "!" in the warning colour says something asked for isn't worn. The selected slot has a light border and a raised fill.
- The sidebar has the garment's whole name, whose it is when it's somebody else's, and the reason in full. Then the ways the slot can be set, and the tree of types while it's set to only these. The tree folds, and a branch with only some of it ticked has a dash.
- Unticking the last box puts the slot on Auto and leaves the tree there, so the next box can be ticked. It goes once another slot is selected.
- Nothing moves or changes size with what it shows. The sidebar scrolls.

#### Inventory tab

What it lists and why is in [equipment.md](../../game-systems/colonists/equipment.md#inventory-tab). Two sides with a vertical divider between them, each scrolling by itself, so neither sets the dialog's height.

**Left, what they carry.** A box for each hand, or one "Both hands" box for something that takes both; an empty hand's box is dimmer and reads "Empty". Under the hands, two columns: the belt's box with the slots used at its right ("1 of 2") over a row for each tool, and the same for the back with a row for each stack, its amount after the name and its weight at the right. At the bottom, outside the scroll: "Carrying", a meter that turns to `warn` above 85%, and "9.7 of 25 kg".

**Right, "Owned, kept elsewhere"** with the total beside the title. A heading for each place, with a chevron and a count, and a line for each kind of thing there, with how many after the name when there is more than one ("Shirt, Material One x12"). The counts are of things, not lines. A press on a heading closes or opens its place, and it stays that way until the dialog shows another colonist; all of them start open. The list can run to hundreds of lines, so every heading is built but only the lines in view. A count that changes moves nothing. When a line above the top one comes or goes, the scroll moves with it and the lines being read stay where they are, except that a list scrolled to its very end shifts when something is added above.

#### Memory tab

![Memory tab](../mocks/in-game-dossier-memory.png)

The colonist's personal, line-of-sight knowledge (the `Memory` component, populated by the vision system). A summary row at top shows two metrics: locations known (total) and sight range (meters). Below, a 2-column grid of capability categories — **Food Sources**, **Water Sources**, **Resources**, **Colonists**, **Threats** — each with an icon, name, and count `Badge`. Under each category, a sample of known entities: name + distance (mono, `--data-bright`) + last-seen freshness (mono, `--text-faint`; stale entries read "may be gone" in `--status-warn`), with a "+N more" line when the list is truncated. Empty categories read "None sighted."

Trailing muted note: memory is personal (not the colony's shared map) and goes stale until revisited.

#### Tasks tab

![Tasks tab](../mocks/in-game-dossier-tasks.png)

The colonist's work, drawn from the colony goal registry. A prominent **Currently** panel (amber left border) shows the active, self-assigned task: type (Chakra Petch), target, nav state + distance (mono), and a progress `Meter`. Below a "Known Work" `Divider`, the Tasks panel's rows for the goals the colonist works or its last decision offered work toward (a craft or build counts as well as a cut or haul), distances measured from the colonist; "No known work nearby." when there are none, and a "+N more" line past 40. Each row: the goal over its detail (the panel's detail, e.g. "Idris; needs 12, 4 on the way"), the distance, and the status as a `Badge`: Working (`data`), Available (`ok`), Blocked (`crit`), either Waiting (`warn`), anything else plain.

Trailing muted note: colonists pick the highest-priority job they know about on their own; what the player wants each one to favour is set in the [work table](../../game-systems/colonists/work-priorities.md), which the footer's Work Priorities opens.

#### Log tab

The colonist's thoughts ([Thoughts](../../game-systems/colonists/thoughts.md)), newest first by the latest arrival (a repeat folded into a held thought moves it up). A `SegmentedControl` (size `sm`) above the blocks reads Notable / All: Notable, the default, shows every thought that bubbled, the major thoughts, and those with a mood effect, and All shows every one recorded. At most the newest 50 blocks show; a ghost "Show older" button under them adds the next 50, and is gone when none are left. Another colonist starts again at 50. Each thought is one block:

- When it arrived, as the game date and time (mono, `--fs-2xs`, `--text-faint`): "Day 2, 07:55", the day clock as it read then, which setting the clock later doesn't change.
- The event, the feeling, and the mood adjustment in one line (`--fs-sm`, `--text`): "Slept on the ground. Miserable. -10 mood, 1 day". A stack shows its count and its whole amount ("Bottled up x3. Resigned. -6 mood, 1 day"); one held by a condition reads "while" and its cause ("-6 mood, while soaked"); one with no mood effect has no mood part ("Very hungry. Annoyed.").
- The quip in quotes, when the thought has one (`--fs-sm`, `--text-dim`).

Durations read in whole units: "45 min", "1 hour 15 min", "6 hours", "1 day". Event and feeling names are the `label`s in `assets/config/thoughts`, and none ends in a period (the loader refuses one). With no thoughts, an empty state reads "No thoughts yet"; with thoughts but none notable, "Nothing notable yet". The tab doesn't set the dialog's height ([Tabs](#tabs-9)): it fills the tab area and scrolls there. The log is built only while the tab is shown, and again only when the record changes.

### Dialog footer

Three buttons: Close (ghost, sm), Work Priorities (secondary, sm, icon `list`), Draft (primary, sm, icon `bolt`).

---

## Work table

A dialog over the running game, opened with P, the bottom bar's Work, or the Priorities buttons above: a row per kind of work and a column per colonist, Everyone first. What it holds and why is in [Work priorities](../../game-systems/colonists/work-priorities.md); this is how it is laid out.

- **Header:** the title, and at the right the colony's idle count, "3 idle", whose hover names them.
- **Above the rows:** Simple and Detailed, the **Show all work** checkbox, the search field (132 ui px), and the filter button (152), all within the width of the labels and the numbers, so they fit at every window and interface size. With a filter on, the button has an accent border and says what it is ("Open work, Ann"); more than it has room for is cut short, with all of it on hover. Its menu is checkboxes, rows with open work and rows changed from the default over a line, the colonists under it, and stays open while they are checked and as colonists come and go: the name under the pointer stays where it is, or with the pointer elsewhere the one with the keyboard's place, or the first in view. Past nine colonists they scroll.
- **Each row, left to right:** the label with its fold arrow (190 ui px), its numbers (424), then the cells: Everyone (72) and 64 a colonist.
- **The numbers:** Open, Done/day in hours, Trend, Allowed, Idle, Status. Zeros are dim (textDisabled), and so are Allowed and Idle on a row with nothing open. The trend is a line of the open count over five days with a dot at now, halfway up while it hasn't changed, and a row that has had nothing open in that time has none. Status is empty while the row moves; Nobody allowed is a red badge, a group's names of the rows nobody may do are red text, trouble the player can act on is orange text, and what is only waiting its turn is quiet text. A status too long for its column is cut short, and its hover has all of it, over each colonist's own reason, one line a colonist. An open hover follows the numbers.
- **Hovers:** a colonist's cell has his name and the row, then a line each for Last done, Tool, Skill, and Why not, as they apply; his head has his name and what he is doing, or why he is idle. An Everyone cell has one only where a newcomer would get something else than it shows: "A newcomer", "Starts with it on". None opens while a menu or the number strip is open, as it would lie over it.
- **A cell he can't use** is dimmed: its fill is under half as strong, a check, a "~", and a number up to 5 are textDim, and a cross, a higher number, and the skill are textDisabled.
- **The row under the pointer** is marked across its label, its numbers, and its cells with the kit's hover colour, which is faint. It lies over the cells, so it shows on the black of a forbidden one. The other rows have no colour of their own.
- **Scrolling:** the labels, the numbers, and the column heads stay put; the cells go both ways. Moving by the keys keeps the column and the row beside the focused one in view. Rows that join by the colony's work scroll the table so the one under the pointer stays put.
- **Size:** measured from the rows listed and the colonists as it opens, with room for twelve rows at least, and held until it closes, up to 92% x 86% of the window. At 1280 x 720 that is all but the last of the 27 rows, and eleven colonists.

---

## Notes on equipment model

The Equipped and Inventory tabs visualize the equipment model; for the underlying rules (hand classes, the slots of the pack and the belt, two-hand item exclusivity, worn apparel vs. carry capacity) see [equipment.md](../../game-systems/colonists/equipment.md). The summary: `hands = 0` items are pocket items (fit pack or belt pocket), `hands = 1` items are one-hand tools (fit hand slot, pack, or belt slot), `hands = 2` items occupy both hand slots and cannot be stowed.
