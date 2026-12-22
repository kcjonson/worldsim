# cmake -DGLSLANG=<glslangValidator> -DSHADERS=<dir> -DDIR=<dir> -P check-tile-shader.cmake
#
# The ground pass's program, <SHADERS>/tile.vert and tile.frag, compiled and linked by
# glslangValidator the way the game loads it: each #include resolved first, as cedar's
# ShaderPreprocessor does at run time (from the folder of the file that includes it). The
# assembled stages are written to <DIR>. An error or a warning fails the build.

foreach(required GLSLANG SHADERS DIR)
    if(NOT ${required})
        message(FATAL_ERROR "check-tile-shader: ${required} is not set")
    endif()
endforeach()

if(NOT EXISTS "${GLSLANG}")
    message(FATAL_ERROR
        "check-tile-shader: glslangValidator is not at ${GLSLANG} any more (vcpkg_installed was cleared?). "
        "Reconfigure, or set CEDAR_GLSLANG_VALIDATOR.")
endif()

function(assemble file out)
    file(READ "${file}" source)
    get_filename_component(folder "${file}" DIRECTORY)
    set(assembled "")
    while(TRUE)
        # cedar's ShaderPreprocessor::parseIncludeLine takes only whitespace after the name; any other
        # line stays as it is, and fails to compile here as it would in the game
        string(REGEX MATCH "(^|\n)[ \t]*#[ \t]*include[ \t]*[\"<]([^\">\n]+)[\">][ \t\r]*(\n|$)" line "${source}")
        if(line STREQUAL "")
            break()
        endif()
        set(name "${CMAKE_MATCH_2}")
        string(FIND "${source}" "${line}" at)
        string(LENGTH "${line}" length)
        math(EXPR after "${at} + ${length}")
        string(SUBSTRING "${source}" 0 ${at} before)
        string(SUBSTRING "${source}" ${after} -1 source)
        assemble("${folder}/${name}" included)
        string(APPEND assembled "${before}\n// BEGIN INCLUDE: ${name}\n${included}// END INCLUDE: ${name}\n")
    endwhile()
    set(${out} "${assembled}${source}" PARENT_SCOPE)
endfunction()

foreach(stage vert frag)
    assemble("${SHADERS}/tile.${stage}" assembled)
    file(WRITE "${DIR}/tile.${stage}" "${assembled}")
endforeach()

execute_process(
    COMMAND "${GLSLANG}" -l "${DIR}/tile.vert" "${DIR}/tile.frag"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
)
# What glslang says, less the two file names it echoes
string(REPLACE "\r" "" said "${output}")
string(REPLACE "${DIR}/tile.vert\n" "" said "${said}")
string(REPLACE "${DIR}/tile.frag\n" "" said "${said}")
string(STRIP "${said}${errors}" said)
if(NOT result EQUAL 0 OR NOT said STREQUAL "")
    message(FATAL_ERROR
        "check-tile-shader: glslangValidator rejects the ground pass shader (a warning counts). Its line numbers "
        "count in ${DIR}/tile.vert and tile.frag, where each include's start and end are marked.\n${said}")
endif()
