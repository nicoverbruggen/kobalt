file(GLOB_RECURSE controls CONFIGURE_DEPENDS "*.cpp")
add_library(kobalt_ui OBJECT ${controls})
set_target_properties(kobalt_ui PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_ui
    PUBLIC ${qt}::Widgets kobalt_model kobalt_platform kobalt_render kobalt_support
    PRIVATE kobalt_assets "${prefix}/lib/libharfbuzz.a" ${kobalt_freetype_libraries} ${kobalt_zlib} "${prefix}/lib/libfribidi.a")
target_include_directories(kobalt_ui SYSTEM PRIVATE
    "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2" "${prefix}/include/fribidi")
