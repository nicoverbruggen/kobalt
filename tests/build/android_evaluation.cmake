# Collect through an adb stand-in without an Android SDK or connected device.
cmake_minimum_required(VERSION 3.22)
get_filename_component(source "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(work "${CMAKE_CURRENT_BINARY_DIR}/android-evaluation")
file(REMOVE_RECURSE "${work}")
set(remote "${work}/files/eval")
file(MAKE_DIRECTORY "${remote}/profile/diagnostics")
file(WRITE "${work}/adb" [=[#!/bin/sh
set -eu
test "$1 $2 $3" = "-s emulator-test shell"
shift 3
if test "$1" = pidof; then
    test -e active
    echo 42
    exit 0
fi
test "$1 $2 $3" = "-T run-as com.nicoverbruggen.kobalt.eval"
shift 3
case "$1" in
    ls|cat) "$@" ;;
    rm) touch collected ;;
    *) exit 2 ;;
esac
]=])
file(CHMOD "${work}/adb" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

function(collect name expected)
    file(REMOVE "${work}/collected")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DADB=${work}/adb" -DSERIAL=emulator-test
        -DCOLLECT_ONLY=ON "-DOUTPUT=${work}/${name}" -P "${source}/cmake/android/run-eval.cmake"
        WORKING_DIRECTORY "${work}" RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE errors)
    if(expected STREQUAL "refused")
        if(status EQUAL 0 OR EXISTS "${work}/collected")
            message(FATAL_ERROR "Unsafe Android collection: ${name}")
        endif()
        return()
    endif()
    if((status EQUAL 0 AND NOT expected STREQUAL "PASSED") OR
       (NOT status EQUAL 0 AND expected STREQUAL "PASSED") OR NOT EXISTS "${work}/collected")
        message(FATAL_ERROR "Unexpected ${name} result: ${log}${errors}")
    endif()
    file(READ "${work}/${name}/summary.txt" summary)
    if(NOT summary MATCHES "Result: ${expected}" OR NOT EXISTS "${work}/${name}/events.jsonl")
        message(FATAL_ERROR "Missing results: ${summary}")
    endif()
endfunction()

set(header [=[{"kind":"kobalt-device-run","target":"android","isolated_profile":true,"suite_sha256":"abc","result_count":2}]=])
set(timing [=[{"id":"book.open","status":"completed","samples":[12]}]=])
set(check [=[{"id":"check.notes","kind":"check","status":"completed"}]=])
file(WRITE "${remote}/profile/diagnostics/events.jsonl" "log")
file(WRITE "${remote}/validation-report.json" "{\"run\":${header},\"results\":[${timing},${check}]}")
file(WRITE "${remote}/scenarios.jsonl" "${header}\n${timing}\n${check}\n")
file(WRITE "${work}/active" "")
collect(active-run refused)
file(REMOVE "${work}/active")
collect(complete PASSED)
collect(complete refused)
string(REPLACE "android" "kindle" wrong "${header}")
file(WRITE "${remote}/scenarios.jsonl" "${wrong}\n${timing}\n${check}\n")
file(WRITE "${remote}/validation-report.json" "{\"run\":${wrong},\"results\":[${timing},${check}]}")
collect(wrong-host refused)
string(REPLACE "completed" "failed" check "${check}")
file(WRITE "${remote}/scenarios.jsonl" "${header}\n${timing}\n${check}\n")
collect(mismatched-report refused)
file(WRITE "${remote}/validation-report.json" "{\"run\":${header},\"results\":[${timing},${check}]}")
collect(failure FAILED)
file(WRITE "${remote}/scenarios-running.jsonl" "${header}\n${timing}\n"
    [=[{"id":"check.notes","status":"running"}]=])
collect(interrupted "STOPPED during check.notes")
file(REMOVE_RECURSE "${work}")
