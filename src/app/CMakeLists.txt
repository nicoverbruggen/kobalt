file(GLOB_RECURSE application CONFIGURE_DEPENDS "*.cpp")
add_library(kobalt_app OBJECT ${application} "${KOBALT_ROOT}/dependencies/qrcodegen/qrcodegen.c")
set_source_files_properties("${KOBALT_ROOT}/dependencies/qrcodegen/qrcodegen.c" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
set_target_properties(kobalt_app PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_app PRIVATE
    kobalt_assets kobalt_dictionaries kobalt_engine kobalt_library kobalt_model kobalt_platform
    kobalt_publication kobalt_reading kobalt_render kobalt_settings kobalt_storage kobalt_support
    kobalt_sync kobalt_ui)
if(KOBALT_TARGET STREQUAL "desktop" AND NOT KOBALT_DESKTOP_SENSORS)
    target_compile_definitions(kobalt_app PRIVATE KOBALT_NO_SENSORS)
else()
    target_link_libraries(kobalt_app PRIVATE ${qt}::Sensors)
endif()
set_property(SOURCE reader/activity/activity_controller.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS "KOBALT_ACTIVITY_CALENDAR_COLORS=$<BOOL:${KOBALT_ACTIVITY_CALENDAR_COLORS}>")
set_property(SOURCE about/about_page.cpp about/update_settings_modal.cpp reader/controllers/debug_diagnostics_controller.cpp
    APPEND PROPERTY COMPILE_DEFINITIONS KOBALT_VERSION="${KOBALT_VERSION}")
