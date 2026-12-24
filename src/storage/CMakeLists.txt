add_library(kobalt_storage STATIC
    activity_days.cpp
    activity_records.cpp
    annotation_database.cpp
    annotation_export.cpp
    bookmark_store.cpp
    custom_pins.cpp
    highlight_store.cpp
    preview_store.cpp
    profile_database.cpp
    profile_repair.cpp
    reader_storage.cpp
    reading_history.cpp
    record_writer.cpp
    saved_words.cpp
    sleep_snapshot.cpp)
set_target_properties(kobalt_storage PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_storage
    PUBLIC ${qt_gui} ${qt}::Sql kobalt_model kobalt_render
    PRIVATE kobalt_settings kobalt_support "${prefix}/lib/liblunasvg.a" ${kobalt_zlib})
target_include_directories(kobalt_storage SYSTEM PRIVATE "${prefix}/include")
target_include_directories(kobalt_storage PRIVATE "${kobalt_generated_dir}")
kobalt_configure_storage_sources()
