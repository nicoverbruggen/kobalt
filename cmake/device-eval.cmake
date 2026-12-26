# Embedded player and fixtures shared by standalone evaluation builds.
function(kobalt_device_eval reader_target)
    if(NOT TARGET Qt6::GuiPrivate)
        find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
    endif()
    target_link_libraries(${reader_target} PRIVATE Qt6::GuiPrivate)
    target_compile_definitions(${reader_target} PRIVATE KOBALT_DEVICE_EVAL)
    target_sources(${reader_target} PRIVATE
        "${KOBALT_ROOT}/tools/scenario/player.cpp"
        "${KOBALT_ROOT}/tools/scenario/resources.cpp"
        "${KOBALT_ROOT}/tools/scenario/files.cpp"
        "${KOBALT_ROOT}/tools/scenario/sync_server.cpp"
        "${KOBALT_ROOT}/tools/scenario/device.cpp")
    qt_add_resources(${reader_target} benchmark PREFIX "/eval" BASE "${KOBALT_ROOT}" FILES
        "${KOBALT_ROOT}/tools/eval/scenarios.json"
        "${KOBALT_ROOT}/tests/fixtures/kobalt-benchmark.kepub.epub"
        "${KOBALT_ROOT}/tests/fixtures/perf-notes.epub"
        "${KOBALT_ROOT}/tests/fixtures/validation-dictionary/kobalt-validation.dict"
        "${KOBALT_ROOT}/tests/fixtures/validation-dictionary/kobalt-validation.idx"
        "${KOBALT_ROOT}/tests/fixtures/validation-dictionary/kobalt-validation.ifo")
endfunction()
