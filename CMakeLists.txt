# 3.25 for CMAKE_MSVC_DEBUG_INFORMATION_FORMAT (CMP0141): the Windows preset
# selects /Z7 embedded debug info, which ccache requires to cache MSVC objects.
cmake_minimum_required(VERSION 3.25)

# Refuse Visual Studio's bundled vcpkg. A developer shell (vcvars64, VsDevCmd) sets
# VCPKG_ROOT to it, over your own checkout, and the preset's toolchain follows: no
# binary cache, every port built from source. vcpkg installs the manifest's ports
# inside project(), so the check sits before it (PROJECT_IS_TOP_LEVEL isn't set yet,
# hence the source dir comparison). The same check is in salal's CMakeLists.txt,
# which skips it when pulled in below this one.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND CMAKE_TOOLCHAIN_FILE)
    block(SCOPE_FOR VARIABLES)
        string(REPLACE "\\" "/" toolchain "${CMAKE_TOOLCHAIN_FILE}")
        string(TOLOWER "${toolchain}" toolchain_lower)
        if(toolchain_lower MATCHES "^(.*/microsoft visual studio/.+/vc/vcpkg)(/|$)")
            string(LENGTH "${CMAKE_MATCH_1}" bundled_length)
            string(SUBSTRING "${toolchain}" 0 ${bundled_length} bundled)
            message(FATAL_ERROR
                "CMAKE_TOOLCHAIN_FILE is in Visual Studio's bundled vcpkg (${bundled}); a developer shell sets VCPKG_ROOT to it.\n"
                "Set VCPKG_ROOT to your own vcpkg checkout, then configure with --fresh or delete the build directory.")
        endif()
    endblock()
endif()

project(world-sim VERSION 0.1.0 LANGUAGES CXX)

# Set C++20 standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Treat out-of-order designated initializers as an error where supported.
# MSVC enforces C++20 declaration-order for designators (C7560); enabling the
# matching warning-as-error on Clang/GCC catches the same portability breaks
# locally. Feature-detect the flag so this is safe on AppleClang and on
# compilers that don't recognize the warning group (e.g. some GCC versions).
if(MSVC)
    # Sources are UTF-8 (authored on macOS/Clang). Tell MSVC so Unicode character
    # literals compile instead of erroring as multibyte constants (C2015).
    add_compile_options(/utf-8)
else()
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-Werror=reorder-init-list" HAS_WERROR_REORDER_INIT_LIST)
    if(HAS_WERROR_REORDER_INIT_LIST)
        add_compile_options(-Werror=reorder-init-list)
    endif()
endif()

# Force use of LLVM's libc++ on macOS
if(APPLE)
    add_link_options("-L/usr/local/opt/llvm/lib/c++" "-Wl,-rpath,/usr/local/opt/llvm/lib/c++")
endif()

# Export compile commands for IDE support
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Find required packages
find_package(OpenGL REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(GLEW REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

# Enable testing (must be before subdirectories)
include(CTest)
enable_testing()
include(cmake/test-data.cmake)

# The engine, salal, pinned to a tag. It fetches cedar (the renderer) and sitka (the
# ui library) at the tags it pins, so salal's tag decides all three. Their vcpkg.json
# files are ignored here (manifest mode reads only the top-level manifest); this one
# provides every port their libraries need. To build against local checkouts instead:
#   cmake -S . -B build -DFETCHCONTENT_SOURCE_DIR_SALAL=C:/Users/kevin/Code/salal
# and FETCHCONTENT_SOURCE_DIR_CEDAR / FETCHCONTENT_SOURCE_DIR_SITKA the same way.
include(FetchContent)
FetchContent_Declare(salal
    GIT_REPOSITORY https://github.com/kcjonson/salal.git
    GIT_TAG        v0.45.0
    GIT_SHALLOW    TRUE
)
set(SALAL_BUILD_APP ON)
set(SALAL_BUILD_SANDBOX OFF)
set(SALAL_BUILD_TESTS OFF)
FetchContent_MakeAvailable(salal)

# Add subdirectories in dependency order
# What tests and benchmarks find the checkout and make scratch folders with (below every library, so each can link it)
add_subdirectory(libs/test-support)

# Geometry layer (pure math, depends only on foundation)
add_subdirectory(libs/geometry)

# Feature layers
add_subdirectory(libs/theme)
add_subdirectory(libs/worldgen)
add_subdirectory(libs/planet-view)

# The game: the world, its assets, the simulation over them, and the world's rendering.
# sim and world link neither renderer nor ui; world-view is the side that draws.
add_subdirectory(libs/world)
add_subdirectory(libs/assets)
add_subdirectory(libs/sim)
add_subdirectory(libs/world-view)

# Applications
add_subdirectory(apps/world-sim)
add_subdirectory(apps/ui-sandbox)
add_subdirectory(apps/worldgen-cli)
add_subdirectory(apps/asset-cli)
add_subdirectory(apps/asset-manager)

# Build tools (atlas generator, etc.)
add_subdirectory(tools/generate_sdf_atlas)

# Generate the SDF font atlases as a build step so a fresh checkout runs without a
# manual tool invocation. The PNGs are gitignored build artifacts, rebuilt when the
# source font changes; the JSON metadata regenerates deterministically.
#
# Each entry is "AtlasBaseName:SourceTTF". The atlas base names must match
# kFontAtlases in libs/theme/theme/Fonts.h, which each app hands to salal's FontRenderer
# through AppConfig; salal ships no fonts, so this repo makes them here and stage_fonts
# (cmake/stage-fonts.cmake) copies fonts/ beside each app's exe.
set(SDF_FONT_ATLASES
    "Roboto-SDF:Roboto-Regular.ttf"
    "ChakraPetch-SDF:ChakraPetch-SemiBold.ttf"
    "Barlow-SDF:Barlow-Regular.ttf"
    "JetBrainsMono-SDF:JetBrainsMono-Regular.ttf"
)

set(SDF_ATLAS_OUTPUTS "")
foreach(atlas_entry ${SDF_FONT_ATLASES})
    string(REPLACE ":" ";" atlas_parts ${atlas_entry})
    list(GET atlas_parts 0 atlas_name)
    list(GET atlas_parts 1 atlas_ttf)

    set(atlas_png ${CMAKE_SOURCE_DIR}/fonts/${atlas_name}.png)
    set(atlas_json ${CMAKE_SOURCE_DIR}/fonts/${atlas_name}.json)

    add_custom_command(
        OUTPUT ${atlas_png} ${atlas_json}
        COMMAND $<TARGET_FILE:generate_sdf_atlas>
            --font ${CMAKE_SOURCE_DIR}/fonts/${atlas_ttf}
            --output ${atlas_png}
            --metadata ${atlas_json}
        DEPENDS generate_sdf_atlas ${CMAKE_SOURCE_DIR}/fonts/${atlas_ttf}
        COMMENT "Generating SDF font atlas (fonts/${atlas_name}.png)"
        VERBATIM
    )

    list(APPEND SDF_ATLAS_OUTPUTS ${atlas_png} ${atlas_json})
endforeach()

add_custom_target(font-atlas DEPENDS ${SDF_ATLAS_OUTPUTS})
include(cmake/stage-fonts.cmake)
stage_fonts(world-sim)
stage_fonts(ui-sandbox)
stage_fonts(asset-manager)
include(cmake/stage-assets.cmake)
stage_assets(world-sim)
stage_assets(ui-sandbox)
stage_assets(asset-manager)
stage_assets(asset-cli)
# FontAtlases.test.cpp loads the atlases from fonts/: the PNGs aren't tracked, and the JSON is the current tool's
if(TARGET theme-tests)
    add_dependencies(theme-tests font-atlas)
endif()

# Quickstart planet — the prebuilt planet that ships with the game. Players never
# generate it; the main menu disables Quick Start when it is absent. This is an
# EXPLICIT target (deliberately NOT part of ALL): generating the n=4096 planet
# takes minutes, so it is not imposed on routine builds. Run it once (CI and
# packaging do too) with an optimized config:
#   cmake --build build --config RelWithDebInfo --target quickstart-planet
# It generates the planet (only if missing) and stages it next to the world-sim
# exe at assets/planets/, where findResource locates it. The seed/n here are the
# single source of truth for the shipped planet.
set(QUICKSTART_PLANET_SRC ${CMAKE_SOURCE_DIR}/planets/quickstart.wsplanet)

# Generate the source planet. Regenerates if the file is absent OR if worldgen-cli
# changed (it's a DEPENDS prerequisite) — which is what we want: the shipped planet
# stays in sync with the generator. A worldgen-output change shifts the worldHash,
# and a stale planet would mismatch. Each regen is the n=4096 bake, about ten minutes
# and 14 GB of memory at its peak, a 5.2 GiB file;
# but this is an explicit target, so only an intentional build pays it.
add_custom_command(
    OUTPUT ${QUICKSTART_PLANET_SRC}
    COMMAND $<TARGET_FILE:worldgen-cli>
        --n 4096 --seed 424242 --save-planet ${QUICKSTART_PLANET_SRC}
    DEPENDS worldgen-cli
    COMMENT "Generating quickstart planet (n=4096, seed 424242), about ten minutes"
    VERBATIM
)

# Stage it next to the world-sim exe. The genex path is per-config, so it lands
# beside whichever config the target is built in. The staged file is a hard link
# to the source, not a copy: at 5 GiB a copy per config costs minutes and the disk
# it fills. The build tree is on the source's volume, which a hard link needs.
add_custom_target(quickstart-planet
    DEPENDS ${QUICKSTART_PLANET_SRC}
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:world-sim>/assets/planets
    COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE_DIR:world-sim>/assets/planets/quickstart.wsplanet
    COMMAND ${CMAKE_COMMAND} -E create_hardlink
        ${QUICKSTART_PLANET_SRC}
        $<TARGET_FILE_DIR:world-sim>/assets/planets/quickstart.wsplanet
    COMMENT "Staging quickstart planet next to world-sim"
    VERBATIM
)
add_dependencies(quickstart-planet world-sim)

# Developer client (web app)
# Tri-state: AUTO builds it in single-config Debug/Development (multi-config
# generators have no CMAKE_BUILD_TYPE, so AUTO never fires there — Windows users
# opt in with -DBUILD_DEVELOPER_CLIENT=ON). OFF forces it off regardless of
# config; CI uses that to keep npm out of single-config Debug test jobs.
set(BUILD_DEVELOPER_CLIENT AUTO CACHE STRING
    "Build the React developer-client web app: AUTO, ON, or OFF (requires npm)")
set_property(CACHE BUILD_DEVELOPER_CLIENT PROPERTY STRINGS AUTO ON OFF)
# Migrate build dirs configured before the tri-state: option() left a BOOL cache
# entry whose OFF default still auto-built in single-config Debug, so a surviving
# legacy OFF must become AUTO (same semantics), not a forced-off.
get_property(_bdc_legacy_type CACHE BUILD_DEVELOPER_CLIENT PROPERTY TYPE)
if(_bdc_legacy_type STREQUAL "BOOL")
    if(BUILD_DEVELOPER_CLIENT)
        set(BUILD_DEVELOPER_CLIENT ON CACHE STRING
            "Build the React developer-client web app: AUTO, ON, or OFF (requires npm)" FORCE)
    else()
        set(BUILD_DEVELOPER_CLIENT AUTO CACHE STRING
            "Build the React developer-client web app: AUTO, ON, or OFF (requires npm)" FORCE)
    endif()
endif()
if(NOT BUILD_DEVELOPER_CLIENT MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "BUILD_DEVELOPER_CLIENT must be AUTO, ON, or OFF (got '${BUILD_DEVELOPER_CLIENT}')")
endif()
if(BUILD_DEVELOPER_CLIENT STREQUAL "ON"
   OR (BUILD_DEVELOPER_CLIENT STREQUAL "AUTO"
       AND (CMAKE_BUILD_TYPE STREQUAL "Development" OR CMAKE_BUILD_TYPE STREQUAL "Debug")))
    # Check if npm is available
    find_program(NPM_EXECUTABLE npm)
    if(NPM_EXECUTABLE)
        message(STATUS "Building developer-client web app...")

        # Build web app during make
        add_custom_target(developer-client ALL
            COMMAND ${NPM_EXECUTABLE} install
            COMMAND ${NPM_EXECUTABLE} run build
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/apps/developer-client
            COMMENT "Building developer client web app with Vite"
        )

        # Copy built files to output directory
        add_custom_command(TARGET developer-client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_SOURCE_DIR}/apps/developer-client/dist/
                ${CMAKE_BINARY_DIR}/developer-client/
            COMMENT "Copying developer client to build/developer-client/"
        )

        # Make applications depend on developer-client so it's always built first
        add_dependencies(world-sim developer-client)
        add_dependencies(ui-sandbox developer-client)
    else()
        message(WARNING "npm not found - skipping developer-client build. Install Node.js to enable developer tools.")
    endif()
endif()
