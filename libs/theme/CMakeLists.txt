# Worldsim's design system on sitka (the ui library salal hosts): worldsim's theme as Design Tokens and its icon set, both
# compiled in by sitka's build steps, worldsim's own components (Panel, Avatar), and the interface scale
# every app's App takes (theme/InterfaceScale.h, over salal's app). tokens/ and icons/
# are written by docs/ui-prototype/scripts/gen-cpp-theme.mjs and gen-icon-geometry.mjs; don't edit them
# by hand.
add_library(theme STATIC
    theme/Avatar.cpp
    theme/InterfaceScale.cpp
    theme/Panel.cpp
    theme/Theme.cpp
)

target_include_directories(theme
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
)

target_compile_features(theme PUBLIC cxx_std_20)

target_link_libraries(theme
    PUBLIC
        sitka::ui
        salal::app
)

sitka_tokens(theme tokens NAMESPACE theme HEADER theme/Tokens.h)
sitka_icons(theme icons NAMESPACE theme HEADER theme/Icons.h)

if(BUILD_TESTING)
    file(GLOB_RECURSE THEME_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    if(THEME_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(theme-tests ${THEME_TEST_SOURCES})
        target_link_libraries(theme-tests
            PRIVATE
                theme
                test-support
                GTest::gtest
                GTest::gtest_main
        )
        # FontAtlases.test.cpp starts the renderer on the null backend, which takes a base
        # shader; the hooks don't matter there, so it gets cedar's plain one.
        cedar_base_shader(theme-tests)
        worldsim_add_test(theme-tests theme-tests)
        worldsim_test_data(theme-tests fonts)
    endif()
endif()
