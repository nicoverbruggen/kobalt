# Use the reader's inspection code without linking the adapter that consumes the table.
add_executable(kobalt-font-generator generate.cpp "${KOBALT_ROOT}/src/assets/font_catalog.cpp"
    "${KOBALT_ROOT}/src/engine/blaze/adapter/font_weight.cpp")
set_target_properties(kobalt-font-generator PROPERTIES AUTOMOC OFF)
add_dependencies(kobalt-font-generator kobalt-local-engine)
target_include_directories(kobalt-font-generator PRIVATE "${KOBALT_ROOT}/src")
target_include_directories(kobalt-font-generator SYSTEM PRIVATE
    "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
    "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2"
    "${prefix}/include/fribidi" "${KOBALT_TEST_PNG_INCLUDE}")
target_link_libraries(kobalt-font-generator PRIVATE Qt6::Gui kobalt-blaze)

set(table "${CMAKE_BINARY_DIR}/bundled_font_data.inc")
add_custom_command(OUTPUT "${table}"
    COMMAND kobalt-font-generator "${table}" ${KOBALT_FONT_ARGUMENTS}
    DEPENDS kobalt-font-generator ${KOBALT_ASSET_INPUTS}
    VERBATIM)
add_custom_target(kobalt-font-metadata DEPENDS "${table}")
