add_library(kobalt_reading STATIC
    annotation_draft.cpp
    appearance_settings.cpp
    book_checkpoint.cpp
    book_opening_pipeline.cpp
    book_persistence.cpp
    bookmark_session.cpp
    clipping_ranges.cpp
    crosspoint.cpp
    document_navigator.cpp
    document_search_service.cpp
    engine_scheduler.cpp
    header_footer.cpp
    highlight_session.cpp
    markup_query_service.cpp
    opening_job.cpp
    reader_session.cpp
    reading_activity.cpp
    reading_book.cpp
    reading_progress.cpp
    reading_timer.cpp
    rendering_mode.cpp
    search_results.cpp
    sleep_status.cpp
    style_sample.cpp
    style_sample_cache.cpp)
set_target_properties(kobalt_reading PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_reading
    PUBLIC kobalt_assets kobalt_engine kobalt_model kobalt_platform kobalt_publication
        kobalt_settings kobalt_storage kobalt_support
    PRIVATE kobalt_dictionaries kobalt_render kobalt_sync)
target_compile_definitions(kobalt_reading PRIVATE
    KOBALT_LAYOUT_POLICY="${layout_policy}" KOBALT_RENDERING_POLICY="${rendering_policy}")
