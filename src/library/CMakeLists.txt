add_library(kobalt_library STATIC
    arrangement.cpp
    book_metadata.cpp
    cover_thumbnails.cpp
    library_database.cpp
    library_index.cpp
    library_store.cpp
    scanner.cpp
    transfer_hostname.cpp
    transfer_server.cpp)
# Keep browser typography independent of the installed reader font set.
if(qt STREQUAL "Qt5")
    qt5_add_resources(transfer_resources transfer_assets.qrc)
else()
    qt6_add_resources(transfer_resources transfer_assets.qrc)
endif()
target_sources(kobalt_library PRIVATE ${transfer_resources})
set_target_properties(kobalt_library PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_library
    PUBLIC ${qt_gui} kobalt_storage
    PRIVATE ${qt}::Network ${qt}::Sql kobalt_publication kobalt_support ${kobalt_zlib})
target_include_directories(kobalt_library SYSTEM PRIVATE "${prefix}/include")
kobalt_configure_directory_sources()
