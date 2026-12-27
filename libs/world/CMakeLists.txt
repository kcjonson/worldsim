# Tests spend most of their time making ground, so Debug optimizes this library and keeps its asserts, debug info, and
# debug runtime.
option(WORLDSIM_OPTIMIZE_WORLD "Optimize the world library in Debug builds; OFF to step through it" ON)

# On MSVC, /RTC1 can't be combined with /O2 (D8016) and /Od under it warns (D9025). CMAKE_CXX_FLAGS_DEBUG holds for every
# target of this directory, so these come out of it here and each target takes back what it wants.
if(MSVC)
    string(REGEX REPLACE "/(Od|Ob0|RTC1)" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    set(worldDebugChecks "$<$<CONFIG:Debug>:/Od;/Ob0;/RTC1>")
    set(worldDebugOptimize "$<$<CONFIG:Debug>:/O2>")
else()
    set(worldDebugChecks "")
    set(worldDebugOptimize "$<$<CONFIG:Debug>:-O2>")
endif()
if(NOT WORLDSIM_OPTIMIZE_WORLD)
    set(worldDebugOptimize "${worldDebugChecks}")
endif()

add_library(world
    world/Surface.cpp
    world/chunk/ChunkJobs.cpp
    world/chunk/SurfaceFieldParams.cpp
    world/camera/GroundTurn.cpp
    world/camera/WorldCamera.cpp
    world/coordinates/CornerBox.cpp
    world/coordinates/Frame.cpp
    world/coordinates/WorldGrid.cpp
    world/coordinates/WorldPoint.cpp
    world/generation/GroveShape.cpp
    world/globe/BiomeContest.cpp
    world/globe/ChunkGround.cpp
    world/globe/ChunkLoader.cpp
    world/globe/ChunksNear.cpp
    world/globe/CoarseLattice.cpp
    world/globe/EdgeTrace.cpp
    world/globe/GlobeLattice.cpp
    world/globe/GroundAmounts.cpp
    world/globe/GroundAnswers.cpp
    world/globe/GroundChunks.cpp
    world/globe/GroundEdges.cpp
    world/globe/GroundKeeper.cpp
    world/globe/GroundMesh.cpp
    world/globe/GroundNoise.cpp
    world/globe/GroundRules.cpp
    world/globe/GroundSpecks.cpp
    world/globe/GroundWobble.cpp
    world/globe/Groves.cpp
    world/globe/MeshSlope.cpp
    world/globe/MeshStrips.cpp
    world/globe/MeshTriangle.cpp
    world/globe/MeshWindow.cpp
    world/globe/PlantCells.cpp
    world/globe/PointBiomes.cpp
    world/globe/RowLattice.cpp
    world/globe/SeaPatch.cpp
    world/globe/ShorePoints.cpp
    world/globe/WaterDepth.cpp
    world/globe/WaterIndex.cpp
    world/planet/LandingSearch.cpp
    world/planet/PlanetGround.cpp
)

target_include_directories(world
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(world PUBLIC cxx_std_20)
target_compile_options(world PRIVATE "${worldDebugOptimize}")

# The game world: places, chunks, the ground and the world camera. No renderer, no ui.
target_link_libraries(world
    PUBLIC
        salal::foundation
        cedar::core
        geometry
        worldgen
)

# Tests
if(BUILD_TESTING)
    file(GLOB_RECURSE WORLD_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    file(GLOB_RECURSE WORLD_BENCHMARK_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.bench.cpp"
    )

    if(WORLD_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(world-tests ${WORLD_TEST_SOURCES})
        target_link_libraries(world-tests
            PRIVATE
                world
                GTest::gtest
                GTest::gtest_main
        )
        if(MSVC)
            target_compile_options(world-tests PRIVATE /Od "$<$<CONFIG:Debug>:/Ob0;/RTC1>")
        else()
            target_compile_options(world-tests PRIVATE -O0 -g)
        endif()
        # gtest shards, as geometry-tests runs. TIMEOUT is per shard, and it is the only hang guard.
        # Calibration (2026-12-25, Debug, Windows CI, ctest -j4, two runs): the slowest of five took
        # 503 and 584 s. The slower doubled is 1168 s, and 3000 s is over 2.5x that.
        # Keep TIMEOUT at least 2.5x the slowest shard on a 2x-slow runner, or add shards.
        set(WORLD_TESTS_SHARDS 5)
        math(EXPR worldTestsLastShard "${WORLD_TESTS_SHARDS} - 1")
        foreach(shard RANGE ${worldTestsLastShard})
            worldsim_add_test(world-tests-${shard} world-tests)
            set_tests_properties(world-tests-${shard} PROPERTIES
                TIMEOUT 3000
                ENVIRONMENT "GTEST_TOTAL_SHARDS=${WORLD_TESTS_SHARDS};GTEST_SHARD_INDEX=${shard}")
        endforeach()
    endif()

    if(WORLD_BENCHMARK_SOURCES)
        find_package(benchmark CONFIG REQUIRED)
        add_executable(world-benchmarks ${WORLD_BENCHMARK_SOURCES})
        target_link_libraries(world-benchmarks
            PRIVATE
                world
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: per-config defaults (/O2 in Release); forcing /O2 collides with
        # Debug's /RTC1 (D8016).
        if(MSVC)
            target_compile_options(world-benchmarks PRIVATE "${worldDebugChecks}")
        else()
            target_compile_options(world-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(world-benchmarks world-benchmarks)
    endif()
endif()
