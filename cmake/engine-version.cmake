# engine-version.cmake
# Writes the engine's identity into a header for the ground bake cache key (GroundTileCache.cpp): for each
# engine repo this build compiles against (salal, and cedar, which draws the bake), git describe --tags
# --always --dirty of its checkout, and when it's dirty, 12 hex digits of a SHA-1 of its uncommitted diff,
# so two different edits of a sibling checkout never share a key. The header is rewritten only when that
# text changes, so what includes it recompiles only then. A git that fails fails the build: there is no
# version to key on without it.
#
# Required variables (pass via cmake -D<name>=...):
#   GIT        git executable
#   REPOS      name=dir pairs, comma-separated: each repo's source dir (<name>_SOURCE_DIR: the FetchContent
#              clone, or FETCHCONTENT_SOURCE_DIR_<NAME>)
#   OUTPUT     the header to write

foreach(required GIT REPOS OUTPUT)
    if(NOT ${required})
        message(FATAL_ERROR "engine-version: ${required} is not set")
    endif()
endforeach()

get_filename_component(output_dir "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${output_dir}")

string(REPLACE "," ";" repos "${REPOS}")
set(identity "")
foreach(pair IN LISTS repos)
    string(FIND "${pair}" "=" split)
    string(SUBSTRING "${pair}" 0 ${split} name)
    math(EXPR dir_start "${split} + 1")
    string(SUBSTRING "${pair}" ${dir_start} -1 dir)

    execute_process(
        COMMAND "${GIT}" -C "${dir}" describe --tags --always --dirty
        RESULT_VARIABLE result
        OUTPUT_VARIABLE version
        ERROR_VARIABLE error
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_STRIP_TRAILING_WHITESPACE
    )
    if(NOT result EQUAL 0 OR version STREQUAL "")
        message(FATAL_ERROR
            "engine-version: git describe failed in ${dir} (${result}: ${error}). "
            "The ground bake cache key needs ${name}'s version; ${name} must be a git checkout.")
    endif()

    if(version MATCHES "-dirty$")
        # To a file, not a variable: a CMake string can't hold every byte a diff can.
        set(diff_file "${OUTPUT}.${name}.diff")
        execute_process(
            COMMAND "${GIT}" -C "${dir}" diff HEAD --binary --no-color --no-ext-diff --no-textconv
            RESULT_VARIABLE result
            OUTPUT_FILE "${diff_file}"
            ERROR_VARIABLE error
            ERROR_STRIP_TRAILING_WHITESPACE
        )
        if(NOT result EQUAL 0)
            file(REMOVE "${diff_file}")
            message(FATAL_ERROR
                "engine-version: git diff failed in ${dir} (${result}: ${error}). "
                "The ground bake cache key needs a hash of ${name}'s uncommitted changes.")
        endif()
        file(SHA1 "${diff_file}" diff_hash)
        file(REMOVE "${diff_file}")
        string(SUBSTRING "${diff_hash}" 0 12 diff_hash)
        string(APPEND version "-${diff_hash}")
    endif()

    if(NOT identity STREQUAL "")
        string(APPEND identity " ")
    endif()
    string(APPEND identity "${name}=${version}")
endforeach()

string(REPLACE "\\" "\\\\" escaped "${identity}")
string(REPLACE "\"" "\\\"" escaped "${escaped}")
set(content
"#pragma once

// Written by cmake/engine-version.cmake on every build: the engine checkouts this build compiles against.

namespace worldview {
	inline constexpr char kEngineVersion[] = \"${escaped}\";
}
")

set(existing "")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" existing)
endif()
if(NOT content STREQUAL existing)
    file(WRITE "${OUTPUT}" "${content}")
endif()
