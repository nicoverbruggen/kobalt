# Installs and collects evaluation runs on folders that stand in for a Kobo, Kindle and PocketBook.
cmake_minimum_required(VERSION 3.22)
get_filename_component(source "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(work "${CMAKE_CURRENT_BINARY_DIR}/device-validation")
file(REMOVE_RECURSE "${work}")

function(run expected)
    execute_process(COMMAND "${CMAKE_COMMAND}" ${ARGN} -P "${source}/tools/eval/device.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    string(APPEND stdout "${stderr}")
    if((expected AND NOT result EQUAL 0) OR (NOT expected AND result EQUAL 0))
        message(FATAL_ERROR "Unexpected result ${result} of ${ARGN}:\n${stdout}")
    endif()
    set(output "${stdout}" PARENT_SCOPE)
endfunction()

function(expect)
    math(EXPR last "${ARGC} - 1")
    # A list would join texts at their brackets.
    foreach(index RANGE ${last})
        set(text "${ARGV${index}}")
        string(FIND "${output}" "${text}" found)
        if(found LESS 0)
            message(FATAL_ERROR "Expected \"${text}\" in:\n${output}")
        endif()
    endforeach()
endfunction()

include("${CMAKE_CURRENT_LIST_DIR}/embedded_files.cmake")
function(pack name)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${work}/${name}.zip" --format=zip ${ARGN}
        WORKING_DIRECTORY "${package}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

foreach(kit qt5 qt6)
    set(package "${work}/package-${kit}")
    kobo_evaluation_files("${package}" "${kit}")
    pack("${kit}-release" .kobo .adds/kobalt/releases)
    string(SHA256 book "fixture")
    file(WRITE "${package}/.adds/kobalt/scenarios/scenarios.json"
        "{\"kind\":\"kobalt-scenarios\",\"books\":{\"benchmark\":{\"sha256\":\"${book}\"}}}")
    file(WRITE "${package}/.adds/kobalt/scenarios/build.json" [=[{"commit":"abcd1234"}]=])
    pack("${kit}" .kobo .adds kobalt-eval)
    if(kit STREQUAL "qt6")
        # Correct manifest for firmware 4, wrong installer.
        file(WRITE "${package}/.adds/kobalt/releases/current/manifest.json" [=[{"target":"qt5"}]=])
        pack(wrong-installer .kobo .adds kobalt-eval)
    endif()
endforeach()

foreach(family kindle pocketbook)
    set(package "${work}/package-${family}")
    if(family STREQUAL "kindle")
        set(programs kobalt/runtime/kindle-armhf/bin/kobalt kobalt/runtime/kindle-softfp/bin/kobalt)
        file(WRITE "${package}/documents/Kobalt.sh" "launcher")
        file(WRITE "${package}/Kobalt-build.json" [=[{"target":"kindle"}]=])
        set(members kobalt documents Kobalt-build.json)
    else()
        set(programs applications/kobalt/bin/kobalt applications/kobalt/bin-armhf/kobalt)
        file(WRITE "${package}/applications/kobalt.app" "launcher")
        set(members applications)
    endif()
    foreach(program IN LISTS programs)
        file(WRITE "${package}/${program}" "reader\n")
    endforeach()
    pack("${family}-release" ${members})
    foreach(program IN LISTS programs)
        file(APPEND "${package}/${program}"
            "the host cannot report whether the reader is busy\nthe sync server has no progress\n")
        append_embedded_files("${package}/${program}" scenarios.json kobalt-benchmark.kepub.epub
            kobalt-validation.ifo kobalt-validation.idx kobalt-validation.dict)
    endforeach()
    pack("${family}" ${members})
endforeach()

function(snapshot device output)
    file(GLOB_RECURSE files RELATIVE "${device}" LIST_DIRECTORIES true "${device}/*")
    set(contents "")
    foreach(path IN LISTS files)
        if(NOT IS_DIRECTORY "${device}/${path}")
            file(SHA256 "${device}/${path}" digest)
            list(APPEND contents "${digest}")
        endif()
    endforeach()
    set(${output} "${files};${contents}" PARENT_SCOPE)
endfunction()

function(reject_collection device folder)
    snapshot("${device}" before)
    run(OFF -DACTION=collect "-DDEVICE=${device}" "-DOUTPUT=${folder}")
    expect("different output folder")
    snapshot("${device}" after)
    if(NOT before STREQUAL after)
        message(FATAL_ERROR "Collecting into ${folder} changed files on the reader")
    endif()
endfunction()

# REPLACE permits deleting previous results only for a valid installation.
function(reject device name)
    snapshot("${device}" before)
    set(args "-DDEVICE=${device}" "-DPACKAGE=${work}/${name}.zip")
    if(ARGV2 STREQUAL "direct")
        execute_process(COMMAND "${CMAKE_COMMAND}" ${args} -P "${source}/cmake/kobo/install-eval.cmake"
            RESULT_VARIABLE status ERROR_VARIABLE output)
        if(status EQUAL 0)
            message(FATAL_ERROR "The direct installer accepted ${name}")
        endif()
    else()
        run(OFF -DACTION=install -DREPLACE=ON ${args})
    endif()
    if(ARGC GREATER 3)
        expect("${ARGV3}")
    else()
        expect("evaluation package")
    endif()
    snapshot("${device}" after)
    if(NOT before STREQUAL after)
        message(FATAL_ERROR "Rejecting ${name} changed files on ${device}")
    endif()
endfunction()

set(kobo "${work}/kobo")
set(diagnostics "${kobo}/.adds/kobalt/diagnostics")
file(WRITE "${kobo}/.kobo/version" "N000,4.1,4.46.23852,4.1,4.1,00000000-0000-0000-0000-000000000391")
file(WRITE "${kobo}/.adds/kobalt/scenarios/profile/old" "old")
run(OFF -DACTION=collect "-DDEVICE=${kobo}")
expect("no results yet")
file(WRITE "${diagnostics}/scenarios.jsonl" "previous results")
file(WRITE "${kobo}/.adds/kobalt/releases/current/manifest.json" "original")
reject("${kobo}" qt6)
reject("${kobo}" qt6 direct)
reject("${kobo}" wrong-installer)
reject("${kobo}" qt5-release)
reject("${kobo}" kindle)
foreach(installer KoboRoot.tgz Kobo.tgz)
    file(WRITE "${kobo}/.kobo/${installer}" "pending firmware")
    reject("${kobo}" qt5 direct "pending update")
    reject("${kobo}" qt5 auto "pending update")
    file(REMOVE "${kobo}/.kobo/${installer}")
endforeach()
run(ON -DACTION=install "-DDEVICE=${kobo}" "-DPACKAGE=${work}/qt5.zip" -DREPLACE=ON)
file(REMOVE "${kobo}/.kobo/KoboRoot.tgz")
set(newer "${work}/newer")
file(WRITE "${newer}/.kobo/version" "N000,6.1,6.0.1234")
reject("${newer}" qt5)
run(ON -DACTION=install "-DDEVICE=${newer}" "-DPACKAGE=${work}/qt6.zip")
if(NOT EXISTS "${newer}/.kobo/Kobo.tgz")
    message(FATAL_ERROR "The Qt 6 installer is missing")
endif()
if(EXISTS "${kobo}/.adds/kobalt/scenarios/profile/old" OR NOT IS_DIRECTORY "${kobo}/.adds/kobalt/scenarios/profile")
    message(FATAL_ERROR "The run does not start with an empty scratch profile")
endif()

# A finished run, next to an earlier one. Brackets and semicolons in a reason
# must not merge rows.
set(header [=[{"kind":"kobalt-device-run","target":"qt5","version":"v1","commit":"abc1234","modified":true,"qt":"5.2.1","firmware":"4.46.23852","hardware_uuid":"00000000-0000-0000-0000-000000000391","duration_ms":125000,"result_count":5}]=])
set(timings [=[{"id":"page.turn","kind":"e2e","status":"completed","unit":"ms","samples":[30,10.5,20,40.25]}
{"id":"memory.book","kind":"memory","status":"completed","unit":"KiB","samples":[20480]}
]=])
file(WRITE "${diagnostics}/scenarios.jsonl" "${header}\n${timings}"
    [=[{"id":"check.one","kind":"check","status":"completed","samples":[],"checks":[{"check":"Opens","pass":true}]}
{"id":"check.two","kind":"check","status":"failed","samples":[],"reason":"no [panel; found","cleanup":"no button"}
{"id":"check.three","kind":"check","status":"skipped","samples":[],"reason":"no ] dictionary"}
]=])
file(WRITE "${diagnostics}/events.jsonl" [=[{"event": "scenario-run-end"}
{"event": "usb-release-start"}
{"event": "usb-release-complete"}
]=])
file(CREATE_LINK "${diagnostics}" "${work}/alias" SYMBOLIC)
reject_collection("${kobo}" "${work}/alias")
set(uppercase "${kobo}/.adds/kobalt/DIAGNOSTICS")
if(IS_DIRECTORY "${uppercase}")
    reject_collection("${kobo}" "${uppercase}")
else()
    # On case-sensitive storage the same names can refer to separate folders.
    file(MAKE_DIRECTORY "${uppercase}")
    run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${uppercase}")
    if(NOT EXISTS "${uppercase}/scenarios.jsonl")
        message(FATAL_ERROR "The separate output folder has no results")
    endif()
endif()
file(WRITE "${work}/reference.jsonl"
    [=[{"kind":"kobalt-device-run"}
{"id":"page.turn","status":"completed","samples":[10]}
{"id":"memory.book","status":"completed","samples":[20480]}
]=])
run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${work}/finished" "-DREFERENCE=${work}/reference.jsonl")
file(READ "${work}/finished/summary.txt" output)
expect("Kobo 391 (clara-bw), firmware 4.46.23852" "abc1234, with uncommitted changes" "2 min 5 s"
    "Result: FAILED" "Checks: 1 passed, 1 failed, 1 skipped" "Timings: 2 measured, 0 failed, 0 skipped"
    "FAIL  check.two: no [panel; found" "could not undo its changes: no button" "skip  check.three: no ] dictionary"
    "25.0 ms     10.0 ms     +150%  higher" "20 MiB      20 MiB      0%" "USB connect save: passed"
    "Power-off save: not checked")
# Without a reference, the newest archived run of this model and firmware.
run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${work}/archived")
expect("next to clara-bw 2026-")
if(NOT EXISTS "${work}/finished/summary.txt")
    message(FATAL_ERROR "The summary is missing")
endif()
# A new package can replace results that were collected, but no later ones.
run(ON -DACTION=install "-DDEVICE=${kobo}" "-DPACKAGE=${work}/qt5.zip")
file(REMOVE "${kobo}/.kobo/KoboRoot.tgz")
file(WRITE "${diagnostics}/scenarios.jsonl" "${header}\n${timings}")
run(OFF -DACTION=install "-DDEVICE=${kobo}" "-DPACKAGE=${work}/qt5.zip")
expect("results that were not collected")

# A reader that restarted during a scenario, while it wrote its last line.
file(APPEND "${diagnostics}/events.jsonl" [=[{"event":"shutdown-save-start"}
{"event":"shutdown-save-complete"}
{"event":"scenario-run-start"}
]=])
file(WRITE "${diagnostics}/scenarios-running.jsonl" "${header}\n"
    [=[{"id":"page.turn","status":"running"}
{"id":"page.turn","kind":"e2e","status":"completed","samples":[10]}
{"id":"check.two","status":"running"}
{"id":"check.tw]=])
run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${work}/stopped")
file(READ "${work}/stopped/validation-report.json" report)
string(JSON stopped GET "${report}" run stopped_in)
string(JSON failed GET "${report}" results 1 reason)
if(NOT stopped STREQUAL "check.two" OR NOT failed MATCHES "Kobalt stopped or restarted")
    message(FATAL_ERROR "The report does not say where the run stopped:\n${report}")
endif()
expect("Result: STOPPED during check.two" "Checks: 0 passed, 1 failed" "Timings: 1 measured"
    "FAIL  check.two: Kobalt stopped or restarted"
    "USB connect save: not checked" "Power-off save: not checked")
run(ON -DACTION=install "-DDEVICE=${kobo}" "-DPACKAGE=${work}/qt5.zip" -DREPLACE=ON)
if(EXISTS "${diagnostics}/scenarios-running.jsonl" OR EXISTS "${diagnostics}/scenarios.jsonl")
    message(FATAL_ERROR "Results of the earlier run are still on the Kobo")
endif()
file(WRITE "${diagnostics}/scenarios-running.jsonl" "${header}\n")
run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${work}/start")
expect("Result: STOPPED" "Kobalt stopped before the first scenario")

# A folder that is used again shows the new run, not the stopped one. A run
# without one completed check did not validate anything.
file(REMOVE "${diagnostics}/scenarios-running.jsonl")
file(WRITE "${diagnostics}/scenarios.jsonl" "${header}\n${timings}"
    [=[{"id":"check.one","kind":"check","status":"skipped","samples":[],"reason":"no light"}
{"id":"check.two","kind":"check","status":"skipped","samples":[],"reason":"no light"}
{"id":"check.three","kind":"check","status":"skipped","samples":[],"reason":"no light"}
]=])
file(WRITE "${diagnostics}/validation-report.json" "{}\n")
run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${work}/stopped")
expect("FAILED. Every check was skipped.")
file(READ "${work}/stopped/validation-report.json" report)
if(EXISTS "${work}/stopped/scenarios-running.jsonl" OR NOT report STREQUAL "{}\n")
    message(FATAL_ERROR "The folder still has files of the run that stopped")
endif()

# A timing that completed without a valid sample measured nothing.
foreach(samples "\"samples\":[]" "\"samples\":[null]" "\"samples\":[10,\"20\"]" "\"samples\":[-1]"
        "\"samples\":{\"0\":10}" "\"samples\":10" "\"unit\":\"ms\"")
    file(WRITE "${diagnostics}/scenarios.jsonl"
        "{\"kind\":\"kobalt-device-run\",\"result_count\":2}\n"
        "{\"id\":\"book.open\",\"kind\":\"e2e\",\"status\":\"completed\",\"samples\":[10]}\n"
        "{\"id\":\"page.turn\",\"kind\":\"e2e\",\"status\":\"completed\",${samples}}\n")
    run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${work}/samples")
    expect("Result: FAILED" "Timings: 1 measured, 1 failed, 0 skipped"
        "FAIL  page.turn: it completed without valid samples")
endforeach()
# Memory is a difference, so the system can make it negative.
file(WRITE "${diagnostics}/scenarios.jsonl"
    "{\"kind\":\"kobalt-device-run\",\"result_count\":1}\n"
    "{\"id\":\"memory.book\",\"kind\":\"memory\",\"unit\":\"KiB\",\"status\":\"completed\",\"samples\":[-12288,1024,-4096,-20480]}\n")
run(ON -DACTION=collect "-DDEVICE=${kobo}" "-DOUTPUT=${work}/samples"
    "-DREFERENCE=${diagnostics}/scenarios.jsonl")
expect("Result: PASSED" "Timings: 1 measured, 0 failed, 0 skipped" "memory.book" "-8 MiB      -8 MiB")

# Kindle and PocketBook keep their results next to the reader.
foreach(family kindle pocketbook)
    set(device "${work}/${family}")
    set(results "${device}/kobalt/eval")
    set(folder documents)
    set(launcher Kobalt.sh)
    if(family STREQUAL "pocketbook")
        set(results "${device}/applications/kobalt/eval")
        set(folder applications)
        set(launcher kobalt.app)
    endif()
    file(MAKE_DIRECTORY "${device}/${folder}")
    file(WRITE "${results}/profile/old" "old")
    file(WRITE "${results}/scenarios.jsonl" "previous results")
    reject("${device}" "${family}-release")
    reject("${device}" qt5)
    if(family STREQUAL "pocketbook")
        reject("${device}" kindle)
    else()
        reject("${device}" pocketbook)
    endif()
    run(ON -DACTION=install "-DDEVICE=${device}" "-DPACKAGE=${work}/${family}.zip" -DREPLACE=ON)
    if(EXISTS "${results}" OR NOT EXISTS "${device}/${folder}/${launcher}")
        message(FATAL_ERROR "Expected a ${family} launcher and an empty profile")
    endif()
    file(WRITE "${results}/scenarios.jsonl"
        "{\"kind\":\"kobalt-device-run\",\"target\":\"${family}\",\"model\":\"Model X\",\"firmware\":\"5.16\",\"result_count\":2}\n"
        "{\"id\":\"page.turn\",\"kind\":\"e2e\",\"status\":\"completed\",\"samples\":[1234.5]}\n")
    reject_collection("${device}" "${results}/profile/diagnostics")
    file(WRITE "${results}/profile/diagnostics/events.jsonl" "{}\n")
    reject_collection("${device}" "${results}")
    reject_collection("${device}" "${results}/profile/diagnostics")
    run(ON -DACTION=collect "-DDEVICE=${device}" "-DOUTPUT=${work}/${family}-results")
    expect("Model X, firmware 5.16" "INCOMPLETE. The file has 1 of 2 results." "1235 ms" "no earlier run")
    if(NOT EXISTS "${work}/${family}-results/events.jsonl")
        message(FATAL_ERROR "The ${family} event log was not collected")
    endif()
endforeach()
file(REMOVE_RECURSE "${work}")
