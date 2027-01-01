#include "reader_ui.h"
#include "reading/rendering_mode.h"
#include <QScopeGuard>
#include "app/reader/window/opening.h"
#include "app/reader_window.h"
#include "platform/api/reader_host_services.h"
#include "ui/controls/options/described_option.h"
#include "support/strings.h"
#include "tests/support/host_presentation.h"
#include "tests/support/paint_regions.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QResizeEvent>
#include <QSignalSpy>
#include <QTest>

using namespace kobalt;
using test::PaintRegions;

// A hidden reader can resize before it has a book and keep its controls when the hook starts.
void ReaderUiTests::preparedReaderSurvivesAnimationChange()
{
    ReaderDisplay display;
    ReaderHardware hardware;
    ReaderIntegrations integrations;
    hardware.pageButtons = hardware.reverseLandscapeButtons = [] { return false; };
    auto support = PageAnimationSupport::Unavailable;
    display.animationSupport = [&] { return support; };
    std::shared_ptr<reader::PreparedControls> controls;
    QJsonObject preferences;
    QPointer<QWidget> window;
    {
        QWidget host;
        reader::prepareControls(controls, display, hardware, integrations, false, &preferences,
                                &host);
        window = host.findChild<QWidget *>("preparedReaderControls");
        QVERIFY(window && window->isHidden());
        QResizeEvent resize(QSize(1072, 1448), window->size());
        QCoreApplication::sendEvent(window, &resize);
        QVERIFY(window->isHidden());
        QPointer<QWidget> menu = window->findChild<QWidget *>("readingMenuSettings");
        QPointer<ui::DescribedOption> option = dynamic_cast<ui::DescribedOption *>(
                window->findChild<QWidget *>("settingsPageAnimations"));
        QVERIFY(menu && option && !option->isEnabled());
        // A host stylesheet can replace a control's palette after preparation.
        const auto prepared = menu->palette();
        auto changed = prepared;
        changed.setColor(QPalette::Mid, QColor(234, 21, 182));
        menu->setPalette(changed);
        QVERIFY(menu->palette() != prepared);
        support = PageAnimationSupport::Supported;
        display.backButtonLabel = strings::get("library.exit_to_library");
        reader::prepareControls(controls, display, hardware, integrations, false, &preferences,
                                &host);
        QVERIFY(window && menu && option);
        QCOMPARE(menu->palette(), prepared);
        auto *title = window->findChild<QLabel *>("readingMenuReturnTitle");
        QVERIFY(title);
        QCOMPARE(title->text(), display.backButtonLabel);
        QCOMPARE(title->parentWidget()->accessibleName(), display.backButtonLabel);
        QVERIFY(option->isEnabled());
        QCOMPARE(option->descriptionText(), strings::get("settings.animations_description"));
    }
    QVERIFY(!window);
    QWidget next;
    reader::prepareControls(controls, display, hardware, integrations, false, &preferences, &next);
    QVERIFY(next.findChild<QWidget *>("readingMenuSettings"));
}

// A book can open before all controls exist. The hook starts in between.
void ReaderUiTests::partlyPreparedReaderSeesAnimationChange()
{
    ReaderDisplay display;
    ReaderHardware hardware;
    ReaderIntegrations integrations;
    hardware.pageButtons = hardware.reverseLandscapeButtons = [] { return false; };
    auto support = PageAnimationSupport::Unavailable;
    display.animationSupport = [&] { return support; };
    std::shared_ptr<reader::PreparedControls> controls;
    QJsonObject preferences;
    QWidget host;
    const auto prepare = [&](bool onePart) {
        return reader::prepareControls(controls, display, hardware, integrations, false,
                                       &preferences, &host, onePart);
    };
    // Interrupt between the appearance and header/footer sheets, then
    // change animation support between the Display and Zen sections.
    while (!host.findChild<QWidget *>("appearanceFont"))
        QVERIFY(!prepare(true));
    QVERIFY(!host.findChild<QWidget *>("headerFooterHint"));
    QVERIFY(!prepare(true));
    QVERIFY(host.findChild<QWidget *>("headerFooterHint"));
    while (!host.findChild<QWidget *>("settingsPanel"))
        QVERIFY(!prepare(true));
    QVERIFY(host.findChild<QWidget *>("settingsPageAnimations"));
    support = PageAnimationSupport::Supported;
    QVERIFY(prepare(false));
    QVERIFY(host.findChild<QWidget *>("bottomNavigation"));
    auto *option = dynamic_cast<ui::DescribedOption *>(
            host.findChild<QWidget *>("settingsPageAnimations"));
    QVERIFY(option && option->isEnabled());
}

void ReaderUiTests::openingProgressPaintsAfterTheEventLoop()
{
    QWidget owner;
    owner.resize(600, 800);
    auto opening = createEmbeddedOpening(&owner, test::makeHostPresentation);
    opening->window()->setGeometry(owner.rect());
    owner.show();
    opening->window()->show();
    QCoreApplication::processEvents();
    auto *bar = opening->window()->findChild<QProgressBar *>("openingProgress");
    QVERIFY(bar);
    QVERIFY(bar->isVisible());
    PaintRegions paints;
    bar->installEventFilter(&paints);
    opening->setProgress(20);
    opening->setProgress(40);
    QCOMPARE(bar->value(), 40);
    QCOMPARE(paints.count, 0);
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 1);
    paints.count = 0;
    opening->setProgress(40);
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 0);
    opening->setProgress(60);
    opening->setProgress(100);
    opening->window()->hide();
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 0);
}

// An opening step paints at once, without an event-loop pass, so the full
// bar is on screen before showing the reader keeps the main thread busy.
void ReaderUiTests::openingProgressStepsPaintAtOnce()
{
    QWidget owner;
    owner.resize(600, 800);
    auto opening = createEmbeddedOpening(&owner, test::makeHostPresentation);
    opening->window()->setGeometry(owner.rect());
    owner.show();
    opening->window()->show();
    QCoreApplication::processEvents();
    auto *bar = opening->window()->findChild<QProgressBar *>("openingProgress");
    QVERIFY(bar);
    PaintRegions paints;
    bar->installEventFilter(&paints);
    opening->showProgress(33);
    QCOMPARE(bar->value(), 33);
    QCOMPARE(paints.count, 1);
    // The step does not paint again later: each paint is an e-ink refresh.
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 1);
    opening->showProgress(33);
    QCOMPARE(paints.count, 1);
    opening->showProgress(100);
    QCOMPARE(bar->value(), 100);
    QCOMPARE(paints.count, 2);
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 2);

    QWidget hiddenOwner;
    hiddenOwner.resize(600, 800);
    auto hidden = createEmbeddedOpening(&hiddenOwner, test::makeHostPresentation);
    auto *hiddenBar = hidden->window()->findChild<QProgressBar *>("openingProgress");
    QVERIFY(hiddenBar);
    PaintRegions hiddenPaints;
    hiddenBar->installEventFilter(&hiddenPaints);
    hidden->showProgress(67);
    QCOMPARE(hiddenBar->value(), 67);
    QCOMPARE(hiddenPaints.count, 0);
}

// The logo and every thumbnail share the same progress and status anchors.
void ReaderUiTests::openingLogoLayout()
{
    for (const QSize screen : { QSize(1072, 1448), QSize(1448, 1072), QSize(600, 800) }) {
        QWidget owner;
        owner.resize(screen);
        auto opening = createEmbeddedOpening(&owner, test::makeHostPresentation);
        auto *view = opening->window();
        view->setGeometry(owner.rect());
        owner.show();
        view->show();
        QVERIFY(view->findChild<QLabel *>("openingBrand")->isVisible());
        {
            namespace opening = ui::metrics::opening;
            const qreal scale = qMin(screen.width() / opening::referenceWidth,
                                     screen.height() / opening::referenceHeight);
            auto *brand = view->findChild<QLabel *>("openingBrand");
            auto *hint = view->findChild<QLabel *>("openingHint");
            const qreal logoTop = brand->y() - (opening::brand.top() - opening::icon.top()) * scale;
            const QFontMetricsF metrics(hint->font());
            const qreal baseline = hint->geometry().center().y() + 0.5
                    + (metrics.ascent() - metrics.descent()) / 2;
            QVERIFY2(qAbs((logoTop + baseline) / 2 - screen.height() / 2.0) <= 1.5,
                     qPrintable(QString("Logo group %1..%2 on %3")
                                        .arg(logoTop)
                                        .arg(baseline)
                                        .arg(screen.height())));
        }
        auto *bar = view->findChild<QProgressBar *>("openingProgress");
        QVERIFY(bar && bar->isVisible());
        const auto track = bar->geometry();
        opening->showProgress(45);
        opening->setReopening();
        QCoreApplication::processEvents();
        QCOMPARE(bar->geometry(), track);
        QCOMPARE(bar->value(), 45);
        auto *hint = view->findChild<QLabel *>("openingHint");
        for (const QSize size : { QSize(240, 360), QSize(240, 100), QSize(90, 360) }) {
            auto illustrated = createEmbeddedOpening(&owner, test::makeHostPresentation);
            auto *dialog = illustrated->window();
            dialog->setGeometry(owner.rect());
            QImage thumbnail(size, QImage::Format_RGB32);
            thumbnail.fill(Qt::red);
            illustrated->setCover(thumbnail);
            dialog->show();
            auto *progress = dialog->findChild<QProgressBar *>("openingProgress");
            auto *status = dialog->findChild<QLabel *>("openingHint");
            QVERIFY(dialog->findChild<QLabel *>("openingBrand")->isHidden());
            QCOMPARE(progress->geometry(), track);
            QCOMPARE(status->geometry(), hint->geometry());
            const auto pixels = dialog->grab().toImage();
            namespace layout = ui::metrics::opening;
            const auto factor = qMin(screen.width() / layout::referenceWidth,
                                     screen.height() / layout::referenceHeight);
            const auto y = screen.height() / 2.0
                    + (layout::cover.center().y() - layout::referenceHeight / 2) * factor;
            QCOMPARE(pixels.pixelColor(pixels.width() / 2, qRound(y * pixels.devicePixelRatio())),
                     QColor(Qt::red));
            illustrated->showFallback(OpeningFallback::Protected, {});
            QCOMPARE(progress->geometry(), track);
            QCOMPARE(status->geometry(), hint->geometry());
            QVERIFY(dialog->findChild<QLabel *>("openingBrand")->isHidden());
        }
    }
}

void ReaderUiTests::openingHandoffLayout_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("protectedBook");
    QTest::addColumn<bool>("resources");
    QTest::newRow("resources") << false << false << true;
    for (bool dark : { false, true })
        for (bool protectedBook : { false, true })
            QTest::newRow(qPrintable(QString("%1-%2")
                                             .arg(dark ? "dark" : "light")
                                             .arg(protectedBook ? "protected" : "remembered")))
                    << dark << protectedBook << false;
}

// Native handoff keeps the logo, completed bar and status anchors in both themes.
void ReaderUiTests::openingHandoffLayout()
{
    QFETCH(bool, dark);
    QFETCH(bool, protectedBook);
    QFETCH(bool, resources);
    for (const auto screen : { QSize(1072, 1448), QSize(1448, 1072), QSize(720, 1600),
                               QSize(1480, 720), QSize(320, 480) }) {
        QWidget owner;
        auto opening = createOpening(&owner, { { "dark_mode", dark } }, test::makeHostPresentation);
        auto *view = opening->window();
        view->resize(screen);
        opening->setProgress(45);
        view->show();
        QCoreApplication::processEvents();
        auto *bar = view->findChild<QProgressBar *>("openingProgress");
        auto *label = view->findChild<QLabel *>("openingLabel");
        auto *hint = view->findChild<QLabel *>("openingHint");
        auto *redirect = view->findChild<QWidget *>("openingRedirect");
        QVERIFY(redirect && !redirect->isVisible());
        const auto barRect = bar->geometry(), hintRect = hint->geometry();
        const int labelCenter = label->geometry().center().y();
        // Deliver deferred show and resize work before measuring the handoff.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateLater);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
        QCoreApplication::processEvents();
        const auto brand = protectedBook ? QString() : QStringLiteral("Tolino");
        opening->showFallback(
                protectedBook ? OpeningFallback::Protected : OpeningFallback::Remembered, brand);
        QCoreApplication::processEvents();
        QCOMPARE(bar->geometry(), barRect);
        QCOMPARE(hint->geometry(), hintRect);
        QCOMPARE(label->geometry().center().y(), labelCenter);
        QVERIFY(bar->isVisible() && hint->isVisible() && redirect->isVisible());
        QCOMPARE(bar->value(), 100);
        opening->setProgress(80);
        QCOMPARE(bar->value(), 100);
        QCOMPARE(label->text(),
                 protectedBook ? strings::get("opening.native")
                               : strings::get("opening.native_brand").arg("Tolino"));
        QCOMPARE(hint->text(),
                 QLocale().toUpper(
                         protectedBook ? strings::get("opening.protected")
                                       : strings::get("opening.remembered_brand").arg("Tolino")));
        QVERIFY(ui::interfaceTextWidth(hint->text(), hint->font()) <= hint->width());
        QVERIFY(view->rect().contains(label->geometry()));
        QVERIFY(view->rect().contains(redirect->geometry()));
        QVERIFY(redirect->geometry().right() < label->geometry().left());
        QVERIFY(label->geometry().bottom() < bar->geometry().top());
        const auto row = redirect->geometry().united(label->geometry());
        QVERIFY(qAbs(row.center().x() - view->rect().center().x()) <= 1);
        QVERIFY(view->findChild<QLabel *>("openingBrand")->isVisible());
        opening->showFallback(resources ? OpeningFallback::Resources : OpeningFallback::Failure,
                              brand);
        QVERIFY(!redirect->isVisible() && !bar->isVisible() && !hint->isVisible());
        auto *failure =
                dynamic_cast<ui::ChoiceModal *>(view->findChild<QWidget *>("openingFailure"));
        QVERIFY(failure && failure->isVisible());
        QCOMPARE(failure->descriptionLabel()->text(),
                 resources ? strings::get("opening.resources_detail")
                         : protectedBook
                         ? strings::get("opening.failed_detail")
                         : strings::get("opening.failed_detail_brand").arg("Tolino"));
    }
}

// A failed backup still offers the built-in reader.
void ReaderUiTests::openingDamagedDatabase()
{
    for (const auto state : { OpeningFallback::FreshDatabase, OpeningFallback::DatabaseWrite }) {
        QWidget owner;
        auto opening = createOpening(&owner, {}, test::makeHostPresentation);
        opening->window()->resize(1072, 1448);
        opening->window()->show();
        opening->showFallback(state, {});
        auto *failure = dynamic_cast<ui::ChoiceModal *>(
                opening->window()->findChild<QWidget *>("openingFailure"));
        QVERIFY(failure && failure->isVisible());
        QCOMPARE(failure->descriptionLabel()->text(),
                 state == OpeningFallback::DatabaseWrite ? strings::get("error.database_write")
                                                         : strings::get("error.database_fresh"));
        QVERIFY(opening->window()->rect().contains(failure->card()->geometry()));
    }
    for (const auto *action : { "openingBack", "openingNative", "escape" }) {
        QWidget owner;
        auto opening = createOpening(&owner, {}, test::makeHostPresentation);
        auto *view = opening->window();
        view->resize(1072, 1448);
        view->show();
        opening->showFallback(OpeningFallback::Backup, {});
        auto *failure =
                dynamic_cast<ui::ChoiceModal *>(view->findChild<QWidget *>("openingFailure"));
        QVERIFY(failure && failure->isVisible());
        QCOMPARE(failure->titleLabel()->text(), strings::get("opening.backup_failed"));
        QCOMPARE(failure->descriptionLabel()->text(), strings::get("error.database_backup"));
        QVERIFY(view->rect().contains(failure->card()->geometry()));
        QSignalSpy finished(view, &QDialog::finished);
        if (qstrcmp(action, "escape") == 0)
            QTest::keyClick(failure, Qt::Key_Escape);
        else
            view->findChild<QPushButton *>(action)->click();
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toInt(),
                 qstrcmp(action, "openingNative") == 0 ? int(QDialog::Accepted)
                                                       : int(QDialog::Rejected));
    }
}

void ReaderUiTests::openingMessages_data()
{
    QTest::addColumn<bool>("reopening");
    QTest::newRow("preparing") << false;
    QTest::newRow("reopening") << true;
}

// Both opening paths reserve a visible status line and keep it fixed after the delay.
void ReaderUiTests::openingMessages()
{
    QFETCH(bool, reopening);
    QWidget owner;
    owner.resize(600, 800);
    auto opening = createEmbeddedOpening(&owner, test::makeHostPresentation);
    auto *view = opening->window();
    view->setGeometry(owner.rect());
    owner.show();
    view->show();
    auto *hint = view->findChild<QLabel *>("openingHint");
    QCoreApplication::processEvents();
    auto *bar = view->findChild<QProgressBar *>("openingProgress");
    const auto track = bar->geometry();
    QVERIFY(hint->isVisible());
    QCOMPARE(hint->text(), QLocale().toUpper(strings::get("opening.preparing")));
    if (reopening) {
        opening->setReopening();
        QCOMPARE(hint->text(), QLocale().toUpper(strings::get("opening.reopening")));
    }
    const auto bounds = hint->geometry();
    QTRY_COMPARE_WITH_TIMEOUT(hint->text(),
                              QLocale().toUpper(strings::get("opening.may_take_a_while")), 5000);
    QCOMPARE(hint->geometry(), bounds);
    QCOMPARE(bar->geometry(), track);
    opening->setReopening();
    QCOMPARE(hint->text(), QLocale().toUpper(strings::get("opening.may_take_a_while")));
}

void ReaderUiTests::openingCoverFirstFrame()
{
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    renderingMode::setOverride(0);
    QWidget owner;
    auto opening = createOpeningSurface(&owner, false, test::makeHostPresentation);
    auto *view = opening->window();
    view->resize(1072, 1448);
    QImage thumbnail(355, 503, QImage::Format_RGB32);
    thumbnail.fill(Qt::red);
    opening->setCover(thumbnail);
    opening->setReopening();
    QVERIFY(view->findChildren<QProgressBar *>().isEmpty());
    opening->prepareControls({}, OpeningControls::Waiting);
    QCOMPARE(view->findChild<QLabel *>("openingHint")->text(),
             QLocale().toUpper(strings::get("opening.reopening")));
    int frames = 0;
    opening->afterFirstPaint([&] {
        ++frames;
        const auto first = view->grab().toImage();
        QCOMPARE(first.pixelColor(first.width() / 2, first.height() / 2), QColor(Qt::red));
        QVERIFY(view->findChild<QLabel *>("openingBrand")->isHidden());
        QVERIFY(view->findChild<QLabel *>("openingLabel")->isVisible());
        QVERIFY(view->findChild<QLabel *>("openingHint")->isVisible());
        auto *bar = view->findChild<QProgressBar *>("openingProgress");
        QVERIFY(bar && !bar->isVisible());
        opening->showProgress(45);
        QVERIFY(!bar->isVisible());
        opening->prepareControls({}, OpeningControls::Slow);
        QCOMPARE(view->findChild<QLabel *>("openingLabel")->text(),
                 strings::get("opening.loading"));
        QCOMPARE(view->findChild<QLabel *>("openingHint")->text(),
                 QLocale().toUpper(strings::get("opening.may_take_a_while")));
        QVERIFY(bar->isVisible());
        QCOMPARE(bar->value(), 45);
        QCOMPARE(view->grab().toImage().pixelColor(first.width() / 2, first.height() / 2),
                 QColor(Qt::red));
    });
    view->show();
    QTRY_COMPARE(frames, 1);
}

void ReaderUiTests::openingLogoSplash()
{
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    renderingMode::setOverride(1);
    {
        QWidget owner;
        auto opening = createOpeningSurface(&owner, false, test::makeHostPresentation);
        opening->prepareControls({}, OpeningControls::Slow);
        auto *view = opening->window();
        QCOMPARE(view->findChild<QLabel *>("openingLabel")->text(),
                 strings::get("opening.loading"));
        QCOMPARE(view->findChild<QLabel *>("openingHint")->text(),
                 QLocale().toUpper(strings::get("opening.may_take_a_while")));
    }
    renderingMode::setOverride(2);
    for (bool dark : { false, true }) {
        for (const QSize size : { QSize(1072, 1448), QSize(1448, 1072) }) {
            QWidget owner;
            auto opening = createOpeningSurface(&owner, dark, test::makeHostPresentation);
            auto *view = opening->window();
            view->resize(size);
            QVERIFY(view->findChildren<QLabel *>().isEmpty());
            QVERIFY(view->findChildren<QProgressBar *>().isEmpty());
            bool first = false, controls = false;
            opening->afterFirstPaint([&] {
                first = true;
                auto *cancel = view->findChild<QPushButton *>("openingCancel");
                QVERIFY(cancel && cancel->isVisible());
                QImage pixels(size, QImage::Format_RGB32);
                view->render(&pixels, QPoint(), QRegion(), QWidget::DrawWindowBackground);
                const auto background = dark ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
                QRect ink;
                for (int y = 0; y < pixels.height(); ++y)
                    for (int x = 0; x < pixels.width(); ++x)
                        if (pixels.pixel(x, y) != background)
                            ink = ink.united(QRect(x, y, 1, 1));
                QVERIFY(!ink.isEmpty());
                QVERIFY(qAbs(ink.center().x() - pixels.rect().center().x()) <= 1);
                QVERIFY(qAbs(ink.center().y() - pixels.rect().center().y()) <= 1);
                QVERIFY(ink.width() < size.width() / 2);
                QVERIFY(ink.height() < size.height() / 2);
                // The wordmark extends beyond the narrower six-bar symbol.
                QVERIFY(ink.width() > 80 * qMin(size.width() / 402.0, size.height() / 543.0));
                QVERIFY(view->findChildren<QProgressBar *>().isEmpty());
                opening->prepareControls({ { "dark_mode", dark } }, OpeningControls::Slow);
                QCOMPARE(view->findChild<QPushButton *>("openingCancel"), cancel);
                opening->afterFirstPaint([&] { controls = true; });
            });
            view->show();
            QTRY_VERIFY(first);
            QTRY_VERIFY(controls);
            auto *bar = view->findChild<QProgressBar *>("openingProgress");
            QVERIFY(bar && bar->isVisible());
            opening->setProgress(20);
            QCOMPARE(bar->value(), 20);
            opening->setReopening();
            auto *label = view->findChild<QLabel *>("openingLabel");
            auto *hint = view->findChild<QLabel *>("openingHint");
            QCOMPARE(label->text(), strings::get("opening.loading"));
            QCOMPARE(hint->text(), QLocale().toUpper(strings::get("opening.may_take_a_while")));
            QVERIFY(label->geometry().bottom() < bar->geometry().top());
            QVERIFY(hint->geometry().top() > bar->geometry().bottom());
            for (auto *text : { label, hint }) {
                QVERIFY(text->isVisible() && view->rect().contains(text->geometry()));
                QVERIFY(ui::interfaceTextWidth(text->text(), text->font()) <= text->width());
            }
        }
    }
    QWidget owner;
    auto splash = createOpeningSurface(&owner, false, test::makeHostPresentation);
    bool prepared = false;
    splash->afterFirstPaint([&] { prepared = true; });
    splash->window()->show();
    auto *cancel = splash->window()->findChild<QPushButton *>("openingCancel");
    QVERIFY(cancel && cancel->isVisible());
    QSignalSpy rejected(splash->window(), &QDialog::rejected);
    cancel->click();
    QCOMPARE(rejected.count(), 1);
    QCoreApplication::processEvents();
    QVERIFY(!prepared);

    // A Hybrid opening keeps the logo. Progress and status calls
    // before the controls exist change nothing, and a fallback still
    // gets its controls.
    auto logoOnly = createOpeningSurface(&owner, false, test::makeHostPresentation);
    logoOnly->window()->show();
    logoOnly->setProgress(60);
    logoOnly->setReopening();
    QVERIFY(!logoOnly->window()->findChild<QProgressBar *>("openingProgress"));
    logoOnly->showFallback(OpeningFallback::Protected);
    QVERIFY(logoOnly->window()->findChild<QProgressBar *>("openingProgress"));
    QVERIFY(logoOnly->window()->findChild<QPushButton *>("openingCancel")->isHidden());
    QCOMPARE(logoOnly->window()->findChildren<QPushButton *>("openingCancel").size(), 1);
}

void ReaderUiTests::openingFirstPaintCallback()
{
    QWidget owner;
    owner.resize(600, 800);
    auto opening = createEmbeddedOpening(&owner, test::makeHostPresentation);
    opening->window()->setGeometry(owner.rect());
    int calls = 0;
    opening->afterFirstPaint([&] { ++calls; });
    QCoreApplication::processEvents();
    QCOMPARE(calls, 0);
    owner.show();
    opening->window()->show();
    QTRY_COMPARE(calls, 1);
    opening->window()->update();
    QCoreApplication::processEvents();
    QCOMPARE(calls, 1);

    QWidget otherOwner;
    otherOwner.resize(600, 800);
    auto discarded = createEmbeddedOpening(&otherOwner, test::makeHostPresentation);
    discarded->afterFirstPaint([&] { ++calls; });
    discarded.reset();
    otherOwner.show();
    QCoreApplication::processEvents();
    QCOMPARE(calls, 1);
}
