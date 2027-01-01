# Different device targets share one host generator and one Ninja directory.
cmake_minimum_required(VERSION 3.22)
if(NOT IS_ABSOLUTE "$ENV{KOBUILD_BUILD_ROOT}")
    message(FATAL_ERROR "Expected an absolute KOBUILD_BUILD_ROOT")
endif()
set(output "$ENV{KOBUILD_BUILD_ROOT}/font-metadata")
file(LOCK "${output}.lock" GUARD PROCESS)
if(SETUP OR NOT EXISTS "${output}/build.ninja")
    execute_process(COMMAND bash "$ENV{KOBUILD_HOME}/kobuild" prepare COMMAND_ERROR_IS_FATAL ANY)
else()
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${output}" --target kobalt-font-metadata
        COMMAND_ERROR_IS_FATAL ANY)
endif()
