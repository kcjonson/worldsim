add_library(sim
    ecs/systems/TimeSystem.cpp
    ecs/systems/FarAnimalSystem.cpp
    ecs/systems/MovementSystem.cpp
    ecs/systems/PhysicsSystem.cpp
    ecs/systems/NeedsDecaySystem.cpp
    ecs/systems/ThoughtSystem.cpp
    ecs/systems/ThoughtSourceSystem.cpp
    ecs/systems/MoodSystem.cpp
    ecs/systems/PostureSystem.cpp
    ecs/systems/VisionSystem.cpp
    ecs/systems/LookList.cpp
    ecs/systems/AIDecisionSystem.cpp
    ecs/systems/ChainOptions.cpp
    ecs/systems/ClothesChoosing.cpp
    ecs/systems/LowMoodEpisodes.cpp
    ecs/systems/Bumping.cpp
    ecs/systems/ActionSystem.cpp
    ecs/systems/action/NeedActions.cpp
    ecs/systems/action/DressActions.cpp
    ecs/systems/action/FieldActions.cpp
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
    ecs/systems/CropSystem.cpp
    ecs/systems/CraftingGoalSystem.cpp
    ecs/systems/BuildGoalSystem.cpp
    ecs/systems/ConstructionSystem.cpp
    ecs/systems/RegionClearing.cpp
    ecs/systems/Doorway.cpp
    ecs/systems/DoorSystem.cpp
    ecs/systems/MarkSystem.cpp
    ecs/systems/ObtainableTools.cpp
    ecs/systems/RoomDetectionSystem.cpp
    ecs/systems/StripSystem.cpp
    ecs/systems/CollisionSystem.cpp
    ecs/systems/WallCollisionSystem.cpp
    ecs/systems/WallStandPoint.cpp
    ecs/systems/WeatherSystem.cpp
    ecs/systems/WorkHistorySystem.cpp
    ecs/systems/PlacedItemSystem.cpp
    ecs/systems/UseRoom.cpp
    ecs/systems/DeliveryStands.cpp
    ecs/systems/PlacedObstacleCollisionSystem.cpp
    ecs/systems/LastSeenDoors.cpp
    ecs/systems/PlayerVisibilitySystem.cpp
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
    ecs/FieldSeed.cpp
    ecs/FoodServices.cpp
    ecs/GoalTaskRegistry.cpp
    ecs/GroundOffSites.cpp
    ecs/GoalWorkRow.cpp
    ecs/Goods.cpp
    ecs/Ownership.cpp
    ecs/KeptPlaces.cpp
    ecs/UniqueItems.cpp
    ecs/MarkRegistry.cpp
    ecs/NeedLevels.cpp
    ecs/OpenStrips.cpp
    ecs/PlacedItemIndex.cpp
    ecs/SetDown.cpp
    ecs/SimulationChecksum.cpp
    ecs/StorageChanges.cpp
    ecs/StorageLevels.cpp
    ecs/StoreOrDrop.cpp
    ecs/TakeApart.cpp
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
    construction/BuildableGround.cpp
    construction/BuilderSpots.cpp
    construction/ConstructionWorld.cpp
    construction/CornerAngles.cpp
    construction/DrawnAreas.cpp
    construction/FloorMerge.cpp
    construction/FloorShape.cpp
    construction/ConstructionValidator.cpp
    construction/ItemClearance.cpp
    construction/PlannedGround.cpp
    construction/ItemSnap.cpp
    construction/LockedDoors.cpp
    construction/MergeCheck.cpp
    construction/OpeningGeometry.cpp
    construction/OutlineRules.cpp
    construction/RectangleSnap.cpp
    construction/RoomDetection.cpp
    construction/RoomHitTest.cpp
    construction/SeamClosure.cpp
    construction/SnapEngine.cpp
    construction/SnapGuidesDetail.cpp
    construction/SnapLengthsDetail.cpp
    construction/SnapShapes.cpp
    construction/StructureFrame.cpp
    construction/WallJoin.cpp
    construction/WallShape.cpp
    construction/WallSides.cpp
    construction/WallStand.cpp
    fields/CropGrowth.cpp
    fields/FieldConfig.cpp
    fields/FieldEntity.cpp
    fields/FieldGround.cpp
    fields/FieldStore.cpp
    fields/Plantings.cpp
    fields/RowAxes.cpp
    fields/StandLayout.cpp
    fields/StripCutter.cpp
    fields/WorkedGround.cpp
    nav/ClosedDoors.cpp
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
        # /bigobj: AIDecision.bench.cpp outgrows the default section count in Debug.
        if(MSVC)
            target_compile_options(sim-benchmarks PRIVATE /bigobj)
        else()
            target_compile_options(sim-benchmarks PRIVATE -O3)
        endif()
    endif()

    if(SIM_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(sim-tests ${SIM_TEST_SOURCES})
        target_link_libraries(sim-tests
            PRIVATE
                sim
                geometry-test-support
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
        # gtest deals a group's tests out round-robin by index, so NavigationSystemTest's split evenly.
        #
        # The suites that share made-up land (openLand, and the pond, rivers and fords of
        # AIDecisionSystem.test.cpp) go together, since each process makes the land it uses again, a
        # second or more a chunk in Debug. A suite that belongs in a list and is not there only costs
        # the time to make its land in more shards: each group's filter leaves out what the ones before
        # it took, and the last takes all the rest, so every test runs once whatever the lists say.
        set(simTestsByWater
            AIDecision*FordTest
            AIDecisionNarrowRiverTest
            AIDecisionRiverTest
            AIDecisionTwoWatersTest
            AIDecisionWallBuildRiverTest
            BedOwnerTest
            LongCraftTest
            LongOrderTest
            NeedActionInPlaceTest
            PlayerOrderTest
            ReliefOnArrivalTest
            RelievingSpotTest
            SearchForASourceTest
        )
        set(simTestsOnOpenLand
            AIDecisionFirstMeshTest
            AIDecisionHarvestStandTest
            AIDecisionHaulLegTest
            AIDecisionSystemTest
            AIDecisionUseAreaTest
            AIDecisionWallBuildTest
            AIDecisionWallTest
            AIDecisionWalledWaterTest
            ChainDeliveryTest
            ChainMesh*Test
            ChoosingClothesTest
            ClaimsOnRealRoutesTest
            ClothCraftOnRealGroundTest
            CutAndLeave/WoodToFetchTest
            CutAndLeaveOnRealGroundTest
            DressingOnGroundTest
            EnjoyNatureTest
            FetchToolOnRealGroundTest
            FickleNatureTest
            ForwardSnapTest
            KindsOfRecreationTest
            NavigationSystemTest
            OpenAndForest/SeenRecordOnALongWalk
            Orders/AIDecisionSeamCrewTest
            PlacedObstacleCollisionSystemTest
            ToWhoseBedTest
            TwoLegNatureTest
            UnlistedKindOfRecreationTest
            VisionSystemTest
        )
        list(TRANSFORM simTestsByWater APPEND ".*")
        list(TRANSFORM simTestsOnOpenLand APPEND ".*")
        list(JOIN simTestsByWater ":" simTestsByWater)
        list(JOIN simTestsOnOpenLand ":" simTestsOnOpenLand)

        # TIMEOUT is per shard, and it is the only hang guard: the navigation waits block in
        # NavigationSystem::finishPendingBuilds until every build lands, with no wall-clock
        # budget of their own.
        # Calibration (2026-12-26, Debug, Windows CI, ctest -j4, before the land was shared): the
        # slowest even shard took 1098 s of about 7420. Doubled 2196, and 5500 s is 2.5x that.
        # Keep TIMEOUT at least 2.5x the slowest shard on a 2x-slow runner, or add shards.
        set(simTestsShard 0)
        function(add_sim_tests_shards count filter)
            math(EXPR last "${count} - 1")
            foreach(index RANGE ${last})
                set(name sim-tests-${simTestsShard})
                worldsim_add_test(${name} sim-tests)
                worldsim_test_data(${name} assets/config)
                set_tests_properties(${name} PROPERTIES
                    TIMEOUT 5500
                    ENVIRONMENT "GTEST_FILTER=${filter};GTEST_TOTAL_SHARDS=${count};GTEST_SHARD_INDEX=${index}")
                math(EXPR simTestsShard "${simTestsShard} + 1")
            endforeach()
            set(simTestsShard ${simTestsShard} PARENT_SCOPE)
        endfunction()
        add_sim_tests_shards(1 "${simTestsByWater}")
        add_sim_tests_shards(4 "${simTestsOnOpenLand}-${simTestsByWater}")
        add_sim_tests_shards(7 "-${simTestsByWater}:${simTestsOnOpenLand}")
    endif()
endif()
