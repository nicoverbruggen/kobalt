add_library(kobalt_sync STATIC
    kosync.cpp
    kosync_lookup.cpp
    kosync_position.cpp
    kosync_progress.cpp
    kosync_transport.cpp
    sync_coordinator.cpp)
set_target_properties(kobalt_sync PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_sync
    PUBLIC ${qt}::Network kobalt_platform
    PRIVATE kobalt_storage kobalt_support)
