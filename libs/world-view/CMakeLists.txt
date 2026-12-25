add_library(world-view
    world/rendering/ChunkRenderer.cpp
    world/rendering/EntityRenderer.cpp
    world/rendering/BakedChunkRenderer.cpp
    world/rendering/Bc3.cpp
    world/rendering/GroundcoverRenderer.cpp
    world/rendering/GroundLook.cpp
    world/rendering/GroundPairs.cpp
    world/rendering/GroundTileBank.cpp
    world/rendering/GroundTileBaker.cpp
    world/rendering/GroundTileCache.cpp
    world/rendering/GroundTileFilter.cpp
    world/rendering/InstancedEntityRenderer.cpp
    world/rendering/ItemViewDrawing.cpp
    world/rendering/ItemViewIndex.cpp
    world/rendering/OpeningDrawing.cpp
    world/rendering/OverlapGrid.cpp
    world/rendering/RunPlanner.cpp
    world/rendering/Buildings.cpp
    world/rendering/RoomFillCache.cpp
    world/rendering/RoomShadeRenderer.cpp
    world/rendering/ScreenStateGuard.cpp
    world/rendering/SelectionOutline.cpp
    world/rendering/TileNoiseLattices.cpp
    world/rendering/StandingFlora.cpp
    world/rendering/TurnedShapes.cpp
    world/rendering/ViewBakes.cpp
    world/rendering/ViewFrame.cpp
    world/rendering/CoverPieces.cpp
    world/rendering/DrawnShadows.cpp
    world/rendering/SeenFeather.cpp
    world/rendering/VisibilityCoverRenderer.cpp
    world/rendering/NightShade.cpp
    world/rendering/Floorboards.cpp
    world/rendering/FloorView.cpp
    world/rendering/FloorViews.cpp
    world/rendering/WallView.cpp
    world/rendering/WallViews.cpp
    world/rendering/DynamicEntityRenderSystem.cpp
    world/rendering/FigureBuilder.cpp
    world/rendering/FigureDrawing.cpp
    world/rendering/FigureKey.cpp
    world/rendering/FigureStage.cpp
    world/rendering/LooseItem.cpp
    world/rendering/PackagedLayout.cpp
    world/rendering/globe/ChunkPicture.cpp
    world/rendering/globe/GlobeGroundRenderer.cpp
    world/rendering/globe/GlobeLattice.cpp
    world/rendering/globe/GroundCamera.cpp
    world/rendering/globe/GroundPictures.cpp
    world/rendering/globe/ShorePicture.cpp
)

target_include_directories(world-view
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(world-view PUBLIC cxx_std_20)

# The world's rendering: the ground pass, the entity renderers and the ECS system that
# draws dynamic entities. OpenGL and GLEW are PUBLIC: the chunk renderers' headers hold
# GL buffers.
target_link_libraries(world-view
    PUBLIC
        salal::foundation
        cedar::renderer
        world
        assets
        sim
        OpenGL::GL
        GLEW::GLEW
)

# cedar's base shader with the game's hooks, assembled at build time and compiled in
# (cedar's docs/shader-hooks.md). Declared here once for every executable that starts the
# renderer: each GUI app's AppConfig, asset-cli and the GL test fixtures hand
# base_shader::source() to the renderer, and the groundcover renderer and the grass scene
# fill the hook's block.
cedar_base_shader(world-view HOOKS world/rendering/hooks)

# The engine's version, part of the ground bake cache key: EngineVersion.h, which only GroundTileCache.cpp
# includes. It names salal and cedar, which draws the bake. The step runs on every build, since a sibling
# checkout (FETCHCONTENT_SOURCE_DIR_SALAL, _CEDAR) can change under it, and rewrites the header only when
# a version does (cmake/engine-version.cmake).
find_package(Git)
if(NOT Git_FOUND)
    message(FATAL_ERROR "world-view: git not found. The ground bake cache key needs the engine's version, git describe in ${salal_SOURCE_DIR} and ${cedar_SOURCE_DIR}.")
endif()
set(WORLD_VIEW_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated/world-view")
add_custom_target(world-view-engine-version
    COMMAND ${CMAKE_COMMAND}
        -DGIT=${GIT_EXECUTABLE}
        "-DREPOS=salal=${salal_SOURCE_DIR},cedar=${cedar_SOURCE_DIR}"
        -DOUTPUT=${WORLD_VIEW_GENERATED_DIR}/EngineVersion.h
        -P ${CMAKE_SOURCE_DIR}/cmake/engine-version.cmake
    BYPRODUCTS ${WORLD_VIEW_GENERATED_DIR}/EngineVersion.h
    COMMENT "Reading the engine's version for the ground bake cache key"
    VERBATIM
)
add_dependencies(world-view world-view-engine-version)
target_include_directories(world-view PRIVATE ${WORLD_VIEW_GENERATED_DIR})

# The ground pass (tile.vert, tile.frag, includes/) is the game's own GL, loaded at run
# time. Stage it into the shared build shaders/ directory, as planet-view stages its own.
# cedar's base shader and the hooks (world/rendering/hooks/, outside this folder) are
# compiled in, so nothing of theirs is staged.
file(GLOB_RECURSE WORLD_VIEW_SHADER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/world/rendering/shaders/*"
)

set(WORLD_VIEW_SHADERS_STAMP "${CMAKE_BINARY_DIR}/shaders/.world_view_shaders_copied")

# Nothing is staged until glslangValidator accepts the program (cedar_base_shader, above,
# found it): a shader error fails the build instead of the game's start.
set(WORLD_VIEW_SHADERS_CHECKED "${WORLD_VIEW_GENERATED_DIR}/tile-shader/checked")
add_custom_command(
    OUTPUT ${WORLD_VIEW_SHADERS_CHECKED}
    COMMAND ${CMAKE_COMMAND}
        -DGLSLANG=${CEDAR_GLSLANG_VALIDATOR}
        -DSHADERS=${CMAKE_CURRENT_SOURCE_DIR}/world/rendering/shaders
        -DDIR=${WORLD_VIEW_GENERATED_DIR}/tile-shader
        -P ${CMAKE_SOURCE_DIR}/cmake/check-shaders.cmake
    COMMAND ${CMAKE_COMMAND} -E touch ${WORLD_VIEW_SHADERS_CHECKED}
    DEPENDS ${WORLD_VIEW_SHADER_SOURCES} ${CMAKE_SOURCE_DIR}/cmake/check-shaders.cmake "${CEDAR_GLSLANG_VALIDATOR}"
    COMMENT "Checking the ground pass shader"
    VERBATIM
)

add_custom_command(
    OUTPUT ${WORLD_VIEW_SHADERS_STAMP}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/world/rendering/shaders
        ${CMAKE_BINARY_DIR}/shaders
    COMMAND ${CMAKE_COMMAND} -E touch ${WORLD_VIEW_SHADERS_STAMP}
    DEPENDS ${WORLD_VIEW_SHADER_SOURCES} ${WORLD_VIEW_SHADERS_CHECKED}
    COMMENT "Syncing world-view shaders to build shaders directory"
    VERBATIM
)

# The round planet's ground (globe/), checked and staged the same way.
file(GLOB_RECURSE GLOBE_SHADER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/world/rendering/globe/shaders/*"
)
set(GLOBE_SHADERS_STAMP "${CMAKE_BINARY_DIR}/shaders/.globe_shaders_copied")
add_custom_command(
    OUTPUT ${GLOBE_SHADERS_STAMP}
    COMMAND ${CMAKE_COMMAND}
        -DGLSLANG=${CEDAR_GLSLANG_VALIDATOR}
        -DSHADERS=${CMAKE_CURRENT_SOURCE_DIR}/world/rendering/globe/shaders
        -DDIR=${WORLD_VIEW_GENERATED_DIR}/globe-shader
        -P ${CMAKE_SOURCE_DIR}/cmake/check-shaders.cmake
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/world/rendering/globe/shaders
        ${CMAKE_BINARY_DIR}/shaders
    COMMAND ${CMAKE_COMMAND} -E touch ${GLOBE_SHADERS_STAMP}
    DEPENDS ${GLOBE_SHADER_SOURCES} ${CMAKE_SOURCE_DIR}/cmake/check-shaders.cmake "${CEDAR_GLSLANG_VALIDATOR}"
    COMMENT "Checking and staging the round planet's ground shader"
    VERBATIM
)

add_custom_target(world-view-shaders ALL DEPENDS ${WORLD_VIEW_SHADERS_STAMP} ${GLOBE_SHADERS_STAMP})
add_dependencies(world-view world-view-shaders)

# Tests
if(BUILD_TESTING)
    file(GLOB_RECURSE WORLD_VIEW_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    if(WORLD_VIEW_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(world-view-tests ${WORLD_VIEW_TEST_SOURCES})
        # SurfaceFieldGolden.test.cpp renders land.glsl in a hidden GL window.
        target_link_libraries(world-view-tests
            PRIVATE
                world-view
                test-support
                glfw
                GTest::gtest
                GTest::gtest_main
        )
        if(MSVC)
            target_compile_options(world-view-tests PRIVATE /Od)
        else()
            target_compile_options(world-view-tests PRIVATE -O0 -g)
        endif()
        # gtest shards, as sim-tests runs, so `ctest -j4` runs them side by side; gtest deals
        # the tests out round-robin by index.
        #
        # TIMEOUT is per shard, and it is the only hang guard. On the Linux CI job the GL
        # tests run on Mesa llvmpipe.
        # Calibration (2026-12-19, Debug, Windows CI, ctest -j4): unsharded, 138-295 s over
        # sixteen runs (median 187), and a 300 s timeout on a runner about 2x slow. Those
        # runs' tests, dealt as gtest deals them, give median shards 57 and 140 s (slowest
        # seen 214); shard 1 draws VisibilityCoverTest's 64 s fifty-walker test. A 2x-slow
        # runner puts the slowest at 280 s, and 720 s is 2.6x that.
        # If shard times grow, remeasure and keep TIMEOUT at least 2.5x the slowest shard on a
        # 2x-slow runner.
        set(WORLD_VIEW_TESTS_SHARDS 2)
        math(EXPR worldViewTestsLastShard "${WORLD_VIEW_TESTS_SHARDS} - 1")
        foreach(shard RANGE ${worldViewTestsLastShard})
            worldsim_add_test(world-view-tests-${shard} world-view-tests)
            set_tests_properties(world-view-tests-${shard} PROPERTIES
                TIMEOUT 720
                ENVIRONMENT "GTEST_TOTAL_SHARDS=${WORLD_VIEW_TESTS_SHARDS};GTEST_SHARD_INDEX=${shard}")
            worldsim_test_data(world-view-tests-${shard} assets)
        endforeach()
    endif()

    file(GLOB_RECURSE WORLD_VIEW_BENCHMARK_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.bench.cpp"
    )
    if(WORLD_VIEW_BENCHMARK_SOURCES)
        find_package(benchmark CONFIG REQUIRED)
        # The planet's grid, installed for the whole run as the tests have it: a building has no place without one.
        add_executable(world-view-benchmarks ${WORLD_VIEW_BENCHMARK_SOURCES} world/PlanetGrid.test.cpp)
        target_link_libraries(world-view-benchmarks
            PRIVATE
                world-view
                test-support
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: per-config defaults (/O2 in Release); forcing /O2 collides with
        # Debug's /RTC1 (D8016).
        if(NOT MSVC)
            target_compile_options(world-view-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(world-view-benchmarks world-view-benchmarks)
    endif()
endif()
