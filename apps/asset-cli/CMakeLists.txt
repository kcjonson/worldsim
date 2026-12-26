add_executable(asset-cli
    Main.cpp
)

target_include_directories(asset-cli
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(asset-cli PRIVATE cxx_std_20)

# Makes UTF-8 the process's code page, so a path with an accent, an argument included, is UTF-8 in every
# std::string, as it is on Linux, and can go into the JSON.
if(MSVC)
    target_sources(asset-cli PRIVATE asset-cli.manifest)
endif()

# assets pulls in renderer + foundation transitively; world-view holds the assembled
# base shader (BaseShader.h, base_shader::source()) this hands Primitives::init, on the
# hidden GLFW window it opens. nlohmann_json is for machine-readable output. No UI lib,
# no debug server.
target_link_libraries(asset-cli
    PRIVATE
        assets
        world-view
        cedar::renderer
        salal::foundation
        OpenGL::GL
        GLEW::GLEW
        glfw
        nlohmann_json::nlohmann_json
)

# assets/ is staged beside the exe by stage_assets(asset-cli) in the root CMakeLists.txt.

# validate's folder arguments, run on the exe itself: the folders given are the ones read, and one that isn't there fails.
if(BUILD_TESTING)
    worldsim_add_test(asset-cli-validate-folders asset-cli validate
        ${CMAKE_SOURCE_DIR}/assets/sandbox/items ${CMAKE_SOURCE_DIR}/assets/world/misc/TestPartsBox)
    set_tests_properties(asset-cli-validate-folders PROPERTIES
        PASS_REGULAR_EXPRESSION "read [^\n]*/assets/sandbox/items \\(1 definition\\).*read [^\n]*/TestPartsBox \\(1 definition\\).*\n0 error\\(s\\)")
    worldsim_test_data(asset-cli-validate-folders assets)

    worldsim_add_test(asset-cli-validate-missing-folder asset-cli validate ${CMAKE_SOURCE_DIR}/assets/no-such-folder)
    set_tests_properties(asset-cli-validate-missing-folder PROPERTIES PASS_REGULAR_EXPRESSION "error: no such folder: ")
    worldsim_test_data(asset-cli-validate-missing-folder assets)

    # A mod's folder is read on top of the game's definitions, so its garment may fit the game's Human, and one of the
    # game's own folders with the rest of the game's.
    worldsim_add_test(asset-cli-validate-mod asset-cli validate
        ${CMAKE_CURRENT_SOURCE_DIR}/test-data/mod-garment ${CMAKE_SOURCE_DIR}/assets/world/garments/Shirt)
    set_tests_properties(asset-cli-validate-mod PROPERTIES
        PASS_REGULAR_EXPRESSION "/mod-garment \\(1 definition\\)\r?\n[^\n]*/Shirt \\(1 definition\\)\r?\n0 error\\(s\\)")
    worldsim_test_data(asset-cli-validate-mod assets apps/asset-cli/test-data)

    # The mod's own mistake, a bone that Human doesn't have, is all that is reported.
    worldsim_add_test(asset-cli-validate-broken-mod asset-cli validate ${CMAKE_CURRENT_SOURCE_DIR}/test-data/broken-mod-garment)
    set_tests_properties(asset-cli-validate-broken-mod PROPERTIES
        PASS_REGULAR_EXPRESSION "GarmentOne garment: [^\n]*Human's skeleton has no such bone[^\n]*\n1 error\\(s\\), 0 warning")
    worldsim_test_data(asset-cli-validate-broken-mod assets apps/asset-cli/test-data)

    # Another copy of the game's assets, whose view config and one of whose defs are wrong: neither is reported for the
    # folder of the def that isn't, and both are for the whole of it, read as the library it is.
    worldsim_add_test(asset-cli-validate-others-faults asset-cli validate
        ${CMAKE_CURRENT_SOURCE_DIR}/test-data/faulty-library/world/StoneOne ${CMAKE_CURRENT_SOURCE_DIR}/test-data/faulty-library/world)
    set_tests_properties(asset-cli-validate-others-faults PROPERTIES
        PASS_REGULAR_EXPRESSION "/StoneOne \\(1 definition\\)\r?\nread [^\n]*/world \\(2 definitions\\)\r?\n\\[error\\] - view: .*StoneTwo svgPath: Referenced SVG does not exist[^\n]*\n2 error\\(s\\)")
    worldsim_test_data(asset-cli-validate-others-faults assets apps/asset-cli/test-data)

    # Plain validate runs each ground def's script, which the load doesn't, and names the file and the Lua reason.
    worldsim_add_test(asset-cli-validate-ground-script asset-cli validate ${CMAKE_CURRENT_SOURCE_DIR}/test-data/broken-ground)
    set_tests_properties(asset-cli-validate-ground-script PROPERTIES
        PASS_REGULAR_EXPRESSION "BrokenGround generator: variant 0: [^\n]*broken\\.lua:1: no stones left")
    worldsim_test_data(asset-cli-validate-ground-script assets apps/asset-cli/test-data)

    # A creature's def names a motion file in bytes that aren't UTF-8, which on Windows can't be a path: an error of that
    # name, and the folder's check goes on.
    worldsim_add_test(asset-cli-validate-bad-file-name asset-cli validate ${CMAKE_CURRENT_SOURCE_DIR}/test-data/bad-file-name)
    set_tests_properties(asset-cli-validate-bad-file-name PROPERTIES
        PASS_REGULAR_EXPRESSION "/bad-file-name \\(1 definition\\)"
        FAIL_REGULAR_EXPRESSION "stopped partway")
    worldsim_test_data(asset-cli-validate-bad-file-name assets apps/asset-cli/test-data)

    # The exit codes, which ctest ignores in a test with a PASS_REGULAR_EXPRESSION: a folder that isn't there, and an
    # error in one that is (it has no definitions).
    worldsim_add_test(asset-cli-validate-missing-folder-exit asset-cli validate ${CMAKE_SOURCE_DIR}/assets/no-such-folder)
    worldsim_add_test(asset-cli-validate-errors-exit asset-cli validate ${CMAKE_SOURCE_DIR}/assets/shared)
    set_tests_properties(asset-cli-validate-missing-folder-exit asset-cli-validate-errors-exit PROPERTIES WILL_FAIL TRUE)
    worldsim_test_data(asset-cli-validate-missing-folder-exit assets)
    worldsim_test_data(asset-cli-validate-errors-exit assets)
endif()
