add_library(kobalt_settings STATIC
    features.h
    header_footer_layout.cpp
    header_footer_layout.h
    page_navigation.h
    page_refresh.h
    preferences.cpp
    preferences.h
    rendering_preference.h
    reading_timeout.h
    session_timeout.h
    text_presets.cpp
    text_presets.h
    typography.cpp
    typography.h
    web_search.h)
set_target_properties(kobalt_settings PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_settings PUBLIC ${qt_core} kobalt_model PRIVATE kobalt_support)
