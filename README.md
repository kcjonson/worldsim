# World-Sim

A C++20 game project featuring 3D procedural world generation and top-down gameplay on a round planet.

## Features

- 3D spherical world generation
- Top-down gameplay on that planet's own ground, with true distances everywhere
- Ground made in chunks as it is needed, all the way round
- **Vector-based assets (SVG)** with procedural variation and seamless blending
- Testable UI framework with inspection capabilities
- Custom Entity Component System (ECS)

## Prerequisites

- **C++20 compiler** (Clang, GCC, or MSVC)
- **CMake 3.25+**
- **Ninja + ccache** (build toolchain, setup below)
- **vcpkg** (for dependency management)
- **VSCode** (recommended) with extensions:
  - C/C++ (ms-vscode.cpptools)
  - CMake Tools (ms-vscode.cmake-tools)
  - clangd (llvm-vs-code-extensions.vscode-clangd)

## Setup

### 1. Install vcpkg

```bash
git clone https://github.com/Microsoft/vcpkg.git
cd vcpkg
./bootstrap-vcpkg.sh  # or bootstrap-vcpkg.bat on Windows
export VCPKG_ROOT=/path/to/vcpkg  # Add to your shell profile
```

On Windows (PowerShell), set it with an assignment, and persist it for future sessions:

```powershell
$env:VCPKG_ROOT = "C:\vcpkg"                                    # current session
[Environment]::SetEnvironmentVariable("VCPKG_ROOT", "C:\vcpkg", "User")  # persisted
```

> **Keep vcpkg current.** Dependencies are pinned in `vcpkg.json` via `builtin-baseline`
> (a vcpkg commit). If your local vcpkg checkout is older than that commit, configure fails
> with `no version database entry for <pkg> at <version>`. Fix it by updating vcpkg:
> `git -C $VCPKG_ROOT fetch && git -C $VCPKG_ROOT checkout <builtin-baseline> && $VCPKG_ROOT/bootstrap-vcpkg.{sh,bat}`,
> or just pull the latest master (the version database only grows).

### 2. Install the build toolchain (once per machine)

Local builds use Ninja with a ccache compiler cache (the presets wire both in). ccache is
what makes clean rebuilds, branch switches, and fresh git worktrees cheap: identical
compilations replay from the cache instead of re-running the compiler.

**macOS / Linux:**

```bash
brew install ccache ninja   # or apt-get install ccache ninja-build
```

**Windows** (needs VS 2022 or VS Build Tools with the C++ x64 workload):

```powershell
winget install Ccache.Ccache
./scripts/setup-msvc-env.ps1   # persists cl/ninja/rc paths + VCPKG_ROOT to the User env
```

The script makes `cl.exe` and the VS-bundled Ninja available in any plain shell, no VS
developer prompt needed. Re-run it after a Visual Studio update (the symptom of a stale
environment is `cannot open include file: 'corecrt.h'`).

Then configure the cache (any OS). `base_dir` makes ccache normalize absolute paths under
it so identical sources hit the same cache entries from any checkout beneath it: point it
at your checkout dir — git worktrees live inside it under `.claude/worktrees/`, so one
cache serves them all.

```bash
ccache --set-config max_size=30G
ccache --set-config base_dir=C:/Users/you/Code/worldsim   # your checkout dir
ccache --set-config hash_dir=false
ccache --set-config sloppiness=pch_defines,time_macros
ccache --set-config depend_mode=true
ccache --set-config namespace=worldsim-1   # retires pre-depend-mode manifests on upgrading machines
```

`depend_mode=true` is required for correctness with worktrees, not a tune-up; see
[build-performance.md](docs/technical/build-performance.md) for why. On Windows
`setup-msvc-env.ps1` applies this block for you.

### 3. Configure and Build

**macOS / Linux** (Ninja, single-config):

```bash
cmake --preset default

# Build
cmake --build build

# Run
./build/apps/world-sim/world-sim
```

**Windows** (Ninja Multi-Config + MSVC), from any shell:

```powershell
cmake --preset windows

# Build (pick a config)
cmake --build build --config Debug

# Run (note the per-config subdirectory)
./build/apps/world-sim/Debug/world-sim.exe
```

A Debug build optimizes the geometry and world libraries (`libs/geometry`, `libs/world`); configure with `-DWORLDSIM_OPTIMIZE_GEOMETRY=OFF` or `-DWORLDSIM_OPTIMIZE_WORLD=OFF` to step through one.

The build generates the SDF font atlas (`fonts/Roboto-SDF.png`) automatically, so a fresh
checkout needs no manual asset steps. On the multi-config Windows generator binaries land in
a per-config subdirectory (`Debug/`, `RelWithDebInfo/`); on single-config (macOS/Linux)
they're in the target directory directly.

Check cache effectiveness anytime with `ccache -s` (a warm rebuild should be >90% hits).

### 4. VSCode Setup

Open the project in VSCode. CMake should configure automatically.

**Build**: `Cmd+Shift+B` (or `Ctrl+Shift+B`)
**Format code**: `Shift+Alt+F` (manual - not on save)
**Debug**: Use the debug configurations in Run & Debug panel

### 5. Git Hooks Setup (Optional but Recommended)

Enable automatic code formatting on commit:

```bash
cd .git/hooks
ln -s ../../scripts/git-hooks/pre-commit pre-commit
```

This hook automatically formats staged C++ files before each commit.

## Project Structure

```
world-sim/
├── libs/              # Modular libraries (dependency layers)
│   ├── test-support/  # What tests and benchmarks share: the checkout's root, scratch folders
│   ├── geometry/      # Exact integer geometry, flat and on the planet
│   ├── theme/         # Worldsim's design system on salal's ui
│   ├── worldgen/      # Planet generation (the worldgen pipeline)
│   ├── planet-view/   # The planet globe's rendering
│   ├── world/         # The ground in chunks, places, the world camera
│   ├── assets/        # Asset definitions, registries, Lua, placement
│   ├── sim/           # ECS and systems, navigation, vision, construction
│   └── world-view/    # The world's rendering
├── apps/
│   ├── world-sim/     # Main game application
│   │   ├── scenes/   # Splash, menu, world creator, game
│   │   └── assets/   # SVG files, configs
│   └── ui-sandbox/    # UI testing/demo app
│       └── demos/    # Component demos
└── docs/              # Documentation
    ├── workflows.md   # Common development tasks
    ├── technical/     # Technical design docs
    └── specs/         # Product specifications
```

**Dependency Rules:**
- Each layer depends only on layers below it
- No circular dependencies
- `world-view` → `sim` → `assets` → `world` → `worldgen` → `foundation`; `world` and `sim` link neither `renderer` nor `ui`
- `foundation` and `renderer` live in [salal](https://github.com/kcjonson/salal) and arrive via CMake FetchContent, pinned by `GIT_TAG` in the root `CMakeLists.txt` (see `CLAUDE.md` for building against a local checkout)

For full details, see [docs/technical/monorepo-structure.md](docs/technical/monorepo-structure.md).

## Documentation

- **[CLAUDE.md](CLAUDE.md)** - AI assistant guidance (start here for AI agents)
- **Development status** - tracked in Specboard (board: Worldsim), see [CLAUDE.md](CLAUDE.md)
- **[Workflows](docs/workflows.md)** - Common development tasks and how-tos
- **[Technical Docs](docs/technical/INDEX.md)** - Architecture and design decisions
- **[C++ Coding Standards](docs/technical/cpp-coding-standards.md)** - Style guide and best practices
- **[Game Design Documents](docs/design/INDEX.md)** - Feature requirements and game design

## Development Workflow

1. Check Specboard (board: Worldsim) for current work
2. Read relevant technical documentation
3. Write code following **[coding standards](docs/technical/cpp-coding-standards.md)**
4. Format manually with `Shift+Alt+F`
5. Fix clang-tidy warnings
6. Test in `ui-sandbox` before integrating into main game
7. Update the Specboard item after significant work

For detailed workflows (adding libraries, creating scenes, etc.), see **[docs/workflows.md](docs/workflows.md)**.

## Testing

```bash
# Run all tests
ctest --test-dir build --output-on-failure

# Run UI sandbox
./build/apps/ui-sandbox/ui-sandbox --help
./build/apps/ui-sandbox/ui-sandbox --scene=button   # dev server on 8090
```

## Code Quality

- **clang-format**: Code formatting (`.clang-format`)
- **clang-tidy**: Static analysis and linting (`.clang-tidy`)
- Run formatter manually to learn the style
- Address warnings as you code

## License

Copyright (c) 2025 Kevin Jonson. All rights reserved.

This project is licensed under the [PolyForm Noncommercial License 1.0.0](LICENSE). You may use, modify, and distribute this software for non-commercial purposes only. Attribution is required.

For commercial licensing inquiries, please contact the maintainer.
