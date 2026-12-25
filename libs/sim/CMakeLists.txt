add_library(sim
    ecs/systems/TimeSystem.cpp
    ecs/systems/MovementSystem.cpp
    ecs/systems/PhysicsSystem.cpp
    ecs/systems/NeedsDecaySystem.cpp
    ecs/systems/ThoughtSystem.cpp
    ecs/systems/ThoughtSourceSystem.cpp
    ecs/systems/MoodSystem.cpp
    ecs/systems/PostureSystem.cpp
    ecs/systems/VisionSystem.cpp
    ecs/systems/AIDecisionSystem.cpp
    ecs/systems/ChainOptions.cpp
    ecs/systems/ClothesChoosing.cpp
    ecs/systems/LowMoodEpisodes.cpp
    ecs/systems/Bumping.cpp
    ecs/systems/ActionSystem.cpp
    ecs/systems/action/NeedActions.cpp
    ecs/systems/action/DressActions.cpp
    ecs/systems/action/HarvestActions.cpp
    ecs/systems/action/HuntActions.cpp
    ecs/systems/action/CraftActions.cpp
    ecs/systems/action/HaulActions.cpp
    ecs/systems/action/BuildActions.cpp
    ecs/systems/action/ChainRunner.cpp
    ecs/systems/action/ChainRunnerActions.cpp
    ecs/systems/StorageGoalSystem.cpp
    ecs/systems/ChainClaims.cpp
    ecs/systems/ColonyGoalWork.cpp
    ecs/systems/ColonyHarvest.cpp
    ecs/systems/ColonyStock.cpp
    ecs/systems/ColonySupply.cpp
    ecs/systems/CraftMaterials.cpp
    ecs/systems/CraftingGoalSystem.cpp
    ecs/systems/BuildGoalSystem.cpp
    ecs/systems/ConstructionSystem.cpp
    ecs/systems/MarkSystem.cpp
    ecs/systems/ObtainableTools.cpp
    ecs/systems/RoomDetectionSystem.cpp
    ecs/systems/CollisionSystem.cpp
    ecs/systems/WallCollisionSystem.cpp
    ecs/systems/WallStandPoint.cpp
    ecs/systems/WorkHistorySystem.cpp
    ecs/systems/PlacedItemSystem.cpp
    ecs/systems/UseRoom.cpp
    ecs/systems/PlacedObstacleCollisionSystem.cpp
    ecs/systems/NavigationSystem.cpp
    ecs/spatial/AgentSpatialHash.cpp
    ecs/spatial/PointIndex.cpp
    ecs/ActionEntries.cpp
    ecs/ChainEntries.cpp
    ecs/ClaimIndex.cpp
    ecs/ColliderEntityIndex.cpp
    ecs/ColonistRules.cpp
    ecs/ColonyClothing.cpp
    ecs/ColonyMembership.cpp
    ecs/CreaturePose.cpp
    ecs/ChunkHolding.cpp
    ecs/ClothesChange.cpp
    ecs/ChunkHolds.cpp
    ecs/EntityPosition.cpp
    ecs/FoodServices.cpp
    ecs/GoalTaskRegistry.cpp
    ecs/GoalWorkRow.cpp
    ecs/Goods.cpp
    ecs/Ownership.cpp
    ecs/UniqueItems.cpp
    ecs/MarkRegistry.cpp
    ecs/NeedLevels.cpp
    ecs/PlacedItemIndex.cpp
    ecs/SetDown.cpp
    ecs/StorageChanges.cpp
    ecs/StoreOrDrop.cpp
    ecs/ThoughtPruning.cpp
    ecs/ThoughtTypes.cpp
    ecs/Wearing.cpp
    ecs/WhereItGoes.cpp
    ecs/WildAnimals.cpp
    ecs/WorkPriorities.cpp
    ecs/WorkRowNeeds.cpp
    ecs/WorkRowStats.cpp
    ecs/WorkServices.cpp
    ecs/SpawnedThings.cpp
    ecs/WorldSource.cpp
    ecs/components/DecisionTrace.cpp
    ecs/components/Mood.cpp
    ecs/components/Needs.cpp
    ecs/components/Thoughts.cpp
    ecs/components/Attributes.cpp
    ecs/components/Traits.cpp
    ecs/figure/BodyRoll.cpp
    ecs/figure/WornRoll.cpp
    ecs/figure/MoodPosture.cpp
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
    construction/FloorMerge.cpp
    construction/FloorShape.cpp
    construction/ConstructionValidator.cpp
    construction/ItemClearance.cpp
    construction/ItemSnap.cpp
    construction/MergeCheck.cpp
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
    nav/globe/GroundNear.cpp
    nav/globe/NavFeed.cpp
    nav/globe/NavOutlines.cpp
    nav/globe/RouteQueue.cpp
    nav/globe/StructureOutlines.cpp
    outfits/ChooseClothes.cpp
    outfits/ClothingConditions.cpp
    outfits/ColonyOutfits.cpp
    outfits/OutfitWeights.cpp
    outfits/TypeTicks.cpp
    queries/Facts.cpp
    queries/QueryEvaluator.cpp
    vision/SeenRules.cpp
    vision/SightBody.cpp
    vision/SightHeight.cpp
    vision/SightTunables.cpp
    vision/globe/LegHull.cpp
    vision/globe/PlacedSight.cpp
    vision/globe/SeenArea.cpp
    vision/globe/SightFeed.cpp
    vision/globe/SightTurn.cpp
    vision/globe/StructureOutline.cpp
    vision/globe/WallSight.cpp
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
    # Written for the flat map and still to be moved to the round planet (WOR-1665). Each leaves this list as it is.
    set(SIM_TESTS_TO_MOVE
        construction/ConstructionTranslationGate.test.cpp
        construction/ConstructionValidator.test.cpp
        construction/SnapEngine.test.cpp
        conditions/SimTerms.test.cpp
        ecs/ChunkHolds.test.cpp
        ecs/ColliderEntityIndex.test.cpp
        ecs/PlaceKeyTranslationGate.test.cpp
        ecs/WildAnimals.test.cpp
        ecs/spatial/AgentSpatialHash.test.cpp
        ecs/spatial/PointIndex.test.cpp
        ecs/systems/AIDecisionSystem.test.cpp
        ecs/systems/ConstructionClearing.test.cpp
        ecs/systems/GameTranslationGate.test.cpp
        ecs/systems/MarkedWork.test.cpp
        ecs/systems/MovementTranslationGate.test.cpp
        ecs/systems/NavigationSystem.test.cpp
        ecs/systems/PlacedObstacleCollisionSystem.test.cpp
        ecs/systems/PlayerVisibilitySystem.test.cpp
        ecs/systems/RoomDetectionSystem.test.cpp
        ecs/systems/TimeSystem.test.cpp
        ecs/systems/VisionSystem.test.cpp
        ecs/systems/VisionTranslationGate.test.cpp
        ecs/systems/action/Chains.test.cpp
        nav/NavInputBuilder.test.cpp
        nav/PlacedObstacle.test.cpp
        nav/TerrainTranslationGate.test.cpp
        nav/globe/RouteQueue.test.cpp
        queries/Queries.test.cpp
        vision/SightBody.test.cpp
        vision/globe/PlacedSight.test.cpp
        vision/globe/SeenArea.test.cpp
        vision/globe/WallSight.test.cpp
    )
    list(TRANSFORM SIM_TESTS_TO_MOVE PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    list(REMOVE_ITEM SIM_TEST_SOURCES ${SIM_TESTS_TO_MOVE})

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
        # gtest shards, as worldgen's heavy bucket runs, so `ctest -j4` runs them side by side:
        # gtest deals the tests out round-robin by index, so NavigationSystemTest's 172 split
        # evenly with no suite list to maintain.
        #
        # TIMEOUT is per shard, and it is the only hang guard: the navigation waits block in
        # NavigationSystem::finishPendingBuilds until every build lands, with no wall-clock
        # budget of their own.
        # Calibration (2026-12-19, Debug): unsharded, sim-tests timed out at 1200 s on the
        # Windows runner three times in a day and passed in 581-1189 s otherwise. A local run
        # under load took 1185 s in all, the Windows run that timed out one test short of the
        # end 1195 s, so the Windows worst case is about 1x local.
        #   local, ctest -j4:                        shards 251, 232, 415, 367 s
        #   that Windows run's tests, dealt as gtest
        #   deals them:                              shards 248, 182, 470, 296 s
        # Shard 2 is the slow one (it draws WallRoomDrawing's 165 s far-places sweep).
        # Sharded, over twelve Windows runs (2026-12-19): shard 2 took 371-854 s, median 558.
        # A 2x-slow runner puts it at 1116 s, and 2800 s is 2.5x that.
        # If shard times grow, remeasure and keep TIMEOUT at least 2.5x the slowest shard on a
        # 2x-slow runner.
        set(SIM_TESTS_SHARDS 4)
        math(EXPR simTestsLastShard "${SIM_TESTS_SHARDS} - 1")
        foreach(shard RANGE ${simTestsLastShard})
            worldsim_add_test(sim-tests-${shard} sim-tests)
            worldsim_test_data(sim-tests-${shard} assets/config)
            set_tests_properties(sim-tests-${shard} PROPERTIES
                TIMEOUT 2800
                ENVIRONMENT "GTEST_TOTAL_SHARDS=${SIM_TESTS_SHARDS};GTEST_SHARD_INDEX=${shard}")
        endforeach()
    endif()
endif()
