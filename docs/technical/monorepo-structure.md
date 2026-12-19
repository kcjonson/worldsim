# Monorepo Structure

Created: 2025-10-12
Last Updated: 2026-12-11
Status: Active

## Context

World-sim is built as a monorepo containing multiple libraries and applications. Each library is designed to be self-contained and potentially extractable as a standalone open-source project in the future. However, we're avoiding premature optimization - libraries start simple and grow as needed.

## Library Organization

The monorepo is organized by dependency layers, from foundation to high-level:

```
libs/
├── test-support/        # What test and benchmark executables share: where the checkout is, scratch folders
├── geometry/            # Exact integer-mm 2D geometry (predicates, arrangement, booleans, offsetting)
├── theme/               # Worldsim's design system on sitka: the theme's tokens, the icon set
├── worldgen/            # Planet generation and 3D-to-2D sampling
├── planet-view/         # The planet globe's rendering
├── world/               # Chunks, tiles, terrain, the world camera
├── assets/              # Asset definitions, registries, Lua, placement
├── sim/                 # The ECS and its systems, navigation, vision, construction
└── world-view/          # Top layer - the world's rendering

salal (external, build/_deps/salal-src/ after a configure)
└── libs/
    ├── foundation/      # Base layer - the PRNG, deterministic math, noise, arenas, the task pool
    └── app/             # The window, the frame, input, the scene stack, the dev server

cedar (external, fetched by salal, build/_deps/cedar-src/)
└── libs/
    ├── core/            # Math types, colour, rect, styles, UTF-8, the log, resource paths. No GL
    └── renderer/        # Primitives, the batcher, fonts, vector/SVG, render targets

sitka (external, fetched by salal, build/_deps/sitka-src/)
└── libs/
    ├── input/           # Key, MouseButton, the input events, ActionMap
    └── ui/              # Components, layout, focus, theme, icons, which app hosts
```

### Engine libraries: salal, cedar and sitka

The engine lives in three repos, all through CMake FetchContent: [salal](https://github.com/kcjonson/salal), pinned by `GIT_TAG` in the root `CMakeLists.txt`, fetches [cedar](https://github.com/kcjonson/cedar) (the renderer) and [sitka](https://github.com/kcjonson/sitka) (the ui library) at the tags it pins, so salal's tag decides all three. Targets link `salal::foundation`, `cedar::core`, `cedar::renderer` and `sitka::ui`; cedar and sitka keep their headers under their own name (`<cedar/utils/Log.h>`, `<cedar/primitives/Primitives.h>`, `<sitka/Context.h>`) and their code in namespaces `cedar` and `sitka`, while salal's `foundation` keeps its spellings and namespace `foundation` (`<random/Pcg32.h>`). salal's `app` (`salal::app`, `<application/App.h>`, `<scene/Scene.h>`) is what every GUI app runs on: the window, the frame, input, the scene stack and the dev server, which each GUI app links; every GUI app's scenes are on sitka. The layering below still holds, five of its layers just live in other repos. Building against local checkouts instead of the tag is covered in `CLAUDE.md`.

### Dependency Rules

Each layer can only depend on layers below it:

```
theme
  ↓
world-view
  ↓
sim
  ↓
assets
  ↓
world, planet-view, app (salal)
  ↓
worldgen, ui (sitka)
  ↓
renderer (cedar), geometry, input (sitka)
  ↓
core (cedar), foundation (salal)
```

The game's own libraries keep the simulation away from the screen: `world` and `sim` link neither `renderer` nor `ui`, and `world-view` is the side that draws. `assets` links `renderer` for SVG tessellation and its thumbnails, so `sim` still reaches `renderer` through it; that edge is the one left to cut. `theme` links salal's `app` (its interface scale config) and sitka's `ui`, and only the three apps link `theme`, so the game libraries stay clear of it.

**No circular dependencies allowed.** For example:
- ✅ `theme` can depend on `ui` (layer below)
- ✅ `sim` can depend on `world` (layer below)
- ❌ `renderer` cannot depend on `ui` (layer above)
- ❌ `sim` cannot depend on `world-view` (layer above)

### Library Descriptions

**core/** (cedar)
- Math types (vectors, matrices, the 2D affine transform), colour, rect, the drawing styles, UTF-8, the log, resource paths
- No GL

**foundation/** (salal)
- The seeded PRNG, deterministic math, hash noise, arenas, the task pool, tunables
- No external dependencies except standard library

**geometry/**
- Exact 2D geometry on integer-millimeter coordinates (construction, navigation, vision substrate)
- Exact predicates, polygon constraint primitives, planar arrangement + face extraction
- Ring booleans, wall band offsetting with junction trimming
- Depends on: `foundation`, `core` (cedar)

**test-support/**
- What every test and benchmark executable shares, built only when tests are: where the checkout is, found from the running executable (`test_support::repoRoot()`, `<test-support/RepoRoot.h>`; [testing/README.md](../testing/README.md#where-tests-find-the-repo)), and a scratch folder of its own under the system's temp folder (`test_support::TempFolder`, `<test-support/TempFolder.h>`; [testing/README.md](../testing/README.md#temp-folders))
- Only test and benchmark targets link it, never a library
- Not `libs/assets/test-support/`, the `assets-test-support` target: that one belongs to `assets` and holds what tests of assets, sim, and the game read the shipped asset definitions with (`<assets-testing/...>`), while this one knows nothing about the game and sits below every library
- Depends on: `foundation`, `core` (cedar)

**renderer/** (cedar)
- Primitives over a batcher, behind a backend seam (OpenGL, or a null backend for headless tests)
- Fonts and SDF text, vector art and SVG tessellation, render targets, the base shader with a game's hooks
- Depends on: `core`


**theme/**
- Worldsim's design system on sitka: its theme as a Design Tokens file and the icon set as filled SVGs, both compiled in by sitka's `sitka_tokens()` and `sitka_icons()` (`<theme/Tokens.h>`, `<theme/Icons.h>`), and its own components on sitka's, Panel with its kicker and corner ticks and Avatar (`<theme/Panel.h>`, `<theme/Avatar.h>`)
- Both are written by the scripts in `docs/ui-prototype/scripts/`, from the prototype's tokens and icons
- The interface scale config every app and the layout tests share: `theme::uiScaleConfig()`, an `app::UiScaleConfig` (`<theme/InterfaceScale.h>`)
- Depends on: `ui` (sitka) and `app` (salal), both PUBLIC

**worldgen/**
- The planet pipeline: plates, crust, terrain, erosion, climate, biomes (namespace `worldgen`)
- 3D-to-2D sampling (converting the spherical world to flat tiles)
- Depends on: `geometry` (the shift grid river and pond gathers keep their sums on), `foundation`, `core` (cedar)

**planet-view/**
- The planet globe: its mesh, colors, orbit camera and renderer (namespace `planetview`)
- Depends on: `worldgen`, `renderer`, `foundation`, `core`

**input/** (sitka)
- Key, MouseButton, the gamepad enums, the input events, the per-tick snapshot, ActionMap. Plain data

**ui/** (sitka)
- Components, layout, focus, the theme loaded from Design Tokens, icons from an MSDF atlas, animation, overlays, each scene's ui context
- Depends on: `renderer`, `input`

**app/** (salal)
- The window, the frame and its pacing, device input, the scene stack and overlays, the clipboard, settings and saves, the dev server
- Depends on: `ui` (sitka), `renderer` (cedar), `foundation`

The game's libraries each keep their include root at the library folder with one folder inside it, so `libs/sim/ecs/World.h` is `<ecs/World.h>` and `libs/assets/assets/AssetRegistry.h` is `<assets/AssetRegistry.h>`.

**world/**
- Chunks and their streaming, tiles, terrain polygons and distance fields, biome generation, the world camera (namespace `world`)
- Depends on: `worldgen`, `geometry`, `foundation`, `core`

**assets/**
- Asset definitions and registries, the Lua generators, config (work, recipes, task chains), placement (namespace `assets`)
- `assets/placement/` also holds the CPU halves of the world view that placement needs at placement time: `BakedEntityMesh`, `WorldDepthSort` and `RenderContext`
- Depends on: `world`, `geometry`, `renderer`, `foundation`, `core`

**sim/**
- The ECS and its systems (`ecs`), navigation (`nav`), vision, construction (`construction`)
- Depends on: `assets`, `world`, `geometry`, `foundation`, `core`

**world-view/**
- The world's rendering: the ground pass and its shaders, the entity renderers, the ECS system that draws dynamic entities, and cedar's base shader with the game's hooks (namespace `worldview`)
- Depends on: `sim`, `assets`, `world`, `renderer`, `foundation`, `core`

## Applications

```
apps/
├── world-sim/           # Main game application
└── ui-sandbox/          # UI testing and demo application
```

Both applications depend on the libraries they need. The main game uses most/all libraries, while ui-sandbox primarily uses `foundation`, `renderer`, and `ui`.

## CMake Structure

Each library has its own `CMakeLists.txt` and can be built independently. The root `CMakeLists.txt` adds subdirectories in dependency order.

Example library structure:
```
libs/renderer/
├── CMakeLists.txt
├── include/renderer/
│   ├── renderer2d.h
│   └── renderer3d.h
├── src/
│   ├── renderer2d.cpp
│   └── renderer3d.cpp
└── tests/
    └── renderer_tests.cpp
```

## Trade-offs

**Pros:**
- Clear dependency boundaries prevent spaghetti code
- Libraries can be tested independently
- Future extraction to separate repos is straightforward
- AI agents can understand the architecture quickly

**Cons:**
- More boilerplate (CMakeLists.txt per library)
- May feel over-engineered early on
- Need discipline to avoid breaking dependency rules

**Decision:** Accept the upfront structure cost for long-term maintainability.

## Related Documentation

- Design Doc: [Project Requirements](/docs/design/requirements/functional.md)
- Tech: [Build System](./build-system.md)
- Code: *To be added once implemented*
