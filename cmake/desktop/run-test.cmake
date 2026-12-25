# A launcher run owns this root so cancellation can remove only its scratch state.
if(NOT "$ENV{KOBALT_TEST_TMP_ROOT}" STREQUAL "")
    set(TEST_TMP_ROOT "$ENV{KOBALT_TEST_TMP_ROOT}")
endif()
# Own temporary files outside the test process: individual checks can exit or
# abort before their QTemporaryDir destructors run.
if(NOT EXISTS "${TEST_EXECUTABLE}" OR NOT IS_DIRECTORY "${TEST_TMP_ROOT}")
    message(FATAL_ERROR "A test executable and temporary root are required")
endif()
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef run)
set(work "${TEST_TMP_ROOT}/kobalt-regression-${run}")
# Fast checks default to 30 seconds. Integration matrices and the screenshot
# run pass longer limits. CTest leaves a cleanup margin outside this guard.
if(NOT DEFINED TEST_TIMEOUT)
    set(TEST_TIMEOUT 30)
endif()
if(EXISTS "${work}")
    message(FATAL_ERROR "Test temporary directory already exists: ${work}")
endif()
file(MAKE_DIRECTORY "${work}")
# Keep diagnostics capturable with Linux SDKs that otherwise log to the journal.
# Strict main-thread checks abort a test that blocks the main thread while the
# reader takes input (see src/support/main_thread.h). Set the variable to
# `trace` in the environment to list every violation instead.
set(strict "$ENV{KOBALT_STRICT_MAIN_THREAD}")
if(strict STREQUAL "")
    set(strict 1)
endif()
# Whole-book checks default to Accurate. CTest registers separate .hybrid
# cases with mode 2 and .fast cases with mode 1. Both run in the native CI suite.
set(chapter_mode "$ENV{KOBALT_CHAPTER_MODE}")
if(chapter_mode STREQUAL "")
    set(chapter_mode 0)
endif()
set(evidence "$ENV{KOBALT_VALIDATION_RUN}")
set(capture)
if(NOT evidence STREQUAL "" AND "$ENV{KOBALT_TEST_NAME}" MATCHES "^[A-Za-z0-9_.-]+$")
    set(ENV{KOBALT_GUARD_EVIDENCE} 1)
    set(capture ERROR_VARIABLE diagnostics ECHO_ERROR_VARIABLE)
endif()
# Each test has its own cmake -P process. Set its environment here so the
# timeout and exit status apply directly to the test executable.
set(ENV{TMPDIR} "${work}")
set(ENV{QT_FORCE_STDERR_LOGGING} 1)
set(ENV{KOBALT_STRICT_MAIN_THREAD} "${strict}")
set(ENV{KOBALT_CHAPTER_MODE} "${chapter_mode}")
execute_process(
    COMMAND "${TEST_EXECUTABLE}" ${TEST_ARGUMENTS}
    WORKING_DIRECTORY "${work}"
    RESULT_VARIABLE result
    ${capture}
    TIMEOUT ${TEST_TIMEOUT})
if(capture)
    set(check "missing")
    if(diagnostics MATCHES "KOBALT-GUARD-v1 ready")
        set(check "guard")
    elseif(EXISTS "${TEST_EXECUTABLE}")
        # A small unit executable may not link the main-thread guard at all.
        # A linked guard without its handshake is incomplete evidence.
        file(STRINGS "${TEST_EXECUTABLE}" marker LIMIT_COUNT 1 REGEX "KOBALT-GUARD-v1 ready")
        if(NOT marker)
            set(check "unlinked")
        endif()
    endif()
    set(record "native-v1\t${strict}\t${chapter_mode}\t${check}\t${result}\n")
    string(REGEX MATCHALL "KOBALT-GUARD-v1 violation [^\r\n]+" violations "${diagnostics}")
    foreach(event IN LISTS violations)
        string(REPLACE "KOBALT-GUARD-v1 violation " "" operation "${event}")
        string(APPEND record "main-thread\t${operation}\n")
    endforeach()
    file(WRITE "${evidence}/$ENV{KOBALT_TEST_NAME}/${run}.tsv" "${record}")
endif()
file(REMOVE_RECURSE "${work}")
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Regression test failed: ${result}")
endif()
