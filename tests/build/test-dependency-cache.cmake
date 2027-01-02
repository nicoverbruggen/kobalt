# Checks the shared dependency cache in dependencies/cache.cmake: where it
# lives, that one build of a key runs at a time, that only a finished build is
# published, and that downloads are verified and published by rename.

# A launcher run owns this root so cancellation can remove only its scratch state.
if(NOT "$ENV{KOBALT_TEST_TMP_ROOT}" STREQUAL "")
    set(TEST_ROOT "$ENV{KOBALT_TEST_TMP_ROOT}/dependency-cache")
endif()
file(REMOVE_RECURSE "${TEST_ROOT}")
file(MAKE_DIRECTORY "${TEST_ROOT}")
include("${CACHE_SCRIPT}")

# Conditions name variables rather than expanding text that may hold quotes.
function(expect condition message)
    cmake_language(EVAL CODE "if(NOT (${condition}))\nmessage(FATAL_ERROR [==[${message}]==])\nendif()")
endfunction()

# Cache location: a linked worktree shares the main checkout's cache, a tree
# without its own .git uses its own, even inside a checkout, and an explicit
# path wins.
set(repository "${TEST_ROOT}/repository")
file(MAKE_DIRECTORY "${repository}")
file(WRITE "${repository}/README" "fixture\n")
foreach(command "init -q" "add README" "-c user.name=Fixture -c user.email=fixture@example.invalid -c commit.gpgsign=false commit -q -m fixture"
        "worktree add -q -b feature/fixture worktrees/fixture")
    separate_arguments(arguments UNIX_COMMAND "${command}")
    execute_process(COMMAND git ${arguments} WORKING_DIRECTORY "${repository}" RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    expect("result EQUAL 0" "Cannot prepare the Git fixture: git ${command}")
endforeach()
kobalt_dependency_cache_root("${repository}/worktrees/fixture" "" cache)
expect("cache STREQUAL \"${repository}/build/dependency-cache\"" "A linked worktree did not use the main checkout's cache: ${cache}")
kobalt_dependency_cache_root("${repository}" "" cache)
expect("cache STREQUAL \"${repository}/build/dependency-cache\"" "The main checkout did not use its own cache: ${cache}")
file(MAKE_DIRECTORY "${TEST_ROOT}/export")
kobalt_dependency_cache_root("${TEST_ROOT}/export" "" cache)
expect("cache STREQUAL \"${TEST_ROOT}/export/build/dependency-cache\"" "A tree without Git did not use its own cache: ${cache}")
kobalt_dependency_cache_root("${repository}" "/elsewhere/cache" cache)
expect("cache STREQUAL \"/elsewhere/cache\"" "An explicit cache path was ignored")

# CI must use the same recipe digest as configuration, independent of the
# checkout path and of headers and engine sources compiled by the application.
set(recipe_dir "${TEST_ROOT}/dependency-inputs")
file(MAKE_DIRECTORY "${recipe_dir}/patches" "${recipe_dir}/mdns")
file(COPY "${CACHE_SCRIPT}" DESTINATION "${recipe_dir}")
foreach(input CMakeLists.txt manifest.json apply-patches.cmake patches/active.patch)
    file(WRITE "${recipe_dir}/${input}" "original")
endforeach()
kobalt_dependency_recipe("${recipe_dir}" original)
foreach(input mdns/mdns.h mdns/UPSTREAM.txt local-engine.cmake patches/crengine-old.patch)
    file(WRITE "${recipe_dir}/${input}" "unrelated")
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -DPRINT_RECIPE_HASH=ON -P "${recipe_dir}/cache.cmake"
    OUTPUT_VARIABLE restored OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
expect("restored STREQUAL original" "CI invalidated the recipe for unrelated files")
foreach(input CMakeLists.txt manifest.json apply-patches.cmake patches/active.patch cache.cmake)
    file(APPEND "${recipe_dir}/${input}" "changed")
    kobalt_dependency_recipe("${recipe_dir}" changed)
    expect("NOT changed STREQUAL original" "Missing dependency input: ${input}")
    set(original "${changed}")
endforeach()

# Record each attempted build, including the one that fails. Only the two
# competing processes need time to overlap while one holds the lock.
set(source "${TEST_ROOT}/recipes")
set(cache "${TEST_ROOT}/cache")
set(count "${TEST_ROOT}/builds")
set(fail "${TEST_ROOT}/FAIL")
file(WRITE "${source}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(FixtureDependencies NONE)
add_custom_target(fixture ALL COMMAND "${CMAKE_COMMAND}" "-DENTRY=${KOBALT_DEPENDENCY_ENTRY}"
    "-DCOUNT=${FIXTURE_COUNT}" "-DFAIL=${FIXTURE_FAIL}" -P "${CMAKE_CURRENT_SOURCE_DIR}/step.cmake")
]=])
file(WRITE "${source}/step.cmake" [=[
get_filename_component(key "${ENTRY}" NAME)
file(APPEND "${COUNT}" "${key}\n")
if(key STREQUAL "shared")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 2)
endif()
if(EXISTS "${FAIL}")
    message(FATAL_ERROR "Fixture build failed")
endif()
file(WRITE "${ENTRY}/install/lib/libfixture.a" "fixture")
]=])
function(settings key)
    file(WRITE "${TEST_ROOT}/settings-${key}.cmake"
        "set(KOBALT_DEPENDENCY_ENTRY [==[${cache}/${key}]==] CACHE STRING \"\" FORCE)\n"
        "set(FIXTURE_COUNT [==[${count}]==] CACHE STRING \"\" FORCE)\n"
        "set(FIXTURE_FAIL [==[${fail}]==] CACHE STRING \"\" FORCE)\n"
        "set(CMAKE_MAKE_PROGRAM [==[${MAKE_PROGRAM}]==] CACHE FILEPATH \"\" FORCE)\n")
endfunction()
file(WRITE "${TEST_ROOT}/build.cmake" "
include([==[${CACHE_SCRIPT}]==])
kobalt_dependency_set([==[${cache}]==] \"\${KEY}\" [==[${source}]==] \"${TEST_ROOT}/settings-\${KEY}.cmake\")
")
function(build key output)
    execute_process(COMMAND "${CMAKE_COMMAND}" -DKEY=${key} -P "${TEST_ROOT}/build.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
    set(${output} "${result}" PARENT_SCOPE)
    set(${output}_log "${log}" PARENT_SCOPE)
endfunction()
function(expect_builds expected)
    file(STRINGS "${count}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Expected builds [${expected}], got [${actual}]")
    endif()
endfunction()

# Two processes that need the same missing key: one builds, the other waits
# and reuses the published result.
settings(shared)
execute_process(COMMAND sh -c [=[
    "$1" -DKEY=shared -P "$2/build.cmake" > "$2/first.log" 2>&1 & first=$!
    sleep 0.5
    "$1" -DKEY=shared -P "$2/build.cmake" > "$2/second.log" 2>&1 & second=$!
    status=0
    wait "$first" || status=1
    wait "$second" || status=1
    exit "$status"
]=] fixture "${CMAKE_COMMAND}" "${TEST_ROOT}" RESULT_VARIABLE result)
expect("result EQUAL 0" "A concurrent dependency build failed")
expect_builds("shared")
file(READ "${TEST_ROOT}/first.log" first)
file(READ "${TEST_ROOT}/second.log" second)
set(logs "${first}${second}")
expect("logs MATCHES \"Waiting for another build of dependency set shared\"" "The second process did not wait for the lock")
expect("EXISTS \"${cache}/shared/complete\"" "A finished dependency set was not published")
expect("EXISTS \"${cache}/shared/install/lib/libfixture.a\"" "The published dependency set is incomplete")
build(shared result)
expect("result EQUAL 0" "A published dependency set could not be reused")
expect_builds("shared")

# A failed build is never published, and the next attempt builds it again.
settings(failing)
file(WRITE "${fail}" "")
build(failing result)
expect("NOT result EQUAL 0" "A failed dependency build reported success")
expect_builds("shared;failing")
expect("result_log MATCHES \"was not published\"" "A failed dependency build gave no reason: ${result_log}")
expect("NOT EXISTS \"${cache}/failing/complete\"" "A failed dependency build was published")
expect("NOT EXISTS \"${cache}/failing/install/lib/libfixture.a\"" "A failed dependency build installed the fixture")
file(REMOVE "${fail}")
file(WRITE "${cache}/failing/sentinel" "partial")
build(failing result)
expect("result EQUAL 0 AND EXISTS \"${cache}/failing/complete\"" "A failed dependency set was not rebuilt")
expect("EXISTS \"${cache}/failing/sentinel\"" "A partial build from the same recipes was not resumed")
expect_builds("shared;failing;failing")
file(READ "${cache}/failing/install/lib/libfixture.a" library)
expect("library STREQUAL \"fixture\"" "The resumed build did not install the fixture")

# A partial build from another recipe directory starts again.
settings(moved)
file(MAKE_DIRECTORY "${cache}/moved/project")
file(WRITE "${cache}/moved/project/CMakeCache.txt" "CMAKE_HOME_DIRECTORY:INTERNAL=${TEST_ROOT}/other\n")
file(WRITE "${cache}/moved/sentinel" "foreign")
build(moved result)
expect("result EQUAL 0 AND EXISTS \"${cache}/moved/complete\"" "A partial build from another checkout was not rebuilt")
expect("NOT EXISTS \"${cache}/moved/sentinel\"" "A partial build from another checkout was reused")
expect_builds("shared;failing;failing;moved")
file(READ "${cache}/moved/install/lib/libfixture.a" library)
expect("library STREQUAL \"fixture\"" "The new build did not install the fixture")

# Downloads are verified before they are published, and on every use.
set(downloads "${cache}/downloads")
file(WRITE "${TEST_ROOT}/good.archive" "archive")
file(SHA256 "${TEST_ROOT}/good.archive" good)
kobalt_dependency_archive("${downloads}" fixture "${TEST_ROOT}/good.archive" "${good}" archive)
expect("archive STREQUAL \"${downloads}/fixture-${good}.tar\" AND EXISTS \"${archive}\"" "A verified archive was not published")
file(WRITE "${archive}" "damaged")
kobalt_dependency_archive("${downloads}" fixture "${TEST_ROOT}/good.archive" "${good}" archive)
file(SHA256 "${archive}" actual)
expect("actual STREQUAL good" "A damaged cached archive was used")
# Simulate HTTP failures without contacting a server. Each attempt writes bytes
# so the next attempt can check that the failed download was removed.
file(WRITE "${TEST_ROOT}/script.cmake" [=[
cmake_minimum_required(VERSION 3.22)
include("${CACHE_SCRIPT}")
function(kobalt_download_once url partial result)
    if(EXISTS "${partial}")
        message(FATAL_ERROR "Previous attempt left a partial download")
    endif()
    file(APPEND "${downloads}/attempts" "x")
    file(SIZE "${downloads}/attempts" count)
    if(url STREQUAL "recover" AND count EQUAL 2)
        file(WRITE "${partial}" "archive")
        set(${result} "0;OK" PARENT_SCOPE)
    else()
        file(WRITE "${partial}" "partial")
        set(${result} "22;HTTP error" PARENT_SCOPE)
    endif()
endfunction()
kobalt_dependency_archive("${downloads}" fixture "${URL}" "${HASH}" archive)
]=])
set(script "${CMAKE_COMMAND}" "-DCACHE_SCRIPT=${CACHE_SCRIPT}" "-Ddownloads=${downloads}")
string(SHA256 wrong "different")
foreach(case "${TEST_ROOT}/good.archive|${wrong}|Bundled source checksum mismatch: fixture|0"
        "${TEST_ROOT}/missing.archive|${wrong}|Missing bundled source archive: fixture|0"
        "unavailable|${wrong}|Cannot download fixture|3"
        "recover|${wrong}|Downloaded source checksum mismatch: fixture|2")
    string(REPLACE "|" ";" case "${case}")
    list(GET case 0 url)
    list(GET case 1 hash)
    list(GET case 2 expected)
    list(GET case 3 expected_attempts)
    file(WRITE "${downloads}/attempts" "")
    execute_process(COMMAND ${script} "-DURL=${url}" "-DHASH=${hash}" -P "${TEST_ROOT}/script.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
    file(SIZE "${downloads}/attempts" attempts)
    expect("attempts EQUAL expected_attempts" "Unexpected attempt count for ${url}: ${attempts}, ${log}")
    expect("NOT result EQUAL 0" "An unverified archive was accepted: ${expected}")
    expect("log MATCHES \"${expected}\"" "Unexpected archive error: ${log}")
    expect("NOT EXISTS \"${downloads}/fixture-${hash}.tar\"" "An unverified archive was published")
endforeach()
file(REMOVE "${archive}")
file(WRITE "${downloads}/attempts" "")
execute_process(COMMAND ${script} -DURL=recover "-DHASH=${good}" -P "${TEST_ROOT}/script.cmake"
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
expect("result EQUAL 0" "Download did not recover: ${log}")
file(SHA256 "${archive}" actual)
expect("actual STREQUAL good" "Retry published incorrect bytes")
file(GLOB partial "${downloads}/*.partial")
expect("NOT partial" "A rejected archive left a partial download: ${partial}")
file(REMOVE_RECURSE "${TEST_ROOT}")
