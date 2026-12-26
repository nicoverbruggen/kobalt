# Fails when a package has the wrong evaluation parts. An evaluation package
# must contain the scenario player, its sync server, its catalog, the benchmark
# book and the validation dictionary. Any other package must contain none of
# them. `folder` is the unpacked package and the other arguments are its
# programs, relative to it.
function(kobalt_check_evaluation folder eval)
    # Each text comes from one part. See the tests in tests/build/evaluation_content.cmake.
    set(markers "the scenario player|the host cannot report whether the reader is busy")
    # Kobo installs these as files. The standalone readers embed them in each
    # program. Qt stores the name of a resource as its length in two bytes, a
    # hash in four bytes and the name in UTF-16. The code has some of these names
    # in UTF-16 too, so only a complete entry proves that the file is there.
    set(resources
        "the scenario catalog|scenarios.json"
        "the benchmark book|kobalt-benchmark.kepub.epub")
    # Only the installer reads older paired Kobo benchmarks.
    if(NOT eval STREQUAL "LEGACY_KOBO")
        list(APPEND markers "the sync server for checks|the sync server has no progress")
        list(APPEND resources
            "the validation dictionary|kobalt-validation.ifo"
            "the validation dictionary|kobalt-validation.idx"
            "the validation dictionary|kobalt-validation.dict")
    endif()
    foreach(program IN LISTS ARGN)
        if(NOT EXISTS "${folder}/${program}")
            message(FATAL_ERROR "The package has no ${program}")
        endif()
        foreach(marker IN LISTS markers)
            string(REGEX MATCH "^(.*)[|](.*)$" marker "${marker}")
            set(part "${CMAKE_MATCH_1}")
            file(STRINGS "${folder}/${program}" found LIMIT_COUNT 1 REGEX "${CMAKE_MATCH_2}")
            if(eval AND NOT found)
                message(FATAL_ERROR "The evaluation package lacks ${part} in ${program}")
            elseif(NOT eval AND found)
                message(FATAL_ERROR "The package contains ${part} in ${program}")
            endif()
        endforeach()
        # A string search in the file itself would depend on where a name starts.
        file(READ "${folder}/${program}" bytes HEX)
        foreach(resource IN LISTS resources)
            string(REGEX MATCH "^(.*)[|](.*)$" resource "${resource}")
            set(part "${CMAKE_MATCH_1}")
            set(name "${CMAKE_MATCH_2}")
            string(LENGTH "${name}" length)
            math(EXPR length "${length} + 65536" OUTPUT_FORMAT HEXADECIMAL)
            string(SUBSTRING "${length}" 3 4 length)
            string(HEX "${name}" wide)
            string(REGEX REPLACE "(..)" "00\\1" wide "${wide}")
            string(REGEX MATCH "${length}........${wide}" embedded "${bytes}")
            file(GLOB_RECURSE installed "${folder}/${name}")
            if(eval AND NOT embedded AND NOT installed)
                message(FATAL_ERROR "The evaluation package lacks ${part}: ${name}")
            elseif(NOT eval AND (embedded OR installed))
                message(FATAL_ERROR "The package contains ${part}: ${name}")
            endif()
        endforeach()
        # The code that opens the embedded catalog.
        file(STRINGS "${folder}/${program}" embedded LIMIT_COUNT 1 REGEX "tools/eval/scenarios[.]json")
        if(NOT eval AND embedded)
            message(FATAL_ERROR "The package contains the scenario catalog")
        endif()
    endforeach()
    # A normal package has no other form of these files either.
    file(GLOB_RECURSE books "${folder}/kobalt-benchmark*")
    if(NOT eval AND books)
        message(FATAL_ERROR "The package contains the benchmark book")
    endif()
    file(GLOB_RECURSE dictionary "${folder}/kobalt-validation*")
    if(NOT eval AND dictionary)
        message(FATAL_ERROR "The package contains the validation dictionary")
    endif()
endfunction()
