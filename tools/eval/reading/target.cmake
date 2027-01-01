# The same driver links to each exported revision's desktop window and reader.
# Keep the hook out of the cache so ordinary builds cannot pick it up later.
unset(CMAKE_PROJECT_Kobalt_INCLUDE CACHE)
function(add_evaluation_reader)
    add_executable(kobalt-evaluation-reader EXCLUDE_FROM_ALL
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/journey.cpp")
    target_link_libraries(kobalt-evaluation-reader PRIVATE kobalt-desktop kobalt-core Qt6::Test)
    target_compile_definitions(kobalt-evaluation-reader PRIVATE
        KOBALT_VERSION="${KOBALT_VERSION}" KOBALT_TEST_ASSETS="${KOBALT_ASSETS}"
        KOBALT_TEST_ZIP="${KOBALT_TEST_ZIP}")
endfunction()
cmake_language(DEFER CALL add_evaluation_reader)
