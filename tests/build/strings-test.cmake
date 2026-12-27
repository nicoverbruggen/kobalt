# A launcher run owns this root so cancellation can remove only its scratch state.
if(NOT "$ENV{KOBALT_TEST_TMP_ROOT}" STREQUAL "")
    set(TEST_TMP_ROOT "$ENV{KOBALT_TEST_TMP_ROOT}")
endif()
cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/strings.cmake")
if(DEFINED INPUT)
    kobalt_generate_strings("${INPUT}" "${OUTPUT}" ${SOURCE_FILE})
    return()
endif()
if(NOT DEFINED TEST_TMP_ROOT)
    message(FATAL_ERROR "TEST_TMP_ROOT is required")
endif()
set(scratch "${TEST_TMP_ROOT}/strings-build")
file(MAKE_DIRECTORY "${scratch}")
file(WRITE "${scratch}/valid.strings" [=[/* Unsorted, with punctuation and UTF-8. */
"z.key" = "Quotes: \"yes\"; path: C:\\books\nnext\tcolumn\rreturn";
"a.key" = "Élan; 1.5× @key@ ${key}";
]=])
file(WRITE "${scratch}/used.cpp" [=[strings::get(
    "a.key"); strings::key("z.key");]=])
kobalt_generate_strings("${scratch}/valid.strings" "${scratch}/generated.inc" "${scratch}/used.cpp")
file(READ "${scratch}/generated.inc" actual)
set(expected [=[// Generated from assets/en.strings. Do not edit.
    {"a.key", "Élan; 1.5× @key@ ${key}"},
    {"z.key", "Quotes: \"yes\"; path: C:\\books\nnext\tcolumn\rreturn"},
]=])
if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "UI strings changed order, UTF-8 or escaping:\n${actual}")
endif()
foreach(invalid IN ITEMS duplicate escape syntax empty)
    if(invalid STREQUAL "duplicate")
        set(contents "\"a\" = \"one\";\n\"a\" = \"two\";\n")
    elseif(invalid STREQUAL "escape")
        set(contents [=["a" = "bad\q";]=])
    elseif(invalid STREQUAL "syntax")
        set(contents [=["a" = "no semicolon"]=])
    else()
        set(contents "/* empty */\n")
    endif()
    file(WRITE "${scratch}/${invalid}.strings" "${contents}")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DINPUT=${scratch}/${invalid}.strings"
        "-DOUTPUT=${scratch}/invalid.inc" -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(result EQUAL 0)
        message(FATAL_ERROR "Accepted ${invalid} UI strings")
    endif()
endforeach()
# Formatted calls can put the key on a new line. The incremental test below
# checks the single-line get() case.
file(WRITE "${scratch}/missing.cpp" "strings::key(\n\t\"missing.key\");\n")
execute_process(COMMAND "${CMAKE_COMMAND}" "-DINPUT=${scratch}/valid.strings"
    "-DOUTPUT=${scratch}/invalid.inc" "-DSOURCE_FILE=${scratch}/missing.cpp" -P "${CMAKE_CURRENT_LIST_FILE}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0 OR NOT error MATCHES "Missing UI string missing.key")
    message(FATAL_ERROR "Missing UI key did not fail generation: ${output}${error}")
endif()
# Use the production rule. An existing file edit must not configure the project again.
file(MAKE_DIRECTORY "${scratch}/src")
file(COPY "${scratch}/used.cpp" DESTINATION "${scratch}/src")
set(generator "${CMAKE_CURRENT_LIST_DIR}/../../cmake/strings.cmake")
string(CONFIGURE [=[
cmake_minimum_required(VERSION 3.22)
project(Strings NONE)
include("@generator@")
file(APPEND "${CMAKE_CURRENT_BINARY_DIR}/configured" "x")
kobalt_add_strings("${CMAKE_CURRENT_SOURCE_DIR}/valid.strings" "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/strings.inc")
]=] project_file @ONLY)
file(WRITE "${scratch}/CMakeLists.txt" "${project_file}")
file(REMOVE_RECURSE "${scratch}/build")
# Match the native presets. Ninja tracks edits within the same second.
execute_process(COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${scratch}" -B "${scratch}/build"
    COMMAND_ERROR_IS_FATAL ANY)
set(table "${scratch}/build/strings.inc")
if(NOT EXISTS "${table}")
    message(FATAL_ERROR "The syntax check needs the string table at configure time")
endif()
function(rebuild)
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${scratch}/build"
        COMMAND_ERROR_IS_FATAL ANY)
endfunction()
rebuild()
file(APPEND "${scratch}/valid.strings" "\"new.key\" = \"New copy\";\n")
rebuild()
file(READ "${table}" rebuilt)
if(NOT rebuilt MATCHES "new.key")
    message(FATAL_ERROR "Editing canonical strings did not regenerate the compiled table")
endif()
file(TIMESTAMP "${table}" before "%s.%f")
file(WRITE "${scratch}/src/used.cpp" [=[strings::get("unknown.key");]=])
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${scratch}/build"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0 OR NOT "${output}${error}" MATCHES "Missing UI string unknown.key")
    message(FATAL_ERROR "A source edit bypassed string validation: ${output}${error}")
endif()
file(WRITE "${scratch}/src/used.cpp" [=[strings::key("new.key");]=])
rebuild()
file(TIMESTAMP "${table}" after "%s.%f")
file(READ "${scratch}/build/configured" configured)
if(NOT before STREQUAL after OR NOT configured STREQUAL "x")
    message(FATAL_ERROR "An incremental edit rewrote unchanged strings or reran configuration")
endif()
file(REMOVE_RECURSE "${scratch}")
message(STATUS "UI strings generation and rebuild checks passed")
