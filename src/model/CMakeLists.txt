add_library(kobalt_model INTERFACE
    appearance.h
    chapter.h
    header_footer_content.h
    logical_word_counter.h
    native_progress.h
    page_turn_animation.h
    reader_markup_range.h
    sleep_settings.h
    tap_layout.h)
set_target_properties(kobalt_model PROPERTIES AUTOMOC OFF)
target_link_libraries(kobalt_model INTERFACE ${qt_core})
