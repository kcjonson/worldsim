# cmake -DGLSLANG=<glslangValidator> -DSHADERS=<dir> -DDIR=<dir> -P check-shaders.cmake
#
# Every program in <SHADERS>, a <name>.vert and <name>.frag side by side there, compiled and
# linked by glslangValidator the way the game loads it: each #include resolved first, as cedar's
# ShaderPreprocessor does at run time (from the folder of the file that includes it). The
# assembled stages are written to <DIR>. An error or a warning fails the build, and so does a stage
# in a subfolder, which the callers would stage with the rest of the tree but nothing here compiles.

# A script has no policies of its own: without this, CMake before 4 reads while(TRUE) as a variable
cmake_minimum_required(VERSION 3.25)

foreach(required GLSLANG SHADERS DIR)
    if(NOT ${required})
        message(FATAL_ERROR "check-shaders: ${required} is not set")
    endif()
endforeach()

if(NOT EXISTS "${GLSLANG}")
    message(FATAL_ERROR
        "check-shaders: glslangValidator is not at ${GLSLANG} any more (vcpkg_installed was cleared?). "
        "Reconfigure, or set CEDAR_GLSLANG_VALIDATOR.")
endif()

# cedar refuses a file a stage has already included, the stage's own file too (its preprocessor
# never takes a name out of the set it checks for a circular include), so this does as well
function(assemble file out)
    get_filename_component(real "${file}" REALPATH)
    get_property(included GLOBAL PROPERTY stageFiles)
    list(FIND included "${real}" seen)
    if(NOT seen EQUAL -1)
        message(FATAL_ERROR
            "check-shaders: ${real} is included a second time in one stage, which cedar refuses "
            "as a circular include")
    endif()
    set_property(GLOBAL APPEND PROPERTY stageFiles "${real}")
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

file(GLOB_RECURSE stages RELATIVE "${SHADERS}" "${SHADERS}/*.vert" "${SHADERS}/*.frag")
set(deeper ${stages})
list(FILTER deeper INCLUDE REGEX "/")
if(deeper)
    list(JOIN deeper ", " deeper)
    message(FATAL_ERROR
        "check-shaders: ${deeper} would be staged unchecked. Only the programs directly in ${SHADERS} are "
        "checked; move it there.")
endif()
set(programs ${stages})
list(TRANSFORM programs REPLACE "\\.(vert|frag)$" "")
list(REMOVE_DUPLICATES programs)
if(NOT programs)
    message(FATAL_ERROR "check-shaders: no .vert or .frag in ${SHADERS}")
endif()

foreach(program IN LISTS programs)
    foreach(stage vert frag)
        if(NOT "${program}.${stage}" IN_LIST stages)
            message(FATAL_ERROR "check-shaders: ${SHADERS} has no ${program}.${stage} to link with ${program}'s other stage")
        endif()
        set_property(GLOBAL PROPERTY stageFiles "")
        assemble("${SHADERS}/${program}.${stage}" assembled)
        file(WRITE "${DIR}/${program}.${stage}" "${assembled}")
    endforeach()

    execute_process(
        COMMAND "${GLSLANG}" -l "${DIR}/${program}.vert" "${DIR}/${program}.frag"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
    )
    # What glslang says, less the two file names it echoes
    string(REPLACE "\r" "" said "${output}")
    string(REPLACE "${DIR}/${program}.vert\n" "" said "${said}")
    string(REPLACE "${DIR}/${program}.frag\n" "" said "${said}")
    string(STRIP "${said}${errors}" said)
    if(NOT result EQUAL 0 OR NOT said STREQUAL "")
        message(FATAL_ERROR
            "check-shaders: glslangValidator rejects ${SHADERS}/${program}.vert and ${program}.frag (a warning counts). "
            "Its line numbers count in ${DIR}/${program}.vert and ${program}.frag, where each include's start and end "
            "are marked.\n${said}")
    endif()
endforeach()
