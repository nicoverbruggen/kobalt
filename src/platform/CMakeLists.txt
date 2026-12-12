add_library(kobalt_platform STATIC
    qt/export_file.cpp
    posix/diagnostics.cpp)
set_target_properties(kobalt_platform PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_platform PUBLIC ${qt_gui} kobalt_model kobalt_support)

# Publication needs a native image decoder and the loopback policy of its host.
include("${CMAKE_CURRENT_LIST_DIR}/host_sources.cmake")
if(KOBALT_TARGET STREQUAL "desktop")
    set(implementations ${kobalt_platform_desktop})
elseif(KOBALT_TARGET MATCHES "^(kindle|pocketbook|android)$")
    set(implementations ${kobalt_platform_standalone})
else()
    set(implementations ${kobalt_platform_kobo})
endif()
list(TRANSFORM implementations PREPEND "${KOBALT_ROOT}/")
target_sources(kobalt_platform PRIVATE ${implementations})
