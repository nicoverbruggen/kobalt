# The firmware selects the Kobo kit for both the default ZIP and any override.
cmake_minimum_required(VERSION 3.22)
function(kobalt_kobo_kit device output)
    file(READ "${device}/.kobo/version" version LIMIT 512)
    if(NOT version MATCHES "^[^,]+,[^,]*,([456])[.]")
        message(FATAL_ERROR "Cannot determine the Kobo kit from the firmware at ${device}")
    endif()
    if(CMAKE_MATCH_1 EQUAL 4)
        set(${output} qt5 PARENT_SCOPE)
    else()
        set(${output} qt6 PARENT_SCOPE)
    endif()
endfunction()

function(kobalt_validate_evaluation package target)
    # Check the package off the reader. A child process lets us remove the
    # extracted programs even when the archive or a content check fails.
    string(RANDOM LENGTH 16 suffix)
    set(stage "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../build/eval-package-${suffix}")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DPACKAGE=${package}" "-DKIT=${target}"
        "-DSTAGE=${stage}" "-DPAIR_ID=${pair_id}" -P "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
        RESULT_VARIABLE status ERROR_VARIABLE reason)
    file(REMOVE_RECURSE "${stage}")
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "Expected a ${target} evaluation package at ${package}.\n${reason}")
    endif()
endfunction()

function(kobalt_install_evaluation device package target)
    kobalt_validate_evaluation("${package}" "${target}")
    file(ARCHIVE_EXTRACT INPUT "${package}" DESTINATION "${device}")
endfunction()

if(NOT CMAKE_CURRENT_LIST_FILE STREQUAL CMAKE_SCRIPT_MODE_FILE)
    return()
endif()

# Check the same programs and resources as the packagers. Ordinary release
# ZIPs have the same paths but their programs lack the scenario player.
include("${CMAKE_CURRENT_LIST_DIR}/check-evaluation.cmake")
if(KIT STREQUAL "android")
    set(programs lib/arm64-v8a/libkobalt_android_arm64-v8a.so)
    file(ARCHIVE_EXTRACT INPUT "${PACKAGE}" DESTINATION "${STAGE}"
        PATTERNS ${programs} AndroidManifest.xml)
    file(STRINGS "${STAGE}/AndroidManifest.xml" package ENCODING UTF-16LE
        REGEX "^com[.]nicoverbruggen[.]kobalt[.]eval$")
    if(NOT package)
        message(FATAL_ERROR "Expected the Kobalt Eval application ID")
    endif()
elseif(KIT STREQUAL "kindle")
    set(programs kobalt/runtime/kindle-armhf/bin/kobalt kobalt/runtime/kindle-softfp/bin/kobalt)
    file(ARCHIVE_EXTRACT INPUT "${PACKAGE}" DESTINATION "${STAGE}"
        PATTERNS ${programs} documents/Kobalt.sh Kobalt-build.json)
    file(READ "${STAGE}/Kobalt-build.json" metadata)
    string(JSON target GET "${metadata}" target)
    if(NOT target STREQUAL "kindle" OR NOT EXISTS "${STAGE}/documents/Kobalt.sh")
        message(FATAL_ERROR "Expected a Kindle build and launcher")
    endif()
elseif(KIT STREQUAL "pocketbook")
    set(programs applications/kobalt/bin/kobalt applications/kobalt/bin-armhf/kobalt)
    file(ARCHIVE_EXTRACT INPUT "${PACKAGE}" DESTINATION "${STAGE}"
        PATTERNS ${programs} applications/kobalt.app)
    if(NOT EXISTS "${STAGE}/applications/kobalt.app")
        message(FATAL_ERROR "Missing PocketBook launcher")
    endif()
elseif(KIT MATCHES "^qt[56]$")
    set(release ".adds/kobalt/releases/current")
    set(config ".adds/kobalt/scenarios")
    set(book "kobalt-eval/kobalt-benchmark.kepub.epub")
    set(programs "${release}/package/libraries/kobalt.so")
    file(ARCHIVE_EXTRACT INPUT "${PACKAGE}" DESTINATION "${STAGE}" PATTERNS
        ${programs} "${release}/manifest.json" ".kobo/*.tgz" "${config}/build.json"
        "${config}/scenarios.json" "${book}")
    file(READ "${STAGE}/${release}/manifest.json" manifest)
    string(JSON target GET "${manifest}" target)
    file(GLOB installers RELATIVE "${STAGE}/.kobo" "${STAGE}/.kobo/*.tgz")
    if(NOT target STREQUAL KIT OR (KIT STREQUAL "qt5" AND NOT installers STREQUAL "KoboRoot.tgz")
       OR (KIT STREQUAL "qt6" AND NOT installers STREQUAL "Kobo.tgz"))
        message(FATAL_ERROR "The Kobo manifest or installer does not match ${KIT}")
    endif()
    file(READ "${STAGE}/${config}/build.json" build)
    string(JSON commit GET "${build}" commit)
    if(NOT commit MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "Invalid revision in the evaluation package")
    endif()
    file(READ "${STAGE}/${config}/scenarios.json" catalog)
    string(JSON kind GET "${catalog}" kind)
    string(JSON expected GET "${catalog}" books benchmark sha256)
    file(SHA256 "${STAGE}/${book}" actual)
    if(NOT kind STREQUAL "kobalt-scenarios" OR NOT actual STREQUAL expected)
        message(FATAL_ERROR "Invalid scenario catalog or benchmark book")
    endif()
    # benchmark.cmake can pair builds from before the sync and saved-word
    # checks. Those catalogs shipped without a test server or dictionary.
    if(PAIR_ID AND NOT catalog MATCHES [["(sync_server|check[.]saved-words)"]])
        kobalt_check_evaluation("${STAGE}" LEGACY_KOBO ${programs})
        return()
    endif()
    file(ARCHIVE_EXTRACT INPUT "${PACKAGE}" DESTINATION "${STAGE}"
        PATTERNS ".adds/kobalt/dictionaries/validation-dictionary/*")
else()
    message(FATAL_ERROR "Unknown evaluation target: ${KIT}")
endif()
kobalt_check_evaluation("${STAGE}" ON ${programs})
