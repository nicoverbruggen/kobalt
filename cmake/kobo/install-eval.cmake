# Copies an evaluation package onto a Kobo connected over USB.
#   cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader
#       -P cmake/kobo/install-eval.cmake
# Without options, Kobalt runs the timed scenarios and then the device checks,
# on a scratch profile. Optional: -DSCENARIO_FILTER=kosync. runs only matching
# scenarios (check. selects the device checks, also on a scratch profile), and
# -DREPEAT_SCALE=0.2 runs one repetition in five (at least one each).
# -DCHAPTER_VARIANTS=ON runs every scenario twice, with the book opened as a
# whole and in chapter mode.
if(NOT DEFINED PACKAGE OR NOT DEFINED DEVICE)
    message(FATAL_ERROR "PACKAGE and DEVICE are required")
endif()
if(NOT EXISTS "${PACKAGE}")
    message(FATAL_ERROR "No package at ${PACKAGE}. Build it with: bash cmake/kobo/build.sh qt5-eval")
endif()
if(NOT EXISTS "${DEVICE}/.kobo")
    message(FATAL_ERROR "${DEVICE} is not the storage of a Kobo")
endif()
if(EXISTS "${DEVICE}/.kobo/KoboRoot.tgz" OR EXISTS "${DEVICE}/.kobo/Kobo.tgz")
    message(FATAL_ERROR "The Kobo already has a pending update. Eject it, let it restart, and try again.")
endif()
if(DEFINED SCENARIO_FILTER AND NOT SCENARIO_FILTER MATCHES "^[a-z0-9.-]+$")
    message(FATAL_ERROR "SCENARIO_FILTER must be a scenario identifier or prefix")
endif()
# The device ignores a scale of zero, so a number must have a nonzero digit.
if(DEFINED REPEAT_SCALE AND (NOT REPEAT_SCALE MATCHES "^[0-9]+(\\.[0-9]+)?$" OR NOT REPEAT_SCALE MATCHES "[1-9]"))
    message(FATAL_ERROR "REPEAT_SCALE must be a positive number, such as 0.2 for one repetition in five")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/../install-evaluation.cmake")
kobalt_kobo_kit("${DEVICE}" kit)
kobalt_install_evaluation("${DEVICE}" "${PACKAGE}" "${kit}")
set(scenarios "${DEVICE}/.adds/kobalt/scenarios/scenarios.json")
if(DEFINED SCENARIO_FILTER)
    file(READ "${scenarios}" scenario_json)
    string(JSON scenario_json SET "${scenario_json}" filter "\"${SCENARIO_FILTER}\"")
    file(WRITE "${scenarios}" "${scenario_json}\n")
endif()
if(DEFINED REPEAT_SCALE)
    file(READ "${scenarios}" scenario_json)
    string(JSON scenario_json SET "${scenario_json}" repeat_scale "${REPEAT_SCALE}")
    file(WRITE "${scenarios}" "${scenario_json}\n")
endif()
if(CHAPTER_VARIANTS)
    file(READ "${scenarios}" scenario_json)
    string(JSON scenario_json SET "${scenario_json}" chapter_variants true)
    file(WRITE "${scenarios}" "${scenario_json}\n")
endif()
# Results from an earlier run must not pass for this one.
file(REMOVE "${DEVICE}/.adds/kobalt/diagnostics/scenarios.jsonl"
    "${DEVICE}/.adds/kobalt/diagnostics/scenarios-running.jsonl")
# Device checks change settings, bookmarks and highlights. When the run has
# them, Kobalt reads and writes this scratch profile instead of the
# reader's own, so each run starts from an empty one.
set(check_profile "${DEVICE}/.adds/kobalt/scenarios/profile")
file(REMOVE_RECURSE "${check_profile}")
file(MAKE_DIRECTORY "${check_profile}")
if(CMAKE_CURRENT_LIST_FILE STREQUAL CMAKE_SCRIPT_MODE_FILE)
    message(STATUS "Installed ${PACKAGE}. Eject the Kobo and let it restart. Then open "
        "\"Kobalt Benchmark\" in Kobalt and leave it alone. The scenarios start two seconds after "
        "the book opens and end with a notice. "
        "Collect the results with cmake/kobo/collect-eval.cmake.")
endif()
