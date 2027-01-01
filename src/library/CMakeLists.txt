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
set_target_properties(kobalt_library PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_library
    PUBLIC ${qt_gui} kobalt_storage
    PRIVATE ${qt}::Network ${qt}::Sql kobalt_publication kobalt_support ${kobalt_zlib})
target_include_directories(kobalt_library SYSTEM PRIVATE "${prefix}/include")
kobalt_configure_directory_sources()
