add_library(kobalt_render STATIC
    page_content.cpp
    page_refresh_regions.cpp
    preview_paint.cpp
    preview_scale.cpp
    sleep_paint.cpp)
set_target_properties(kobalt_render PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_render PUBLIC kobalt_model kobalt_settings ${qt_gui})
