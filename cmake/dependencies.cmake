# Include after the product selects its SDK. Both setup functions export
# paths to the caller, including the Android runtime and generated headers.
include("${KOBALT_ROOT}/dependencies/cache.cmake")
kobalt_dependencies()
include("${KOBALT_ROOT}/dependencies/local-engine.cmake")
kobalt_local_engine()

# Some consumers link a single module without the reader engine. They need
# FreeType's PNG and Brotli decoders in the same link order as the reader.
set(kobalt_freetype_libraries
    "${prefix}/lib/libfreetype.a" "${prefix}/lib/libbrotlidec.a"
    "${prefix}/lib/libbrotlicommon.a" "${KOBALT_TEST_PNG}")

# Keep static archives in link order between the engine and the system libraries.
set(kobalt_engine_archives
    kobalt_epub_raster
    "${prefix}/lib/libharfbuzz.a" "${prefix}/lib/libxxhash.a" "${prefix}/lib/libutf8proc.a"
    "${prefix}/lib/libjpeg.a" "${prefix}/lib/liblunasvg.a" ${kobalt_freetype_libraries}
    "${prefix}/lib/libwebpdemux.a" "${prefix}/lib/libwebpdecoder.a"
    "${prefix}/lib/libfribidi.a" "${prefix}/lib/libunibreak.a"
    "${prefix}/lib/libmd4c-html.a" "${prefix}/lib/libmd4c.a")

function(kobalt_add_native_engine)
    # GNU ld needs the raster decoder after the engine, even when publication
    # also links it. Give CMake the archive's dependency, not just its path.
    add_library(kobalt-blaze STATIC IMPORTED)
    set_target_properties(kobalt-blaze PROPERTIES IMPORTED_LOCATION "${CRENGINE_BUILD}/libcrengine.a")
    target_link_libraries(kobalt-blaze INTERFACE ${kobalt_engine_archives} z)
    # The engine and Qt must keep separate FreeType glyph implementations.
    if(APPLE)
        target_link_options(kobalt-blaze INTERFACE "LINKER:-force_load,${KOBALT_TEST_DEPENDENCIES}/lib/libfreetype.a")
    else()
        # Keep private static dependencies out of the executable dynamic symbol table,
        # so Qt and its plugins resolve their own font and image library symbols.
        target_link_options(kobalt-blaze INTERFACE "LINKER:--exclude-libs,ALL")
    endif()
    add_subdirectory(tools/fonts)
endfunction()

# Redirect only the engine's FreeType calls. Qt keeps its own glyph functions.
function(kobalt_prepare_reader_engine target output)
    set(archive "${CMAKE_CURRENT_BINARY_DIR}/libcrengine-reader.a")
    add_custom_command(OUTPUT "${archive}"
        COMMAND "${CMAKE_OBJCOPY}" --redefine-sym FT_Load_Glyph=kobalt_font_load_glyph
            --redefine-sym FT_Render_Glyph=kobalt_font_render_glyph "${CRENGINE_BUILD}/libcrengine.a" "${archive}"
        DEPENDS "${CRENGINE_BUILD}/libcrengine.a" VERBATIM)
    add_custom_target(${target} DEPENDS "${archive}")
    set(${output} "${archive}" PARENT_SCOPE)
endfunction()

# Each target needs its own PCH because the compile definitions differ.
function(kobalt_precompile_widgets target)
    target_precompile_headers(${target} PRIVATE <QWidget> <QLabel> <QPainter> <QJsonObject> ${ARGN})

    get_target_property(launcher ${target} CXX_COMPILER_LAUNCHER)
    if(APPLE OR CMAKE_DISABLE_PRECOMPILE_HEADERS OR NOT launcher MATCHES "^([^;]*/)?ccache$")
        return()
    endif()

    # ccache requires both exceptions for PCH. Reject time macros and use
    # the source and compiler dependencies instead of preprocessed output.
    set_property(TARGET ${target} APPEND PROPERTY CXX_COMPILER_LAUNCHER
        sloppiness=pch_defines,time_macros depend_mode=true)
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:-Werror=date-time>"
        "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fpch-deps>"
        "$<$<COMPILE_LANG_AND_ID:CXX,Clang>:SHELL:-Xclang -fno-pch-timestamp>")
endfunction()

function(kobalt_add_core_modules qt)
    set(qt_core ${qt}::Core)
    set(qt_gui ${qt}::Gui)
    set(kobalt_zlib z)
    if(TARGET ZLIB::ZLIB)
        set(kobalt_zlib ZLIB::ZLIB)
    endif()
    set(kobalt_generated_dir "${CMAKE_CURRENT_BINARY_DIR}")
    add_subdirectory("${KOBALT_ROOT}/src/model" src/model)
    add_subdirectory("${KOBALT_ROOT}/src/support" src/support)
    add_subdirectory("${KOBALT_ROOT}/src/settings" src/settings)
    add_subdirectory("${KOBALT_ROOT}/src/render" src/render)
    add_subdirectory("${KOBALT_ROOT}/src/platform" src/platform)
    add_subdirectory("${KOBALT_ROOT}/src/publication" src/publication)
    add_subdirectory("${KOBALT_ROOT}/src/storage" src/storage)
    add_subdirectory("${KOBALT_ROOT}/src/sync" src/sync)
    add_subdirectory("${KOBALT_ROOT}/src/assets" src/assets)
    add_subdirectory("${KOBALT_ROOT}/src/library" src/library)
    add_subdirectory("${KOBALT_ROOT}/src/dictionaries" src/dictionaries)
    add_subdirectory("${KOBALT_ROOT}/src/engine" src/engine)
    add_subdirectory("${KOBALT_ROOT}/src/reading" src/reading)
    add_subdirectory("${KOBALT_ROOT}/src/ui" src/ui)
    add_subdirectory("${KOBALT_ROOT}/src/app" src/app)
    if(KOBALT_TARGET STREQUAL "desktop" OR KOBALT_TARGET STREQUAL "android")
        kobalt_precompile_widgets(kobalt_app)
        kobalt_precompile_widgets(kobalt_ui)
    endif()
    set(compiled kobalt_reading kobalt_engine kobalt_dictionaries kobalt_library kobalt_publication kobalt_platform
        kobalt_assets kobalt_sync kobalt_storage kobalt_render kobalt_settings kobalt_support)
    # The Kobo syntax check keeps the complete shared source list.
    set(kobalt_module_sources "/src/(app|ui|assets|dictionaries|engine|library|model|platform/qt|platform/posix|publication|reading|render|settings|storage|support|sync)/" PARENT_SCOPE)
    # Link these archives before the host's Qt libraries. Otherwise CMake
    # can move Network and Sql after their consumers and change load order.
    set(kobalt_modules ${compiled} kobalt_model PARENT_SCOPE)
    set(kobalt_compiled_modules ${compiled} kobalt_app kobalt_ui kobalt_epub_raster PARENT_SCOPE)
    # Include the same objects in the host and the Kobo test archive.
    set(kobalt_widget_objects $<TARGET_OBJECTS:kobalt_app> $<TARGET_OBJECTS:kobalt_ui> PARENT_SCOPE)
    # Device builds use quoted includes to avoid shadowing SDK headers.
    foreach(module IN ITEMS kobalt_model kobalt_support)
        if(KOBALT_TARGET STREQUAL "desktop")
            target_include_directories(${module} INTERFACE "${KOBALT_ROOT}/src")
        else()
            target_compile_options(${module} INTERFACE "-iquote${KOBALT_ROOT}/src")
        endif()
    endforeach()
endfunction()
