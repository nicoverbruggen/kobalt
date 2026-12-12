add_library(kobalt_platform STATIC
    qt/export_file.cpp
    posix/diagnostics.cpp)
set_target_properties(kobalt_platform PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_platform PUBLIC ${qt_gui} kobalt_model kobalt_render kobalt_support)

# Publication needs a native image decoder and the loopback policy of its host.
set(hosts "${KOBALT_ROOT}/src/hosts")
if(KOBALT_TARGET STREQUAL "desktop")
    target_sources(kobalt_platform PRIVATE "${hosts}/desktop/display.cpp" "${hosts}/standalone/native_image.cpp")
elseif(KOBALT_TARGET MATCHES "^(kindle|pocketbook|android)$")
    target_sources(kobalt_platform PRIVATE "${hosts}/standalone/device-loopback.cpp" "${hosts}/standalone/native_image.cpp")
else()
    target_sources(kobalt_platform PRIVATE "${hosts}/kobo/common/loopback.cpp" "${hosts}/kobo/common/native_image.cpp")
endif()
