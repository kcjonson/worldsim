add_library(sim
    ecs/systems/TimeSystem.cpp
    ecs/systems/MovementSystem.cpp
    ecs/systems/PhysicsSystem.cpp
    ecs/systems/NeedsDecaySystem.cpp
    ecs/systems/ThoughtSystem.cpp
    ecs/systems/ThoughtSourceSystem.cpp
    ecs/systems/MoodSystem.cpp
    ecs/systems/VisionSystem.cpp
    ecs/systems/AIDecisionSystem.cpp
    ecs/systems/ChainOptions.cpp
    ecs/systems/LowMoodEpisodes.cpp
    ecs/systems/Bumping.cpp
    ecs/systems/ActionSystem.cpp
    ecs/systems/action/NeedActions.cpp
    ecs/systems/action/HarvestActions.cpp
    ecs/systems/action/CraftActions.cpp
    ecs/systems/action/HaulActions.cpp
    ecs/systems/action/BuildActions.cpp
    ecs/systems/action/ChainRunner.cpp
    ecs/systems/action/ChainRunnerActions.cpp
    ecs/systems/StorageGoalSystem.cpp
    ecs/systems/ChainClaims.cpp
    ecs/systems/ColonyGoalWork.cpp
    ecs/systems/CraftingGoalSystem.cpp
    ecs/systems/BuildGoalSystem.cpp
    ecs/systems/ConstructionSystem.cpp
    ecs/systems/RoomDetectionSystem.cpp
    ecs/systems/CollisionSystem.cpp
    ecs/systems/WallCollisionSystem.cpp
    ecs/systems/WallStandPoint.cpp
    ecs/systems/PlacedItemSystem.cpp
    ecs/systems/UseRoom.cpp
    ecs/systems/PlacedObstacleCollisionSystem.cpp
    ecs/systems/NavigationSystem.cpp
    ecs/systems/PlayerVisibilitySystem.cpp
    ecs/spatial/AgentSpatialHash.cpp
    ecs/ActionEntries.cpp
    ecs/ChainEntries.cpp
    ecs/ClaimIndex.cpp
    ecs/ColliderEntityIndex.cpp
    ecs/ColonistRules.cpp
    ecs/ColonyMembership.cpp
    ecs/CreaturePose.cpp
    ecs/EntityPosition.cpp
    ecs/FoodServices.cpp
    ecs/GoalTaskRegistry.cpp
    ecs/NeedLevels.cpp
    ecs/PlacedItemIndex.cpp
    ecs/StorageChanges.cpp
    ecs/StoreOrDrop.cpp
    ecs/ThoughtPruning.cpp
    ecs/ThoughtTypes.cpp
    ecs/WorkServices.cpp
    ecs/WorldSource.cpp
    ecs/components/DecisionTrace.cpp
    ecs/components/Mood.cpp
    ecs/components/Needs.cpp
    ecs/components/Thoughts.cpp
    ecs/components/Attributes.cpp
    ecs/components/Traits.cpp
    conditions/ColonistTerms.cpp
    conditions/ConditionParser.cpp
    conditions/ConditionVocabulary.cpp
    conditions/MoodTerms.cpp
    conditions/NearbyTerms.cpp
    conditions/QueryTerms.cpp
    conditions/RowConditions.cpp
    conditions/SimTerms.cpp
    conditions/TimeTerms.cpp
    construction/BuilderSpots.cpp
    construction/ConstructionWorld.cpp
    construction/CornerAngles.cpp
    construction/FloorShape.cpp
    construction/ConstructionValidator.cpp
    construction/ItemClearance.cpp
    construction/ItemSnap.cpp
    construction/OpeningGeometry.cpp
    construction/RectangleSnap.cpp
    construction/RoomDetection.cpp
    construction/RoomHitTest.cpp
    construction/SeamClosure.cpp
    construction/SnapEngine.cpp
    construction/SnapGuidesDetail.cpp
    construction/SnapLengthsDetail.cpp
    construction/StructureFrame.cpp
    construction/WallJoin.cpp
    construction/WallShape.cpp
    construction/WallSides.cpp
    construction/WallStand.cpp
    nav/NavInputBuilder.cpp
    nav/RouteQueue.cpp
    queries/Facts.cpp
    queries/QueryEvaluator.cpp
    vision/GeometryIndex.cpp
    vision/PlacedOccluderIndex.cpp
    vision/SeenArea.cpp
    vision/SightBody.cpp
    vision/SightFeed.cpp
    vision/SightHeight.cpp
    vision/SightTunables.cpp
)

target_include_directories(sim
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(sim PUBLIC cxx_std_20)

# The simulation: the ECS and its systems, navigation, vision, construction, the conditions
# behaviors and thoughts are written in, and the queries that pick their targets. It links
# neither renderer nor ui itself; assets still brings cedar::renderer (its vector module).
target_link_libraries(sim
    PUBLIC
        salal::foundation
        cedar::core
        geometry
        world
        assets
)

# Tests
if(BUILD_TESTING)
    file(GLOB_RECURSE SIM_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    file(GLOB_RECURSE SIM_BENCHMARK_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.bench.cpp"
    )

    if(SIM_BENCHMARK_SOURCES)
        find_package(benchmark CONFIG REQUIRED)
        add_executable(sim-benchmarks ${SIM_BENCHMARK_SOURCES})
        target_link_libraries(sim-benchmarks
            PRIVATE
                sim
                assets-test-support
                test-support
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: per-config defaults (/O2 in Release); forcing /O2 collides with
        # Debug's /RTC1 (D8016).
        if(NOT MSVC)
            target_compile_options(sim-benchmarks PRIVATE -O3)
        endif()
    endif()

    if(SIM_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(sim-tests ${SIM_TEST_SOURCES})
        target_link_libraries(sim-tests
            PRIVATE
                sim
                assets-test-support
                test-support
                GTest::gtest
                GTest::gtest_main
        )
        if(MSVC)
            # /bigobj: AIDecisionSystem.test.cpp's fixtures and tests outgrow the default section count.
            target_compile_options(sim-tests PRIVATE /Od /bigobj)
        else()
            target_compile_options(sim-tests PRIVATE -O0 -g)
        endif()
        worldsim_add_test(sim-tests sim-tests)
        worldsim_test_data(sim-tests assets/config)
        # TIMEOUT is the only hang guard: the navigation waits block in
        # NavigationSystem::finishPendingBuilds until every build lands, with no
        # wall-clock budget of their own.
        # Calibration (2026-11, CI Debug, ctest -j4): 179-384 s across Linux and
        # Windows runners, which differ about 2x run to run. 1200 s is 3x the
        # slowest; keep it at least 2x the slow-runner worst case.
        set_tests_properties(sim-tests PROPERTIES TIMEOUT 1200)
    endif()
endif()
