# Included by each device after it selects its host adapter sources.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network Sensors Sql)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
if(CMAKE_CROSSCOMPILING)
    # The prepared Qt SDK provides libpng as a bundled archive.
    get_filename_component(qt "${Qt6_DIR}/../../.." ABSOLUTE)
    set(PNG_LIBRARY "${qt}/lib/libQt6BundledLibpng.a")
    set(PNG_PNG_INCLUDE_DIR "${qt}/include/QtPng")
endif()
include("${KOBALT_ROOT}/cmake/build-config.cmake")
kobalt_build_config("${KOBALT_ROOT}" "" OFF)
set(source "${KOBALT_ROOT}/src")
include("${KOBALT_ROOT}/cmake/dependencies.cmake")
add_subdirectory("${KOBALT_ROOT}/assets" "${CMAKE_CURRENT_BINARY_DIR}/assets")
if(NOT CMAKE_CROSSCOMPILING)
    kobalt_add_native_engine()
endif()
include("${KOBALT_ROOT}/cmake/shared-inputs.cmake")
set(KOBALT_COMMIT "" CACHE STRING "Source commit supplied by the container launcher")
option(KOBALT_COMMIT_MODIFIED "Source has uncommitted changes" OFF)
if(NOT KOBALT_COMMIT)
    include("${KOBALT_ROOT}/cmake/source-info.cmake")
    kobalt_source_info("${KOBALT_ROOT}")
    if(NOT DEFINED KOBALT_BUILD_NUMBER)
        kobalt_build_number("${KOBALT_ROOT}" KOBALT_BUILD_NUMBER)
    endif()
endif()
configure_file("${source}/support/build_info.h.in" build_info.h @ONLY)
kobalt_add_core_modules(Qt6)
set_property(SOURCE "${host_dir}/main.cpp" APPEND PROPERTY
    COMPILE_DEFINITIONS KOBALT_VERSION="${KOBALT_VERSION}")

file(GLOB_RECURSE shared CONFIGURE_DEPENDS "${source}/*.cpp" "${source}/*.h")
list(FILTER shared EXCLUDE REGEX "/src/hosts/")
list(FILTER shared EXCLUDE REGEX "${kobalt_module_sources}")
list(TRANSFORM adapters PREPEND "${host_dir}/")
list(TRANSFORM shell_sources PREPEND "${source}/hosts/shared/")
list(APPEND adapters ${shell_sources} "${source}/hosts/shared/reader_lifecycle_controller.cpp" "${source}/hosts/shared/reader_lifecycle_controller.h")
qt_add_executable(${reader_target} ${kobalt_widget_objects} ${shared} ${adapters})
option(KOBALT_DEVICE_EVAL "Run the packaged device scenarios on startup" OFF)
if(KOBALT_DEVICE_EVAL)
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
endif()
set_target_properties(${reader_target} PROPERTIES OUTPUT_NAME kobalt RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_include_directories(${reader_target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(${reader_target} SYSTEM PRIVATE "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
    "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2" "${prefix}/include/fribidi"
    "${KOBALT_TEST_PNG_INCLUDE}")
target_compile_options(${reader_target} PRIVATE -Wall -Wextra "-iquote${KOBALT_ROOT}" "-iquote${source}")
target_compile_definitions(${reader_target} PRIVATE ${kobalt_shared_definitions})
foreach(module IN LISTS kobalt_compiled_modules)
    target_compile_options(${module} PRIVATE -Wall -Wextra)
endforeach()
target_compile_definitions(kobalt_support PRIVATE ${kobalt_shared_definitions})
if(APPLE)
    set(engine "${CRENGINE_BUILD}/libcrengine.a")
    target_compile_definitions(${reader_target} PRIVATE fdatasync=fsync)
    target_compile_definitions(kobalt_support PRIVATE fdatasync=fsync)
    target_link_options(${reader_target} PRIVATE "LINKER:-force_load,${prefix}/lib/libfreetype.a")
else()
    kobalt_prepare_reader_engine(${reader_platform}-engine engine)
    add_dependencies(${reader_platform}-engine kobalt-local-engine)
    add_dependencies(${reader_target} ${reader_platform}-engine)
    target_link_options(${reader_target} PRIVATE -Wl,--no-undefined -Wl,--exclude-libs,ALL
        "LINKER:--whole-archive,${prefix}/lib/libfreetype.a,--no-whole-archive")
endif()
add_dependencies(${reader_target} kobalt-local-engine)
target_link_libraries(${reader_target} PRIVATE ${kobalt_modules}
    Qt6::Widgets Qt6::Network Qt6::Sensors Qt6::Sql "${engine}" ${kobalt_engine_archives} ZLIB::ZLIB)
if(UNIX AND NOT APPLE)
    target_link_libraries(${reader_target} PRIVATE dl pthread)
    set_target_properties(${reader_target} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
endif()
qt_add_resources(${reader_target} notices PREFIX "/kobalt" BASE "${kobalt_notice_base}" FILES ${kobalt_notice_resources})
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/bin/assets/manifest.json"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${KOBALT_ASSETS}" "${CMAKE_BINARY_DIR}/bin/assets"
    DEPENDS ${KOBALT_ASSET_INPUTS} VERBATIM)
add_custom_target(${reader_platform}-assets DEPENDS "${CMAKE_BINARY_DIR}/bin/assets/manifest.json")
add_dependencies(${reader_target} ${reader_platform}-assets)
