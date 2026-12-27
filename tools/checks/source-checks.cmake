# Source checks that keep known regressions out of the reader. Checks with exceptions
# compare their matches with an allowlist next to this script. They fail on a
# new match or on an allowlist entry that no longer matches.
#
#   storage-io.allow         app and UI code that writes storage itself
#   blocking-reasons.allow   reasons named by mainthread::AllowBlocking scopes
#   blocking-forwarders.allow  scopes whose reason comes from a caller
#   reader-properties.allow  "reader_*" names with their meaning
#   short-timers.allow       app and UI timers shorter than 100 ms
#   reading-leaf.allow       reading/ headers that the lower folders may include
#   storage-reports.allow    storage helpers that write without a main-thread report
#   test-waits.allow         tests that wait for a fixed time of 100 ms or more
#   adapter-switches.allow   shared Kobo code that differs per Qt version
#
# A change to an allowlist is a decision for the user. Run:
#
#   cmake -P tools/checks/source-checks.cmake
#
# ROOT selects another source tree and LISTS another allowlist folder; the
# self-test in source-checks-test.cmake uses both.
cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/source-scan.cmake")
if(NOT DEFINED ROOT)
    get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
endif()
if(NOT DEFINED LISTS)
    set(LISTS "${CMAKE_CURRENT_LIST_DIR}")
endif()
set(problems)
kobalt_list_sources("${ROOT}" "src/app;src/ui" interface_sources)
kobalt_list_sources("${ROOT}" "src;tools;platforms;cmake" product_sources)
kobalt_list_sources("${ROOT}" "tests/integration/kindle" kindle_tests)
set(host_and_product_sources ${product_sources} ${kindle_tests})
kobalt_list_sources("${ROOT}" "src;tools;platforms;cmake;tests" all_sources)

# Storage writes belong behind the storage helpers, which report themselves to
# the main-thread guard and run on a writer thread.
string(CONCAT storage_write
    "writeJson[ \t]*\\(|QSaveFile|QSettings|QSql[A-Z][A-Za-z]*|storage::checkpointProfile[ \t]*\\("
    "|\\.open[ \t]*\\([ \t]*(QIODevice|QFile)::(WriteOnly|Append|ReadWrite)"
    "|QFile::(remove|rename|copy)[ \t]*\\(|removeRecursively[ \t]*\\("
    "|std::ofstream([^A-Za-z0-9_]|$)"
    "|(^|[^A-Za-z0-9_])fopen[ \t]*\\([^,]*,[ \t]*\"([wa]|rb?\\+)")
kobalt_scan("${ROOT}" "${interface_sources}" "${storage_write}" hits)
kobalt_check_sites("writes storage in app or UI code" "${hits}" "${LISTS}/storage-io.allow" problems)

# Each AllowBlocking scope names why the main thread may wait. A literal reason
# must be listed. A scope that takes its reason from a caller must be listed as
# a forwarder, and the reasons its callers pass must be listed too.
kobalt_scan("${ROOT}" "${host_and_product_sources}"
    "AllowBlocking[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*[({][ \t]*([^)}]*[^ \t)}])" hits)
set(literal_hits)
set(forwarding_hits)
foreach(hit IN LISTS hits)
    if(hit MATCHES "^(.*)\\|\"([^\"]*)\"$")
        list(APPEND literal_hits "${CMAKE_MATCH_1}|${CMAKE_MATCH_2}")
    else()
        list(APPEND forwarding_hits "${hit}")
    endif()
endforeach()
kobalt_check_sites("blocks with a reason from its caller" "${forwarding_hits}"
    "${LISTS}/blocking-forwarders.allow" problems)
kobalt_read_allowlist("${LISTS}/blocking-reasons.allow" reasons)
foreach(hit IN LISTS literal_hits)
    string(REGEX MATCH "^([^|]+)\\|([^|]+)\\|([0-9]+)\\|(.*)$" ignored "${hit}")
    if(NOT CMAKE_MATCH_4 IN_LIST reasons)
        list(APPEND problems "unlisted AllowBlocking reason: `${CMAKE_MATCH_4}` at ${CMAKE_MATCH_1}:${CMAKE_MATCH_3}")
    endif()
endforeach()
# A forwarded reason appears only as a string literal at its caller.
set(product_text "")
foreach(source IN LISTS product_sources)
    file(READ "${ROOT}/${source}" text)
    string(APPEND product_text "${text}")
endforeach()
foreach(reason IN LISTS reasons)
    string(FIND "${product_text}" "\"${reason}\"" position)
    if(position EQUAL -1)
        list(APPEND problems "AllowBlocking reason without a use, remove it: ${reason}")
    endif()
endforeach()

# "reader_*" names pass refresh intent and roles between the reader, the
# platform adapters and the tests through Qt properties. A typo reads as false
# and fails silently, so every name must be listed.
kobalt_scan("${ROOT}" "${all_sources}" "\"(reader_[A-Za-z0-9_]+)\"" hits ALL_QUOTED)
kobalt_check_names("unlisted reader_ name" "${hits}" "${LISTS}/reader-properties.allow" problems MEANINGS)
foreach(hit IN LISTS hits)
    string(REGEX MATCH "^([^|]+)\\|[^|]+\\|([0-9]+)\\|(.*)$" ignored "${hit}")
    if((CMAKE_MATCH_3 STREQUAL "reader_dark" OR CMAKE_MATCH_3 STREQUAL "reader_native_colors")
            AND NOT CMAKE_MATCH_1 STREQUAL "src/ui/style/widget_theme.h")
        list(APPEND problems "use WidgetTheme for ${CMAKE_MATCH_3} at ${CMAKE_MATCH_1}:${CMAKE_MATCH_2}")
    endif()
endforeach()

# Timers shorter than 100 ms wake the device often. 0 ms, which defers work
# to the next event loop pass, is allowed.
kobalt_scan("${ROOT}" "${interface_sources}"
    "(singleShot|setInterval|[.>]start)[ \t]*\\([ \t]*([1-9][0-9]?)[ \t]*[,)]" hits)
kobalt_check_sites("timer shorter than 100 ms" "${hits}" "${LISTS}/short-timers.allow" problems)

# A storage helper that replaces or syncs a file waits for the storage. It must
# report that to the main-thread guard in the same function, or be listed.
kobalt_list_sources("${ROOT}" "src/storage" storage_sources)
kobalt_scan("${ROOT}" "${storage_sources}"
    "(QSaveFile[ \t]+[A-Za-z_]|::rename(at)?[ \t]*\\(|::f(data)?sync[ \t]*\\()" hits)
kobalt_scan("${ROOT}" "${storage_sources}" "(mainthread::(BlockingOperation|blocking))[^A-Za-z]" reports)
set(reported)
foreach(report IN LISTS reports)
    string(REGEX MATCH "^[^|]+\\|[^|]+" key "${report}")
    list(APPEND reported "${key}")
endforeach()
set(unreported)
foreach(hit IN LISTS hits)
    string(REGEX MATCH "^[^|]+\\|[^|]+" key "${hit}")
    if(NOT key IN_LIST reported)
        list(APPEND unreported "${hit}")
    endif()
endforeach()
kobalt_check_sites("writes storage without a main-thread report" "${unreported}"
    "${LISTS}/storage-reports.allow" problems)

# A fixed wait makes a test slow, and it fails on a busy machine. Wait for the
# state instead. A listed test checks that nothing happens in that time, or
# imitates a hold.
kobalt_list_sources("${ROOT}" "tests" test_sources)
set(milliseconds "[1-9][0-9][0-9]+")
set(seconds "[1-9][0-9]*")
string(CONCAT fixed_wait
    "(^|[^A-Za-z0-9_])((qWait|msleep|sleep_for|drainEvents|runFor|QThread::sleep)[ \t]*\\([ \t]*("
    "${milliseconds}(ms|[uUlL]*)|${seconds}s"
    "|(std::chrono::)?milliseconds[ \t]*[({][ \t]*${milliseconds}"
    "|(std::chrono::)?seconds[ \t]*[({][ \t]*${seconds})"
    "|QThread::sleep[ \t]*\\([ \t]*${seconds}[uUlL]*)[ \t]*[)}]")
kobalt_scan("${ROOT}" "${test_sources}" "${fixed_wait}" hits)
kobalt_check_sites("test waits for a fixed time of 100 ms or more" "${hits}"
    "${LISTS}/test-waits.allow" problems)

# The Kobo adapters for Qt 5 and Qt 6 stay separate. Neither uses the other,
# and no allowlist can permit it. Shared Kobo code does not choose between them
# either: the listed functions predate this check, and the list only shrinks.
foreach(pair IN ITEMS "5;6" "6;5")
    list(GET pair 0 own)
    list(GET pair 1 other)
    kobalt_list_sources("${ROOT}" "src/hosts/kobo/nickel-qt${own}" adapter_sources)
    kobalt_scan("${ROOT}" "${adapter_sources}" "(nickel-qt${other}/|nickel_qt${other}([^A-Za-z0-9_]|$))" hits)
    foreach(hit IN LISTS hits)
        string(REGEX MATCH "^([^|]+)\\|([^|]+)\\|([0-9]+)" ignored "${hit}")
        list(APPEND problems "the Qt ${own} adapter uses the Qt ${other} adapter: ${CMAKE_MATCH_1}:${CMAKE_MATCH_3}")
    endforeach()
endforeach()
kobalt_list_sources("${ROOT}" "src/hosts/kobo/common;src/hosts/kobo/display" shared_kobo_sources)
string(CONCAT shared_switch
    "(#[ \t]*(if|elif)[ \t(]+[^\n]*QT_VERSION([^A-Za-z0-9_]|$)"
    "|QT_VERSION[ \t]*([=!]|<[^<]|>[^>]|[<>]$)|[^<>]([<>]=?|[!=]=)[ \t]*QT_VERSION([^A-Za-z0-9_]|$)"
    "|QT_VERSION_MAJOR|KOBALT_QT_MAJOR|nickel-qt[56]/|(^|[^A-Za-z0-9_])nickel_qt[56]([^A-Za-z0-9_]|$))")
kobalt_scan("${ROOT}" "${shared_kobo_sources}" "${shared_switch}" hits)
kobalt_check_sites("shared Kobo code differs per Qt version" "${hits}"
    "${LISTS}/adapter-switches.allow" problems)

# engine, storage, render, platform, ui, publication and support sit below
# reading/. They may include only the listed reading/ headers, which hold
# plain types and need nothing else from reading/.
kobalt_list_sources("${ROOT}"
    "src/engine;src/storage;src/render;src/platform;src/ui;src/publication;src/settings;src/support" lower_sources)
kobalt_scan("${ROOT}" "${lower_sources}" "#[ \t]*include[ \t]*[<\"](reading/[^\">]+)[\">]" hits)
kobalt_check_names("includes an unlisted reading/ header below reading/" "${hits}"
    "${LISTS}/reading-leaf.allow" problems)

# Consumers still include headers relative to src/. Keep the two Qt Core
# modules independent even when another target supplies that search path.
set(model_paths "model|QtCore")
set(support_paths "support|QtCore|sys")
# Existing Qt Core includes can keep their short names. Require QtCore/ for
# new ones so the check can identify the module without an installed Qt SDK.
set(bare_qt_core_headers
    QByteArray QChar QCoreApplication QDateTime QDir QElapsedTimer QFile QFileInfo
    QJsonArray QJsonDocument QJsonObject QLocale QMutex QMutexLocker QObject QPair
    QPointer QRegularExpression QSaveFile QSet QSize QString QStringList QThread
    QTimer QVector QWaitCondition QtGlobal)
foreach(module IN ITEMS model support)
    kobalt_list_sources("${ROOT}" "src/${module}" module_sources)
    kobalt_scan("${ROOT}" "${module_sources}" "#[ \t]*include[ \t]*[<\"]([^\">]+)[\">]" hits)
    foreach(hit IN LISTS hits)
        string(REPLACE "|" ";" fields "${hit}")
        list(GET fields 0 source)
        list(GET fields 2 line)
        list(GET fields 3 header)
        if(header MATCHES "(^|/)[.][.](/|$)" OR
                (header MATCHES "/" AND NOT header MATCHES "^(${${module}_paths})/"))
            list(APPEND problems "${module} includes external path ${header} at ${source}:${line}")
        elseif(header MATCHES "^(Q[^/]*|q[a-z0-9]+(_p)?[.]h)$"
                AND NOT header IN_LIST bare_qt_core_headers)
            list(APPEND problems
                "${module} uses bare Qt header ${header} at ${source}:${line}. Use QtCore/ for new Qt Core includes.")
        endif()
    endforeach()
endforeach()

kobalt_list_sources("${ROOT}" "src/publication" publication_sources)
kobalt_scan("${ROOT}" "${publication_sources}" "#[ \t]*include[ \t]*[<\"](([^\">]*/)?engine/[^\">]+)[\">]" hits)
foreach(hit IN LISTS hits)
    string(REPLACE "|" ";" fields "${hit}")
    list(GET fields 0 source)
    list(GET fields 2 line)
    list(GET fields 3 header)
    list(APPEND problems "publication includes engine header ${header} at ${source}:${line}")
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/modules.cmake")
kobalt_check_modules("${ROOT}" "${host_and_product_sources}" problems)

if(problems)
    list(REMOVE_DUPLICATES problems)
    set(report "")
    foreach(problem IN LISTS problems)
        string(APPEND report "\n  ${problem}")
    endforeach()
    message(FATAL_ERROR "Source checks:${report}\n"
        "Fix the code, or ask the user before adding an allowlist entry in ${LISTS}. "
        "See doc/validation.md#source-checks.")
endif()
message(STATUS "Source checks: only allowlisted matches")
