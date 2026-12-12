add_library(kobalt_assets STATIC
    assets.cpp
    bundled_fonts.cpp
    font_catalog.cpp)
set_target_properties(kobalt_assets PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_assets
    PUBLIC ${qt_gui}
    PRIVATE kobalt_storage kobalt_support "${prefix}/lib/libfreetype.a")
target_include_directories(kobalt_assets SYSTEM PRIVATE "${prefix}/include/freetype2")
if(NOT ANDROID)
    target_sources(kobalt_assets PRIVATE system_fonts.cpp)
    target_link_libraries(kobalt_assets PRIVATE ${kobalt_zlib})
endif()
