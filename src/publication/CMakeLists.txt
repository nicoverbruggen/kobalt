include(epub_raster.cmake)

add_library(kobalt_publication STATIC
    book_cover.cpp
    book_provider.cpp
    fiction_book.cpp
    fiction_chapters.cpp
    image_policy.cpp
    local_resources.cpp
    native_resources.cpp
    page_estimate.cpp
    publication.cpp
    resource_cache.cpp
    resource_server.cpp
    whole_book_memory.cpp
    xhtml_scan.cpp
    zip_resource.cpp
    zip_resource_file.cpp)
set_target_properties(kobalt_publication PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_publication
    PUBLIC ${qt_gui} ${qt}::Network kobalt_model kobalt_platform kobalt_support
    PRIVATE kobalt_epub_raster "${prefix}/lib/libwebpdecoder.a" ${kobalt_freetype_libraries} ${kobalt_zlib})
target_include_directories(kobalt_publication SYSTEM PRIVATE "${prefix}/include" "${prefix}/include/freetype2")
