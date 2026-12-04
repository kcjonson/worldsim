# What every test and benchmark executable finds the checkout with (test-support/RepoRoot.h). It is
# below every library, so any of their test targets can link it.
if(BUILD_TESTING)
    add_library(test-support STATIC
        test-support/RepoRoot.cpp
    )
    target_include_directories(test-support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(test-support PUBLIC cxx_std_20)
    target_link_libraries(test-support PRIVATE salal::foundation)
endif()
