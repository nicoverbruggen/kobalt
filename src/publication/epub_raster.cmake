# Blaze also needs these decoders when a caller links the engine alone.
add_library(kobalt_epub_raster STATIC "${CMAKE_CURRENT_LIST_DIR}/epub_raster.cpp")
set_target_properties(kobalt_epub_raster PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_include_directories(kobalt_epub_raster SYSTEM PRIVATE "${prefix}/include")
target_link_libraries(kobalt_epub_raster PRIVATE
    "${prefix}/lib/libavif.a" "${prefix}/lib/libaom.a"
    "${prefix}/lib/libjxl_dec.a" "${prefix}/lib/libjxl_cms.a" "${prefix}/lib/libhwy.a"
    "${prefix}/lib/libbrotlidec.a" "${prefix}/lib/libbrotlicommon.a")
