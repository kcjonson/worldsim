add_library(geometry
    predicates/Predicates.cpp
    polygon/Polygon.cpp
    polygon/ChainSplice.cpp
    arrangement/Arrangement.cpp
    arrangement/HalfEdge.cpp
    arrangement/SnapRounding.cpp
    offset/WallOffset.cpp
    offset/WallPrism.cpp
    boolean/RingBoolean.cpp
    globe/Arrangement.cpp
    globe/ConstrainedDelaunay.cpp
    globe/CornerView.cpp
    globe/Cutting.cpp
    globe/Frame.cpp
    globe/PatchableMesh.cpp
    globe/PatchableMeshReads.cpp
    globe/PathQuery.cpp
    globe/PathSurface.cpp
    globe/Place.cpp
    globe/PlacePredicates.cpp
    globe/SeenCells.cpp
    globe/SeenGround.cpp
    globe/SeenOutline.cpp
    globe/SightBodies.cpp
    globe/StructureJoin.cpp
    globe/ShoreThinning.cpp
    globe/SnappedOutline.cpp
    globe/WaterOutline.cpp
    silhouette/Silhouette.cpp
    triangulation/ConstrainedDelaunay.cpp
    visibility/ForestDepth.cpp
    visibility/ForestShape.cpp
    visibility/SightClip.cpp
    visibility/SightSkirt.cpp
    visibility/Visibility.cpp
    nav/MeshComponents.cpp
    nav/NavMesh.cpp
    nav/PathQuery.cpp
    nav/SightCover.cpp
    nav/SightFrontier.cpp
)

target_include_directories(geometry
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(geometry PUBLIC cxx_std_20)

target_link_libraries(geometry
    PUBLIC
        salal::foundation
        cedar::core
)

# Tests
if(BUILD_TESTING)
    # A nav mesh of the plane, which the tests of geometry, sim, and world-sim build and search.
    add_library(geometry-test-support STATIC nav/FlatNavMesh.cpp)
    target_link_libraries(geometry-test-support PUBLIC geometry)

    file(GLOB_RECURSE GEOMETRY_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    if(GEOMETRY_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(geometry-tests ${GEOMETRY_TEST_SOURCES})
        target_link_libraries(geometry-tests
            PRIVATE
                geometry-test-support
                GTest::gtest
                GTest::gtest_main
        )
        if(MSVC)
            target_compile_options(geometry-tests PRIVATE /Od)
        else()
            target_compile_options(geometry-tests PRIVATE -O0 -g)
        endif()
        # gtest shards, as sim-tests runs, so `ctest -j4` runs them side by side; gtest deals
        # the tests out round-robin by index.
        #
        # TIMEOUT is per shard, and it is the only hang guard.
        # Calibration (2026-12-19, Debug, Windows CI, ctest -j4): unsharded, 829-1358 s over
        # five runs (median 1108), and a 1500 s timeout on a runner about 2x slow. In three
        # shards, round-robin put the three slowest tests in one, which took 956 s; six split
        # them. The six runs' tests (the five above, and a sharded one on a runner about 1.4x
        # slow), dealt into six as gtest deals them, give a slowest shard of 265-434 s (median
        # 354) and 529 s on the 1.4x runner; shard 2 draws MeshComponents' 279 s flood test.
        # A 2x-slow runner puts it at 756 s, and 1900 s is 2.5x that.
        # If shard times grow, remeasure and keep TIMEOUT at least 2.5x the slowest shard on a
        # 2x-slow runner.
        set(GEOMETRY_TESTS_SHARDS 6)
        math(EXPR geometryTestsLastShard "${GEOMETRY_TESTS_SHARDS} - 1")
        foreach(shard RANGE ${geometryTestsLastShard})
            worldsim_add_test(geometry-tests-${shard} geometry-tests)
            set_tests_properties(geometry-tests-${shard} PROPERTIES
                TIMEOUT 1900
                ENVIRONMENT "GTEST_TOTAL_SHARDS=${GEOMETRY_TESTS_SHARDS};GTEST_SHARD_INDEX=${shard}")
        endforeach()
    endif()

    file(GLOB_RECURSE GEOMETRY_BENCHMARK_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.bench.cpp"
    )

    if(GEOMETRY_BENCHMARK_SOURCES)
        find_package(benchmark CONFIG REQUIRED)
        add_executable(geometry-benchmarks ${GEOMETRY_BENCHMARK_SOURCES})
        target_link_libraries(geometry-benchmarks
            PRIVATE
                geometry
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: per-config defaults (/O2 in Release); forcing /O2 collides with
        # Debug's /RTC1 (D8016).
        if(NOT MSVC)
            target_compile_options(geometry-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(geometry-benchmarks geometry-benchmarks)
    endif()
endif()
