#include "ui/controls/text.h"
#include "app/reader/panels/choice.h"
#include "ui/dialogs/modal_overlay.h"
#include "fixture.h"

namespace desktop_tests {
void verticalJustificationTour(Fixture &fixture, const QString &name, bool screenshots)
{
    const auto scene = [&](const QString &suffix) {
        return !screenshots || capture(fixture, name + "-vertical-" + suffix);
    };
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto fullProsePage = [&] {
        // Pagination varies with the viewport. Stop at the end of the book.
        for (;;) {
            const bool fills =
                    fixture.coordinateQuery(book, false, [](EngineDocument &coordinates) {
                        const int page = coordinates.page();
                        if (!coordinates.applyAppearance(kobalt::appearance::Patch(
                                    { { "vertical_justification", "off" },
                                      { "vertical_spacing_scope", "all" } })))
                            return false;
                        const auto before = coordinates.image(page);
                        if (!coordinates.applyAppearance(kobalt::appearance::Patch(
                                    { { "vertical_justification", "expand" } }))
                            || coordinates.image(page) == before)
                            return false;
                        return coordinates.applyAppearance(kobalt::appearance::Patch(
                                       { { "vertical_justification", "center" } }))
                                && coordinates.image(page) != before;
                    });
            if (fills)
                return true;
            const int previous = fixture.state().value("page").toInt();
            if (!fixture.turnPage(1) || fixture.state().value("page").toInt() <= previous)
                return false;
        }
    };
    QVERIFY2(fullProsePage(), "No full prose page found for the vertical spacing sample");
    const auto before = static_cast<ReadingPage *>(fixture.widget("readingPage"))->image;
    const auto pageCount = fixture.state().value("pages");
    QVERIFY(scene("off"));
    const auto settings = [&](const QString &mode, bool columns, bool config,
                              bool protection = false) {
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        // A resized canvas can report model state before its controls have
        // reached their new visible positions. Wait before sending the click.
        const auto settingsReady = [&] {
            auto *target = fixture.widget("readingMenuSettings");
            auto *reader = fixture.window.readerWindow();
            auto *canvas = fixture.window.findChild<QGraphicsView *>();
            return target && reader && canvas && target->isVisible() && target->isEnabled()
                    && canvas->viewport()->rect().contains(
                            canvas->mapFromScene(target->mapTo(reader, target->rect().center())));
        };
        QTRY_VERIFY(settingsReady());

        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsStyling"));
        auto reveal = [&](const char *key) {
            QCoreApplication::processEvents();
            // Choice captions can change row heights and repaginate Settings.
            // Start from the first page rather than assuming a forward-only tour.
            for (int i = 0; i < 8; ++i) {
                auto *previous = fixture.widget("settingsOptionsPrevious");
                if (!previous || !previous->isEnabled())
                    break;
                if (!fixture.press("settingsOptionsPrevious"))
                    return false;
                QCoreApplication::processEvents();
            }
            for (int i = 0; i < 8; ++i) {
                auto *row = fixture.widget(key);
                if (row && row->visibleRegion().contains(row->rect().center()))
                    return true;
                if (!fixture.press("settingsOptionsNext"))
                    return false;
                QCoreApplication::processEvents();
            }
            return false;
        };
        QVERIFY(reveal("settingsVerticalSpacing"));
        if (config)
            QVERIFY(scene("settings"));
        QVERIFY(fixture.press("settingsVerticalSpacing"));
        QTRY_VERIFY(fixture.visible("settingsVerticalSpacing_off"));
        QTRY_VERIFY_WITH_TIMEOUT(
                fixture.widget("settingsStylingPreview")->property("sample_ready").toBool(), 10000);
        if (config) {
            QVERIFY(scene("choices"));
            QVERIFY(fixture.press("settingsVerticalSpacing_center"));
            QVERIFY(scene("choices-center"));
            QVERIFY(fixture.press("settingsVerticalSpacing_expand"));
            QVERIFY(scene("choices-expand"));
        }
        QVERIFY(fixture.press(qPrintable("settingsVerticalSpacing_" + mode)));
        QVERIFY(fixture.visible("settingsVerticalSpacingPopup"));
        QVERIFY(!fixture.widget("settingsVerticalSpacingScope"));
        auto *scope = fixture.widget("settingsVerticalSpacingScopeControls");
        QVERIFY(scope);
        QCOMPARE(scope->isEnabled(), mode != "off");
        auto *overlay =
                static_cast<ui::ModalOverlay *>(fixture.widget("settingsVerticalSpacingPopup"));
        QTRY_VERIFY(overlay->rect().contains(overlay->card()->geometry()));
        const auto *preview = fixture.widget("settingsStylingPreview");
        const auto *modeControls = fixture.widget("settingsVerticalSpacing_off")->parentWidget();
        QTRY_VERIFY(preview->geometry().bottom() < modeControls->geometry().top());
        QVERIFY(modeControls->geometry().bottom() < scope->geometry().top());
        QCOMPARE(fixture.widget("settingsVerticalSpacingScope_all")->font(),
                 fixture.widget("settingsVerticalSpacing_off")->font());
        if (mode != "off") {
            QVERIFY(fixture.press(protection ? "settingsVerticalSpacingScope_protection"
                                             : "settingsVerticalSpacingScope_all"));
            if (config)
                QVERIFY(scene("scope"));
            if (config) {
                QVERIFY(fixture.press("settingsVerticalSpacingScope_protection"));
                QVERIFY(scene("scope-protection"));
                // Normal keeps the saved scope while disabling its controls.
                QVERIFY(fixture.press("settingsVerticalSpacing_off"));
                QVERIFY(!scope->isEnabled());
                QVERIFY(static_cast<QPushButton *>(
                                fixture.widget("settingsVerticalSpacingScope_protection"))
                                ->isChecked());
                QVERIFY(fixture.press(qPrintable("settingsVerticalSpacing_" + mode)));
                QVERIFY(scope->isEnabled());
                QVERIFY(static_cast<QPushButton *>(
                                fixture.widget("settingsVerticalSpacingScope_protection"))
                                ->isChecked());
                QVERIFY(fixture.press(protection ? "settingsVerticalSpacingScope_protection"
                                                 : "settingsVerticalSpacingScope_all"));
            }
        }
        QVERIFY(fixture.press("settingsVerticalSpacingClose"));
        QTRY_VERIFY(!fixture.visible("settingsVerticalSpacingPopup"));
        if (columns) {
            QVERIFY(fixture.press("settingsDisplay"));
            QVERIFY(reveal("settingsColumnsSettings"));
            QVERIFY(fixture.press("settingsColumnsSettings"));
            // The choice is in the Columns sheet, not on a Settings page.
            QTRY_VERIFY(fixture.visible("settingsLandscapeColumns"));
            auto *choice = qobject_cast<QCheckBox *>(fixture.widget("settingsLandscapeColumns"));
            QVERIFY(choice);
            if (!choice->isChecked())
                QVERIFY(fixture.press("settingsLandscapeColumns"));
            QVERIFY(fixture.press("settingsColumnsDone"));
        }
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_COMPARE(fixture.state().value("vertical_justification").toString(), mode);
        QCOMPARE(storage::readJson(fixture.paths.preferences())
                         .value("vertical_justification")
                         .toString(),
                 mode);
        if (mode != "off")
            QCOMPARE(storage::readJson(fixture.paths.preferences())
                             .value("vertical_spacing_scope")
                             .toString(),
                     protection ? QString("protection") : QString("all"));
        if (fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
    };
    settings("expand", false, true);
    QCOMPARE(fixture.state().value("pages"), pageCount);
    QTRY_VERIFY(static_cast<ReadingPage *>(fixture.widget("readingPage"))->image != before);
    QVERIFY(scene("expand"));
    settings("center", false, false);
    QTRY_VERIFY(static_cast<ReadingPage *>(fixture.widget("readingPage"))->image != before);
    QVERIFY(scene("center"));
    const auto word = fixture.wordPoint();
    QVERIFY(word.x() >= 0);
    auto *paper = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.selectWord(paper, word));
    QTRY_VERIFY(fixture.visible("dictionary") || fixture.visible("annotationPopover"));
    if (fixture.visible("dictionary"))
        QVERIFY(fixture.dismissDictionary());
    else
        QVERIFY(fixture.press("annotationCancel"));
    settings("off", true, false);
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(rotate);
    if (fixture.window.readerWindow()->width() < fixture.window.readerWindow()->height()) {
        if (rotate->isEnabled())
            rotate->trigger();
        else
            fixture.window.resize(1200, 850);
    }
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("columns").toInt(), 2);
    QVERIFY2(fullProsePage(),
             "No full two-column prose page found for the vertical spacing sample");
    const auto columnsBefore = static_cast<ReadingPage *>(fixture.widget("readingPage"))->image;
    QVERIFY(scene("columns-off"));
    settings("expand", false, false);
    QTRY_VERIFY(static_cast<ReadingPage *>(fixture.widget("readingPage"))->image != columnsBefore);
    QVERIFY(scene("columns-expand"));
    settings("center", false, false);
    QTRY_VERIFY(static_cast<ReadingPage *>(fixture.widget("readingPage"))->image != columnsBefore);
    QVERIFY(scene("columns-center"));
    settings("center", false, false, true);
    QCOMPARE(fixture.state().value("vertical_spacing_scope").toString(), QString("protection"));
}

void cancelledAppearancePreview()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    const auto files = test::publisherPackage(
            "en", "Preview cancellation",
            { { "text.xhtml",
                test::publisherHtml("<h1>A short page</h1><p>Keep this passage.</p>") } },
            "<itemref idref=\"text.xhtml\"/>");
    QVERIFY(writeBook(fixture.directory.path(), "preview-cancel.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/preview-cancel.epub");
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    const auto release = std::make_shared<QSemaphore>();
    qt::invoke(engineWorker(), [release] { release->acquire(); }, Qt::QueuedConnection);
    const auto unblock = qScopeGuard([release] { release->release(); });
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.state().value("appearance_preview_pending").toBool());
    QVERIFY(fixture.press("navigationSeek"));
    release->release();
    QTRY_VERIFY(fixture.visible("pageScrubber") && !fixture.visible("appearancePreview"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearancePreview")
                && !fixture.state().value("appearance_preview_pending").toBool());
    QCOMPARE(fixture.state().value("position"), position);
}

bool previewSettled(Fixture &fixture)
{
    const auto state = fixture.state();
    return !state.value("busy").toBool() && !state.value("preview_queued").toBool()
            && !state.value("preview_busy").toBool()
            && !state.value("appearance_preview_pending").toBool();
}

void textPreviewPages()
{
    Fixture fixture;
    selectPreview(fixture, 1);
    {
        reader::AppearancePreview preview(&fixture.window);
        preview.resize(400, 300);
        reader::AppearancePreview::Content text;
        text.text = true;
        text.cropTop = 20;
        text.body = QImage(400, 600, QImage::Format_RGB32);
        text.body.fill(Qt::white);
        PreviewPaints paints;
        preview.installEventFilter(&paints);
        preview.setContent(text);
        preview.show();
        QTRY_VERIFY(paints.count > 0);
        paints.count = 0;
        // A new layout can change the page outside the visible lines only.
        text.body.setPixel(10, 5, qRgb(0, 0, 0));
        text.body.setPixel(10, 500, qRgb(0, 0, 0));
        preview.setContent(text);
        QApplication::processEvents();
        QCOMPARE(paints.count, 0);
        text.body.setPixel(10, 30, qRgb(0, 0, 0));
        preview.setContent(text);
        QTRY_VERIFY(paints.count > 0);

        // Only the first line has a full paper row beneath it. The next lines
        // touch vertically, but the ink above and below each break is disjoint.
        const auto *header = preview.findChild<QWidget *>("textPreviewHeader");
        QVERIFY(header);
        const int top = header->height();
        text.lineHeight = 24;
        for (bool dark : { false, true }) {
            const QRgb paper = dark ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
            const QRgb ink = dark ? qRgb(255, 255, 255) : qRgb(0, 0, 0);
            preview.resize(400, top + 214);
            text.body.fill(paper);
            {
                QPainter painter(&text.body);
                painter.fillRect(20, text.cropTop, 120, 20, QColor(ink));
                for (int line = 0; line < 10; ++line)
                    painter.fillRect(line % 2 ? 200 : 20, text.cropTop + 24 + 20 * line, 120, 20,
                                     QColor(ink));
            }
            QVERIFY(preview.fillsTextCrop(text.body, text.cropTop));
            preview.setContent(text);
            const auto rendered = preview.grab().toImage();
            const auto ratio = rendered.devicePixelRatio();
            QCOMPARE(rendered.pixel(qRound(50 * ratio), qRound((top + 202) * ratio)), ink);
            QCOMPARE(rendered.pixel(qRound(220 * ratio), qRound((top + 208) * ratio)), paper);

            // The final whole line can end exactly at the preview edge.
            preview.resize(400, top + 204);
            const auto exact = preview.grab().toImage();
            QCOMPARE(exact.pixel(qRound(50 * ratio), qRound((top + 203) * ratio)), ink);
        }
    }
    const QByteArray image = "<img src='art.svg' width='64' height='64'/>";
    const QByteArray tallImage =
            "<img src='tall.svg' width='260' height='270' style='display:block'/>";
    const QList<QByteArray> bodies{
        image,
        "<p>A readable page.</p>",
        "<div style='height:100px'>&#160;</div>",
        image + "<p>An illustration with a caption.</p>",
        tallImage
                + "<p>This paragraph follows the tall illustration. It must remain available "
                  "when the Text panel hides the bottom of the reading page.</p>",
        image + image,
        "<table><tr><td style='height:100px;width:100px'> </td></tr></table>",
        "<div style='height:100px;border:4px solid black'></div>"
    };
    QByteArray html;
    for (const auto &body : bodies)
        html += "<div style='page-break-before:always'>" + body + "</div>";
    const auto files = test::publisherPackage(
            "en", "Preview pages",
            { { "text.xhtml", test::publisherHtml(html) },
              { "art.svg",
                "<svg xmlns='http://www.w3.org/2000/svg' width='64' height='64'>"
                "<rect width='64' height='64' fill='black'/></svg>" },
              { "tall.svg",
                "<svg xmlns='http://www.w3.org/2000/svg' width='260' height='270'>"
                "<rect width='260' height='270' fill='#19752b'/></svg>" } },
            "<itemref idref='text.xhtml'/>");
    QVERIFY(writeBook(fixture.directory.path(), "preview.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("preview.epub"));
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    int sampleGap = 0;
    for (int i = 0; i < bodies.size(); ++i) {
        const bool sample = i == 0 || i == 2 || i == 5;
        const auto position = fixture.state().value("position");
        auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        const auto before = page->image;
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationText"));
        auto *preview =
                static_cast<reader::AppearancePreview *>(fixture.widget("appearancePreview"));
        QTRY_VERIFY(preview && preview->isVisible() && previewSettled(fixture));
        QCOMPARE(preview->showsSample(), sample);
        QCOMPARE(page->image, before);
        if (i == 3) {
            const auto illustrations = pageContent(before).images.rectangles;
            QCOMPARE(illustrations.size(), 1);
            const auto art = illustrations.first();
            const auto rendered = preview->grab().toImage();
            const auto ratio = rendered.devicePixelRatio();
            const int x = qRound(art.center().x() * ratio);
            const auto color = before.pixel(art.center());
            int artRows = 0;
            for (int y = 0; y < rendered.height(); ++y)
                artRows += rendered.pixel(x, y) == color;
            QVERIFY2(artRows >= qRound(art.height() * ratio / 2),
                     "The small illustration should stay when its caption fits");
        }
        if (i == 0 || i == 4) {
            const auto rendered = preview->grab().toImage();
            const auto *header = preview->findChild<QWidget *>("textPreviewHeader");
            QVERIFY(header);
            const auto notice = strings::get(sample ? "reader.text_preview_sample"
                                                    : "reader.text_preview_lifted");
            const auto font = ui::interfaceFont(ui::metrics::chrome::descriptionText);
            const int noticeWidth = preview->width() - ui::metrics::panel::contentMargins.left()
                    - ui::metrics::panel::contentMargins.right();
            const int noticeHeight = ui::wrappedInterfaceTextHeight(notice, font, noticeWidth);
            const auto ratio = rendered.devicePixelRatio();
            const int noticeTop = header->geometry().bottom() + 1 + ui::px(8);
            const int bodyTop = qRound((noticeTop + noticeHeight) * ratio);
            const auto hasInk = [&](int y) {
                for (int x = 0; x < rendered.width(); ++x) {
                    const QRgb pixel = rendered.pixel(x, y);
                    if (qRed(pixel) < 100 && qGreen(pixel) < 100 && qBlue(pixel) < 100)
                        return true;
                }
                return false;
            };
            int noticeRows = 0;
            for (int y = qRound(noticeTop * ratio); y < bodyTop; ++y)
                noticeRows += hasInk(y);
            QVERIFY2(noticeRows > 0, "The preview explanation is missing");
            int firstInk = -1, textRows = 0;
            for (int y = bodyTop; y < rendered.height(); ++y) {
                if (hasInk(y)) {
                    if (firstInk < 0)
                        firstInk = y;
                    ++textRows;
                }
            }
            QVERIFY2(textRows > 10, "The preview body is missing");
            const int bodyGap = firstInk - bodyTop;
            if (sample) {
                sampleGap = bodyGap;
            } else {
                QVERIFY2(bodyGap >= qRound(int(ui::metrics::spacing::row) * ratio),
                         "The lifted text is too close to the explanation");
                QVERIFY2(qAbs(bodyGap - sampleGap) <= qRound(ui::px(12) * ratio),
                         "The lifted text and sample have noticeably different padding");
            }
        }
        if (i == 0) {
            const auto rendered = preview->grab().toImage();
            QVERIFY(fixture.press("appearanceLarger"));
            QTRY_VERIFY(previewSettled(fixture) && preview->grab().toImage() != rendered);
            QVERIFY(preview->showsSample());
            selectPreview(fixture, 4);
            QTRY_VERIFY(preview->width() > before.width() && previewSettled(fixture));
            QVERIFY(preview->showsSample());
            selectPreview(fixture, 1);
            QTRY_VERIFY(preview->width() == before.width() && previewSettled(fixture));
        }
        QCOMPARE(fixture.state().value("position"), position);
        QVERIFY(fixture.press("navigationText"));
        QTRY_VERIFY(!preview->isVisible() && previewSettled(fixture));
        if (fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
        if (i + 1 < bodies.size()) {
            QVERIFY(fixture.turnPage(1));
            QTRY_VERIFY(fixture.state().value("position") != position && previewSettled(fixture));
        }
    }
}

void rewindPager(Fixture &fixture, const char *previous)
{
    for (int page = 0;
         page < 20 && fixture.visible(previous) && fixture.widget(previous)->isEnabled(); ++page)
        QVERIFY(fixture.press(previous));
}

void toggleTheme(Fixture &fixture)
{
    const bool dark = fixture.state().value("dark_mode").toBool();
    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsDisplay"));
    QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(revealSettingsOption(fixture, "settingsDarkMode"));
    QVERIFY(fixture.press("settingsDarkMode"));
    QTRY_COMPARE(fixture.state().value("dark_mode").toBool(), !dark);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
}

void grabThemeViews(Fixture &fixture, QVector<ThemeView> *views)
{
    auto *reader = fixture.window.readerWindow();
    const auto grab = [&](const QString &name) {
        QCoreApplication::processEvents();
        views->append({ name, reader->grab().toImage() });
    };
    if (!fixture.visible("navigationText"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceFont"));
    QTRY_VERIFY(previewSettled(fixture));
    grab("text");
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("headerFooter"));
    QTRY_VERIFY(previewSettled(fixture));
    grab("layout");
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    rewindPager(fixture, "headerFooterPrevious");
    grab("header-footer");
    QVERIFY(fixture.press("headerFooterClose"));
    QTRY_VERIFY(!fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    grab("chapters");
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(!fixture.visible("chapter1"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    // The Activity caption arrives from the profile writer after Stats opens.
    if (auto *row = fixture.widget("graphActivity"); row && row->isVisible())
        QTRY_VERIFY_WITH_TIMEOUT(!row->accessibleDescription().isEmpty(), 10000);
    // Stats shows page lengths until the background word count arrives.
    QTRY_VERIFY_WITH_TIMEOUT(!labelText(fixture, "graphBookWords").isEmpty(), 10000);
    grab("stats");
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(!fixture.visible("chapterGraph"));
    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsDisplay"));
    for (const char *tab :
         { "settingsDisplay", "settingsControls", "settingsDefaults", "settingsStyling",
           "settingsDictionaries", "settingsSystem", "settingsAbout", "settingsKosync" }) {
        // Hosts without dictionary management or sync have no such section.
        if (!fixture.visible(tab))
            continue;
        QVERIFY(fixture.press(tab));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        rewindPager(fixture, "settingsOptionsPrevious");
        for (int page = 0; page < 20; ++page) {
            grab(QString("%1-%2").arg(QString(tab).mid(10).toLower()).arg(page + 1));
            if (!fixture.visible("settingsOptionsNext")
                || !fixture.widget("settingsOptionsNext")->isEnabled())
                break;
            QVERIFY(fixture.press("settingsOptionsNext"));
        }
    }
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
}

QString themeViewDifferences(const QVector<ThemeView> &expected, const QVector<ThemeView> &actual)
{
    if (expected.size() != actual.size())
        return QString("%1 views, expected %2").arg(actual.size()).arg(expected.size());
    QStringList result;
    for (int index = 0; index < expected.size(); ++index) {
        const auto a = expected[index].image.convertToFormat(QImage::Format_RGB32);
        const auto b = actual[index].image.convertToFormat(QImage::Format_RGB32);
        if (expected[index].name != actual[index].name || a.size() != b.size()) {
            result << actual[index].name + ": different view or size";
            continue;
        }
        QRect area;
        QHash<QPair<QRgb, QRgb>, int> changes;
        for (int y = 0; y < a.height(); ++y) {
            const auto *left = reinterpret_cast<const QRgb *>(a.constScanLine(y));
            const auto *right = reinterpret_cast<const QRgb *>(b.constScanLine(y));
            for (int x = 0; x < a.width(); ++x)
                if (left[x] != right[x]) {
                    area |= QRect(x, y, 1, 1);
                    ++changes[{ left[x], right[x] }];
                }
        }
        if (area.isEmpty())
            continue;
        QVector<QPair<int, QPair<QRgb, QRgb>>> ranked;
        for (auto change = changes.cbegin(); change != changes.cend(); ++change)
            ranked.append({ change.value(), change.key() });
        std::sort(ranked.begin(), ranked.end(),
                  [](const auto &x, const auto &y) { return x.first > y.first; });
        QStringList colours;
        for (int rank = 0; rank < qMin(3, int(ranked.size())); ++rank)
            colours << QString("%1->%2 x%3")
                               .arg(QColor(ranked[rank].second.first).name(),
                                    QColor(ranked[rank].second.second).name())
                               .arg(ranked[rank].first);
        result << QString("%1: %2,%3 %4x%5 %6")
                          .arg(actual[index].name)
                          .arg(area.x())
                          .arg(area.y())
                          .arg(area.width())
                          .arg(area.height())
                          .arg(colours.join(' '));
    }
    return result.join('\n');
}

void marginPreviewTour(Fixture &fixture, const std::function<bool(const QString &)> &scene)
{
    const auto waitForPreview = [&] {
        return QTest::qWaitFor([&] { return previewSettled(fixture); }, 5000);
    };
    // A short space keeps the panel as it is, without an unreadable page.
    // The saved state follows the panel's geometry a moment after the tab opens.
    QTRY_COMPARE(fixture.visible("appearancePreview"),
                 fixture.state().value("appearance_preview_fits").toBool());
    const bool fits = fixture.visible("appearancePreview");
    QVERIFY(fixture.press("appearanceWider"));
    QVERIFY(waitForPreview());
    QCOMPARE(fixture.visible("appearancePreview"), fits);
    QVERIFY(scene("margin-preview-horizontal"));
    QVERIFY(fixture.press("appearanceNarrower"));
    QVERIFY(waitForPreview());
    // A drag only moves the slider. The page lays out again after the release.
    auto *slider = qobject_cast<QSlider *>(fixture.widget("appearanceMargins"));
    QVERIFY(slider);
    const int restored = slider->value();
    const int y = slider->height() / 2;
    QVERIFY(fixture.holdDrag(
            slider, { slider->width() / 2, y }, { slider->width() * 3 / 4, y }, [&] {
                return slider->value() != restored && slider->value() % marginDragStep == 0
                        && fixture.visible("appearancePreview") == fits
                        && !fixture.state().value("preview_busy").toBool();
            }));
    QVERIFY(waitForPreview());
    // A click snaps to a drag stop. Use the finer button steps for the remainder.
    const int stop = restored - restored % marginDragStep;
    const int inset = ui::metrics::control::sliderInset;
    const int x = inset + qRound(double(slider->width() - 2 * inset) * stop / slider->maximum());
    QVERIFY(fixture.click(slider, { x, y }));
    QVERIFY(waitForPreview());
    QCOMPARE(slider->value(), stop);
    for (int value = stop; value < restored; value += slider->singleStep()) {
        QVERIFY(fixture.press("appearanceWider"));
        QVERIFY(waitForPreview());
    }
    QCOMPARE(slider->value(), restored);
    for (int step = 0; step < 4; ++step) {
        QVERIFY(fixture.press("verticalMarginsMore"));
        QVERIFY(waitForPreview());
    }
    QVERIFY(scene("margin-preview-vertical"));
    for (int step = 0; step < 4; ++step) {
        QVERIFY(fixture.press("verticalMarginsLess"));
        QVERIFY(waitForPreview());
    }
    // The Text tab shows the same space with text at its true size.
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceFont"));
    QTRY_COMPARE(fixture.visible("appearancePreview"),
                 fixture.state().value("appearance_preview_fits").toBool());
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph") && !fixture.visible("appearancePreview"));
    // Each paint is a visible e-ink update, so the preview adds none to opening the tab. On a
    // phone, the toolbar's second row goes with the Recent books button, and the preview moves once.
    const int toolbarHeight = fixture.widget("readingMenuControlsTop")->height();
    PreviewPaints paints, panelPaints;
    fixture.widget("appearancePreview")->installEventFilter(&paints);
    fixture.widget("headerFooter")->installEventFilter(&panelPaints);
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("headerFooter"));
    QTRY_VERIFY(previewSettled(fixture) && fixture.visible("appearancePreview") == fits);
    QTest::qWait(50);
    const int moves = fixture.widget("readingMenuControlsTop")->height() != toolbarHeight;
    QVERIFY2(paints.count <= panelPaints.count + moves,
             qPrintable(QString("%1 > %2").arg(paints.count).arg(panelPaints.count)));
    fixture.widget("appearancePreview")->removeEventFilter(&paints);
    fixture.widget("headerFooter")->removeEventFilter(&panelPaints);
}

int previewBodyLineCount(QWidget *previewMap)
{
    const auto image = previewMap->grab().toImage();
    const int x = image.width() / 3;
    int lines = 0;
    bool inLine = false;
    for (int y = image.height() / 4; y < 3 * image.height() / 4; ++y) {
        const bool painted = image.pixelColor(x, y) == ui::sectionColor(previewMap);
        if (painted && !inLine)
            ++lines;
        inLine = painted;
    }
    return lines;
}
} // namespace desktop_tests
