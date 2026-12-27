#include "reader_ui.h"
#include "hosts/android/keyboard.h"
#include <QtGui/private/qinputmethod_p.h>
#include "platform/api/keyboard_state.h"
#include "input_helpers.h"
#include "support/strings.h"
#include "ui/controls/keyboard.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/scale.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QApplication>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSet>
#include <QTest>
#include <functional>
#include <utility>

using namespace kobalt;
using test::pointerEvent;

namespace {
void checkKeyInversion(QPushButton *key)
{
    // Exclude the rounded border, which keeps its color on press.
    const auto area = key->rect().adjusted(6, 6, -6, -6);
    auto expected = key->grab(area).toImage();
    expected.invertPixels();
    key->setDown(true);
    const auto pressed = key->grab(area).toImage();
    key->setDown(false);
    QVERIFY2(pressed == expected, qPrintable(key->objectName()));
}
} // namespace

// Android may leave the input panel open when one sync editor replaces another.
void ReaderUiTests::androidKeyboardHandoff()
{
    struct Panel final : QPlatformInputContext
    {
        QRectF keyboardRect() const override { return QRectF(0, 340, 400, 260); }
    } panel;

    auto *input = QInputMethodPrivate::get(QGuiApplication::inputMethod());
    auto *previous = std::exchange(input->testContext, &panel);
    const auto restore = qScopeGuard([&] { input->testContext = previous; });
    QWidget host;
    host.resize(400, 600);
    QLineEdit first(&host), next(&host);
    host.show();
    QVERIFY(QTest::qWaitForWindowActive(&host));
    const auto bounds =
            android::keyboardBounds(&host, panel.keyboardRect(), host.devicePixelRatioF());
    {
        android::Keyboard keyboard(&first);
        QVERIFY(keyboard.show());
        QVERIFY(first.hasFocus());
        QGuiApplication::inputMethod()->keyboardRectangleChanged();
        QCOMPARE(platform::keyboardBounds(&host), bounds);
        keyboard.hide();
    }
    QVERIFY(platform::keyboardBounds(&host).isEmpty());
    {
        android::Keyboard keyboard(&next);
        QVERIFY(keyboard.show());
        QVERIFY(next.hasFocus());
        keyboard.place();
        QVERIFY(platform::keyboardBounds(&host).isEmpty());
        QCoreApplication::sendPostedEvents(&keyboard, QEvent::MetaCall);
        QCOMPARE(platform::keyboardBounds(&host), bounds);
    }
    QVERIFY(platform::keyboardBounds(&host).isEmpty());
    {
        android::Keyboard dismissed(&first);
        QVERIFY(dismissed.show());
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(platform::keyboardBounds(&host).isEmpty());
}

// Checks key fonts, layout, press feedback, typing, symbols, selection replacement, deletion, submission and placement.
void ReaderUiTests::widgetKeyboardEntry_data()
{
    variants();
}

void ReaderUiTests::widgetKeyboardEntry()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    host.resize(ui::px(1072), ui::px(1448));
    ui::applyReaderPalette(&host, ui::readerPalette(host.palette(), dark));
    QLineEdit editor(&host), foreign(&host);
    editor.setGeometry(20, 20, 400, 80);
    foreign.setGeometry(20, 110, 400, 80);
    ui::styleRoot(&host);
    auto keyboard = ui::makeWidgetKeyboard(&host, &editor);
    host.show();
    QVERIFY(keyboard->show());
    auto *panel = host.findChild<QWidget *>("widgetKeyboard");
    QVERIFY(panel && panel->isVisible());
    QVERIFY(host.rect().contains(panel->geometry()));
    QCOMPARE(kobalt::platform::keyboardBounds(&host), panel->geometry());
    QCOMPARE(kobalt::platform::keyboardEditorBounds(&host), editor.geometry());
    auto *firstKey = panel->findChild<QPushButton *>("widgetKey1_0");
    QVERIFY(firstKey);
    QCOMPARE(firstKey->font().family(), ui::interfaceFont().family());
    QCOMPARE(firstKey->font().pixelSize(), ui::px(48));
    QCOMPARE(panel->findChild<QPushButton *>("widgetKeyboardSymbols")->text(), QString("123"));
    QCOMPARE(firstKey->grab().toImage().pixelColor(5, 5), ui::themeColors(dark).paper);
    auto *space = panel->findChild<QPushButton *>("widgetKeyboardSpace");
    QVERIFY(space);
    checkKeyInversion(space);
    for (const auto *name :
         { "widgetKeyboardShift", "widgetKeyboardDelete", "widgetKeyboardDone" }) {
        auto *key = panel->findChild<QPushButton *>(name);
        QVERIFY(key && !key->icon().isNull());
        QVERIFY(!key->accessibleName().isEmpty());
        for (bool pressed : { false, true }) {
            key->setDown(pressed);
            const auto image = key->grab().toImage();
            const bool primary = key->objectName() == "widgetKeyboardDone";
            const bool inverted = primary ? !pressed : pressed;
            const auto background =
                    inverted ? ui::themeColors(dark).ink : ui::themeColors(dark).paper;
            const auto foreground =
                    inverted ? ui::themeColors(dark).paper : ui::themeColors(dark).ink;
            QCOMPARE(image.pixelColor(8, image.height() / 2), background);
            const auto keyboardImage = panel->grab().toImage();
            const auto corner = key->mapTo(panel, QPoint()) * keyboardImage.devicePixelRatio();
            QCOMPARE(keyboardImage.pixelColor(corner), ui::themeColors(dark).paper);
            int ink = 0;
            const auto area = image.rect().adjusted(image.width() / 4, image.height() / 4,
                                                    -image.width() / 4, -image.height() / 4);
            for (int y = area.top(); y <= area.bottom(); ++y)
                for (int x = area.left(); x <= area.right(); ++x)
                    if (image.pixelColor(x, y) == foreground)
                        ++ink;
            QVERIFY2(ink > 4, name);
        }
        key->setDown(false);
    }
    auto *shift = panel->findChild<QPushButton *>("widgetKeyboardShift");
    shift->setChecked(true);
    const auto selectedShift = shift->grab().toImage();
    QCOMPARE(selectedShift.pixelColor(8, selectedShift.height() / 2), ui::themeColors(dark).ink);
    shift->setChecked(false);
    auto *submit = panel->findChild<QPushButton *>("widgetKeyboardDone");
    auto *erase = panel->findChild<QPushButton *>("widgetKeyboardDelete");
    auto *symbols = panel->findChild<QPushButton *>("widgetKeyboardSymbols");
    QVERIFY(ui::WidgetTraits::isPrimaryAction(submit));
    QVERIFY(!ui::WidgetTraits::isPrimaryAction(erase));
    QVERIFY(ui::WidgetTraits::invertsOnPress(erase));
    QVERIFY(ui::WidgetTraits::invertsOnPress(symbols));
    QVERIFY(ui::WidgetTraits::invertsOnPress(firstKey));
    QVERIFY(submit->width() > shift->width());
    QVERIFY(submit->width() > symbols->width());
    QVERIFY(erase->mapTo(panel, erase->rect().bottomRight()).y() < submit->geometry().top());
    QVERIFY(submit->geometry().contains(QPoint(erase->mapTo(panel, erase->rect().center()).x(),
                                               submit->geometry().center().y())));
    int letters = 0;
    for (auto *key : panel->findChildren<QPushButton *>()) {
        const auto character = key->property("keyboard.character").toString();
        if (!key->isVisible() || character.isEmpty())
            continue;
        QVERIFY(character.front().isLetter());
        QCOMPARE(key->size(), firstKey->size());
        ++letters;
    }
    QCOMPARE(letters, 26);
    QString expected;
    QSet<QChar> characters;
    const auto typePage = [&] {
        for (auto *key : panel->findChildren<QPushButton *>()) {
            const auto character = key->property("keyboard.character").toString();
            if (!key->isVisible() || character.isEmpty())
                continue;
            checkKeyInversion(key);
            key->click();
            expected += character;
            characters.insert(character.front());
        }
    };
    const auto action = [&](const char *name) {
        auto *key = panel->findChild<QPushButton *>(name);
        if (key)
            key->click();
        return key != nullptr;
    };
    typePage();
    QVERIFY(action("widgetKeyboardShift"));
    QVERIFY(action("widgetKeyboardShift"));
    typePage();
    QVERIFY(action("widgetKeyboardSymbols"));
    QCOMPARE(symbols->text(), QString("ABC"));
    // The full width of every symbol row must accept taps, including after a resize.
    const auto checkSymbolRows = [&] {
        QCoreApplication::processEvents();
        for (auto *key : { symbols, space, submit })
            QVERIFY2(panel->rect().contains(key->geometry()), qPrintable(key->objectName()));
        auto *punctuation = panel->findChild<QPushButton *>("widgetKey3_0");
        QVERIFY(punctuation && punctuation->isVisible());
        for (int row = 0; row < 4; ++row) {
            auto *first = panel->findChild<QPushButton *>(QString("widgetKey%1_0").arg(row));
            auto *last = row == 3
                    ? erase
                    : panel->findChild<QPushButton *>(QString("widgetKey%1_9").arg(row));
            QVERIFY(first && last);
            const int y = first->mapTo(panel, first->rect().center()).y();
            QCOMPARE(panel->childAt(symbols->x(), y), first);
            QCOMPARE(panel->childAt(submit->geometry().right(), y), last);
            QCOMPARE(first->height(), erase->height());
            QVERIFY(first->parentWidget()->rect().contains(first->geometry()));
            if (row < 3)
                QVERIFY(first->width() > punctuation->width());
        }
    };
    checkSymbolRows();
    const auto labelRect = symbols->rect().adjusted(6, 6, -6, -6);
    const auto checkedLabel = symbols->grab(labelRect).toImage();
    symbols->setText({});
    const auto emptyLabel = symbols->grab(labelRect).toImage();
    symbols->setText("ABC");
    QVERIFY2(checkedLabel != emptyLabel, "The checked ABC label is invisible");
    for (auto *key : panel->findChildren<QPushButton *>()) {
        const auto character = key->property("keyboard.character").toString();
        if (key->isVisible() && !character.isEmpty())
            QCOMPARE(key->text(), character);
    }
    typePage();
    QVERIFY(action("widgetKeyboardSpace"));
    expected += ' ';
    characters.insert(' ');
    for (ushort value = 32; value < 127; ++value)
        QVERIFY2(characters.contains(QChar(value)),
                 qPrintable(QString("Missing ASCII key %1").arg(value)));
    QCOMPARE(editor.text(), expected);
    QVERIFY(action("widgetKeyboardDelete"));
    expected.chop(1);
    QCOMPARE(editor.text(), expected);
    editor.setText("replace me");
    editor.selectAll();
    QVERIFY(action("widgetKeyboardSpace"));
    QCOMPARE(editor.text(), QString(" "));
    foreign.setFocus();
    QVERIFY(action("widgetKeyboardSpace"));
    QCOMPARE(foreign.text(), QString());
    QCOMPARE(editor.text(), QString("  "));
    keyboard->setSubmitText("Search");
    QCOMPARE(panel->findChild<QPushButton *>("widgetKeyboardDone")->text(), QString("Search"));
    QCOMPARE(panel->findChild<QPushButton *>("widgetKeyboardDone")->accessibleName(),
             QString("Search"));
    int submitted = 0;
    keyboard->submitted = [&] { ++submitted; };
    QVERIFY(action("widgetKeyboardDone"));
    QCOMPARE(submitted, 1);
    QVERIFY(panel->isHidden());
    QVERIFY(kobalt::platform::keyboardBounds(&host).isEmpty());
    QVERIFY(kobalt::platform::keyboardEditorBounds(&host).isEmpty());
    QTest::mouseClick(&editor, Qt::LeftButton);
    QVERIFY(panel->isVisible());
    QVERIFY(keyboard->show());
    for (const auto size : { QSize(1576, 788), QSize(1480, 720), QSize(800, 600) }) {
        host.resize(size);
        keyboard->place();
        checkSymbolRows();
        QVERIFY(host.rect().contains(panel->geometry()));
        QCOMPARE(kobalt::platform::keyboardBounds(&host), panel->geometry());
    }
    host.hide();
    QVERIFY(kobalt::platform::keyboardBounds(&host).isEmpty());
    QVERIFY(kobalt::platform::keyboardEditorBounds(&host).isEmpty());
    host.show();
    QPointer<QWidget> guardedPanel(panel);
    keyboard.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!guardedPanel);
    QVERIFY(kobalt::platform::keyboardBounds(&host).isEmpty());
    QVERIFY(kobalt::platform::keyboardEditorBounds(&host).isEmpty());
}

// Checks accent popups: delayed releases, uppercase variants, drag selection, Escape, cancellation, hiding and placement.
void ReaderUiTests::widgetKeyboardAccents_data()
{
    variants();
}

void ReaderUiTests::widgetKeyboardAccents()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    host.resize(ui::px(1072), ui::px(1448));
    ui::applyReaderPalette(&host, ui::readerPalette(host.palette(), dark));
    QLineEdit editor(&host);
    ui::styleRoot(&host);
    auto keyboard = ui::makeWidgetKeyboard(&host, &editor);
    host.show();
    QVERIFY(keyboard->show());
    auto *panel = host.findChild<QWidget *>("widgetKeyboard");
    auto *e = panel->findChild<QPushButton *>("widgetKey1_2");
    auto *i = panel->findChild<QPushButton *>("widgetKey1_7");
    QVERIFY(e && i);
    const auto send = [](QPushButton *key, QEvent::Type type, ulong stamp) {
        const auto point = key->rect().center();
        QMouseEvent event(type, point, key->mapToGlobal(point), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        event.setTimestamp(stamp);
        QApplication::sendEvent(key, &event);
    };
    // A queued hold and release must open choices without typing the base
    // letter or choosing a variant underneath the original press point.
    send(e, QEvent::MouseButtonPress, 1000);
    send(e, QEvent::MouseButtonRelease, 2000);
    auto *popup = panel->findChild<QWidget *>("widgetKeyboardAccents");
    QVERIFY(popup && popup->isVisible());
    QVERIFY(panel->rect().contains(popup->geometry()));
    QCOMPARE(editor.text(), QString());
    auto *acute = popup->findChild<QPushButton *>("widgetAccent00e9");
    QVERIFY(acute);
    checkKeyInversion(acute);
    acute->click();
    QCOMPARE(editor.text(), QString::fromUtf8("é"));
    QVERIFY(!panel->findChild<QWidget *>("widgetKeyboardAccents"));
    panel->findChild<QPushButton *>("widgetKeyboardShift")->click();
    send(i, QEvent::MouseButtonPress, 3000);
    send(i, QEvent::MouseButtonRelease, 4000);
    popup = panel->findChild<QWidget *>("widgetKeyboardAccents");
    QVERIFY(popup);
    auto *dotted = popup->findChild<QPushButton *>("widgetAccent0130");
    QVERIFY(dotted);
    dotted->click();
    QCOMPARE(editor.text(), QString::fromUtf8("éİ"));
    panel->findChild<QPushButton *>("widgetKeyboardDelete")->click();
    QCOMPARE(editor.text(), QString::fromUtf8("é"));
    // Return to letters after rotating on the symbol page, then select an accent.
    auto *symbols = panel->findChild<QPushButton *>("widgetKeyboardSymbols");
    symbols->click();
    host.resize(host.size().transposed());
    keyboard->place();
    symbols->click();
    QCoreApplication::processEvents();
    QTest::mousePress(e, Qt::LeftButton);
    QTRY_VERIFY(panel->findChild<QWidget *>("widgetKeyboardAccents"));
    QEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(e, &cancel);
    QTest::mouseRelease(e, Qt::LeftButton);
    QVERIFY(!panel->findChild<QWidget *>("widgetKeyboardAccents"));
    QCOMPARE(editor.text(), QString::fromUtf8("é"));
    send(e, QEvent::MouseButtonPress, 4100);
    send(e, QEvent::MouseButtonRelease, 4700);
    QVERIFY(panel->findChild<QWidget *>("widgetKeyboardAccents"));
    QTest::keyClick(&editor, Qt::Key_Escape);
    QVERIFY(!panel->findChild<QWidget *>("widgetKeyboardAccents"));
    QCOMPARE(editor.text(), QString::fromUtf8("é"));
    send(e, QEvent::MouseButtonPress, 4800);
    QTRY_VERIFY(panel->findChild<QWidget *>("widgetKeyboardAccents"));
    popup = panel->findChild<QWidget *>("widgetKeyboardAccents");
    QVERIFY(panel->rect().contains(popup->geometry()));
    acute = popup->findChild<QPushButton *>("widgetAccent00e9");
    const auto destination = e->mapFromGlobal(acute->mapToGlobal(acute->rect().center()));
    QMouseEvent release(QEvent::MouseButtonRelease, destination, e->mapToGlobal(destination),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    release.setTimestamp(4900);
    QApplication::sendEvent(e, &release);
    QCOMPARE(editor.text(), QString::fromUtf8("éé"));
    QVERIFY(!panel->findChild<QWidget *>("widgetKeyboardAccents"));
    editor.setText(QString::fromUtf8("é"));
    send(e, QEvent::MouseButtonPress, 5000);
    send(e, QEvent::MouseButtonRelease, 5050);
    QCOMPARE(editor.text(), QString::fromUtf8("ée"));
    send(e, QEvent::MouseButtonPress, 6000);
    keyboard->hide();
    send(e, QEvent::MouseButtonRelease, 7000);
    QCOMPARE(editor.text(), QString::fromUtf8("ée"));
    QVERIFY(!panel->findChild<QWidget *>("widgetKeyboardAccents"));
}

// Checks the letter rows of each locale's keyboard layout and the switch to symbols and back.
void ReaderUiTests::widgetKeyboardLayouts_data()
{
    QTest::addColumn<QString>("localeName");
    QTest::addColumn<QStringList>("rows");
    const QStringList qwerty{ "qwertyuiop", "asdfghjkl", "zxcvbnm" };
    QTest::newRow("Dutch") << QString("nl_NL") << qwerty;
    QTest::newRow("English") << QString("en_GB") << qwerty;
    QTest::newRow("German") << QString("de_DE")
                            << QStringList{ "qwertzuiop", "asdfghjkl", "yxcvbnm" };
    QTest::newRow("French") << QString("fr_FR")
                            << QStringList{ "azertyuiop", "qsdfghjklm", "wxcvbn" };
    QTest::newRow("French-Canada") << QString("fr_CA") << qwerty;
    QTest::newRow("fallback") << QString("ja_JP") << qwerty;
}

void ReaderUiTests::widgetKeyboardLayouts()
{
    QFETCH(QString, localeName);
    QFETCH(QStringList, rows);
    const QLocale original;
    const auto restore = qScopeGuard([original] { QLocale::setDefault(original); });
    QLocale::setDefault(QLocale(localeName));
    QWidget host;
    host.resize(1072, 1448);
    QLineEdit editor(&host);
    ui::styleRoot(&host);
    auto keyboard = ui::makeWidgetKeyboard(&host, &editor);
    host.show();
    QVERIFY(keyboard->show());
    auto *panel = host.findChild<QWidget *>("widgetKeyboard");
    for (int row = 0; row < rows.size(); ++row) {
        QString actual;
        for (int column = 0; column < rows[row].size(); ++column) {
            auto *key = panel->findChild<QPushButton *>(
                    QString("widgetKey%1_%2").arg(row + 1).arg(column));
            QVERIFY(key && key->isVisible());
            actual += key->property("keyboard.character").toString();
            key->click();
        }
        QCOMPARE(actual, rows[row]);
    }
    QCOMPARE(editor.text(), rows.join(""));
    auto *symbols = panel->findChild<QPushButton *>("widgetKeyboardSymbols");
    QCoreApplication::processEvents();
    const auto letters = panel->grab().toImage();
    symbols->click();
    QCoreApplication::processEvents();
    auto *one = panel->findChild<QPushButton *>("widgetKey0_0");
    auto *zero = panel->findChild<QPushButton *>("widgetKey0_9");
    QVERIFY(one && zero);
    QTest::mouseClick(one, Qt::LeftButton, Qt::NoModifier, QPoint(2, one->height() / 2));
    QTest::mouseClick(zero, Qt::LeftButton, Qt::NoModifier,
                      QPoint(zero->width() - 3, zero->height() / 2));
    QCOMPARE(editor.text(), rows.join("") + "10");
    symbols->click();
    QCOMPARE(panel->findChild<QPushButton *>("widgetKey1_0")->text(), rows[0].left(1));
    QTRY_COMPARE(panel->grab().toImage(), letters);
}

// Checks one-shot Shift, double-tap Caps Lock, missing or delayed timestamps, clock wrap and input at the length limit.
void ReaderUiTests::widgetKeyboardCase_data()
{
    variants();
}

void ReaderUiTests::widgetKeyboardCase()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    host.resize(ui::px(1072), ui::px(1448));
    ui::applyReaderPalette(&host, ui::readerPalette(host.palette(), dark));
    QLineEdit editor(&host);
    ui::styleRoot(&host);
    auto keyboard = ui::makeWidgetKeyboard(&host, &editor);
    host.show();
    QVERIFY(keyboard->show());
    auto *panel = host.findChild<QWidget *>("widgetKeyboard");
    auto *shift = panel->findChild<QPushButton *>("widgetKeyboardShift");
    auto *q = panel->findChild<QPushButton *>("widgetKey1_0");
    auto *w = panel->findChild<QPushButton *>("widgetKey1_1");
    auto *symbols = panel->findChild<QPushButton *>("widgetKeyboardSymbols");
    auto *erase = panel->findChild<QPushButton *>("widgetKeyboardDelete");
    auto *space = panel->findChild<QPushButton *>("widgetKeyboardSpace");
    const auto tap = [&](ulong stamp, bool second = false) {
        pointerEvent(shift, second ? QEvent::MouseButtonDblClick : QEvent::MouseButtonPress, stamp,
                     shift->rect().center());
        pointerEvent(shift, QEvent::MouseButtonRelease, stamp + 20, shift->rect().center());
    };
    tap(1000);
    const auto once = shift->grab().toImage();
    QVERIFY(shift->isChecked());
    q->click();
    w->click();
    QCOMPARE(editor.text(), QString("Qw"));
    QVERIFY(!shift->isChecked());
    tap(2000);
    tap(2100, true);
    QVERIFY(shift->isChecked());
    QCOMPARE(shift->accessibleName(), strings::get("keyboard.caps_lock"));
    QVERIFY(shift->grab().toImage() != once);
    q->click();
    w->click();
    space->click();
    QCOMPARE(editor.text(), QString("QwQW "));
    QVERIFY(shift->isChecked());
    symbols->click();
    panel->findChild<QPushButton *>("widgetKey0_0")->click();
    symbols->click();
    q->click();
    QCOMPARE(editor.text(), QString("QwQW 1Q"));
    tap(2300);
    q->click();
    QVERIFY(editor.text().endsWith("Qq"));
    // Queued events must respect the real gap, not their delivery speed.
    tap(3000);
    tap(5000);
    QVERIFY(!shift->isChecked());
    // Unsigned source-clock wrap still permits a real double tap.
    tap(0xffffff00u);
    tap(0x20u);
    QCOMPARE(shift->accessibleName(), strings::get("keyboard.caps_lock"));
    tap(0x80u);
    tap(6000);
    erase->click();
    QVERIFY(shift->isChecked());
    symbols->click();
    panel->findChild<QPushButton *>("widgetKey0_0")->click();
    symbols->click();
    QVERIFY(shift->isChecked());
    q->click();
    w->click();
    QVERIFY(editor.text().endsWith("1Qw"));
    QVERIFY(!shift->isChecked());
    tap(7000);
    space->click();
    QVERIFY(!shift->isChecked());
    editor.setText("q");
    editor.selectAll();
    tap(8000);
    q->click();
    QCOMPARE(editor.text(), QString("Q"));
    QVERIFY(!shift->isChecked());
    editor.setMaxLength(1);
    tap(9000);
    w->click();
    QCOMPARE(editor.text(), QString("Q"));
    QVERIFY(shift->isChecked());
    erase->click();
    w->click();
    QCOMPARE(editor.text(), QString("W"));
    QVERIFY(!shift->isChecked());
    editor.setMaxLength(256);
    editor.clear();
    auto *e = panel->findChild<QPushButton *>("widgetKey1_2");
    tap(10000);
    pointerEvent(e, QEvent::MouseButtonPress, 11000, e->rect().center());
    pointerEvent(e, QEvent::MouseButtonRelease, 11600, e->rect().center());
    QVERIFY(panel->findChild<QWidget *>("widgetKeyboardAccents"));
    QTest::keyClick(&editor, Qt::Key_Escape);
    QVERIFY(shift->isChecked());
    QCOMPARE(editor.text(), QString());
    e->click();
    QCOMPARE(editor.text(), QString("E"));
    QVERIFY(!shift->isChecked());
    tap(12000);
    pointerEvent(e, QEvent::MouseButtonPress, 13000, e->rect().center());
    pointerEvent(e, QEvent::MouseButtonRelease, 13600, e->rect().center());
    auto *popup = panel->findChild<QWidget *>("widgetKeyboardAccents");
    QVERIFY(popup);
    auto *acute = popup->findChild<QPushButton *>("widgetAccent00c9");
    QVERIFY(acute);
    acute->click();
    QCOMPARE(editor.text(), QString::fromUtf8("EÉ"));
    QVERIFY(!shift->isChecked());
    const auto untimedTap = [&] {
        pointerEvent(shift, QEvent::MouseButtonPress, 0, shift->rect().center());
        pointerEvent(shift, QEvent::MouseButtonRelease, 0, shift->rect().center());
    };
    // The Qt5 touch fallback synthesizes mouse events without timestamps.
    untimedTap();
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    untimedTap();
    QVERIFY(!shift->isChecked());
    untimedTap();
    untimedTap();
    QCOMPARE(shift->accessibleName(), strings::get("keyboard.caps_lock"));
}

namespace {
void checkKeyboardReplacement()
{
    using namespace kobalt::platform;
    QWidget host;
    QWidget first(&host), next(&host);
    QLineEdit field(&host);
    host.show();
    const QRect a(0, 200, 400, 100), b(0, 150, 400, 150);
    const QRect editor(40, 40, 200, 50);

    struct Observer : QObject
    {
        QVector<RefreshHint> order;
        std::function<void()> replace;

        bool eventFilter(QObject *, QEvent *event) override
        {
            for (const auto hint :
                 { RefreshHint::KeyboardOwner, RefreshHint::KeyboardEditorBounds,
                   RefreshHint::NativeKeyboardEditor, RefreshHint::KeyboardBounds }) {
                if (!RefreshHintChange::is(event, hint))
                    continue;
                order.append(hint);
                if (hint == RefreshHint::KeyboardEditorBounds && replace)
                    std::exchange(replace, {})();
            }
            return false;
        }
    } observer;

    host.installEventFilter(&observer);
    field.installEventFilter(&observer);
    publishWidgetKeyboard(&host, &first, editor, a);
    const QVector<RefreshHint> widgetOrder{ RefreshHint::KeyboardEditorBounds,
                                            RefreshHint::KeyboardOwner,
                                            RefreshHint::KeyboardBounds };
    QVERIFY(observer.order == widgetOrder);
    observer.order.clear();
    publishWidgetKeyboard(&host, &first, editor, a);
    QVERIFY(observer.order.isEmpty());
    clearWidgetKeyboard(&host, &first);
    QVERIFY(observer.order == widgetOrder);
    publishWidgetKeyboard(&host, &first, editor, a);

    observer.replace = [&] { publishWidgetKeyboard(&host, &next, editor, b); };
    clearWidgetKeyboard(&host, &first);
    QVERIFY(ownsKeyboardBounds(&host, &next));
    QCOMPARE(keyboardBounds(&host), b);
    QCOMPARE(keyboardEditorBounds(&host), editor);
    observer.order.clear();
    publishNativeKeyboard(&host, &first, &field, a);
    const QVector<RefreshHint> nativeOrder{ RefreshHint::KeyboardOwner,
                                            RefreshHint::KeyboardEditorBounds,
                                            RefreshHint::NativeKeyboardEditor,
                                            RefreshHint::KeyboardBounds };
    QVERIFY(observer.order == nativeOrder);
    QVERIFY(nativeKeyboardEditor(&field));
    publishNativeKeyboard(&host, &next, &field, b);
    clearNativeKeyboard(&host, &first, &field);
    QVERIFY(ownsKeyboardBounds(&host, &next));
    QVERIFY(nativeKeyboardEditor(&field));
    QCOMPARE(keyboardBounds(&host), b);
    observer.order.clear();
    clearNativeKeyboard(&host, &next, &field);
    const QVector<RefreshHint> nativeClear{ RefreshHint::NativeKeyboardEditor,
                                            RefreshHint::KeyboardOwner,
                                            RefreshHint::KeyboardBounds };
    QVERIFY(observer.order == nativeClear);
    QVERIFY(!nativeKeyboardEditor(&field));
    QVERIFY(keyboardBounds(&host).isEmpty());

    observer.replace = [&] { publishNativeKeyboard(&host, &next, &field, b); };
    publishWidgetKeyboard(&host, &first, editor, a);
    QVERIFY(ownsKeyboardBounds(&host, &next));
    QCOMPARE(keyboardBounds(&host), b);
    QVERIFY(keyboardEditorBounds(&host).isEmpty());
    clearNativeKeyboard(&host, &next, &field);

    auto *transient = new QWidget(&host);
    transient->show();
    observer.replace = [&] { delete transient; };
    publishWidgetKeyboard(&host, transient, editor, a);
    QVERIFY(keyboardBounds(&host).isEmpty());
    QVERIFY(keyboardEditorBounds(&host).isEmpty());
}
} // namespace

// Checks that the keyboard survives a deleted editor or parent, and destruction from its submit callback or a bounds callback in `show()` or `place()`.
void ReaderUiTests::widgetKeyboardLifetime()
{
    checkKeyboardReplacement();
    QWidget host;
    auto *editor = new QLineEdit(&host);
    ui::styleRoot(&host);
    auto keyboard = ui::makeWidgetKeyboard(&host, editor);
    host.show();
    QVERIFY(keyboard->show());
    delete editor;
    QVERIFY(!keyboard->show());
    keyboard->hide();
    keyboard.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QLineEdit survivingEditor;
    auto *parent = new QWidget;
    keyboard = ui::makeWidgetKeyboard(parent, &survivingEditor);
    delete parent;
    QVERIFY(!keyboard->show());
    keyboard->hide();
    keyboard->place();
    keyboard.reset();
    auto *nested = new QWidget(&host);
    keyboard = ui::makeWidgetKeyboard(nested, &survivingEditor);
    nested->show();
    QVERIFY(keyboard->show());
    delete nested;
    QVERIFY(kobalt::platform::keyboardBounds(&host).isEmpty());
    QVERIFY(kobalt::platform::keyboardEditorBounds(&host).isEmpty());
    keyboard.reset();
    QLineEdit submitEditor(&host);
    ui::styleRoot(&host);
    keyboard = ui::makeWidgetKeyboard(&host, &submitEditor);
    QVERIFY(keyboard->show());
    auto *done = host.findChild<QPushButton *>("widgetKeyboardDone");
    QVERIFY(done);
    int submissions = 0;
    keyboard->submitted = [&] {
        ++submissions;
        keyboard.reset();
    };
    done->click();
    QVERIFY(!keyboard);
    QVERIFY(!done->isVisible());
    done->click();
    QCOMPARE(submissions, 1);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    class CloseOnBounds final : public QObject
    {
    public:
        std::function<void()> close;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (kobalt::platform::RefreshHintChange::is(
                        event, kobalt::platform::RefreshHint::KeyboardBounds)
                && !kobalt::platform::keyboardBounds(static_cast<QWidget *>(object)).isEmpty()) {
                const auto callback = std::exchange(close, {});
                if (callback)
                    callback();
            }
            return false;
        }
    } closer;

    ui::styleRoot(&host);

    keyboard = ui::makeWidgetKeyboard(&host, &submitEditor);
    closer.close = [&] { keyboard.reset(); };
    host.installEventFilter(&closer);
    QVERIFY(!keyboard->show());
    QVERIFY(!keyboard);
    QVERIFY(kobalt::platform::keyboardBounds(&host).isEmpty());
    QVERIFY(kobalt::platform::keyboardEditorBounds(&host).isEmpty());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!host.findChild<QWidget *>("widgetKeyboard"));

    keyboard = ui::makeWidgetKeyboard(&host, &submitEditor);
    QVERIFY(keyboard->show());
    host.resize(host.width() + 100, host.height());
    closer.close = [&] { keyboard.reset(); };
    keyboard->place();
    QVERIFY(!keyboard);
    QVERIFY(kobalt::platform::keyboardBounds(&host).isEmpty());
    QVERIFY(kobalt::platform::keyboardEditorBounds(&host).isEmpty());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!host.findChild<QWidget *>("widgetKeyboard"));
}
