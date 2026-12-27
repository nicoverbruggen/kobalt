file(GLOB_RECURSE controls CONFIGURE_DEPENDS "*.cpp")
add_library(kobalt_ui OBJECT ${controls})
set_target_properties(kobalt_ui PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_ui
    PUBLIC ${qt}::Widgets kobalt_model kobalt_platform kobalt_render kobalt_support
    PRIVATE kobalt_assets "${prefix}/lib/libharfbuzz.a" ${kobalt_freetype_libraries} ${kobalt_zlib} "${prefix}/lib/libfribidi.a")
target_include_directories(kobalt_ui SYSTEM PRIVATE
    "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2" "${prefix}/include/fribidi")

# Compile icon artwork only for targets that build the UI.
set(icons "${KOBALT_ROOT}/assets/icons")
file(GLOB artwork CONFIGURE_DEPENDS "${icons}/*.svg" "${icons}/*/*.svg")
set(icon_table "${kobalt_generated_dir}/kobalt_icons.inc")
# A deletion or rename can change the set without leaving a newer SVG.
set(icon_list "${CMAKE_CURRENT_BINARY_DIR}/icon-files.txt")
file(CONFIGURE OUTPUT "${icon_list}" CONTENT "@artwork@" @ONLY)
add_custom_command(OUTPUT "${icon_table}"
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${icon_table}" -P "${KOBALT_ROOT}/cmake/icons.cmake"
    DEPENDS "${icon_list}" ${artwork} "${KOBALT_ROOT}/cmake/icons.cmake"
    VERBATIM)
target_sources(kobalt_ui PRIVATE "${icon_table}")
