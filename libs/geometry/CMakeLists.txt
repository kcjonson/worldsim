# Unions, nav cuts, and silhouettes run 40 to 100 times slower unoptimized, so Debug optimizes this library and keeps
# its asserts, debug info, and debug runtime.
option(WORLDSIM_OPTIMIZE_GEOMETRY "Optimize the geometry library in Debug builds; OFF to step through it" ON)

# On MSVC, /RTC1 can't be combined with /O2 (D8016) and /Od under it warns (D9025). CMAKE_CXX_FLAGS_DEBUG holds for every
# target of this directory, so these come out of it here and each target takes back what it wants.
if(MSVC)
    string(REGEX REPLACE "/(Od|Ob0|RTC1)" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    set(geometryDebugChecks "$<$<CONFIG:Debug>:/Od;/Ob0;/RTC1>")
    set(geometryDebugOptimize "$<$<CONFIG:Debug>:/O2>")
else()
    set(geometryDebugChecks "")
    set(geometryDebugOptimize "$<$<CONFIG:Debug>:-O2>")
endif()
if(NOT WORLDSIM_OPTIMIZE_GEOMETRY)
    set(geometryDebugOptimize "${geometryDebugChecks}")
endif()

add_library(geometry
    predicates/Predicates.cpp
    polygon/Polygon.cpp
    polygon/ChainSplice.cpp
    polygon/Region.cpp
    polygon/RingEdges.cpp
    arrangement/Arrangement.cpp
    arrangement/HalfEdge.cpp
    arrangement/SnapRounding.cpp
    offset/WallOffset.cpp
    offset/WallPrism.cpp
    boolean/PaintedArea.cpp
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
target_compile_options(geometry PRIVATE "${geometryDebugOptimize}")

target_link_libraries(geometry
    PUBLIC
        salal::foundation
        cedar::core
)

# Tests
if(BUILD_TESTING)
    # A nav mesh of the plane, which the tests of geometry, sim, and world-sim build and search, and the
    # flat triangulation it is cut with.
    add_library(geometry-test-support STATIC nav/FlatNavMesh.cpp triangulation/ConstrainedDelaunay.cpp)
    target_link_libraries(geometry-test-support PUBLIC geometry)
    target_compile_options(geometry-test-support PRIVATE "${geometryDebugOptimize}")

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
            target_compile_options(geometry-tests PRIVATE /Od "$<$<CONFIG:Debug>:/Ob0;/RTC1>")
        else()
            target_compile_options(geometry-tests PRIVATE -O0 -g)
        endif()
        # gtest shards, as sim-tests runs, so `ctest -j4` runs them side by side; gtest deals
        # the tests out round-robin by index.
        #
        # TIMEOUT is per shard, and it is the only hang guard.
        # Calibration (2026-12-25, Debug, Windows CI, ctest -j4, two runs): the slowest of six took
        # 479 and 575 s, about half of it MeshComponents' flood test, which more shards can't split.
        # The slower doubled is 1150 s, and 2900 s is 2.5x that.
        # Keep TIMEOUT at least 2.5x the slowest shard on a 2x-slow runner, or add shards.
        set(GEOMETRY_TESTS_SHARDS 6)
        math(EXPR geometryTestsLastShard "${GEOMETRY_TESTS_SHARDS} - 1")
        foreach(shard RANGE ${geometryTestsLastShard})
            worldsim_add_test(geometry-tests-${shard} geometry-tests)
            set_tests_properties(geometry-tests-${shard} PROPERTIES
                TIMEOUT 2900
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
                geometry-test-support
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: per-config defaults (/O2 in Release); forcing /O2 collides with
        # Debug's /RTC1 (D8016).
        if(MSVC)
            target_compile_options(geometry-benchmarks PRIVATE "${geometryDebugChecks}")
        else()
            target_compile_options(geometry-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(geometry-benchmarks geometry-benchmarks)
    endif()
endif()
