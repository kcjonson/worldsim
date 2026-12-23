add_library(planet-view
    planet-view/PlanetMesh.cpp
    planet-view/PlanetColorizer.cpp
    planet-view/PlanetTileColor.cpp
    planet-view/OrbitCamera.cpp
    planet-view/PlanetRenderer.cpp
)

target_include_directories(planet-view
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(planet-view PUBLIC cxx_std_20)

target_link_libraries(planet-view
    PUBLIC
        salal::foundation
        cedar::renderer
        worldgen
        OpenGL::GL
        GLEW::GLEW
        glm::glm
)

# ── Shader deployment ──
# Copy planet-view shaders to the shared build shaders/ directory, as world-view
# does its ground pass, so both ui-sandbox and world-sim find them at runtime.
file(GLOB_RECURSE PLANET_VIEW_SHADER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*"
)

set(PLANET_VIEW_SHADERS_STAMP "${CMAKE_BINARY_DIR}/shaders/.planet_view_shaders_copied")

# Nothing is staged until glslangValidator accepts both programs, as world-view checks its ground
# pass. cedar_base_shader caches the same variable, but its first call can come after this.
find_program(CEDAR_GLSLANG_VALIDATOR glslangValidator REQUIRED)
set(PLANET_VIEW_CHECKED_DIR "${CMAKE_BINARY_DIR}/generated/planet-view/shaders")
set(PLANET_VIEW_SHADERS_CHECKED "${PLANET_VIEW_CHECKED_DIR}/checked")
add_custom_command(
    OUTPUT ${PLANET_VIEW_SHADERS_CHECKED}
    COMMAND ${CMAKE_COMMAND}
        -DGLSLANG=${CEDAR_GLSLANG_VALIDATOR}
        -DSHADERS=${CMAKE_CURRENT_SOURCE_DIR}/shaders
        -DDIR=${PLANET_VIEW_CHECKED_DIR}
        -P ${CMAKE_SOURCE_DIR}/cmake/check-shaders.cmake
    COMMAND ${CMAKE_COMMAND} -E touch ${PLANET_VIEW_SHADERS_CHECKED}
    DEPENDS ${PLANET_VIEW_SHADER_SOURCES} ${CMAKE_SOURCE_DIR}/cmake/check-shaders.cmake "${CEDAR_GLSLANG_VALIDATOR}"
    COMMENT "Checking the planet view's shaders"
    VERBATIM
)

add_custom_command(
    OUTPUT ${PLANET_VIEW_SHADERS_STAMP}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders
        ${CMAKE_BINARY_DIR}/shaders
    COMMAND ${CMAKE_COMMAND} -E touch ${PLANET_VIEW_SHADERS_STAMP}
    DEPENDS ${PLANET_VIEW_SHADER_SOURCES} ${PLANET_VIEW_SHADERS_CHECKED}
    COMMENT "Syncing planet-view shaders to build shaders directory"
    VERBATIM
)

add_custom_target(planet-view-shaders ALL DEPENDS ${PLANET_VIEW_SHADERS_STAMP})
add_dependencies(planet-view planet-view-shaders)

# ── Tests ──
if(BUILD_TESTING)
    file(GLOB_RECURSE PLANET_VIEW_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cpp"
    )

    file(GLOB_RECURSE PLANET_VIEW_BENCHMARK_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.bench.cpp"
    )

    if(PLANET_VIEW_TEST_SOURCES)
        find_package(GTest CONFIG REQUIRED)
        add_executable(planet-view-tests ${PLANET_VIEW_TEST_SOURCES})
        target_link_libraries(planet-view-tests
            PRIVATE
                planet-view
                GTest::gtest
                GTest::gtest_main
        )
        if(MSVC)
            target_compile_options(planet-view-tests PRIVATE /Od)
        else()
            target_compile_options(planet-view-tests PRIVATE -O0 -g)
        endif()
        worldsim_add_test(planet-view-tests planet-view-tests)
        # The PlanetColorizerBake tests run full PlanetGenerator pipelines whose
        # internal pool is hardware_concurrency - 1. Declare that footprint so
        # parallel ctest doesn't co-schedule other pool-spawning exes and starve
        # the generation (bit us on the 4-core CI runners).
        #
        # TIMEOUT is the only hang guard: the generations wait for their run to end
        # with no deadline of their own (worldgen's PlanetGenerator.test.h).
        # Calibration (2026-11, CI Debug, ctest -j4): 28-75 s across Linux and
        # Windows runners. 300 s is 4x the slowest; keep it at least 2x the
        # slow-runner worst case if tests add generations.
        set_tests_properties(planet-view-tests PROPERTIES PROCESSORS 3 TIMEOUT 300)
    endif()

    if(PLANET_VIEW_BENCHMARK_SOURCES)
        find_package(benchmark CONFIG REQUIRED)
        add_executable(planet-view-benchmarks ${PLANET_VIEW_BENCHMARK_SOURCES})
        target_link_libraries(planet-view-benchmarks
            PRIVATE
                planet-view
                benchmark::benchmark
                benchmark::benchmark_main
        )
        # MSVC: per-config defaults (/O2 in Release); forcing /O2 collides with
        # Debug's /RTC1 (D8016).
        if(NOT MSVC)
            target_compile_options(planet-view-benchmarks PRIVATE -O3)
        endif()
        worldsim_add_test(planet-view-benchmarks planet-view-benchmarks)
    endif()
endif()
