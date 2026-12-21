# The host links the private Blaze archive after the adapter. Device targets
# first redirect its FreeType calls to the adapter's glyph functions.
file(GLOB adapter CONFIGURE_DEPENDS "blaze/adapter/*.cpp")
add_library(kobalt_engine STATIC engine_worker.cpp ${adapter})
set_target_properties(kobalt_engine PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_engine
    PUBLIC kobalt_assets kobalt_model kobalt_platform kobalt_publication
    PRIVATE kobalt_render kobalt_settings kobalt_support ${kobalt_zlib})
target_compile_definitions(kobalt_engine PRIVATE KOBALT_RENDERING_POLICY="${rendering_policy}")
target_include_directories(kobalt_engine SYSTEM PRIVATE
    "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
    "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2"
    "${prefix}/include/fribidi" "${KOBALT_TEST_PNG_INCLUDE}")
if(TARGET kobalt-local-engine)
    add_dependencies(kobalt_engine kobalt-local-engine)
endif()
if(TARGET kobalt-font-metadata)
    add_dependencies(kobalt_engine kobalt-font-metadata)
else()
    # Device launchers prepare the table with the native Linux SDK.
    target_include_directories(kobalt_engine PRIVATE "${KOBALT_ROOT}/build/font-metadata")
endif()
