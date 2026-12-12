add_library(kobalt_dictionaries STATIC
    manager.cpp
    stardict.cpp)
set_target_properties(kobalt_dictionaries PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_dictionaries
    PUBLIC kobalt_platform
    PRIVATE ${qt}::Network kobalt_publication kobalt_storage kobalt_support ${kobalt_zlib})
