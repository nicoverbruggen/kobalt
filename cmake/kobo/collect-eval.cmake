# Copies the scenario results and the diagnostics log from a Kobo connected
# over USB into a run's device folder, which compare.cmake reads. A run that
# stopped halfway leaves its journal, which becomes the results. Then writes
# `manual-checks.json`, the USB and power-off saves that the event log shows,
# and `summary.txt`, and prints the summary.
#   cmake -DDEVICE=/Volumes/KOBOeReader -DOUTPUT=build/eval/<label>/runs/<time>/device-qt5
#       -P cmake/kobo/collect-eval.cmake
# Optional: -DREFERENCE=<scenarios.jsonl> compares the timings with that run
# instead of the archived one.
if(NOT DEFINED DEVICE OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "DEVICE and OUTPUT are required")
endif()
set(diagnostics "${DEVICE}/.adds/kobalt/diagnostics")
if(NOT EXISTS "${diagnostics}/scenarios.jsonl" AND NOT EXISTS "${diagnostics}/scenarios-running.jsonl")
    message(FATAL_ERROR "The Kobo has no scenario results yet. Open the test book in Kobalt and wait for "
        "the scenario-run-end event.")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/../../tools/eval/device-summary.cmake")
file(MAKE_DIRECTORY "${OUTPUT}")
clear_results("${OUTPUT}")
foreach(name scenarios.jsonl scenarios-running.jsonl validation-report.json events.jsonl events.jsonl.previous)
    if(EXISTS "${diagnostics}/${name}")
        file(COPY "${diagnostics}/${name}" DESTINATION "${OUTPUT}")
    endif()
endforeach()
# The journal only stays when the run after the last results did not finish.
if(EXISTS "${OUTPUT}/scenarios-running.jsonl")
    finish_journal("${OUTPUT}/scenarios-running.jsonl" "${OUTPUT}/scenarios.jsonl")
endif()

# The last USB release and power-off save after the run. Kobalt saves for
# them only while a book is open in it. Qt 5.2 writes a space after the colon.
set(log "")
foreach(name events.jsonl.previous events.jsonl)
    if(EXISTS "${OUTPUT}/${name}")
        file(STRINGS "${OUTPUT}/${name}" found REGEX
            "\"event\": ?\"(scenario-run-end|usb-release-start|usb-release-complete|usb-save-deadline|shutdown-save-start|shutdown-save-complete|shutdown-save-deadline)\"")
        list(APPEND log ${found})
    endif()
endforeach()
set(events "")
foreach(line IN LISTS log)
    if(line MATCHES "\"event\": ?\"([a-z-]+)\"")
        list(APPEND events "${CMAKE_MATCH_1}")
    endif()
endforeach()
list(FIND events scenario-run-end start)
set(usb "not checked")
set(power "not checked")
# A stopped run has no end event. Any saves after the last end belong to an older run.
if(start GREATER_EQUAL 0 AND NOT EXISTS "${OUTPUT}/scenarios-running.jsonl")
    # Only events after the last run count.
    list(LENGTH events total)
    set(index ${total})
    while(index GREATER 0)
        math(EXPR index "${index} - 1")
        list(GET events ${index} event)
        if(event STREQUAL "scenario-run-end")
            break()
        endif()
    endwhile()
    math(EXPR first "${index} + 1")
    set(after "")
    if(first LESS total)
        list(SUBLIST events ${first} -1 after)
    endif()
    foreach(event IN LISTS after)
        if(event STREQUAL "usb-release-start")
            set(usb "failed: the USB release did not finish")
        elseif(event STREQUAL "usb-save-deadline")
            set(usb "failed: the save before USB ran out of time")
        elseif(event STREQUAL "usb-release-complete" AND usb MATCHES "did not finish")
            set(usb "passed")
        elseif(event STREQUAL "shutdown-save-start")
            set(power "failed: the power-off save did not finish")
        elseif(event STREQUAL "shutdown-save-deadline")
            set(power "failed: the power-off save ran out of time")
        elseif(event STREQUAL "shutdown-save-complete" AND power MATCHES "did not finish")
            set(power "passed")
        endif()
    endforeach()
endif()
string(REGEX REPLACE ":.*" "" usb_status "${usb}")
string(REGEX REPLACE ":.*" "" power_status "${power}")
file(WRITE "${OUTPUT}/manual-checks.json"
    "{\"usb_save\": \"${usb_status}\", \"power_off_save\": \"${power_status}\"}\n")
summarize("${OUTPUT}" "${REFERENCE}")
results_digest("${diagnostics}" digest)
file(WRITE "${diagnostics}/collected.txt" "${digest}")
message(STATUS "Collected the results into ${OUTPUT}")
