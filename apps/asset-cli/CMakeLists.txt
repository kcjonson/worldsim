add_executable(asset-cli
    Main.cpp
)

target_include_directories(asset-cli
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(asset-cli PRIVATE cxx_std_20)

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
endif()
