# Lua raises an error with longjmp, which on Windows unwinds the C++ frames it crosses. CMake's /EHsc promises that no
# extern "C" call does that, so an optimized build may destroy an object never made. /EHs makes no such promise; it has to
# replace /EHsc (added after it, c stays on), and in the tests too, since the linker keeps one copy of sol2's inline code.
if(MSVC)
    string(REPLACE "/EHsc" "/EHs" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

add_library(assets
    assets/AttributeConfig.cpp
    assets/AssetBootstrap.cpp
    assets/AssetRegistry.cpp
    assets/AssetMarks.cpp
    assets/AssetRenderer.cpp
    assets/SourceAssets.cpp
    assets/SvgPathNodes.cpp
    assets/MotionEval.cpp
    assets/AssetValidator.cpp
    assets/CheckedSvg.cpp
    assets/NamedFiles.cpp
    assets/SimpleSvg.cpp
    assets/GroundSvg.cpp
    assets/LodSvg.cpp
    assets/PartsAsset.cpp
    assets/PartsList.cpp
    assets/UseAreaRoom.cpp
    assets/FaceTone.cpp
    assets/DepthStrips.cpp
    assets/ItemView.cpp
    assets/StrokeBands.cpp
    assets/ItemOverlays.cpp
    assets/TurnQuanta.cpp
    assets/MeshSilhouette.cpp
    assets/SilhouettePrewarm.cpp
    assets/ViewConfig.cpp
    assets/figure/FigureBody.cpp
    assets/figure/FigureCloth.cpp
    assets/figure/FigureCover.cpp
    assets/figure/FigureGarments.cpp
    assets/figure/FigureHead.cpp
    assets/figure/FigureLoader.cpp
    assets/figure/FigureLoft.cpp
    assets/figure/FigureLook.cpp
    assets/figure/FigureMesh.cpp
    assets/figure/FigureOrder.cpp
    assets/figure/FigurePose.cpp
    assets/figure/FigureRings.cpp
    assets/figure/FigureSlices.cpp
    assets/figure/GarmentCut.cpp
    assets/figure/GarmentPicture.cpp
    assets/figure/GarmentSlots.cpp
    assets/figure/GarmentTypes.cpp
    assets/figure/HeadCloth.cpp
    assets/GroundTint.cpp
    assets/GroundTransition.cpp
    assets/TessellatedPaths.cpp
    assets/PlantFields.cpp
    assets/TreeDefSchema.cpp
    assets/TraitRegistry.cpp
    assets/TreeTraits.cpp
    assets/ConstructionRegistry.cpp
    assets/AssetBatcher.cpp
    assets/ConditionConfig.cpp
    assets/ConfigFiles.cpp
    assets/ConfigValidator.cpp
    assets/CreatureConfigFiles.cpp
    assets/EntryActionReading.cpp
    assets/EntryBehaviorReading.cpp
    assets/EntryChainReading.cpp
    assets/EntryCreatureLoading.cpp
    assets/EntryLoader.cpp
    assets/EntryQueryReading.cpp
    assets/EntryReading.cpp
    assets/EntryResolution.cpp
    assets/EntrySharedReading.cpp
    assets/GroundSpeedModifiers.cpp
    assets/MemoryConfig.cpp
    assets/MoodConfig.cpp
    assets/PriorityConfig.cpp
    assets/TerrainConfig.cpp
    assets/RecipeRegistry.cpp
    assets/ThoughtConfig.cpp
    assets/WorkConfig.cpp
    assets/WorkRows.cpp
    assets/lua/CoverScript.cpp
    assets/lua/LuaEngine.cpp
    assets/lua/LuaGenerator.cpp
    assets/lua/PartsScript.cpp
    assets/lua/ScriptState.cpp
    assets/placement/DependencyGraph.cpp
    assets/placement/SpatialIndex.cpp
    assets/placement/PlacementExecutor.cpp
    assets/placement/BakedEntityMesh.cpp
    assets/placement/WorldDepthSort.cpp
    assets/placement/RenderFrame.cpp
    assets/placement/FloraMeasure.cpp
    assets/placement/BiomeProvisions.cpp
    assets/placement/CanopyCover.cpp
    assets/placement/globe/GroundAround.cpp
    assets/placement/globe/PlantPlacement.cpp
    assets/placement/globe/PlantRules.cpp
    assets/placement/globe/PlantTraits.cpp
)

target_include_directories(assets
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(assets PUBLIC cxx_std_20)

# Find pugixml
find_package(pugixml CONFIG REQUIRED)

# NanoSVG's header, which cedar's loadSVG parses with: CheckedSvg.cpp compiles its own copy, with internal linkage, to check
# a drawing as NanoSVG reads it. Header only: linking the package's library defines NanoSVG twice.
find_package(NanoSVG CONFIG REQUIRED)

# Find Lua and sol2
find_package(Lua REQUIRED)
find_path(SOL2_INCLUDE_DIRS "sol/sol.hpp")

# cedar::renderer is PUBLIC: AssetRegistry tessellates each SVG into a renderer::TessellatedMesh
# (the vector module) and hands those out, and AssetRenderer draws an asset to a PNG.
# placement/ holds the CPU halves of the world view that placement needs at placement time
# (BakedEntityMesh, WorldDepthSort, RenderContext); world-view links them from here.
target_link_libraries(assets
    PUBLIC
        salal::foundation
        cedar::renderer
        geometry
        world
    PRIVATE
        pugixml::pugixml
        # The art check parts drawings pass (renderer::svg::checkArt).
        cedar::svg_build
        ${LUA_LIBRARIES}
)

target_include_directories(assets
    PRIVATE
        $<TARGET_PROPERTY:NanoSVG::nanosvg,INTERFACE_INCLUDE_DIRECTORIES>
        ${LUA_INCLUDE_DIR}
        ${SOL2_INCLUDE_DIRS}
)

# Tests
if(BUILD_TESTING)
    # What tests and benchmarks of assets, sim, and the game read the shipped config with, kept out of the
    # assets library: the shipped definition names (assets-testing/DefinitionNames.h).
    add_library(assets-test-support STATIC
        test-support/assets-testing/DefinitionNames.cpp
    )
    target_include_directories(assets-test-support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/test-support)
    target_compile_features(assets-test-support PUBLIC cxx_std_20)
    target_link_libraries(assets-test-support PRIVATE pugixml::pugixml)

    file(GLOB_RECURSE ASSETS_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    file(GLOB_RECURSE ASSETS_BENCHMARK_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.bench.cpp"
    )

    if(ASSETS_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(assets-tests ${ASSETS_TEST_SOURCES})
        # assets/lua/ScriptState.h, which the library keeps to itself, is sol2's.
        target_include_directories(assets-tests PRIVATE ${LUA_INCLUDE_DIR} ${SOL2_INCLUDE_DIRS})
        # AssetRenderer.test.cpp draws through a hidden GL window with the game's base
        # shader, which world-view assembles.
        target_link_libraries(assets-tests
            PRIVATE
                assets
                assets-test-support
                test-support
                world-view
                OpenGL::GL
                GLEW::GLEW
                glfw
                GTest::gtest
                GTest::gtest_main
        )
        if(MSVC)
            target_compile_options(assets-tests PRIVATE /Od)
        else()
            target_compile_options(assets-tests PRIVATE -O0 -g)
        endif()
        # gtest shards, as sim-tests runs, so `ctest -j4` runs them side by side; gtest deals
        # the tests out round-robin by index.
        #
        # TIMEOUT is per shard, and it is the only hang guard: the async-load and
        # chunk-placement waits have no deadline of their own (AssetRegistry.test.h).
        # Calibration (2026-12-23, Debug, Windows CI, ctest -j4): unsharded, 660-1490 s over
        # eight runs, and a 1600 s timeout on a runner about 2x slow. That run's 773 finished
        # tests of 829, dealt as gtest deals them, give shards of 237 to 561 s. 1600 s is 2.8x
        # the slowest.
        # If shard times grow, remeasure and keep TIMEOUT at least 2.5x the slowest shard on a
        # 2x-slow runner.
        set(ASSETS_TESTS_SHARDS 4)
        math(EXPR assetsTestsLastShard "${ASSETS_TESTS_SHARDS} - 1")
        foreach(shard RANGE ${assetsTestsLastShard})
            worldsim_add_test(assets-tests-${shard} assets-tests)
            set_tests_properties(assets-tests-${shard} PROPERTIES
                TIMEOUT 1600
                ENVIRONMENT "GTEST_TOTAL_SHARDS=${ASSETS_TESTS_SHARDS};GTEST_SHARD_INDEX=${shard}")
            worldsim_test_data(assets-tests-${shard} assets)
        endforeach()
    endif()

    if(ASSETS_BENCHMARK_SOURCES)
        find_package(benchmark CONFIG REQUIRED)
        add_executable(assets-benchmarks ${ASSETS_BENCHMARK_SOURCES})
        target_link_libraries(assets-benchmarks
            PRIVATE
                assets
                test-support
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: per-config defaults (/O2 in Release); forcing /O2 collides with
        # Debug's /RTC1 (D8016).
        if(NOT MSVC)
            target_compile_options(assets-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(assets-benchmarks assets-benchmarks)
    endif()
endif()
