# Included by each standalone e-reader after it selects its host adapter sources.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network Sensors Sql)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
if(CMAKE_CROSSCOMPILING)
    # The prepared Qt SDK provides libpng as a bundled archive.
    get_filename_component(qt "${Qt6_DIR}/../../.." ABSOLUTE)
    set(PNG_LIBRARY "${qt}/lib/libQt6BundledLibpng.a")
    set(PNG_PNG_INCLUDE_DIR "${qt}/include/QtPng")
endif()
get_filename_component(KOBALT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
include("${KOBALT_ROOT}/platforms/build-config.cmake")
kobalt_build_config("${KOBALT_ROOT}" "" OFF)
set(source "${KOBALT_ROOT}/src")
include("${KOBALT_ROOT}/dependencies/cache.cmake")
kobalt_dependencies()
include("${KOBALT_ROOT}/dependencies/local-engine.cmake")
kobalt_local_engine()
add_subdirectory("${KOBALT_ROOT}/assets" "${CMAKE_CURRENT_BINARY_DIR}/assets")
file(READ "${KOBALT_ASSETS}/manifest.json" assets)
string(JSON KOBALT_VERSION GET "${assets}" version)
include("${KOBALT_ROOT}/platforms/shared-inputs.cmake")
set(KOBALT_COMMIT "" CACHE STRING "Source commit supplied by the container launcher")
option(KOBALT_COMMIT_MODIFIED "Source has uncommitted changes" OFF)
if(NOT KOBALT_COMMIT)
    execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY "${KOBALT_ROOT}"
        OUTPUT_VARIABLE KOBALT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND git status --porcelain WORKING_DIRECTORY "${KOBALT_ROOT}"
        OUTPUT_VARIABLE modified COMMAND_ERROR_IS_FATAL ANY)
    if(modified)
        set(KOBALT_COMMIT_MODIFIED ON)
    endif()
endif()
configure_file("${source}/support/build_info.h.in" build_info.h @ONLY)

file(GLOB_RECURSE shared CONFIGURE_DEPENDS "${source}/*.cpp" "${source}/*.h")
# The scenario player is built only into evaluation builds.
list(FILTER shared EXCLUDE REGEX "/src/scenario/")
list(FILTER shared EXCLUDE REGEX "/src/engine/blaze/")
file(GLOB_RECURSE engine_adapter CONFIGURE_DEPENDS "${source}/engine/blaze/adapter/*.cpp" "${source}/engine/blaze/adapter/*.h")
list(APPEND shared ${engine_adapter})
list(TRANSFORM adapters PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
qt_add_executable(${reader_target} ${shared} ${adapters} "${CMAKE_CURRENT_LIST_DIR}/device-loopback.cpp")
set_target_properties(${reader_target} PROPERTIES OUTPUT_NAME kobalt RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_include_directories(${reader_target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(${reader_target} SYSTEM PRIVATE "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
    "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2" "${prefix}/include/fribidi"
    "${KOBALT_TEST_PNG_INCLUDE}")
target_compile_options(${reader_target} PRIVATE -Wall -Wextra "-iquote${KOBALT_ROOT}" "-iquote${source}")
target_compile_definitions(${reader_target} PRIVATE ${kobalt_shared_definitions})
if(APPLE)
    set(engine "${CRENGINE_BUILD}/libcrengine.a")
    target_compile_definitions(${reader_target} PRIVATE fdatasync=fsync)
    target_link_options(${reader_target} PRIVATE "LINKER:-force_load,${prefix}/lib/libfreetype.a")
else()
    set(engine "${CMAKE_CURRENT_BINARY_DIR}/libcrengine-reader.a")
    add_custom_command(OUTPUT "${engine}"
        COMMAND "${CMAKE_OBJCOPY}" --redefine-sym FT_Load_Glyph=kobalt_font_load_glyph
            --redefine-sym FT_Render_Glyph=kobalt_font_render_glyph "${CRENGINE_BUILD}/libcrengine.a" "${engine}"
        DEPENDS "${CRENGINE_BUILD}/libcrengine.a" VERBATIM)
    add_custom_target(${reader_platform}-engine DEPENDS "${engine}")
    add_dependencies(${reader_platform}-engine kobalt-local-engine)
    add_dependencies(${reader_target} ${reader_platform}-engine)
    target_link_options(${reader_target} PRIVATE -Wl,--no-undefined -Wl,--exclude-libs,ALL
        "LINKER:--whole-archive,${prefix}/lib/libfreetype.a,--no-whole-archive")
endif()
add_dependencies(${reader_target} kobalt-local-engine)
target_link_libraries(${reader_target} PRIVATE Qt6::Widgets Qt6::Network Qt6::Sensors Qt6::Sql "${engine}"
    "${prefix}/lib/libharfbuzz.a" "${prefix}/lib/libxxhash.a" "${prefix}/lib/libutf8proc.a"
    "${prefix}/lib/libjpeg.a" "${prefix}/lib/liblunasvg.a" "${prefix}/lib/libfreetype.a"
    "${prefix}/lib/libbrotlidec.a" "${prefix}/lib/libbrotlicommon.a" "${prefix}/lib/libwebpdemux.a"
    "${prefix}/lib/libwebpdecoder.a" "${prefix}/lib/libfribidi.a" "${prefix}/lib/libunibreak.a"
    "${KOBALT_TEST_PNG}" ZLIB::ZLIB)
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
