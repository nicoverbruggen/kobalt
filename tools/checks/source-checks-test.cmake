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
#include <QWidget>
#include "qimage.h"
]=])
file(WRITE "${scratch}/src/model/values.h" [=[#include "reading/planted.h"
#include <../engine/private.h>
#include "model/../app/window.h"
#  include <QImage>
#include "QWidget"
#include <QtGui>
#include <QJsonValue>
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
file(WRITE "${scratch}/src/platform/api/window_presentation.h" "#include \"render/sleep_frame.h\"\n")
# Only the host files compiled into kobalt_platform have its narrower dependencies.
file(WRITE "${scratch}/src/hosts/desktop/window.h" "#pragma once\n")
file(WRITE "${scratch}/src/hosts/desktop/dialogs/menu.h" "#pragma once\n")
file(WRITE "${scratch}/src/hosts/desktop/window.cpp" [=[#include "app/reader_window.h"
#include "window.h"
#include "dialogs/menu.h"
]=])
file(WRITE "${scratch}/src/hosts/desktop/display.cpp" [=[#include "app/reader_window.h"
#include "window.h"
#include "dialogs/menu.h"
#include "dialogs/../window.h"
]=])
file(WRITE "${scratch}/src/hosts/shared/native_image.cpp" "#include \"reading/reader_session.h\"\n")
file(WRITE "${scratch}/src/hosts/shared/device-loopback.cpp" "#include \"ui/controls/text.h\"\n")
file(WRITE "${scratch}/src/hosts/kobo/common/native_image.cpp" "#include \"storage/record_writer.h\"\n")
file(WRITE "${scratch}/src/hosts/kobo/common/loopback.cpp" "#include \"hosts/desktop/window.h\"\n")
file(WRITE "${scratch}/src/ui/keyboard.cpp" [=[
widget->property("reader_keyboard_widget");
widget->property("reader_keyboard_bounds");
widget->property("reader_keyboard_editor_bounds");
widget->property("reader_native_keyboard_editor");
]=])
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
file(WRITE "${scratch}/src/ui/navigation.cpp" [=[
widget->property("reader_controls_opening");
widget->property("reader_navigation_bar");
widget->property("reader_navigation_dismissal");
widget->property("reader_navigation_dismissal_plain");
widget->property("reader_partial_controls");
widget->property("reader_plain_controls");
]=])
file(WRITE "${scratch}/tests/integration/kindle/qpa/probe.cpp" [=[mainthread::AllowBlocking allow("planted wait");
widget->setProperty("reader_kindle_probe", true);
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
widget->property("reader_group_end");
]=])
file(WRITE "${scratch}/src/ui/transition.cpp" [=[
widget->property("reader_transition_save_failed");
]=])
file(WRITE "${scratch}/src/ui/handoff.cpp" [=[
widget->property("reader_preparing_handoff");
widget->property("reader_preparing_wake");
widget->property("reader_sleep_handoff");
widget->property("reader_sleep_clean_pending");
widget->property("reader_exit_clean_pending");
]=])
file(WRITE "${scratch}/src/ui/cutout.cpp" [=[
widget->property("reader_safe_top");
]=])
file(WRITE "${scratch}/src/ui/zen.cpp" [=[
widget->property("reader_hold_step");
widget->property("reader_hold_step_ms");
]=])
file(WRITE "${scratch}/src/ui/font_selection.cpp" [=[
widget->property("reader_font_family");
]=])
file(WRITE "${scratch}/src/ui/widget_roles.cpp" [=[
widget->property("reader_arrow_only");
widget->property("reader_entry");
widget->property("reader_return_divider");
widget->property("reader_standard_modal");
widget->property("reader_tab_icon");
widget->property("reader_tab_label");
]=])
file(WRITE "${scratch}/src/ui/annotation.cpp" [=[
widget->property("reader_annotation_regions");
widget->setProperty("reader_annotation_repairs", repairs);
widget->property("reader_palette_regions");
widget->setProperty("reader_palette_repairs", repairs);
widget->setProperty("reader_annotation_drag", true);
]=])
file(WRITE "${scratch}/src/ui/swipes.cpp" [=[
widget->setProperty("reader_owns_swipes", true);
widget->property("reader_swipe_hold");
]=])
file(WRITE "${scratch}/src/ui/actions.cpp" [=[
button->setProperty("reader_primary_action", true);
button->property("reader_invert_pressed");
button->property("reader_modal_left_rule");
]=])
file(WRITE "${scratch}/src/ui/theme.cpp" [=[
widget->setProperty("reader_dark", false);
frame->property("reader_native_colors");
copyProperties(widget, { "reader_planted", "reader_dark" });
copyProperties(widget, { "reader_planted", "reader_second_typo" });
copyProperties(widget, { "reader_dark", "reader_native_colors" });
]=])
file(WRITE "${scratch}/src/storage/files.cpp" [=[#include <QSaveFile>
bool reportedWrite(const QString &path)
{
    mainthread::BlockingOperation wait("planted write");
    QSaveFile file(path);
    return ::fsync(descriptor) == 0;
}

bool hiddenWrite(const QString &path)
{
    QSaveFile file(path);
    return true;
}

bool hiddenRename()
{
    return ::rename(from, to) == 0;
}
]=])
file(WRITE "${scratch}/tests/unit/waits.cpp" [=[void waits()
{
    QTest::qWait(99);
    QTest::qWait(100);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    std::this_thread::sleep_for(std::chrono::seconds(1));
    QThread::msleep(20);
    child.waitForFinished(5000);
    std::this_thread::sleep_for(99ms);
    std::this_thread::sleep_for(100ms);
    std::this_thread::sleep_for(1s);
    std::this_thread::sleep_for(150us);
    QThread::sleep(1);
    std::this_thread::sleep_for(0s);
    QThread::sleep(250ms);
    QThread::sleep(50ms);
    QThread::sleep(std::chrono::seconds{1});
    QThread::msleep(150UL);
    QThread::sleep(1u);
    check(); // Replaces QThread::sleep(1).
}
]=])
file(WRITE "${scratch}/src/hosts/kobo/nickel-qt5/reader.cpp" "#include \"../nickel-qt6/reader.h\"\n")
file(WRITE "${scratch}/src/hosts/kobo/nickel-qt6/reader.cpp" "using namespace kobalt::nickel_qt5;\n")
file(WRITE "${scratch}/src/hosts/kobo/common/shared.cpp" [=[#include "../nickel-qt5/refresh.h"
int target = QT_VERSION >> 16;
void choose()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#endif
#if QT_VERSION_CHECK(6, 0, 0) <= QT_VERSION
    kobalt::nickel_qt5::start();
    kobalt::nickel_qt6::start();
    stream << QT_VERSION;
    namespace alias = fake_nickel_qt5;
    int version = QT_VERSION; // Used by nickel_qt6.
#elif (QT_VERSION >> 16) == 5
#elif (QT_VERSION) >= QT_VERSION_CHECK(6, 0, 0)
#endif
    if (QT_VERSION <
        QT_VERSION_CHECK(6, 0, 0)) return;
    if (QT_VERSION >
        QT_VERSION_CHECK(5, 2, 0)) return;
}
]=])
set(empty "${scratch}/empty")
foreach(list IN ITEMS storage-io blocking-reasons blocking-forwarders reader-properties short-timers
        reading-leaf storage-reports test-waits adapter-switches)
    file(WRITE "${empty}/${list}.allow" "# Nothing is allowed.\n")
endforeach()
run_check("${scratch}" "${empty}" result output)
foreach(accepted IN ITEMS "in reportedWrite" "waits.cpp:3 " "waits.cpp:7 " "waits.cpp:8 " "waits.cpp:9 "
        "waits.cpp:12 " "waits.cpp:14 " "waits.cpp:16 " "waits.cpp:20 "
        "shared.cpp:2 " "shared.cpp:10 " "shared.cpp:11 " "shared.cpp:12 ")
    string(FIND "${output}" "${accepted}" position)
    if(NOT position EQUAL -1)
        message(FATAL_ERROR "The check reported allowed code `${accepted}`:\n${output}")
    endif()
endforeach()
foreach(expected IN ITEMS
        "writes storage without a main-thread report: src/storage/files.cpp:11 in hiddenWrite"
        "writes storage without a main-thread report: src/storage/files.cpp:17 in hiddenRename"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:4 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:5 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:6 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:10 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:11 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:13 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:15 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:17 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:18 in waits"
        "test waits for a fixed time of 100 ms or more: tests/unit/waits.cpp:19 in waits"
        "the Qt 5 adapter uses the Qt 6 adapter: src/hosts/kobo/nickel-qt5/reader.cpp:1"
        "the Qt 6 adapter uses the Qt 5 adapter: src/hosts/kobo/nickel-qt6/reader.cpp:1"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:1 in (file scope)"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:5 in choose"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:7 in choose"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:8 in choose"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:9 in choose"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:13 in choose"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:14 in choose"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:16 in choose"
        "shared Kobo code differs per Qt version: src/hosts/kobo/common/shared.cpp:18 in choose"
        "unlisted reader_ name: `reader_controls_opening` at src/ui/navigation.cpp:1"
        "unlisted reader_ name: `reader_navigation_bar` at src/ui/navigation.cpp:2"
        "unlisted reader_ name: `reader_navigation_dismissal` at src/ui/navigation.cpp:3"
        "unlisted reader_ name: `reader_navigation_dismissal_plain` at src/ui/navigation.cpp:4"
        "unlisted reader_ name: `reader_partial_controls` at src/ui/navigation.cpp:5"
        "unlisted reader_ name: `reader_plain_controls` at src/ui/navigation.cpp:6"
        "render includes undeclared module app: app/dialog.h"
        "render includes undeclared module ui: src/ui/controls/text.h"
        "render includes undeclared module storage: ../storage/reader_storage.h"
        "render includes undeclared module hosts: model/../hosts/kobo.h"
        "settings includes undeclared module engine: engine/engine.h"
        "app includes undeclared module hosts: hosts/desktop/window.h"
        "platform includes undeclared module render: render/sleep_frame.h at src/platform/api/window_presentation.h"
        "platform includes undeclared module app: app/reader_window.h"
        "platform includes undeclared module reading: reading/reader_session.h"
        "platform includes undeclared module ui: ui/controls/text.h"
        "platform includes undeclared module storage: storage/record_writer.h"
        "platform includes undeclared module hosts: hosts/desktop/window.h"
        "platform includes undeclared module hosts: window.h at src/hosts/desktop/display.cpp"
        "platform includes undeclared module hosts: dialogs/menu.h at src/hosts/desktop/display.cpp"
        "platform includes undeclared module hosts: dialogs/../window.h at src/hosts/desktop/display.cpp"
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
        "unlisted reader_ name: `reader_group_end` at src/ui/repairs.cpp:11"
        "unlisted reader_ name: `reader_transition_save_failed` at src/ui/transition.cpp:1"
        "unlisted reader_ name: `reader_preparing_handoff` at src/ui/handoff.cpp:1"
        "unlisted reader_ name: `reader_preparing_wake` at src/ui/handoff.cpp:2"
        "unlisted reader_ name: `reader_sleep_handoff` at src/ui/handoff.cpp:3"
        "unlisted reader_ name: `reader_sleep_clean_pending` at src/ui/handoff.cpp:4"
        "unlisted reader_ name: `reader_exit_clean_pending` at src/ui/handoff.cpp:5"
        "unlisted reader_ name: `reader_safe_top` at src/ui/cutout.cpp:1"
        "unlisted reader_ name: `reader_hold_step` at src/ui/zen.cpp:1"
        "unlisted reader_ name: `reader_hold_step_ms` at src/ui/zen.cpp:2"
        "unlisted reader_ name: `reader_font_family` at src/ui/font_selection.cpp:1"
        "unlisted reader_ name: `reader_arrow_only` at src/ui/widget_roles.cpp:1"
        "unlisted reader_ name: `reader_entry` at src/ui/widget_roles.cpp:2"
        "unlisted reader_ name: `reader_return_divider` at src/ui/widget_roles.cpp:3"
        "unlisted reader_ name: `reader_standard_modal` at src/ui/widget_roles.cpp:4"
        "unlisted reader_ name: `reader_tab_icon` at src/ui/widget_roles.cpp:5"
        "unlisted reader_ name: `reader_tab_label` at src/ui/widget_roles.cpp:6"
        "unlisted reader_ name: `reader_annotation_regions` at src/ui/annotation.cpp:1"
        "unlisted reader_ name: `reader_annotation_repairs` at src/ui/annotation.cpp:2"
        "unlisted reader_ name: `reader_palette_regions` at src/ui/annotation.cpp:3"
        "unlisted reader_ name: `reader_palette_repairs` at src/ui/annotation.cpp:4"
        "unlisted reader_ name: `reader_annotation_drag` at src/ui/annotation.cpp:5"
        "unlisted reader_ name: `reader_owns_swipes` at src/ui/swipes.cpp:1"
        "unlisted reader_ name: `reader_swipe_hold` at src/ui/swipes.cpp:2"
        "unlisted reader_ name: `reader_primary_action` at src/ui/actions.cpp:1"
        "unlisted reader_ name: `reader_invert_pressed` at src/ui/actions.cpp:2"
        "unlisted reader_ name: `reader_modal_left_rule` at src/ui/actions.cpp:3"
        "use WidgetTheme for reader_dark at src/ui/theme.cpp:1"
        "use WidgetTheme for reader_native_colors at src/ui/theme.cpp:2"
        "use WidgetTheme for reader_dark at src/ui/theme.cpp:3"
        "unlisted reader_ name: `reader_second_typo` at src/ui/theme.cpp:4"
        "use WidgetTheme for reader_dark at src/ui/theme.cpp:5"
        "use WidgetTheme for reader_native_colors at src/ui/theme.cpp:5"
        "support includes external path platform/api/display.h at src/support/helper.h:1"
        "support includes external path QtGui/QFont at src/support/helper.h:2"
        "support includes external path support/../model/chapter.h at src/support/helper.h:3"
        "support uses bare Qt header QWidget at src/support/helper.h:4"
        "support uses bare Qt header qimage.h at src/support/helper.h:5"
        "unlisted reader_ name: `reader_keyboard_widget` at src/ui/keyboard.cpp:1"
        "unlisted reader_ name: `reader_keyboard_bounds` at src/ui/keyboard.cpp:2"
        "unlisted reader_ name: `reader_keyboard_editor_bounds` at src/ui/keyboard.cpp:3"
        "unlisted reader_ name: `reader_native_keyboard_editor` at src/ui/keyboard.cpp:4"
        "model includes external path reading/planted.h at src/model/values.h:1"
        "model includes external path ../engine/private.h at src/model/values.h:2"
        "model includes external path model/../app/window.h at src/model/values.h:3"
        "model uses bare Qt header QImage at src/model/values.h:4"
        "model uses bare Qt header QWidget at src/model/values.h:5"
        "model uses bare Qt header QtGui at src/model/values.h:6"
        "model uses bare Qt header QJsonValue at src/model/values.h:7"
        "publication includes engine header engine/font_defaults.h at src/publication/fonts.cpp:1"
        "publication includes engine header ../engine/private.h at src/publication/fonts.cpp:2"
        "unlisted AllowBlocking reason: `planted wait` at tools/probe.cpp:1"
        "unlisted reader_ name: `reader_tool_probe` at tools/probe.cpp:2"
        "unlisted AllowBlocking reason: `planted wait` at cmake/probe.cpp:1"
        "unlisted reader_ name: `reader_cmake_probe` at cmake/probe.cpp:2"
        "unlisted AllowBlocking reason: `planted wait` at platforms/probe.cpp:1"
        "unlisted reader_ name: `reader_platforms_probe` at platforms/probe.cpp:2"
        "unlisted AllowBlocking reason: `planted wait` at tests/integration/kindle/qpa/probe.cpp:1"
        "unlisted reader_ name: `reader_kindle_probe` at tests/integration/kindle/qpa/probe.cpp:2"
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

foreach(dir IN ITEMS cmake platforms tests/integration/kindle/qpa)
    file(WRITE "${scratch}/${dir}/probe.cpp" "widget->setProperty(\"reader_tool_probe\", true);\n")
endforeach()

file(WRITE "${scratch}/src/ui/repairs.cpp" "tab->setGroupEnd(true);\nauto page = pageRefreshContent(widget);\nauto refresh = takeReaderRefresh(widget);\n")
file(WRITE "${scratch}/src/ui/transition.cpp" [=[
auto failed = reader->automation().transitionSaveFailed();
]=])
file(WRITE "${scratch}/src/ui/handoff.cpp" [=[
setPreparingHandoff(widget, true);
setPreparingWake(widget, true);
setSleepHandoff(widget, true);
setSleepCleanPending(widget, false);
setExitCleanPending(widget, false);
auto state = handoffRefresh(widget);
]=])
file(WRITE "${scratch}/src/ui/cutout.cpp" [=[
panel->setSafeTop(top);
]=])
file(WRITE "${scratch}/src/ui/zen.cpp" [=[
ZenPage::setHoldInterval(button, 10);
auto step = ZenPage::holdStep(button);
]=])
file(WRITE "${scratch}/src/ui/font_selection.cpp" [=[
auto family = fontChoiceFamily(option);
]=])
file(WRITE "${scratch}/src/ui/widget_roles.cpp" [=[
button->setArrowOnly(true);
row->setEntry(3);
button->setDivider(true);
modal->setStandardModal(true);
new TabButton(label, glyph, parent);
]=])
file(WRITE "${scratch}/src/ui/annotation.cpp" [=[
setAnnotationRegions(widget, regions, repairs);
setPaletteRegions(widget, regions);
auto damage = annotationRefresh(widget);
consumeAnnotationRepairs(widget, submitted);
clearAnnotationRepairs(widget);
setAnnotationDragging(widget, true);
auto dragging = annotationDragging(widget);
]=])
file(WRITE "${scratch}/src/ui/swipes.cpp" "auto owned = WidgetTraits::ownsSwipes(widget);\n")
file(WRITE "${scratch}/src/ui/actions.cpp" [=[
button->setPrimaryAction(true);
auto invert = WidgetTraits::invertsOnPress(button);
auto rule = WidgetTraits::hasModalLeftRule(button);
]=])
file(WRITE "${scratch}/src/ui/keyboard.cpp" [=[
auto active = ownsKeyboardBounds(window, panel);
auto bounds = keyboardBounds(window);
auto field = keyboardEditorBounds(window);
auto native = nativeKeyboardEditor(editor);
]=])
file(WRITE "${scratch}/src/ui/theme.cpp" [=[
copyProperties(widget, { "reader_planted", "reader_tool_probe" });
WidgetTheme::setDark(widget, false);
auto theme = WidgetTheme::local(widget);
WidgetTheme::set(widget, WidgetTheme::Mode::Inherit);
WidgetTheme::useNativeColors(frame);
auto native = WidgetTheme::usesNativeColors(frame);
]=])
file(WRITE "${scratch}/src/support/helper.h" [=[#include "support/diagnostics.h"
#include "qt_compat.h"
#include <QtCore/QObject>
#include <QWaitCondition>
#include <queue>
#include <sys/stat.h>
]=])
file(WRITE "${scratch}/src/model/values.h" [=[#include "model/chapter.h"
#include "logical_word_counter.h"
#include <QChar>
#include <QtCore/QVector>
#include <QtCore/QJsonValue>
// #include <QWidget>
// #include "reading/comment.h"
]=])
file(WRITE "${scratch}/src/publication/fonts.cpp" [=[#include "font_limits.h"
]=])
file(WRITE "${scratch}/src/ui/navigation.cpp" [=[
auto navigation = WidgetTraits::isNavigationBar(widget);
auto transitions = takeControlTransitions(widget);
auto controls = controlsRefresh(widget);
]=])
file(WRITE "${scratch}/src/render/example.cc" "#include \"model/page_turn_animation.h\"\n")
file(WRITE "${scratch}/src/settings/preferences.h" "#include \"support/page_labels.h\"\n")
file(WRITE "${scratch}/src/app/host.cpp" "#include \"platform/api/reader_host_services.h\"\n")
file(WRITE "${scratch}/src/engine/blaze/adapter/example.cpp" "#include \"publication/location.h\"\n")
file(WRITE "${scratch}/src/platform/api/window_presentation.h" [=[#include "model/sleep_settings.h"
namespace kobalt::sleep { struct Snapshot; }
]=])
foreach(file IN ITEMS desktop/display shared/native_image shared/device-loopback
        kobo/common/native_image kobo/common/loopback)
    file(WRITE "${scratch}/src/hosts/${file}.cpp" "#include \"platform/api/native_image.h\"\n")
endforeach()
file(APPEND "${scratch}/src/hosts/desktop/display.cpp" "#include <window.h>\n#include <dialogs/menu.h>\n")
set(lists "${scratch}/lists")
file(WRITE "${lists}/storage-io.allow" "src/app/planted.cpp|Planted::save|Fixture.\nsrc/ui/files.cpp|Files::save|Fixture.\n")
file(WRITE "${lists}/short-timers.allow" "src/app/planted.cpp|Planted::save|Fixture.\n")
file(WRITE "${lists}/blocking-forwarders.allow" "src/app/planted.cpp|Planted::wait|Fixture.\n")
file(WRITE "${lists}/blocking-reasons.allow" "planted wait\n")
file(WRITE "${lists}/reader-properties.allow" "reader_planted|Fixture.\nreader_tool_probe|Fixture.\n")
file(WRITE "${lists}/reading-leaf.allow" "reading/planted.h\n")
file(WRITE "${lists}/storage-reports.allow"
    "src/storage/files.cpp|hiddenWrite|Fixture.\nsrc/storage/files.cpp|hiddenRename|Fixture.\n")
file(WRITE "${lists}/test-waits.allow" "tests/unit/waits.cpp|waits|Fixture.\n")
file(WRITE "${lists}/adapter-switches.allow"
    "src/hosts/kobo/common/shared.cpp|(file scope)|Fixture.\nsrc/hosts/kobo/common/shared.cpp|choose|Fixture.\n")
# No allowlist can let one Kobo adapter use the other.
run_check("${scratch}" "${lists}" result output)
if(result EQUAL 0 OR NOT output MATCHES "Qt 5 adapter uses the Qt 6" OR NOT output MATCHES "Qt 6 adapter uses the Qt 5")
    message(FATAL_ERROR "The adapters must stay separate whatever the lists say:\n${output}")
endif()
file(REMOVE_RECURSE "${scratch}/src/hosts/kobo/nickel-qt5" "${scratch}/src/hosts/kobo/nickel-qt6")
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
file(APPEND "${lists}/storage-reports.allow" "src/storage/files.cpp|gone|Fixture.\n")
file(APPEND "${lists}/test-waits.allow" "tests/unit/waits.cpp|gone|Fixture.\n")
file(APPEND "${lists}/adapter-switches.allow" "src/hosts/kobo/common/shared.cpp|gone|Fixture.\n")
run_check("${scratch}" "${lists}" result output)
foreach(expected IN ITEMS "remove it: src/app/planted.cpp|Planted::gone" "without a use, remove it: gone wait"
        "remove it: reader_gone" "remove it: reading/gone.h" "remove it: src/storage/files.cpp|gone"
        "remove it: tests/unit/waits.cpp|gone" "remove it: src/hosts/kobo/common/shared.cpp|gone")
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
