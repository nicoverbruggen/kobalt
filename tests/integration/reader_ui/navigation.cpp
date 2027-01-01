#include "reader_ui.h"
#include "app/reader/navigation/navigation.h"
#include "hosts/kobo/display/navigation_refresh.h"
#include "platform/api/reader_refresh.h"
#include "support/strings.h"
#include "tests/support/paint_regions.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QPushButton>
#include <QScopeGuard>
#include <QRegion>
#include <QSignalSpy>
#include <QTest>
#include <memory>
#include <vector>

using namespace kobalt;
using test::PaintRegions;

// Reapplying the Recent books divider after pagination must not repaint the button.
void ReaderUiTests::unchangedCellRuleDoesNotRepaint()
{
    QWidget toolbar;
    ui::CellButton recent(ui::ControlIcon::Books, &toolbar);
    PaintRegions paints;
    recent.installEventFilter(&paints);
    recent.resize(130, 112);
    toolbar.show();
    QCoreApplication::processEvents();
    const auto setRule = [&](ui::Edges edges) {
        paints.count = 0;
        recent.setRule(edges);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
        return paints.count;
    };
    QVERIFY(setRule(Qt::RightEdge) > 0);
    QCOMPARE(setRule(Qt::RightEdge), 0);
    QVERIFY(setRule({}) > 0);
    QCOMPARE(setRule({}), 0);
}

void ReaderUiTests::landscapeStatsReturnKeepsDestination()
{
    const auto scale = ui::textScale();
    const auto restore = qScopeGuard([scale] { ui::setLargeText(scale); });
    ui::setLargeText(1.25);
    QWidget owner;
    reader::BottomNavigation bar(&owner);
    bar.resize(ui::px(1448), bar.barHeight());
    bar.show();
    owner.show();
    auto *button = bar.findChild<QPushButton *>("navigationLinkReturn");
    QVERIFY(button);
    const QString chapter = "Island 6";
    const auto note = strings::get("reader.jumped_from_chapter").arg(chapter);
    for (const bool screen : { false, true }) {
        const auto label =
                strings::get(screen ? "reader.return_screen" : "reader.return_page").arg(1234);
        const auto compact =
                strings::get(screen ? "reader.screen_number" : "search_panel.page_number")
                        .arg(1234);
        bar.setReturnLabel(label, note, true, compact, chapter);
        QCoreApplication::processEvents();
        QCOMPARE(button->text(), compact);
        QCOMPARE(button->accessibleName(), label + " " + note);
        namespace chrome = ui::metrics::chrome;
        const int available = button->width() - 2 * chrome::inset - chrome::cellIcon - ui::px(24);
        QVERIFY(ui::interfaceTextWidth(button->text(), ui::interfaceFont(chrome::labelText))
                <= available);
        bar.setReturnLabel(label, note, false, compact, chapter);
        QCOMPARE(button->text(), label);
    }
}

// Checks tab labels when Return takes or releases space in landscape Stats.
void ReaderUiTests::landscapeStatsReturnFitsTabLabels()
{
    QWidget owner;
    reader::BottomNavigation bar(&owner);
    QVERIFY(ui::WidgetTraits::isNavigationBar(&bar));
    QVERIFY(!ui::WidgetTraits::isNavigationBar(&owner));
    bar.setDefaultView(int(NavigationDestination::Stats));
    bar.setReturnLabel({}, {}, true);
    auto *chapters = bar.findChild<QPushButton *>("navigationChapters");
    QVERIFY(chapters);
    int widest = 0, count = 0;
    for (auto *tab : chapters->parentWidget()->findChildren<QPushButton *>()) {
        if (tab->isHidden())
            continue;
        widest = qMax(widest, ui::interfaceTextWidth(tab->text(), tab->font()));
        ++count;
    }
    // All labels just fit at full width. Return shares this row in landscape.
    bar.resize(count * (widest + ui::px(4) + 1), bar.barHeight());
    bar.show();
    owner.show();
    QCoreApplication::processEvents();
    for (const bool returning : { false, true, false }) {
        bar.setReturnLabel(returning ? QStringLiteral("Return to page 6") : QString(), {}, true);
        bar.setLabelsHidden(false);
        QCoreApplication::processEvents();
        QCOMPARE(chapters->property("labels_hidden").toBool(), returning);
    }
}

void ReaderUiTests::navigationPressKeepsDamageInItsTab_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("panelOpen");
    QTest::addColumn<bool>("selected");
    for (bool dark : { false, true })
        for (bool open : { false, true })
            for (bool selected : { false, true })
                QTest::newRow(qPrintable(
                        QString("dark-%1-panel-%2-selected-%3").arg(dark).arg(open).arg(selected)))
                        << dark << open << selected;
}

// Checks that pressing or cancelling a tab leaves unrelated toolbar pixels unpainted.
void ReaderUiTests::navigationPressKeepsDamageInItsTab()
{
    QFETCH(bool, dark);
    QFETCH(bool, panelOpen);
    QFETCH(bool, selected);
    QWidget owner;
    owner.resize(1072, 1448);
    kobalt::ui::WidgetTheme::setDark(&owner, dark);
    owner.setPalette(ui::readerPalette(owner.palette(), dark));
    reader::BottomNavigation bar(&owner);
    bar.setReturnLabel({}, {});
    bar.setGeometry(0, owner.height() - bar.barHeight(), owner.width(), bar.barHeight());
    bar.setPanelOpen(panelOpen);
    bar.select(-1, true, true);
    bar.show();
    owner.show();
    QVERIFY(QTest::qWaitForWindowExposed(&owner));
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
    PaintRegions paints;
    bar.installEventFilter(&paints);
    for (const char *name : { "navigationChapters", "navigationSeek", "navigationText",
                              "navigationLayout", "navigationLight", "navigationStats" }) {
        auto *tab = bar.findChild<QPushButton *>(name);
        QVERIFY(tab && tab->isVisible());
        tab->setChecked(selected);
        tab->setFocus();
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
        const auto before = bar.grab().toImage();
        const QRect column(tab->mapTo(&bar, QPoint()).x(), 0, tab->width(), bar.height());
        paints.painted = {};
        QTest::mousePress(tab, Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(tab->isDown());
        QVERIFY2(paints.painted.subtracted(column).isEmpty(),
                 "Pressing one tab repaints the rest of the navigation bar");
        paints.painted = {};
        // Cancel outside the tab so its pressed fill must be cleared.
        QTest::mouseMove(tab, QPoint(-10, -10));
        QTest::mouseRelease(tab, Qt::LeftButton, Qt::NoModifier, QPoint(-10, -10));
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
        QVERIFY(!tab->isDown());
        QVERIFY2(paints.painted.subtracted(column).isEmpty(),
                 "Cancelling one tab repaints the rest of the navigation bar");
        QCOMPARE(bar.grab().toImage(), before);
        tab->setChecked(false);
    }
    if (!selected && !panelOpen) {
        auto *seek = bar.findChild<QPushButton *>("navigationSeek");
        QSignalSpy clicks(seek, &QPushButton::clicked);
        const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
        auto touch = QTest::touchEvent(&owner, device.get(), false);
        const auto center = seek->rect().center();
        QCOMPARE(owner.childAt(seek->mapTo(&owner, center)), seek);
        QVERIFY(seek->isEnabled() && seek->testAttribute(Qt::WA_AcceptTouchEvents));
        const auto before = bar.grab().toImage();
        touch.press(0, center, seek).commit();
        QCOMPARE(bar.grab().toImage(), before);
        touch.release(0, QPoint(-10, -10), seek).commit();
        QCOMPARE(clicks.count(), 0);
        touch.press(0, center, seek).commit();
        QCOMPARE(clicks.count(), 0);
        touch.release(0, center, seek).commit();
        QCOMPARE(clicks.count(), 1);
    }
}

namespace {
void checkControlTransitions()
{
    using namespace kobalt::platform;
    QWidget host;
    QWidget reader(&host);

    struct Changes final : QObject
    {
        std::vector<RefreshHint> hints;
        bool openOnDismissal = false;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (RefreshHintChange::is(event, RefreshHint::NavigationDismissal)) {
                hints.push_back(RefreshHint::NavigationDismissal);
                if (openOnDismissal)
                    setControlsOpening(static_cast<QWidget *>(object), true);
            }
            if (RefreshHintChange::is(event, RefreshHint::ControlsOpening))
                hints.push_back(RefreshHint::ControlsOpening);
            return false;
        }
    } changes;

    reader.installEventFilter(&changes);
    const auto empty = takeControlTransitions(&reader);
    QVERIFY(!empty.navigationDismissal && !empty.opening);
    const std::vector<RefreshHint> first{ RefreshHint::NavigationDismissal,
                                          RefreshHint::ControlsOpening };
    QVERIFY(changes.hints == first);
    changes.hints.clear();
    takeControlTransitions(&reader);
    QVERIFY(changes.hints.empty());

    setNavigationDismissal(&reader, true);
    setNavigationDismissalPlain(&reader, true);
    setPlainControls(&reader, true);
    setPartialControls(&reader, QRect(0, 0, 100, 100));
    const QRect latest(10, 20, 40, 50);
    setPartialControls(&reader, latest);
    takeReaderRefresh(&reader);
    QVERIFY(!controlsRefresh(&host).navigationDismissal);
    changes.hints.clear();
    changes.openOnDismissal = true;
    const auto frame = takeControlTransitions(&reader);
    QVERIFY(frame.navigationDismissal && frame.opening);
    const std::vector<RefreshHint> nested{ RefreshHint::NavigationDismissal,
                                           RefreshHint::ControlsOpening,
                                           RefreshHint::ControlsOpening };
    QVERIFY(changes.hints == nested);
    const auto current = controlsRefresh(&reader);
    QVERIFY(!current.navigationDismissal && !current.opening);
    QVERIFY(current.navigationDismissalPlain && current.plain);
    QCOMPARE(current.partial, latest);
}
} // namespace

// Checks partial tab refresh coverage without changing panel or overlay cleanup policies.
void ReaderUiTests::navigationRefreshKeepsOverlayAndPanelPolicies()
{
    checkControlTransitions();
    QWidget owner;
    owner.resize(300, 400);

    struct Bar final : QWidget, ui::WidgetTraits
    {
        explicit Bar(QWidget *parent) : QWidget(parent), WidgetTraits(this)
        {
            setNavigationBar(true);
        }
    } bar(&owner);

    bar.setGeometry(0, 340, 300, 60);
    QWidget overlay(&owner);
    overlay.setGeometry(100, 320, 100, 80);
    owner.show();
    bar.show();
    overlay.show();
    overlay.raise();
    const auto navigation = navigationRefreshRegion(&owner);
    QCOMPARE(navigation, QRegion(bar.geometry()).subtracted(overlay.geometry()));
    using Policies = QVector<QPair<QRect, quint64>>;
    constexpr quint64 text = 16, repair = 32, full = 2, partial = 1, modes = 3;
    const QRect combined(0, 200, 300, 200);
    const auto selected = partialNavigationRefresh(Policies{ { combined, text | full } }, combined,
                                                   navigation, text | full, modes, partial);
    QRegion coverage, partialCoverage;
    for (const auto &entry : selected) {
        QVERIFY(coverage.intersected(entry.first).isEmpty());
        coverage += entry.first;
        if (entry.second == (text | partial))
            partialCoverage += entry.first;
        else
            QCOMPARE(entry.second, text | full);
    }
    QCOMPARE(coverage, QRegion(combined));
    QCOMPARE(partialCoverage, navigation);
    coverage = {};
    partialCoverage = {};
    submitNavigationRefresh(Policies{ { combined, text | full }, { bar.geometry(), text | full } },
                            combined, navigation, text | full, modes, partial, 64,
                            [&](const QRegion &damage, const Policies &policies) {
                                QVERIFY(coverage.intersected(damage).isEmpty());
                                coverage += damage;
                                const bool tabs = damage.subtracted(navigation).isEmpty();
                                QVERIFY(tabs || damage.intersected(navigation).isEmpty());
                                for (const auto &entry : policies) {
                                    QVERIFY(damage.contains(entry.first));
                                    QCOMPARE(entry.second,
                                             text | (tabs ? partial : full) | quint64(64));
                                }
                                if (tabs)
                                    partialCoverage += damage;
                            });
    QCOMPARE(coverage, QRegion(combined));
    QCOMPARE(partialCoverage, navigation);
    const Policies clean{ { combined, repair | full } };
    QCOMPARE(partialNavigationRefresh(clean, combined, navigation, text | full, modes, partial),
             clean);
    int unchangedCalls = 0;
    submitNavigationRefresh(clean, combined, navigation, text | full, modes, partial, 64,
                            [&](const QRegion &damage, const Policies &policies) {
                                ++unchangedCalls;
                                QCOMPARE(damage, QRegion(combined));
                                QCOMPARE(policies, clean);
                            });
    QCOMPARE(unchangedCalls, 1);
    for (bool plain : { true, false }) {
        int calls = 0;
        const bool handled = submitNavigationDismissal(
                Policies{ { combined, text | full } }, combined, navigation, text | full,
                repair | full, modes, partial, full, 64, plain,
                [&](const QRegion &damage, const Policies &policies) {
                    ++calls;
                    QCOMPARE(damage, QRegion(combined));
                    QCOMPARE(policies.size(), 1);
                    QCOMPARE(policies[0].second, text | (plain ? partial : full) | quint64(64));
                });
        QVERIFY(handled);
        QCOMPARE(calls, 1);
    }
    const Policies mixed{ { QRect(0, 200, 300, 140), repair | full },
                          { bar.geometry(), text | full } };
    int mixedCalls = 0;
    QVERIFY(submitNavigationDismissal(
            mixed, combined, navigation, text | full, repair | full, modes, partial, full, 64, true,
            [&](const QRegion &damage, const Policies &policies) {
                ++mixedCalls;
                QCOMPARE(damage, QRegion(combined));
                QCOMPARE(policies.size(), mixed.size());
                for (int i = 0; i < policies.size(); ++i) {
                    QCOMPARE(policies[i].first, mixed[i].first);
                    QCOMPARE(policies[i].second, mixed[i].second | quint64(64));
                }
            }));
    QCOMPARE(mixedCalls, 1);
    bool unfamiliarSubmitted = false;
    QVERIFY(!submitNavigationDismissal(
            Policies{ { combined, quint64(128) | full } }, combined, navigation, text | full,
            repair | full, modes, partial, full, 64, true,
            [&](const QRegion &, const Policies &) { unfamiliarSubmitted = true; }));
    QVERIFY(!unfamiliarSubmitted);
    // A masked overlay covers only its painted/input region, not its gaps.
    overlay.setMask(QRegion(0, 0, 100, 40));
    QCOMPARE(navigationRefreshRegion(&owner),
             QRegion(bar.geometry()).subtracted(QRect(100, 340, 100, 20)));
    overlay.hide();
    QCOMPARE(navigationRefreshRegion(&owner), QRegion(bar.geometry()));
    bar.hide();
    QVERIFY(navigationRefreshRegion(&owner).isEmpty());
}
