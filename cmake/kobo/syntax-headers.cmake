# Record configure-time inputs alongside the desktop headers. Comparing content
# avoids false alarms when a checkout only changes file timestamps.
set(kobo_configured_headers reader_styles.h reader_hyphenation.h dictionary_catalog.h
    annotation_export_html.h kobalt_strings.inc build_info.h)

set(kobo_inputs_reader_styles.h cmake/shared-inputs.cmake src/engine/blaze/adapter/reader_styles.h.in
    src/engine/blaze/data/html5.css src/engine/blaze/data/fb2.css)
set(kobo_inputs_reader_hyphenation.h cmake/shared-inputs.cmake src/engine/blaze/adapter/reader_hyphenation.h.in
    src/engine/blaze/data/hyphenation-patterns.txt)
set(kobo_inputs_dictionary_catalog.h assets/CMakeLists.txt src/dictionaries/catalog.h.in assets/dictionaries.json)
set(kobo_inputs_annotation_export_html.h assets/CMakeLists.txt src/storage/annotation_export_html.h.in
    assets/export/annotations.css assets/export/annotations.js)
set(kobo_inputs_kobalt_strings.inc assets/en.strings cmake/strings.cmake)
set(kobo_inputs_build_info.h src/support/build_info.h.in cmake/source-info.cmake)

function(kobo_syntax_headers mode root desktop)
    set(record "${desktop}/kobo-syntax-headers.txt")
    if(mode STREQUAL "CHECK")
        get_filename_component(preset "${desktop}" NAME)
        string(REGEX REPLACE "^desktop-" "" preset "${preset}")
        set(refresh "Run cmake --preset ${preset} before the Kobo syntax check.")
        if(NOT EXISTS "${record}")
            message(FATAL_ERROR "Missing desktop header record. ${refresh}")
        endif()
        file(STRINGS "${record}" configured)
    endif()
    set(contents "")
    foreach(header IN LISTS kobo_configured_headers)
        set(digest "")
        foreach(input IN LISTS kobo_inputs_${header})
            file(SHA256 "${root}/${input}" hash)
            string(APPEND digest "${hash}")
        endforeach()
        # The desktop build updates source provenance between configurations.
        if(NOT header STREQUAL "build_info.h" AND EXISTS "${desktop}/${header}")
            file(SHA256 "${desktop}/${header}" hash)
            string(APPEND digest "${hash}")
        endif()
        string(SHA256 signature "${digest}")
        set(entry "${header} ${signature}")
        if(mode STREQUAL "CHECK" AND (NOT EXISTS "${desktop}/${header}" OR NOT entry IN_LIST configured))
            message(FATAL_ERROR "Missing or stale desktop header ${header}. ${refresh}")
        endif()
        string(APPEND contents "${entry}\n")
    endforeach()
    if(mode STREQUAL "RECORD")
        file(CONFIGURE OUTPUT "${record}" CONTENT "${contents}" @ONLY)
    endif()
endfunction()
