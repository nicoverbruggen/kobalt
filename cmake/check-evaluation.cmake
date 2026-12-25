# Fails when a package has the wrong evaluation parts. An evaluation package
# must contain the scenario player, its sync server and its catalog. Any other
# package must contain none of them. `folder` is the unpacked package and the
# other arguments are its programs, relative to it.
function(kobalt_check_evaluation folder eval)
    # Each text comes from one part. See the tests in tests/build/evaluation_content.cmake.
    set(markers
        "the scenario player|the host cannot report whether the reader is busy"
        "the sync server for checks|the sync server has no progress")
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
        # Kindle and PocketBook embed the catalog. Kobo installs it as a file.
        file(STRINGS "${folder}/${program}" embedded LIMIT_COUNT 1 REGEX "tools/eval/scenarios[.]json")
        file(GLOB_RECURSE catalog "${folder}/scenarios.json")
        if(eval AND NOT embedded AND NOT catalog)
            message(FATAL_ERROR "The evaluation package lacks the scenario catalog")
        elseif(NOT eval AND (embedded OR catalog))
            message(FATAL_ERROR "The package contains the scenario catalog")
        endif()
    endforeach()
    # Kindle and PocketBook embed the book together with the player, so the
    # player's text stands for both.
    file(GLOB_RECURSE books "${folder}/kobalt-benchmark*")
    if(NOT eval AND books)
        message(FATAL_ERROR "The package contains the benchmark book")
    endif()
endfunction()
