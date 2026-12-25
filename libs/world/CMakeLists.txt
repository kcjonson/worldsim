add_library(world
    world/Surface.cpp
    world/TileGrid.cpp
    world/chunk/Chunk.cpp
    world/chunk/ChunkHold.cpp
    world/chunk/ChunkJobs.cpp
    world/chunk/ChunkManager.cpp
    world/chunk/GroundMacro.cpp
    world/chunk/NoiseLattice.cpp
    world/chunk/LatticeNoise.cpp
    world/chunk/TilePostProcessor.cpp
    world/chunk/MockWorldSampler.cpp
    world/chunk/SyntheticWorldSampler.cpp
    world/chunk/GeneratedWorldSampler.cpp
    world/chunk/ApronField.cpp
    world/chunk/SurfaceField.cpp
    world/chunk/SurfaceFieldParams.cpp
    world/chunk/TerrainSpeeds.cpp
    world/chunk/TerrainChannelBuilder.cpp
    world/chunk/TerrainDistanceField.cpp
    world/chunk/TerrainPolygonBuilder.cpp
    world/chunk/TerrainPolygonQuery.cpp
    world/chunk/TileBiomes.cpp
    world/camera/GroundTurn.cpp
    world/camera/WorldCamera.cpp
    world/coordinates/Frame.cpp
    world/coordinates/Lattice.cpp
    world/coordinates/WorldGrid.cpp
    world/coordinates/WorldPoint.cpp
    world/generation/GroveField.cpp
    world/generation/GroveShape.cpp
    world/generation/PatchNoise.cpp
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
    world/planet/PlanetLocator.cpp
)

target_include_directories(world
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(world PUBLIC cxx_std_20)

# The game world: chunks, tiles, terrain and the world camera. No renderer, no ui.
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
            target_compile_options(world-tests PRIVATE /Od)
        else()
            target_compile_options(world-tests PRIVATE -O0 -g)
        endif()
        # gtest shards, as geometry-tests runs. TIMEOUT is per shard, and it is the only hang guard.
        # Calibration (2026-12-24, Debug, Windows CI, ctest -j4): unsharded, 1150 s and 1293 s, and
        # over 1500 s on a third run. What it ran, dealt into five,
        # has a slowest shard of 375 s, and in four, 497 s.
        # If shard times grow, remeasure and keep TIMEOUT at least 2.5x the slowest shard on a 2x-slow runner.
        set(WORLD_TESTS_SHARDS 5)
        math(EXPR worldTestsLastShard "${WORLD_TESTS_SHARDS} - 1")
        foreach(shard RANGE ${worldTestsLastShard})
            worldsim_add_test(world-tests-${shard} world-tests)
            set_tests_properties(world-tests-${shard} PROPERTIES
                TIMEOUT 1900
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
        if(NOT MSVC)
            target_compile_options(world-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(world-benchmarks world-benchmarks)
    endif()
endif()
