add_library(kobalt_support STATIC diagnostics.cpp main_thread.cpp page_labels.cpp)
set_target_properties(kobalt_support PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(kobalt_support PUBLIC ${qt_core})
# diagnostics.cpp reads build_info.h and the public strings.h reads kobalt_strings.inc.
target_include_directories(kobalt_support PUBLIC "${kobalt_generated_dir}")
