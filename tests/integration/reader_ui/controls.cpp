#include "reader_ui.h"
#include "tests/support/paint_regions.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/highlights/highlight_swatch.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "app/reader/annotations/annotation_mode_notice.h"
#include "ui/controls/rows/list_row.h"
#include "ui/dialogs/action_menu.h"
#include "ui/dialogs/button_feedback.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QScopeGuard>
#include <QTest>

using namespace kobalt;
using test::PaintRegions;

void ReaderUiTests::annotationModeNotice_data()
{
    variants();
}

void ReaderUiTests::annotationModeNotice()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    ui::styleRoot(&host);
    host.resize(ui::px(1072), ui::px(1448));
    ui::AnnotationModeNotice notice(&host);
    notice.centerIn(host.size());
    host.show();
    notice.show();
    notice.setModeEnabled(true);
    QCoreApplication::processEvents();
    const auto enabled = notice.grab().toImage();
    notice.setModeEnabled(false);
    const auto disabled = notice.grab().toImage();
    const QRect icon(ui::metrics::lightSwipe::inset,
                     (notice.height() - ui::metrics::lightSwipe::iconWidth) / 2,
                     ui::metrics::lightSwipe::iconWidth, ui::metrics::lightSwipe::iconWidth);
    QVERIFY(enabled.copy(icon) != disabled.copy(icon));
    QCOMPARE(notice.size(), QSize(ui::metrics::lightSwipe::width, ui::metrics::lightSwipe::height));
    QVERIFY(notice.testAttribute(Qt::WA_TransparentForMouseEvents));
    // The caption fits in the largest interface text.
    {
        const auto restore = qScopeGuard([] { ui::setInterfaceTextSize(100); });
        ui::setInterfaceTextSize(ui::maximumInterfaceTextSize);
        ui::AnnotationModeNotice large(&host);
        large.centerIn(host.size());
        large.show();
        QCoreApplication::processEvents();
        const auto *caption = large.findChild<QLabel *>("annotationModeCaption");
        QVERIFY(caption);
        QVERIFY(caption->width() >= caption->sizeHint().width());
    }
    const auto captures = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        const auto suffix = QString("-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi);
        QVERIFY(enabled.save(captures + "/mode-on" + suffix));
        QVERIFY(disabled.save(captures + "/mode-off" + suffix));
    }
}

void ReaderUiTests::regularIconWeight_data()
{
    variants();
}

void ReaderUiTests::regularIconWeight()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    const auto bounds = [](const QImage &image) {
        QRect result;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qAlpha(image.pixel(x, y)) > 128)
                    result = result.united(QRect(x, y, 1, 1));
        return result;
    };
    for (qreal dpr : { 1., 1.5, 2. }) {
        qreal firstScale = 0;
        for (auto glyph :
             { ui::ControlIcon::Search, ui::ControlIcon::Settings, ui::ControlIcon::Annotate,
               ui::ControlIcon::Bookmark, ui::ControlIcon::FolderPlus, ui::ControlIcon::Folders,
               ui::ControlIcon::Dictionary }) {
            ui::Button button;
            kobalt::ui::WidgetTheme::setDark(&button, dark);
            button.setIconConfiguration({ glyph, ui::IconRendition::Action });
            const int side = 256;
            ui::Button source;
            kobalt::ui::WidgetTheme::setDark(&source, dark);
            source.setIconConfiguration({ glyph, ui::IconRendition::OriginalAsset });
            const auto original = source.icon().pixmap(QSize(side, side), dpr).toImage();
            const auto action = button.icon().pixmap(QSize(side, side), dpr).toImage();
            ui::Button outlined;
            kobalt::ui::WidgetTheme::setDark(&outlined, dark);
            ui::iconAction(&outlined, glyph, "Action");
            QCOMPARE(outlined.icon().pixmap(QSize(side, side), dpr).toImage(), action);
            const auto originalBounds = bounds(original), actionBounds = bounds(action);
            QVERIFY(!originalBounds.isEmpty() && !actionBounds.isEmpty());
            const qreal scale = qreal(qMax(actionBounds.width(), actionBounds.height()))
                    / qMax(originalBounds.width(), originalBounds.height());
            if (firstScale == 0)
                firstScale = scale;
            QVERIFY2(
                    qAbs(scale - firstScale) < .015,
                    "Regular icons were resized by different factors, changing their stroke weight");
        }
    }
}

// Checks that the continuation-hint area repaints blank after paging to the last page, a one-page list, a smaller gap or a page reset.
void ReaderUiTests::continuationHintClears_data()
{
    variants();
}

void ReaderUiTests::continuationHintClears()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    ui::Panel owner;
    // The hint's style sheet follows the reader theme, not the palette.
    kobalt::ui::WidgetTheme::setDark(&owner, dark);
    auto colors = owner.palette();
    const QColor paper = dark ? Qt::black : Qt::white;
    colors.setColor(QPalette::Window, paper);
    colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    owner.setPalette(colors);
    owner.resize(ui::px(1072), ui::px(800));
    ui::PagerBar pager(&owner, "hint");
    pager.setGeometry(0, owner.height() - pager.height(), owner.width(), pager.height());
    const QRect gap(ui::px(40), ui::px(400), owner.width() - ui::px(80), ui::px(200));
    auto *hint = owner.findChild<QLabel *>("hintContinuationHint");
    QVERIFY(hint);
    PaintRegions paints;
    owner.installEventFilter(&paints);
    owner.show();
    for (int change = 0; change < 4; ++change) {
        pager.setPage(0, 2);
        pager.setBlankArea(gap);
        QTRY_VERIFY(hint->isVisible());
        QCoreApplication::processEvents();
        const auto visible = owner.grab().toImage().copy(gap);
        QImage blank(visible.size(), visible.format());
        blank.fill(paper);
        QVERIFY(visible != blank);
        paints.painted = {};
        if (change == 0)
            pager.setPage(1, 2);
        else if (change == 1)
            pager.setPage(0, 1);
        else if (change == 2)
            pager.setBlankArea(QRect(gap.topLeft(), QSize(gap.width(), 1)));
        else
            pager.setPage(0, 2);
        QVERIFY(hint->isHidden());
        // Check the actual damage before grab() can force a fresh render.
        QTRY_VERIFY(paints.painted.contains(gap));
        QCOMPARE(owner.grab().toImage().copy(gap), blank);
    }
}

// Checks that rows, trailing row actions and menu actions press gray, while a selected row and a pressed toolbar cell fill with ink.
void ReaderUiTests::listPressFeedback_data()
{
    variants();
}

void ReaderUiTests::listPressFeedback()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    host.setPalette(ui::readerPalette(host.palette(), dark));
    host.resize(ui::px(1072), ui::px(1448));
    ui::ListRow row(&host);
    row.resize(ui::px(700), ui::px(160));
    auto *more = row.addAction("more", "More");
    row.setActionIcon(ui::ControlIcon::More);
    ui::ActionMenu menu(&host, {},
                        { ui::actionItem("Modify bookmark", "modify", ui::ControlIcon::Pin, {}) });
    menu.setPalette(host.palette());
    menu.card()->setPalette(host.palette());
    menu.fitCard();
    const auto background = [](QWidget *widget) {
        return widget->grab().toImage().pixelColor(ui::px(8), ui::px(8));
    };
    const auto gray = ui::themeColors(dark).pressedPaper;
    row.setDown(true);
    QCOMPARE(background(&row), gray);
    more->setDown(true);
    QCOMPARE(background(more), gray);
    auto *action = menu.action("modify");
    action->setDown(true);
    QCOMPARE(background(action), gray);
    action->setDown(false);
    QCOMPARE(background(action), ui::themeColors(dark).paper);
    row.setCheckable(true);
    row.setChecked(true);
    QCOMPARE(background(&row), ui::themeColors(dark).ink);
    ui::CellButton toolbar(ui::ControlIcon::Search, &host);
    toolbar.resize(ui::px(112), ui::px(112));
    toolbar.setDown(true);
    QCOMPARE(background(&toolbar), ui::themeColors(dark).ink);
}

// Checks the gray press on checkbox rows and color swatches, its cancellation and the unchanged disabled controls.
void ReaderUiTests::optionAndSwatchPressFeedback_data()
{
    variants();
}

void ReaderUiTests::optionAndSwatchPressFeedback()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    host.setPalette(ui::readerPalette(host.palette(), dark));
    host.resize(ui::px(800), ui::px(500));
    ui::DescribedOption option("Check at start", "Scan configured folders", &host);
    auto look = option.presentation();
    look.indicator = ui::DescribedOption::Indicator::Square;
    option.setPresentation(look);
    option.resize(ui::px(700), ui::px(160));
    ui::HighlightSwatch swatch("yellow", "Yellow", &host);
    swatch.move(0, ui::px(200));
    swatch.resize(ui::px(160), swatch.height());
    host.show();
    for (auto *control :
         { static_cast<QAbstractButton *>(&option), static_cast<QAbstractButton *>(&swatch) }) {
        for (bool checked : { false, true }) {
            control->setChecked(checked);
            const auto normal = control->grab().toImage();
            QTest::mousePress(control, Qt::LeftButton);
            QVERIFY(control->isDown());
            QCOMPARE(control->grab().toImage().pixelColor(ui::px(4), ui::px(4)),
                     ui::themeColors(dark).pressedPaper);
            QCOMPARE(control->isChecked(), checked);
            QTest::mouseRelease(control, Qt::LeftButton, Qt::NoModifier, QPoint(-1, -1));
            QVERIFY(!control->isDown());
            QCOMPARE(control->grab().toImage(), normal);
        }
        control->setEnabled(false);
        control->setDown(true);
        QCOMPARE(control->grab().toImage().pixelColor(ui::px(4), ui::px(4)),
                 ui::themeColors(dark).paper);
    }
}

// A new palette replaces the text colors that style sheets gave widgets.
// refreshInterfaceText gives them back, as after a palette-only theme switch.
void ReaderUiTests::paletteSwitchKeepsSheetColors()
{
    QWidget root;
    root.setStyleSheet("QLabel{color:#cccccc;}");
    QLabel caption("CAPTION", &root);
    root.show();
    QVERIFY(QTest::qWaitForWindowExposed(&root));
    const QColor sheet(0xcc, 0xcc, 0xcc);
    QCOMPARE(caption.palette().color(QPalette::WindowText), sheet);
    auto palette = caption.palette();
    palette.setColor(QPalette::WindowText, Qt::white);
    caption.setPalette(palette);
    QCOMPARE(caption.palette().color(QPalette::WindowText), QColor(Qt::white));
    ui::refreshInterfaceText(&root);
    QCOMPARE(caption.palette().color(QPalette::WindowText), sheet);
}

// Moving the feedback card must keep its pointer anchored to the button and allow input.
void ReaderUiTests::buttonFeedbackPointsInsideButton()
{
    QWidget owner;
    owner.resize(800, 600);
    QPushButton button("Save", &owner);
    button.setGeometry(600, 300, 100, 100);
    ui::ButtonFeedback feedback(&owner);
    owner.show();
    feedback.showFor(&button, "Added to My Words");
    QVERIFY(feedback.isVisible());
    QVERIFY(!feedback.inputBarrier());
    QVERIFY(feedback.testAttribute(Qt::WA_TransparentForMouseEvents));
    QVERIFY(feedback.card()->geometry().bottom() > button.y());
    QVERIFY(feedback.card()->geometry().bottom() < button.geometry().center().y());
    auto *pointer = feedback.findChild<QWidget *>("anchorPointer");
    QVERIFY(pointer && pointer->isVisible());
    QVERIFY(pointer->geometry().bottom() > button.y());
    QVERIFY(button.geometry().contains(pointer->geometry().center().x(),
                                       pointer->geometry().bottom()));
    feedback.showFor(&button, "Bookmark added!", { ui::ButtonFeedback::AnchorSide::Left, {}, {} });
    QVERIFY(feedback.card()->geometry().right() < button.x());
    QVERIFY(qAbs(pointer->geometry().center().y() - button.geometry().center().y()) <= 1);
    QVERIFY(pointer->property("card_left").toBool());
    const auto tip = pointer->geometry().topRight() + QPoint(0, pointer->height() / 2);
    const auto before = feedback.card()->pos();
    feedback.showFor(&button, "Bookmark added!",
                     { ui::ButtonFeedback::AnchorSide::Left, {}, QPoint(ui::px(8), ui::px(8)) });
    QCOMPARE(feedback.card()->pos(), before + QPoint(ui::px(8), ui::px(8)));
    QCOMPARE(pointer->geometry().topRight() + QPoint(0, pointer->height() / 2), tip);
    // A button at the top uses the same pointer below the bar.
    button.move(600, 0);
    feedback.showFor(&button, "Removed from My Words");
    QVERIFY(feedback.card()->y() < button.geometry().bottom());
    QVERIFY(feedback.card()->y() > button.geometry().center().y());
    QVERIFY(pointer->y() < button.geometry().bottom());
    QTRY_VERIFY(!feedback.isVisible());
}
