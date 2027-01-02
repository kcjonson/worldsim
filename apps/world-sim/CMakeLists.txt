# Everything but main, so world-sim-tests runs the scenes and the HUD the game runs
add_library(world-sim-game STATIC
    SceneTypes.cpp
    GameWorldState.cpp
    GameStartConfig.cpp
    NewGameSetup.cpp
    GameBootstrap.cpp
    UserSettings.cpp
    WorldSaver.cpp
    WorldGround.cpp
    # Game scene UI - views
    scenes/game/ui/views/ColonistListView.cpp
    scenes/game/ui/views/EntityInfoView.cpp
    scenes/game/ui/views/TaskListView.cpp
    scenes/game/ui/views/GameplayBar.cpp
    scenes/game/ui/views/DebugOverlay.cpp
    scenes/game/ui/views/ZoomControlPanel.cpp
    scenes/game/ui/views/TopBar.cpp
    scenes/game/ui/views/RegionMinimapPanel.cpp
    scenes/game/ui/views/ResourcesPanel.cpp
    scenes/game/ui/views/GlobalTaskListView.cpp
    scenes/game/ui/views/SectionHeader.cpp
    scenes/game/ui/views/StatusTextLine.cpp
    # Game scene UI - components
    scenes/game/ui/components/ColonistListItem.cpp
    scenes/game/ui/components/GlobalTaskRow.cpp
    scenes/game/ui/components/NeedBar.cpp
    scenes/game/ui/components/ZoomControl.cpp
    scenes/game/ui/components/SpeedButton.cpp
    scenes/game/ui/components/DayDial.cpp
    scenes/game/ui/components/ChoiceRow.cpp
    scenes/game/ui/components/FoldControl.cpp
    scenes/game/ui/components/FullnessBar.cpp
    scenes/game/ui/components/StorageSummary.cpp
    scenes/game/ui/components/ThoughtLogList.cpp
    # Game scene UI - clothing slots, shared by the screens that set them
    scenes/game/ui/clothing/ClothingFigure.cpp
    scenes/game/ui/clothing/ClothingSlotBoxes.cpp
    scenes/game/ui/clothing/ClothingSlotSidebar.cpp
    scenes/game/ui/clothing/ClothingTypeTree.cpp
    scenes/game/ui/clothing/ClothingTypes.cpp
    scenes/game/ui/clothing/CopyClothingMenu.cpp
    scenes/game/ui/clothing/OutfitNames.cpp
    # Game scene UI - adapters
    scenes/game/ui/adapters/ColonistAdapter.cpp
    scenes/game/ui/adapters/CraftingAdapter.cpp
    scenes/game/ui/adapters/FieldCropRows.cpp
    scenes/game/ui/adapters/GlobalTaskAdapter.cpp
    scenes/game/ui/adapters/OwnerChoice.cpp
    scenes/game/ui/adapters/ResourcesAdapter.cpp
    scenes/game/ui/adapters/SelectionAdapter.cpp
    scenes/game/ui/adapters/StorageAdapter.cpp
    scenes/game/ui/adapters/TaskRowText.cpp
    scenes/game/ui/adapters/TimeAdapter.cpp
    scenes/game/ui/adapters/WornByChoice.cpp
    scenes/game/ui/adapters/WorkStallText.cpp
    # Game scene UI - models
    scenes/game/ui/models/ColonistListModel.cpp
    scenes/game/ui/models/GlobalTaskListModel.cpp
    scenes/game/ui/models/EntityInfoModel.cpp
    scenes/game/ui/models/ResourcesModel.cpp
    scenes/game/ui/models/OwnedElsewhereModel.cpp
    scenes/game/ui/models/ThoughtLogModel.cpp
    # Game scene UI - dialogs
    scenes/game/ui/dialogs/ColonistDetailsDialog.cpp
    scenes/game/ui/dialogs/ColonistDetailsModel.cpp
    scenes/game/ui/dialogs/ConditionsDialog.cpp
    scenes/game/ui/dialogs/ConditionsModel.cpp
    scenes/game/ui/dialogs/conditions/ConditionHoursMenu.cpp
    scenes/game/ui/dialogs/conditions/ConditionOutfitMenu.cpp
    scenes/game/ui/dialogs/conditions/ConditionPicker.cpp
    scenes/game/ui/dialogs/conditions/ConditionRow.cpp
    scenes/game/ui/dialogs/CraftingDialog.cpp
    scenes/game/ui/dialogs/CraftingDialogModel.cpp
    scenes/game/ui/dialogs/DialogSize.cpp
    scenes/game/ui/dialogs/EquippedModel.cpp
    scenes/game/ui/dialogs/OutfitsDialog.cpp
    scenes/game/ui/dialogs/OutfitsModel.cpp
    scenes/game/ui/dialogs/PauseMenuDialog.cpp
    scenes/game/ui/dialogs/RenameFieldDialog.cpp
    scenes/game/ui/dialogs/StorageConfigDialog.cpp
    scenes/game/ui/dialogs/StorageConfigDialogModel.cpp
    scenes/game/ui/dialogs/storage/GarmentPictures.cpp
    scenes/game/ui/dialogs/storage/StorageConfigurationTable.cpp
    scenes/game/ui/dialogs/storage/StorageContents.cpp
    scenes/game/ui/dialogs/storage/StorageContentsTable.cpp
    scenes/game/ui/dialogs/storage/StorageTableParts.cpp
    scenes/game/ui/dialogs/WorkPrioritiesDialog.cpp
    scenes/game/ui/dialogs/WorkPrioritiesModel.cpp
    scenes/game/ui/dialogs/work/HeldPlace.cpp
    scenes/game/ui/dialogs/work/WorkCell.cpp
    scenes/game/ui/dialogs/work/WorkEdgeFade.cpp
    scenes/game/ui/dialogs/work/WorkFilterMenu.cpp
    scenes/game/ui/dialogs/work/WorkHeader.cpp
    scenes/game/ui/dialogs/work/WorkLevelStrip.cpp
    scenes/game/ui/dialogs/work/WorkRowLabel.cpp
    scenes/game/ui/dialogs/work/WorkRowNumbers.cpp
    scenes/game/ui/dialogs/work/WorkSparkline.cpp
    scenes/game/ui/dialogs/tabs/BioTabView.cpp
    scenes/game/ui/dialogs/tabs/NeedsTabView.cpp
    scenes/game/ui/dialogs/tabs/SkillsTabView.cpp
    scenes/game/ui/dialogs/tabs/SocialTabView.cpp
    scenes/game/ui/dialogs/tabs/EquippedTabView.cpp
    scenes/game/ui/dialogs/tabs/InventoryTabView.cpp
    scenes/game/ui/dialogs/tabs/MemoryTabView.cpp
    scenes/game/ui/dialogs/tabs/TasksTabView.cpp
    scenes/game/ui/dialogs/tabs/LogTabView.cpp
    # Game scene UI - main container
    scenes/game/ui/GameUI.cpp
    # Game scene - world subsystems
    scenes/game/world/Arrival.cpp
    scenes/game/world/CountedNouns.cpp
    scenes/game/world/GameSimulation.cpp
    scenes/game/world/GameTicks.cpp
    scenes/game/world/HeldOrders.cpp
    scenes/game/world/MoveOrderGoal.cpp
    scenes/game/world/recording/OrderRecorder.cpp
    scenes/game/world/recording/PlayerState.cpp
    scenes/game/world/recording/RecordedGame.cpp
    scenes/game/world/WorldPointer.cpp
    scenes/game/world/mood/EpisodeMarkers.cpp
    scenes/game/world/orders/BadgeClusters.cpp
    scenes/game/world/orders/HuntSightings.cpp
    scenes/game/world/orders/MarkMarkers.cpp
    scenes/game/world/orders/MarkOrder.cpp
    scenes/game/world/orders/OrderTool.cpp
    scenes/game/world/placement/BlockedMarkers.cpp
    scenes/game/world/placement/GhostRenderer.cpp
    scenes/game/world/placement/PlacementMode.cpp
    scenes/game/world/placement/PlacementSystem.cpp
    scenes/game/world/selection/LiveSelection.cpp
    scenes/game/world/selection/SelectionSystem.cpp
    scenes/game/world/selection/WorldEntityResolve.cpp
    scenes/game/world/construction/AreaTarget.cpp
    scenes/game/world/construction/CommittedGeometryCache.cpp
    scenes/game/world/construction/DrawingFeedback.cpp
    scenes/game/world/construction/DrawingStatusHint.cpp
    scenes/game/world/construction/DrawingSystem.cpp
    scenes/game/world/construction/FieldGeometryCache.cpp
    scenes/game/world/construction/FieldRowHandle.cpp
    scenes/game/world/construction/FieldClearing.cpp
    scenes/game/world/construction/FieldTarget.cpp
    scenes/game/world/construction/FoundationSizing.cpp
    scenes/game/world/construction/FoundationTarget.cpp
    scenes/game/world/construction/KeyGuideVisibility.cpp
    scenes/game/world/construction/LockMarks.cpp
    scenes/game/world/construction/RowDirection.cpp
    scenes/game/world/rooms/RoomOverlay.cpp
    scenes/game/world/nav/NavOverlay.cpp
    scenes/game/world/vision/VisionOverlay.cpp
    scenes/game/world/terrain/TerrainPolygonOverlay.cpp
    scenes/game/ui/views/ConstructionConfigStrip.cpp
    scenes/game/ui/views/DrawingKeyGuide.cpp
    # Scenes
    scenes/shared/GlobeView.cpp
    scenes/shared/DecorativePlanet.cpp
    scenes/shared/LandingSiteSurvey.cpp
    scenes/shared/LoadFailureView.cpp
    scenes/shared/SalalUi.cpp
    scenes/splash/SplashScene.cpp
    scenes/menu/MainMenuScene.cpp
    scenes/scenario-select/ScenarioSelectScene.cpp
    scenes/party-select/PartySelectScene.cpp
    scenes/world-creator/WorldCreatorScene.cpp
    scenes/world-creator/WorldCreatorModel.cpp
    scenes/world-creator/ui/ParameterPanel.cpp
    scenes/world-creator/ui/WorldSurveyPanel.cpp
    scenes/landing/LandingSiteDetailsModel.cpp
    scenes/landing/LandingSiteDetailsPanel.cpp
    scenes/loading/GameConfig.cpp
    scenes/loading/GameLoadingScene.cpp
    scenes/loading/PlanetReader.cpp
    scenes/game/dev/CameraCommand.cpp
    scenes/game/dev/CameraStateJson.cpp
    scenes/game/dev/ChunkMemoryJson.cpp
    scenes/game/dev/ClothingCommand.cpp
    scenes/game/dev/ConstructionStateJson.cpp
    scenes/game/dev/DevCommandHandler.cpp
    scenes/game/dev/DevJson.cpp
    scenes/game/dev/DevParams.cpp
    scenes/game/dev/DevWorldRefusal.cpp
    scenes/game/dev/EpisodeJson.cpp
    scenes/game/dev/RoomStateJson.cpp
    scenes/game/dev/SightJson.cpp
    scenes/game/dev/SimulationJson.cpp
    scenes/game/dev/DrawingStateJson.cpp
    scenes/game/dev/GarmentMoves.cpp
    scenes/game/dev/GiveShortfall.cpp
    scenes/game/dev/GpuHold.cpp
    scenes/game/dev/GpuHoldCommand.cpp
    scenes/game/dev/GroundRefusal.cpp
    scenes/game/dev/UnmadeGround.cpp
    scenes/game/dev/ItemsStateJson.cpp
    scenes/game/dev/MovementJson.cpp
    scenes/game/dev/DevCoordinate.cpp
    scenes/game/dev/DoorCommand.cpp
    scenes/game/dev/TestBase.cpp
    scenes/game/dev/TillCommand.cpp
    scenes/game/dev/ViewConfigCommand.cpp
    scenes/game/dev/WallViewCommand.cpp
    scenes/game/dev/WorkPriorityCommand.cpp
    scenes/game/dev/WorkRowsJson.cpp
    scenes/game/GameScene.cpp
    scenes/settings/SettingsScene.cpp
)

target_include_directories(world-sim-game
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(world-sim-game PUBLIC cxx_std_20)

# /bigobj: GameScene.cpp outgrows the default section count in a Debug build.
if(MSVC)
    set_source_files_properties(scenes/game/GameScene.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
endif()

target_link_libraries(world-sim-game
    PUBLIC
        world-view
        sim
        world
        worldgen
        assets
        theme
        planet-view
        salal::app
        cedar::renderer
        salal::foundation
        OpenGL::GL
        GLEW::GLEW
)

add_executable(world-sim Main.cpp)
target_link_libraries(world-sim PRIVATE world-sim-game)
salal_windows_manifest(world-sim)
# UTF-8 as the process's code page, so an asset file's name in any language is a path the app can open.
if(MSVC)
    target_sources(world-sim PRIVATE ${CMAKE_SOURCE_DIR}/apps/asset-cli/asset-cli.manifest)
endif()

# The game's own passes' shaders (cedar's base shader is compiled in) are staged into
# ${CMAKE_BINARY_DIR}/shaders by world-view-shaders and planet-view-shaders. findResource
# reads the exe directory first, so mirror them beside the exe on every build; a
# POST_BUILD step only runs on relink and goes stale on shader edits.
# The mirror snapshots the whole staging directory, so it has to wait for every target that
# writes into it: a staging copy running concurrently fails on Windows file locks.
add_custom_target(world-sim-shaders ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_BINARY_DIR}/shaders
        $<TARGET_FILE_DIR:world-sim>/shaders
    COMMENT "Mirroring shaders beside world-sim"
    VERBATIM
)
add_dependencies(world-sim-shaders world-view-shaders planet-view-shaders)

# Make world-sim depend on the shader mirror so it is in place before running. Assets and fonts
# are staged by the root CMakeLists (stage_assets, stage_fonts).
add_dependencies(world-sim world-sim-shaders)

# world-sim's own code, which no library's test target reaches, and its scenes laid out headless
if(BUILD_TESTING)
    # Whole games with no window, for the tests, the benches, and world-sim-replay
    add_library(world-sim-headless STATIC
        headless/HeadlessGame.cpp
        headless/MadeUpWork.cpp
        scenes/game/world/recording/OrderReplay.cpp
    )
    target_link_libraries(world-sim-headless PUBLIC world-sim-game test-support)

    add_executable(world-sim-replay headless/Replay.cpp)
    target_link_libraries(world-sim-replay PRIVATE world-sim-headless)

    find_package(benchmark CONFIG REQUIRED)
    add_executable(world-sim-benchmarks headless/WholeGame.bench.cpp)
    target_link_libraries(world-sim-benchmarks PRIVATE world-sim-headless benchmark::benchmark benchmark::benchmark_main)
    if(NOT MSVC)
        target_compile_options(world-sim-benchmarks PRIVATE -O3)
    endif()
    # As world-sim-tests: away from the files staged for the game.
    set_target_properties(world-sim-replay world-sim-benchmarks PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/headless)

    find_package(GTest CONFIG REQUIRED)
    add_executable(world-sim-tests
        GameWorldState.test.cpp
        PlanetGrid.test.cpp
        UserSettings.test.cpp
        WorldGround.test.cpp
        WorldSaver.test.cpp
        headless/FarAnimals.test.cpp
        headless/HeadlessGame.test.cpp
        headless/HoleInTheGround.test.cpp
        scenes/game/dev/CameraCommand.test.cpp
        scenes/game/dev/CameraStateJson.test.cpp
        scenes/game/dev/ChunkMemoryJson.test.cpp
        scenes/game/dev/ClothingCommand.test.cpp
        scenes/game/dev/ConstructionStateJson.test.cpp
        scenes/game/dev/DevJson.test.cpp
        scenes/game/dev/DevParams.test.cpp
        scenes/game/dev/DevWorldRefusal.test.cpp
        scenes/game/dev/DrawingStateJson.test.cpp
        scenes/game/dev/EpisodeJson.test.cpp
        scenes/game/dev/GarmentMoves.test.cpp
        scenes/game/dev/GiveShortfall.test.cpp
        scenes/game/dev/ItemsStateJson.test.cpp
        scenes/game/dev/MovementJson.test.cpp
        scenes/game/dev/GpuHoldCommand.test.cpp
        scenes/game/dev/GroundRefusal.test.cpp
        scenes/game/dev/DevCoordinate.test.cpp
        scenes/game/dev/RoomStateJson.test.cpp
        scenes/game/dev/SightJson.test.cpp
        scenes/game/dev/SimulationJson.test.cpp
        scenes/game/dev/TestBase.test.cpp
        scenes/game/dev/TillCommand.test.cpp
        scenes/game/dev/UnmadeGround.test.cpp
        scenes/game/dev/ViewConfigCommand.test.cpp
        scenes/game/dev/WallViewCommand.test.cpp
        scenes/game/dev/WorkPriorityCommand.test.cpp
        scenes/game/dev/WorkRowsJson.test.cpp
        scenes/game/GameSceneEntry.test.cpp
        scenes/game/world/Arrival.test.cpp
        scenes/game/world/EscapeKey.test.cpp
        scenes/game/world/GameTicks.test.cpp
        scenes/game/world/HeldOrders.test.cpp
        scenes/game/world/MoveOrderGoal.test.cpp
        scenes/game/world/WorldPointer.test.cpp
        scenes/game/world/construction/AreaTarget.test.cpp
        scenes/game/world/construction/CommittedGeometryCache.test.cpp
        scenes/game/world/construction/DrawingByHand.test.cpp
        scenes/game/world/construction/DrawingFeedback.test.cpp
        scenes/game/world/construction/DrawingSeams.test.cpp
        scenes/game/world/construction/DrawingSystem.test.cpp
        scenes/game/world/construction/FieldRowHandle.test.cpp
        scenes/game/world/construction/FieldTarget.test.cpp
        scenes/game/world/construction/LockMarks.test.cpp
        scenes/game/world/construction/RowDirection.test.cpp
        scenes/game/world/mood/EpisodeMarkers.test.cpp
        scenes/game/world/orders/BadgeClusters.test.cpp
        scenes/game/world/orders/HuntSightings.test.cpp
        scenes/game/world/orders/MarkMarkers.test.cpp
        scenes/game/world/orders/MarkOrder.test.cpp
        scenes/game/world/orders/OrderTool.test.cpp
        scenes/game/world/placement/GhostRenderer.test.cpp
        scenes/game/world/placement/PendingSpawns.test.cpp
        scenes/game/world/placement/PlacementSystem.test.cpp
        scenes/game/world/recording/PlayerState.test.cpp
        scenes/game/world/selection/LiveSelection.test.cpp
        scenes/game/world/selection/SelectionSystem.test.cpp
        scenes/game/ui/RelativePlaceText.test.cpp
        scenes/game/ui/adapters/FieldCropRows.test.cpp
        scenes/game/ui/adapters/GlobalTaskAdapter.test.cpp
        scenes/game/ui/clothing/ClothingTypes.test.cpp
        scenes/game/ui/adapters/ResourcesAdapter.test.cpp
        scenes/game/ui/adapters/SelectionAdapter.test.cpp
        scenes/game/ui/adapters/TaskRowText.test.cpp
        scenes/game/ui/adapters/TimeAdapter.test.cpp
        scenes/game/ui/adapters/WornByChoice.test.cpp
        scenes/game/ui/dialogs/ColonistDetailsModel.test.cpp
        scenes/game/ui/dialogs/ConditionsModel.test.cpp
        scenes/game/ui/dialogs/CraftingDialogModel.test.cpp
        scenes/game/ui/dialogs/EquippedModel.test.cpp
        scenes/game/ui/dialogs/OutfitsModel.test.cpp
        scenes/game/ui/dialogs/StorageConfigDialogModel.test.cpp
        scenes/game/ui/dialogs/WorkPrioritiesModel.test.cpp
        scenes/game/ui/models/EntityInfoModel.test.cpp
        scenes/game/ui/models/OwnedElsewhereModel.test.cpp
        scenes/game/ui/models/ThoughtLogModel.test.cpp
        scenes/game/ui/views/DrawingKeyGuide.test.cpp
        scenes/loading/GameConfig.test.cpp
        scenes/loading/PlanetReader.test.cpp
        scenes/SceneLayout.test.cpp
        scenes/shared/LandingSiteSurvey.test.cpp
        )
    # Not beside world-sim: the tests must not find the files staged for the game (the quickstart
    # planet the menu's backdrop loads, the assets, the fonts), only what they ask for by path.
    set_target_properties(world-sim-tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/tests)
    target_link_libraries(world-sim-tests
        PRIVATE
            world-sim-headless
            assets-test-support
            geometry-test-support
            test-support
            nlohmann_json::nlohmann_json
            GTest::gtest
            GTest::gtest_main
    )
    add_dependencies(world-sim-tests font-atlas)
    if(MSVC)
        # /bigobj: DrawingSystem.test.cpp's fixtures and tests outgrow the default section count.
        target_compile_options(world-sim-tests PRIVATE /Od /bigobj)
    else()
        target_compile_options(world-sim-tests PRIVATE -O0 -g)
    endif()
    # The asset library the layout tests load reads all of assets, not just its config.
    worldsim_add_test(world-sim-tests world-sim-tests)
    worldsim_test_data(world-sim-tests assets fonts)
    # TIMEOUT: 486 and 541 s on Windows CI (2026-12-25, Debug, ctest -j4). The slower doubled is 1082 s, and
    # 2800 s is over 2.5x that. Keep it so.
    set_tests_properties(world-sim-tests PROPERTIES TIMEOUT 2800)
endif()
