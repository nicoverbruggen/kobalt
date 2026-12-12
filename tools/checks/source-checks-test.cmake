# Checks source-checks.cmake on this tree and on a small planted tree.
cmake_minimum_required(VERSION 3.22)
if(NOT DEFINED TEST_TMP_ROOT)
    message(FATAL_ERROR "TEST_TMP_ROOT is required")
endif()
set(check "${CMAKE_CURRENT_LIST_DIR}/source-checks.cmake")

function(run_check root lists result_variable output_variable)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DROOT=${root}" "-DLISTS=${lists}" -P "${check}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(${result_variable} "${result}" PARENT_SCOPE)
    set(${output_variable} "${output}${error}" PARENT_SCOPE)
endfunction()

get_filename_component(tree "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
run_check("${tree}" "${CMAKE_CURRENT_LIST_DIR}" result output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The tree fails its own source checks:\n${output}")
endif()

set(scratch "${TEST_TMP_ROOT}/source-checks")
file(REMOVE_RECURSE "${scratch}")
# Each planted line follows lines that a naive line split would merge or group.
file(WRITE "${scratch}/src/app/planted.cpp" [=[#define JOIN(a, b) \
    a##b
int values[2] = { 1, 2 };

void Planted::save()
{
    // QSaveFile in a comment does not count.
    QSaveFile file(path);
    timer.setInterval(16);
    timer.start(0);
    widget->setProperty("reader_planted", true);
}

void Planted::wait(const char *reason)
{
    mainthread::AllowBlocking allow("planted wait");
    mainthread::AllowBlocking forwarded(reason);
}
]=])
file(WRITE "${scratch}/src/ui/clean.cpp" "void Clean::run() { QTimer::singleShot(250, this, [] {}); }\n")
file(WRITE "${scratch}/src/support/helper.h" [=[#include "platform/api/display.h"
#include <QtGui/QFont>
#include "support/../model/chapter.h"
]=])
file(WRITE "${scratch}/src/model/values.h" [=[#include "reading/planted.h"
#include <../engine/private.h>
#include "model/../app/window.h"
]=])
file(WRITE "${scratch}/src/publication/fonts.cpp" [=[#include "engine/font_defaults.h"
#include <../engine/private.h>
]=])
file(WRITE "${scratch}/src/render/example.cc" [=[#include "app/dialog.h"
#include <src/ui/controls/text.h>
#include "../storage/reader_storage.h"
#include "model/../hosts/kobo.h"
]=])
file(WRITE "${scratch}/src/settings/preferences.h" "#include \"engine/engine.h\"\n")
file(WRITE "${scratch}/src/app/host.cpp" "#include \"hosts/desktop/window.h\"\n")
file(WRITE "${scratch}/src/engine/blaze/adapter/example.cpp" "#include \"ui/controls/text.h\"\n")
file(WRITE "${scratch}/src/engine/planted.cpp" [=[#include "engine/planted.h"
// #include "reading/comment.h" does not count.
#include "reading/planted.h"
]=])
# A reading/ include above reading/ is not checked.
file(WRITE "${scratch}/src/app/above.cpp" "#include \"reading/above.h\"\n")
file(WRITE "${scratch}/src/ui/files.cpp" [=[void Files::save()
{
    QFile::remove(path);
    QFile::rename(path, target);
    QDir(path).removeRecursively();
    std::fopen(path, "wb");
    fopen(path, "a");
    fopen(path, "rb+");
    std::ofstream stream(path);
    QFile::copy(path, target);
    fopen(path, "r+");
    fopen(path, "rb");
}
]=])
file(WRITE "${scratch}/tools/probe.cpp" [=[mainthread::AllowBlocking allow("planted wait");
widget->setProperty("reader_tool_probe", true);
]=])
# The scanner reports each unlisted reader name only once.
foreach(dir IN ITEMS cmake platforms)
    file(WRITE "${scratch}/${dir}/probe.cpp"
        "mainthread::AllowBlocking allow(\"planted wait\");\n"
        "widget->setProperty(\"reader_${dir}_probe\", true);\n")
endforeach()
file(WRITE "${scratch}/src/ui/repairs.cpp" [=[
widget->property("reader_image_repairs");
widget->property("reader_mono_repairs");
widget->property("reader_colour_regions");
widget->property("reader_animation_direction");
widget->property("reader_page_turn");
widget->property("reader_progress_update");
widget->property("reader_full_flash");
widget->property("reader_refresh_backend");
widget->property("reader_regal_supported");
widget->property("reader_eclipse_supported");
]=])
file(WRITE "${scratch}/src/ui/swipes.cpp" [=[
widget->setProperty("reader_owns_swipes", true);
widget->property("reader_swipe_hold");
]=])
set(empty "${scratch}/empty")
foreach(list IN ITEMS storage-io blocking-reasons blocking-forwarders reader-properties short-timers
        reading-leaf)
    file(WRITE "${empty}/${list}.allow" "# Nothing is allowed.\n")
endforeach()
run_check("${scratch}" "${empty}" result output)
foreach(expected IN ITEMS
        "render includes undeclared module app: app/dialog.h"
        "render includes undeclared module ui: src/ui/controls/text.h"
        "render includes undeclared module storage: ../storage/reader_storage.h"
        "render includes undeclared module hosts: model/../hosts/kobo.h"
        "settings includes undeclared module engine: engine/engine.h"
        "app includes undeclared module hosts: hosts/desktop/window.h"
        "engine includes undeclared module ui: ui/controls/text.h"
        "unlisted reader_ name: `reader_image_repairs` at src/ui/repairs.cpp:1"
        "unlisted reader_ name: `reader_mono_repairs` at src/ui/repairs.cpp:2"
        "unlisted reader_ name: `reader_colour_regions` at src/ui/repairs.cpp:3"
        "unlisted reader_ name: `reader_animation_direction` at src/ui/repairs.cpp:4"
        "unlisted reader_ name: `reader_page_turn` at src/ui/repairs.cpp:5"
        "unlisted reader_ name: `reader_progress_update` at src/ui/repairs.cpp:6"
        "unlisted reader_ name: `reader_full_flash` at src/ui/repairs.cpp:7"
        "unlisted reader_ name: `reader_refresh_backend` at src/ui/repairs.cpp:8"
        "unlisted reader_ name: `reader_regal_supported` at src/ui/repairs.cpp:9"
        "unlisted reader_ name: `reader_eclipse_supported` at src/ui/repairs.cpp:10"
        "unlisted reader_ name: `reader_owns_swipes` at src/ui/swipes.cpp:1"
        "unlisted reader_ name: `reader_swipe_hold` at src/ui/swipes.cpp:2"
        "support includes external path platform/api/display.h at src/support/helper.h:1"
        "support includes external path QtGui/QFont at src/support/helper.h:2"
        "support includes external path support/../model/chapter.h at src/support/helper.h:3"
        "model includes external path reading/planted.h at src/model/values.h:1"
        "model includes external path ../engine/private.h at src/model/values.h:2"
        "model includes external path model/../app/window.h at src/model/values.h:3"
        "publication includes engine header engine/font_defaults.h at src/publication/fonts.cpp:1"
        "publication includes engine header ../engine/private.h at src/publication/fonts.cpp:2"
        "unlisted AllowBlocking reason: `planted wait` at tools/probe.cpp:1"
        "unlisted reader_ name: `reader_tool_probe` at tools/probe.cpp:2"
        "unlisted AllowBlocking reason: `planted wait` at cmake/probe.cpp:1"
        "unlisted reader_ name: `reader_cmake_probe` at cmake/probe.cpp:2"
        "unlisted AllowBlocking reason: `planted wait` at platforms/probe.cpp:1"
        "unlisted reader_ name: `reader_platforms_probe` at platforms/probe.cpp:2"
        "writes storage in app or UI code: src/app/planted.cpp:8 in Planted::save"
        "timer shorter than 100 ms: src/app/planted.cpp:9 in Planted::save"
        "unlisted reader_ name: `reader_planted` at src/app/planted.cpp:11"
        "unlisted AllowBlocking reason: `planted wait` at src/app/planted.cpp:16"
        "blocks with a reason from its caller: src/app/planted.cpp:17 in Planted::wait"
        "includes an unlisted reading/ header below reading/: `reading/planted.h` at src/engine/planted.cpp:3")
    string(FIND "${output}" "${expected}" position)
    if(result EQUAL 0 OR position EQUAL -1)
        message(FATAL_ERROR "Planted match not reported as `${expected}`:\n${output}")
    endif()
endforeach()
foreach(line RANGE 3 11)
    string(FIND "${output}" "writes storage in app or UI code: src/ui/files.cpp:${line} in Files::save" found)
    if(found LESS 0)
        message(FATAL_ERROR "Missed storage write on line ${line}: ${output}")
    endif()
endforeach()
if(output MATCHES "files.cpp:12 ")
    message(FATAL_ERROR "Read-only fopen reported as a write: ${output}")
endif()
if(output MATCHES "planted.cpp:(7|10)[^0-9]" OR output MATCHES "clean.cpp")
    message(FATAL_ERROR "A comment, a 0 ms timer or a 250 ms timer was reported:\n${output}")
endif()
if(output MATCHES "reading/(comment|above)\\.h")
    message(FATAL_ERROR "A reading/ include in a comment or above reading/ was reported:\n${output}")
endif()

foreach(dir IN ITEMS cmake platforms)
    file(WRITE "${scratch}/${dir}/probe.cpp" "widget->setProperty(\"reader_tool_probe\", true);\n")
endforeach()

file(WRITE "${scratch}/src/ui/repairs.cpp" "auto page = pageRefreshContent(widget);\nauto refresh = takeReaderRefresh(widget);\n")
file(WRITE "${scratch}/src/ui/swipes.cpp" "auto owned = WidgetTraits::ownsSwipes(widget);\n")
file(WRITE "${scratch}/src/support/helper.h" [=[#include "support/diagnostics.h"
#include "qt_compat.h"
#include <QtCore/QObject>
#include <sys/stat.h>
]=])
file(WRITE "${scratch}/src/model/values.h" [=[#include "model/chapter.h"
#include "logical_word_counter.h"
#include <QChar>
#include <QtCore/QVector>
// #include "reading/comment.h"
]=])
file(WRITE "${scratch}/src/publication/fonts.cpp" [=[#include "font_limits.h"
]=])
file(WRITE "${scratch}/src/render/example.cc" "#include \"model/page_turn_animation.h\"\n")
file(WRITE "${scratch}/src/settings/preferences.h" "#include \"support/page_labels.h\"\n")
file(WRITE "${scratch}/src/app/host.cpp" "#include \"platform/api/reader_host_services.h\"\n")
file(WRITE "${scratch}/src/engine/blaze/adapter/example.cpp" "#include \"publication/location.h\"\n")
set(lists "${scratch}/lists")
file(WRITE "${lists}/storage-io.allow" "src/app/planted.cpp|Planted::save|Fixture.\nsrc/ui/files.cpp|Files::save|Fixture.\n")
file(WRITE "${lists}/short-timers.allow" "src/app/planted.cpp|Planted::save|Fixture.\n")
file(WRITE "${lists}/blocking-forwarders.allow" "src/app/planted.cpp|Planted::wait|Fixture.\n")
file(WRITE "${lists}/blocking-reasons.allow" "planted wait\n")
file(WRITE "${lists}/reader-properties.allow" "reader_planted|Fixture.\nreader_tool_probe|Fixture.\n")
file(WRITE "${lists}/reading-leaf.allow" "reading/planted.h\n")
# Even an allowlist entry cannot authorize a reverse dependency.
run_check("${scratch}" "${lists}" result output)
if(result EQUAL 0 OR NOT output MATCHES "engine includes undeclared module reading"
        OR output MATCHES "unlisted reading/ header|allowlist entry without a use")
    message(FATAL_ERROR "The module check must independently reject the reverse dependency:\n${output}")
endif()
file(WRITE "${scratch}/src/engine/planted.cpp" "#include \"engine/planted.h\"\n")
file(WRITE "${lists}/reading-leaf.allow" "")

run_check("${scratch}" "${lists}" result output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Allowlisted matches failed:\n${output}")
endif()

file(APPEND "${lists}/storage-io.allow" "src/app/planted.cpp|Planted::gone|Fixture.\n")
file(APPEND "${lists}/blocking-reasons.allow" "gone wait\n")
file(APPEND "${lists}/reader-properties.allow" "reader_gone|Fixture.\n")
file(APPEND "${lists}/reading-leaf.allow" "reading/gone.h\n")
run_check("${scratch}" "${lists}" result output)
foreach(expected IN ITEMS "remove it: src/app/planted.cpp|Planted::gone" "without a use, remove it: gone wait"
        "remove it: reader_gone" "remove it: reading/gone.h")
    string(FIND "${output}" "${expected}" position)
    if(result EQUAL 0 OR position EQUAL -1)
        message(FATAL_ERROR "Stale allowlist entry not reported as `${expected}`:\n${output}")
    endif()
endforeach()
file(WRITE "${lists}/reader-properties.allow" "reader_planted\n")
run_check("${scratch}" "${lists}" result output)
if(result EQUAL 0 OR NOT output MATCHES "expected `name\\|meaning`: reader_planted")
    message(FATAL_ERROR "A reader_ name without a meaning passed:\n${output}")
endif()
file(REMOVE_RECURSE "${scratch}")
message(STATUS "Source checks report planted and stale matches")
