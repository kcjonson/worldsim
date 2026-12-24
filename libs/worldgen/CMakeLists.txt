add_library(worldgen
    worldgen/grid/SphereGrid.cpp
    worldgen/grid/WrappedLattice.cpp
    worldgen/data/PlanetParams.cpp
    worldgen/pipeline/PlanetGenerator.cpp
    worldgen/stages/TectonicHistoryStage.cpp
    worldgen/stages/CrustStage.cpp
    worldgen/stages/TerrainStage.cpp
    worldgen/stages/ErosionStage.cpp
    worldgen/tectonics/PlateSim.cpp
    worldgen/tectonics/TectonicHistory.cpp
    worldgen/stages/AtmosphereStage.cpp
    worldgen/stages/DrainageRouting.cpp
    worldgen/stages/SeedDistance.cpp
    worldgen/stages/PrecipitationStage.cpp
    worldgen/stages/OceanStage.cpp
    worldgen/stages/BiomeStage.cpp
    worldgen/stages/SnowStage.cpp
    worldgen/stages/GlacierStage.cpp
    worldgen/sampling/SheetMapping.cpp
    worldgen/sampling/PlanetSampler.cpp
    worldgen/sampling/RiverNetwork2D.cpp
    worldgen/sampling/PondNetwork2D.cpp
    worldgen/sampling/SpawnSite.cpp
    worldgen/sampling/LandingSite.cpp
    worldgen/globe/LandingRules.cpp
    worldgen/globe/PlaceLatLon.cpp
    worldgen/globe/PlanetBiomes.cpp
    worldgen/globe/PlanetLanding.cpp
    worldgen/globe/PlanetPonds.cpp
    worldgen/globe/PlanetRivers.cpp
    worldgen/globe/PlanetWater.cpp
    worldgen/orbit/PlanetOrbit.cpp
    worldgen/orbit/SunPosition.cpp
    worldgen/orbit/Season.cpp
    worldgen/orbit/PlanetClock.cpp
    worldgen/io/PlanetIO.cpp
    worldgen/debug/DebugImageExporter.cpp
    worldgen/debug/WorldStats.cpp
)

target_include_directories(worldgen
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(worldgen PUBLIC cxx_std_20)

# Link dependencies
target_link_libraries(worldgen
    PUBLIC
        salal::foundation
        cedar::core
        geometry
)

# Tests
if(BUILD_TESTING)
    # Discover test files using naming pattern
    file(GLOB_RECURSE WORLDGEN_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    # Discover benchmark files using naming pattern
    file(GLOB_RECURSE WORLDGEN_BENCHMARK_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.bench.cpp"
    )

    # Create test executable if tests found
    if(WORLDGEN_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(worldgen-tests ${WORLDGEN_TEST_SOURCES})
        target_link_libraries(worldgen-tests
            PRIVATE
                worldgen
                test-support
                GTest::gtest
                GTest::gtest_main
        )
        if(NOT MSVC)
            target_compile_options(worldgen-tests PRIVATE -O0 -g)
        endif()
        # Fast/heavy split by gtest SUITE name against the SAME executable: any
        # suite whose name ends in "Heavy" is the heavy bucket. The filters use
        # "*Heavy.*" (Heavy immediately before the Suite.Test separator) so only a
        # suite-name suffix classifies a test, never a "Heavy" substring in a test
        # name. Add the "Heavy" suffix to a test's SUITE to make it heavy; no list to
        # maintain here.
        #
        # A test belongs in a *Heavy suite when it is materially slow in a Debug build:
        # in practice that means it runs the full PlanetGenerator pipeline
        # (runPipeline/runToCompletion) or a full PlateSim history. These dominate the
        # suite at the resolutions used (coarseN ~32-256); cheap tests (tiny n,
        # single-stage, or pure-logic) stay in the fast bucket.
        #
        # Fast-bucket TIMEOUT calibration (2026-12-12, Debug):
        #   local wall time: ~53s, ~3s of it the orbit tests
        #   CI ran the bucket without the orbit tests in 38s (Linux) and 49s (Windows)
        #   300s gives >5x margin over the slowest CI run.
        # It crept past 300s on Linux CI when each fast test generated its own planet.
        # A fast test that needs a generated world reads its file's shared run
        # (observedRun, sharedStats) instead of running the pipeline itself.
        # If the fast wall time grows, remeasure and keep TIMEOUT at least 2.5x the
        # slowest CI run.
        worldsim_add_test(worldgen-tests worldgen-tests --gtest_filter=-*Heavy.*)
        # PROCESSORS: even fast-bucket tests run PlanetGenerator pipelines whose
        # internal pool is hardware_concurrency - 1; declaring the footprint keeps
        # parallel ctest from co-scheduling other pool-spawning exes (they starve
        # each other on 4-core CI runners).
        set_tests_properties(worldgen-tests PROPERTIES LABELS "fast" TIMEOUT 300 PROCESSORS 3)

        # The heavy bucket runs as gtest shards so `ctest -j -L heavy` spreads it
        # across cores (one entry serialized ~16 min Linux / ~27 min Windows on CI).
        # gtest distributes filtered tests round-robin by index, with no suite list to
        # maintain.
        #
        # TIMEOUT is per shard, and it is the only hang guard: the test helpers
        # (PlanetGenerator.test.h) wait for a run to end with no deadline of their
        # own, since a fixed per-run deadline failed slow runners as null worlds.
        # Calibration (2026-12-19, Windows Debug, ctest -j4): in four shards the 49
        # tests took 1022-1063 s a shard over the last four runs. Those tests, dealt
        # into twelve as gtest deals them, give a slowest shard of 516 s (median 509);
        # the slowest single test, TerrainStageHeavy's cliff check, takes 351 s. A
        # 2x-slow runner puts the slowest shard at 1017 s, and 2600 s is 2.5x that.
        # If shard times grow, remeasure and keep TIMEOUT at least 2.5x the slowest
        # shard on a 2x-slow runner.
        set(WORLDGEN_HEAVY_SHARDS 12)
        math(EXPR worldgenHeavyLastShard "${WORLDGEN_HEAVY_SHARDS} - 1")
        foreach(shard RANGE ${worldgenHeavyLastShard})
            worldsim_add_test(worldgen-tests-heavy-${shard} worldgen-tests --gtest_filter=*Heavy.*)
            set_tests_properties(worldgen-tests-heavy-${shard} PROPERTIES
                LABELS "heavy"
                TIMEOUT 2600
                ENVIRONMENT "GTEST_TOTAL_SHARDS=${WORLDGEN_HEAVY_SHARDS};GTEST_SHARD_INDEX=${shard}")
        endforeach()
    endif()

    # Create benchmark executable if benchmarks found
    if(WORLDGEN_BENCHMARK_SOURCES)
        find_package(benchmark CONFIG REQUIRED)
        add_executable(worldgen-benchmarks ${WORLDGEN_BENCHMARK_SOURCES})
        target_link_libraries(worldgen-benchmarks
            PRIVATE
                world
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: rely on per-config defaults (/O2 in Release); forcing /O2 here
        # collides with Debug's /RTC1 (D8016).
        if(NOT MSVC)
            target_compile_options(worldgen-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(worldgen-benchmarks worldgen-benchmarks)
    endif()
endif()
