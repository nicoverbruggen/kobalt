#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"
#include <memory>

using namespace desktop_tests;

// A highlight from a newer reader can have a color this reader cannot apply.
void DesktopTests::annotationUnknownColor()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    const auto word = fixture.pageEdges().first;
    QVERIFY(!word.rectangles.isEmpty() && !word.text.isEmpty());
    const auto state = fixture.state();
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());

    HighlightStore store(fixture.paths.annotations(), state.value("book").toString(),
                         state.value("fingerprint").toString().toLatin1(), "Fixture",
                         fixture.paths.database());
    QVERIFY(store.load());
    Highlight mark{
        "future", word.start, word.end, word.text, {}, QDateTime::currentDateTimeUtc()
    };
    mark.color = "orange";
    mark.note = "Keep this note";
    store.setHighlights({ mark });
    QVERIFY(store.save());

    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(fixture.readingReady());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto point = word.rectangles.first().center() + QPoint(0, page->topHeight());
    QVERIFY(fixture.startAnnotation(page, point));
    QTRY_VERIFY(fixture.visible("annotationAppearance"));
    QVERIFY(fixture.press("annotationAppearance"));
    QVERIFY(fixture.press("annotationStyle_dotted"));
    QVERIFY(fixture.press("annotationApply"));
    QVERIFY(fixture.visible("annotationStyleError"));
    QCOMPARE(labelText(fixture, "annotationStyleError"), strings::get("annotations.save_failed"));
    QVERIFY(!fixture.visible("highlightError"));
    const auto saved = [&] { return fixture.stored("highlights.json", "highlights"); };
    QCOMPARE(saved(), QJsonArray{ highlightJson(mark) });

    // Retry with a known color without choosing the style again.
    QVERIFY(fixture.press("annotationColor_gray"));
    QVERIFY(fixture.press("annotationApply"));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    mark.color = "gray";
    mark.style = "dotted";
    QTRY_COMPARE(saved(), QJsonArray{ highlightJson(mark) });
}

void DesktopTests::annotationModeFeedback_data()
{
    bookmarks_data();
}

void DesktopTests::annotationModeFeedback()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = fixture.widget("readingPage");
    const auto checkMode = [&](bool enabled) {
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
        QCOMPARE(
                qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked(),
                enabled);
        QTRY_VERIFY(fixture.visible("annotationModeNotice"));
        auto *notice = fixture.widget("annotationModeNotice");
        QVERIFY(notice->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(notice->findChild<QLabel *>("annotationModeState")->text(),
                 strings::get(enabled ? "common.on" : "common.off"));
        QTRY_VERIFY(!fixture.visible("annotationModeNotice"));
    };
    for (bool enabled : { true, false }) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuAnnotate"));
        QVERIFY(fixture.press("readingMenuAnnotate"));
        checkMode(enabled);
    }

    // Send the two contacts to the reading page as Kobo does.
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    const auto center = page->rect().center();
    const auto touch = [&](QEvent::Type type, QEventPoint::State state) {
        QList<QEventPoint> points;
        for (const auto offset : { -20, 20 }) {
            const auto local = center + QPoint(offset, 0);
            QEventPoint point(points.size(), state, local, page->mapToGlobal(local));
            QMutableEventPoint::setPosition(point, local);
            points.append(point);
        }
        QTouchEvent event(type, device.get(), Qt::NoModifier, points);
        QApplication::sendEvent(page, &event);
    };
    for (bool enabled : { true, false }) {
        touch(QEvent::TouchBegin, QEventPoint::Pressed);
        touch(QEvent::TouchEnd, QEventPoint::Released);
        checkMode(enabled);
    }
    QVERIFY(fixture.selectWord(page, fixture.wordPoint()));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(!fixture.visible("annotationModeNotice"));
}

void DesktopTests::annotations()
{
    QFETCH(bool, dark);
    QFETCH(bool, pickerExport);
    QFETCH(bool, markdownExport);
    const char *exportAction = markdownExport ? "annotationExportMarkdown" : "annotationExportHtml";
    Fixture fixture(dark, false, false, true, !pickerExport);
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.preferences(),
                               { { "dark_mode", dark }, { "highlight_help_seen", false } }));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto points = fixture.wordPoints(2);
    QCOMPARE(points.size(), 2);
    const auto word = points[0], end = points[1];
    QVERIFY(word.x() >= 0);
    QVERIFY(end.x() >= 0 && end != word);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto position = fixture.state().value("position");
    const auto image = page->image;
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!fixture.window.readerWindow()->findChild<QWidget *>("annotationHeader"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QCOMPARE(page->image, image);
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(page->annotationHandleRect(true).isEmpty());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!fixture.visible("annotationHeader"));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const QRect draftStart = page->annotationHandleRect(true),
                draftEnd = page->annotationHandleRect(false);
    // The menu opens on release; a tap outside it closes it and keeps the draft.
    QTRY_VERIFY(fixture.visible("annotationPopover"));
    QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.click(page, QPoint(page->width() / 2, page->height() / 2)));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_COMPARE(page->annotationHandleRect(true), draftStart);
    QTRY_COMPARE(page->annotationHandleRect(false), draftEnd);
    QVERIFY(fixture.click(page, word));
    QTRY_VERIFY(fixture.visible("annotationColor_yellow"));
    QVERIFY(fixture.press("annotationColor_yellow"));
    QVERIFY(fixture.visible("annotationPopover"));
    QVERIFY(fixture.stored("highlights.json", "highlights").isEmpty());
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    const auto saved = fixture.stored("highlights.json", "highlights").first().toObject();
    QVERIFY(!saved.value("text").toString().isEmpty());
    QVERIFY(!saved.value("start").toString().isEmpty());
    QVERIFY(!saved.value("end").toString().isEmpty());
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(page->image, image);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationEdit"));
    QTRY_VERIFY(fixture.visible("annotationColor_blue"));
    QVERIFY(fixture.press("annotationColor_blue"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").first().toObject(), saved);
    {
        BlockedFile blocked(fixture.storedPath("highlights.json"));
        QVERIFY(blocked.active());
        // The change shows at once. A failed save returns to the saved
        // highlight and says so.
        QVERIFY(fixture.press("annotationApply"));
        QTRY_VERIFY(fixture.visible("highlightError"));
        QVERIFY(blocked.restore());
    }
    QCOMPARE(fixture.stored("highlights.json", "highlights").first().toObject(), saved);
    QVERIFY(fixture.press("highlightErrorConfirm"));
    QTRY_VERIFY(!fixture.visible("highlightError"));
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationColor_blue"));
    QVERIFY(fixture.press("annotationColor_blue"));
    QVERIFY(fixture.press("annotationApply"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights")
                         .first()
                         .toObject()
                         .value("color")
                         .toString(),
                 QString("blue"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").first().toObject().value("id"),
             saved.value("id"));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationEdit"));
    QVERIFY(!fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationEdit"));
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const auto handle = page->annotationHandleRect(false).center();
    // Expansion requires crossing the next word's far edge. A distance
    // between word centres can stop inside a longer word after reflow.
    const QPoint target = handle + fixture.selectionHandleTarget(end, false)
            - fixture.selectionHandleTarget(word, false) + QPoint(ui::px(8), 0);
    QVERIFY(fixture.drag(page, handle, target));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    QTRY_VERIFY(page->annotationContains(end - QPoint(0, page->topHeight())));
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.click(page, end));
    QTRY_VERIFY(fixture.visible("annotationStyle_dotted"));
    QVERIFY(fixture.press("annotationStyle_dotted"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QTRY_VERIFY(fixture.stored("highlights.json", "highlights").first().toObject().value("text")
                != saved.value("text"));
    QVERIFY(fixture.stored("highlights.json", "highlights")
                    .first()
                    .toObject()
                    .value("text")
                    .toString()
                    .contains(saved.value("text").toString()));
    QCOMPARE(fixture.stored("highlights.json", "highlights").first().toObject().value("id"),
             saved.value("id"));
    QCOMPARE(fixture.stored("highlights.json", "highlights")
                     .first()
                     .toObject()
                     .value("style")
                     .toString(),
             QString("dotted"));
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationColor_blue"));
    QVERIFY(fixture.press("annotationColor_blue"));
    QVERIFY(fixture.visible("annotationPopover"));
    QVERIFY(fixture.press("annotationApply"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights")
                         .first()
                         .toObject()
                         .value("style")
                         .toString(),
                 QString("dotted"));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    const QString note = "Compare <this> & that\nSecond line";
    if (!pickerExport) {
        const auto later = fixture.wordPoint(6);
        QVERIFY(later.x() >= 0);
        QVERIFY(fixture.selectWord(page, later));
        QTRY_VERIFY(fixture.visible("annotationAddNote"));
        QVERIFY(fixture.press("annotationAddNote"));
        QTRY_VERIFY(fixture.visible("noteEditor"));
        auto *editor = qobject_cast<QTextEdit *>(fixture.widget("noteText"));
        QVERIFY(editor);
        editor->setPlainText(note);
        QVERIFY(fixture.press("noteSave"));
        QTRY_VERIFY(!fixture.visible("noteEditor"));
        QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 2);
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("annotationHeader"));
    QVERIFY(!qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("annotationHeader"));
    QVERIFY(!qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    auto *annotationsTab = qobject_cast<QPushButton *>(fixture.widget("annotationsTab"));
    auto *bookmarksTab = qobject_cast<QPushButton *>(fixture.widget("bookmarksTab"));
    QVERIFY(annotationsTab && bookmarksTab);
    // A book with a bookmark opens on Bookmarks, even with annotations.
    QTRY_VERIFY(bookmarksTab->isChecked());
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(annotationsTab->isChecked());
    QTRY_VERIFY(fixture.widget("annotationMore")->isEnabled());
    QVERIFY(!fixture.widget("annotationExportHtml"));
    QVERIFY(fixture.widget("annotationMore")->x() > fixture.widget("marksSort")->x());
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("annotationExportHtml"));
    QCOMPARE(qobject_cast<QPushButton *>(fixture.widget("annotationExportHtml"))->text(),
             strings::get("annotations.export_html"));
    auto *actions = fixture.widget("annotationActions");
    auto *reader = fixture.window.readerWindow();
    QVERIFY(actions && actions->parentWidget() == reader);
    QCOMPARE(actions->geometry(), reader->rect());
    QVERIFY(!fixture.widget("bookmarkExport"));
    QVERIFY(fixture.widget("annotationExportMarkdown")->isEnabled());
    if (!pickerExport) {
        auto *canvas = fixture.window.findChild<QGraphicsView *>();
        QVERIFY(canvas);
        for (const char *name : { "annotationExportMarkdown", "annotationExportHtml" }) {
            QPointer<QPushButton> action = qobject_cast<QPushButton *>(fixture.widget(name));
            QVERIFY(action);
            const auto sample = [&] {
                const auto image = canvas->viewport()->grab().toImage();
                const auto point = canvas->mapFromScene(
                        action->mapTo(reader, QPoint(action->width() - 10, action->height() / 3)));
                return image.pixelColor(qRound(point.x() * image.devicePixelRatio()),
                                        qRound(point.y() * image.devicePixelRatio()));
            };
            const auto normal = sample();
            const auto point = canvas->mapFromScene(action->mapTo(reader, action->rect().center()));
            const QSignalBlocker holdAction(action.data());
            QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
            QTRY_VERIFY(action->isDown());
            QTest::qWait(50);
            const auto pressed = sample();
            QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
            QTRY_VERIFY(action && !action->isDown());
            QTRY_COMPARE(sample(), normal);
            QCOMPARE(pressed, ui::themeColors(dark).pressedPaper);
        }
    }
    const int currentPage = fixture.state().value("page").toInt();
    reader->pageButton(1);
    QCOMPARE(fixture.state().value("page").toInt(), currentPage);
    QVERIFY(fixture.click(actions, QPoint(5, 5)));
    QTRY_VERIFY(!fixture.widget("annotationActions"));
    QVERIFY(!fixture.visible("annotationExportConfirm"));
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("annotationExportHtml"));
    actions = fixture.widget("annotationActions");
    auto *bookmarksTabWidget = fixture.widget("bookmarksTab");
    QVERIFY(fixture.click(actions,
                          actions->mapFrom(reader,
                                           bookmarksTabWidget->mapTo(
                                                   reader, bookmarksTabWidget->rect().center()))));
    QTRY_VERIFY(!fixture.widget("annotationActions"));
    QVERIFY(annotationsTab->isChecked());
    const int moreX = fixture.widget("annotationMore")->x();
    const int sortX = fixture.widget("marksSort")->x();
    QVERIFY(fixture.press("bookmarksTab"));
    QTRY_VERIFY(bookmarksTab->isChecked());
    QVERIFY(fixture.widget("annotationMore")->isVisible());
    QCOMPARE(fixture.widget("annotationMore")->x(), moreX);
    QCOMPARE(fixture.widget("marksSort")->x(), sortX);
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("bookmarkRemoveCurrent"));
    QVERIFY(!fixture.visible("annotationExportHtml"));
    QVERIFY(fixture.click(fixture.widget("bookmarkActions"), QPoint(5, 5)));
    QTRY_VERIFY(!fixture.widget("bookmarkActions"));
    QVERIFY(fixture.press("annotationsTab"));
    QVERIFY(fixture.pressAnnotationExport(exportAction));
    QTRY_VERIFY(fixture.visible("annotationExportConfirm"));
    QVERIFY(!fixture.widget("annotationExportPicker"));
    QVERIFY(fixture.press("annotationExportCancel"));
    QTRY_VERIFY(!fixture.widget("annotationExportDialog"));
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(annotationsTab->isChecked());
    if (pickerExport) {
        QVERIFY(fixture.pressAnnotationExport(exportAction));
        QTRY_VERIFY(fixture.visible("annotationExportConfirm"));
        QVERIFY(fixture.press("annotationExportConfirm"));
        QTRY_VERIFY(fixture.visible("annotationExportPicker"));
        auto *picker = qobject_cast<QFileDialog *>(fixture.widget("annotationExportPicker"));
        QVERIFY(picker && picker->selectedFiles().value(0).endsWith(".zip"));
        QVERIFY(!picker->testOption(QFileDialog::DontConfirmOverwrite));
        QCOMPARE(picker->parentWidget(), static_cast<QWidget *>(&fixture.window));
        QVERIFY(!picker->graphicsProxyWidget());
        QPointer<QFileDialog> cancelledPicker = picker;
        picker->reject();
        QTRY_VERIFY(cancelledPicker.isNull());
        QVERIFY(!fixture.visible("annotationExportDone"));
    }
    QVERIFY(!QDir(fixture.paths.directory + "/Kobalt/Annotations").exists());
    const auto exportNotice = [&]() -> const ui::NoticeModal * {
        for (auto *parent = fixture.widget("annotationExportDone")->parentWidget(); parent;
             parent = parent->parentWidget())
            if (auto *notice = dynamic_cast<ui::NoticeModal *>(parent))
                return notice;
        return nullptr;
    };
    if (!pickerExport) {
        // A file in place of the destination directory blocks writing after confirmation.
        QVERIFY(fixture.pressAnnotationExport(exportAction));
        QTRY_VERIFY(fixture.visible("annotationExportConfirm"));
        QVERIFY(QDir().mkpath(fixture.paths.directory + "/Kobalt"));
        QFile blocker(fixture.paths.directory + "/Kobalt/Annotations");
        QVERIFY(blocker.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        QCOMPARE(blocker.write("keep"), qint64(4));
        blocker.close();
        QVERIFY(fixture.press("annotationExportConfirm"));
        QTRY_VERIFY(fixture.visible("annotationExportDone"));
        const auto *notice = exportNotice();
        QVERIFY(notice);
        QCOMPARE(notice->descriptionLabel()->text(), strings::get("annotations.export_failed"));
        QVERIFY(fixture.press("annotationExportDone"));
        QTRY_VERIFY(!fixture.widget("annotationExportDone"));
        QVERIFY(blocker.open(QIODevice::ReadOnly));
        QCOMPARE(blocker.readAll(), QByteArray("keep"));
        blocker.close();
        QVERIFY(blocker.remove());
    }
    QVERIFY(fixture.pressAnnotationExport(exportAction));
    QTRY_VERIFY(fixture.visible("annotationExportConfirm"));
    if (!pickerExport) {
        const auto *dialog =
                dynamic_cast<ui::ChoiceModal *>(fixture.widget("annotationExportDialog"));
        QVERIFY(dialog);
        const auto description = dialog->descriptionLabel()->text();
        QVERIFY(description.contains("Save to Kobalt/Annotations/"));
        QVERIFY(!description.contains(fixture.paths.directory));
    }
    QVERIFY(fixture.press("annotationExportConfirm"));
    QString exportedPath;
    QPointer<QFileDialog> exportPicker;
    if (pickerExport) {
        QTRY_VERIFY(fixture.visible("annotationExportPicker"));
        auto *picker = qobject_cast<QFileDialog *>(fixture.widget("annotationExportPicker"));
        QVERIFY(picker);
        exportPicker = picker;
        QCOMPARE(picker->parentWidget(), static_cast<QWidget *>(&fixture.window));
        QVERIFY(!picker->graphicsProxyWidget());
        exportedPath = fixture.directory.path() + "/chosen annotations.zip";
        auto *filename = picker->findChild<QLineEdit *>("fileNameEdit");
        QVERIFY(filename);
        filename->setFocus();
        filename->setText(exportedPath);
        QTRY_COMPARE(picker->selectedFiles().value(0), exportedPath);
        QVERIFY(QMetaObject::invokeMethod(picker, "accept", Qt::QueuedConnection));
    }
    QTRY_VERIFY(fixture.visible("annotationExportDone"));
    if (!pickerExport) {
        const QDir exportFolder(fixture.paths.directory + "/Kobalt/Annotations");
        const auto exportedFiles = exportFolder.entryList({ "*.zip" }, QDir::Files);
        QCOMPARE(exportedFiles.size(), 1);
        exportedPath = exportFolder.filePath(exportedFiles.first());
        const auto *notice = exportNotice();
        QVERIFY(notice);
        QCOMPARE(notice->descriptionLabel()->text(),
                 strings::get("annotations.export_saved")
                         .arg("Kobalt/Annotations/" + exportedFiles.first()));
    }
    QTRY_VERIFY(!fixture.widget("annotationExportDialog"));
    QTRY_VERIFY(exportPicker.isNull());
    QFile exportedFile(exportedPath);
    QVERIFY(exportedFile.open(QIODevice::ReadOnly));
    const auto originalZip = exportedFile.readAll();
    QVERIFY(originalZip.startsWith("PK"));
    exportedFile.close();
    ZipResource exportedHtml;
    QVERIFY(exportedHtml.open(exportedPath,
                              markdownExport ? "annotations.md" : "annotations.html"));
    QByteArray exportedMarkup;
    while (!exportedHtml.finished() && exportedHtml.valid())
        exportedMarkup += exportedHtml.next();
    QVERIFY(exportedHtml.valid() && exportedHtml.finished());
    QCOMPARE(originalZip.mid(originalZip.size() - 14, 4), QByteArray::fromHex("01000100"));
    if (markdownExport) {
        QVERIFY(exportedMarkup.startsWith("# ") && exportedMarkup.contains("### Annotation 001"));
    } else {
        QVERIFY(exportedMarkup.contains("data:font/ttf;base64,"));
        QVERIFY(exportedMarkup.contains(">#1</a>"));
    }
    if (!pickerExport) {
        const auto rows = fixture.stored("highlights.json", "highlights");
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.last().toObject().value("note").toString(), note);
        const auto first =
                exportedMarkup.indexOf(markdownExport ? "### Annotation 001" : ">#1</a>");
        const auto second =
                exportedMarkup.indexOf(markdownExport ? "### Annotation 002" : ">#2</a>");
        QVERIFY(first >= 0 && second > first);
        const auto firstText = rows.first().toObject().value("text").toString().toUtf8();
        const auto secondText = rows.last().toObject().value("text").toString().toUtf8();
        QVERIFY(!firstText.isEmpty() && !secondText.isEmpty() && firstText != secondText);
        QVERIFY(exportedMarkup.mid(first, second - first).contains(firstText));
        const auto passage = exportedMarkup.indexOf(secondText, second);
        QVERIFY(passage > second);
        const QByteArray escaped = "Compare &lt;this&gt; &amp; that\nSecond line";
        QCOMPARE(exportedMarkup.count(escaped), 1);
        QVERIFY(exportedMarkup.indexOf(escaped) > passage);
    }
    QVERIFY(fixture.press("annotationExportDone"));
    if (!pickerExport) {
        QVERIFY(fixture.pressAnnotationExport(exportAction));
        QTRY_VERIFY(fixture.visible("annotationExportReplace"));
        QVERIFY(!fixture.visible("annotationExportConfirm"));
        const auto *dialog =
                dynamic_cast<ui::ChoiceModal *>(fixture.widget("annotationExportReplaceDialog"));
        QVERIFY(dialog);
        QVERIFY(dialog->descriptionLabel()->text().contains("Save to Kobalt/Annotations/"));
        QVERIFY(!dialog->descriptionLabel()->text().contains(fixture.paths.directory));
        QVERIFY(fixture.press("annotationExportCancel"));
        QTRY_VERIFY(!fixture.widget("annotationExportReplaceDialog"));
        QFile preserved(exportedPath);
        QVERIFY(preserved.open(QIODevice::ReadOnly));
        QCOMPARE(preserved.readAll(), originalZip);
        preserved.close();
        QFile replaceTarget(exportedPath);
        QVERIFY(replaceTarget.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(replaceTarget.write("replace this existing export"), qint64(28));
        replaceTarget.close();
        QVERIFY(fixture.pressAnnotationExport(exportAction));
        QTRY_VERIFY(fixture.visible("annotationExportReplace"));
        QVERIFY(fixture.press("annotationExportReplace"));
        QTRY_VERIFY(fixture.visible("annotationExportDone"));
        QTRY_VERIFY(!fixture.widget("annotationExportReplaceDialog"));
        QFile replaced(exportedPath);
        QVERIFY(replaced.open(QIODevice::ReadOnly));
        const auto replacementZip = replaced.readAll();
        QVERIFY(replacementZip.startsWith("PK"));
        QVERIFY(replacementZip != QByteArray("replace this existing export"));
        replaced.close();
        QVERIFY(fixture.press("annotationExportDone"));
        // A file created after the new-export prompt must also need approval.
        QVERIFY(QFile::remove(exportedPath));
        QVERIFY(fixture.pressAnnotationExport(exportAction));
        QTRY_VERIFY(fixture.visible("annotationExportConfirm"));
        QFile appeared(exportedPath);
        QVERIFY(appeared.open(QIODevice::WriteOnly));
        QCOMPARE(appeared.write("keep this existing file"), qint64(23));
        appeared.close();
        QVERIFY(fixture.press("annotationExportConfirm"));
        QTRY_VERIFY(fixture.visible("annotationExportReplace"));
        QTRY_VERIFY(!fixture.widget("annotationExportDialog"));
        QVERIFY(fixture.press("annotationExportCancel"));
        QTRY_VERIFY(!fixture.widget("annotationExportReplaceDialog"));
        QVERIFY(appeared.open(QIODevice::ReadOnly));
        QCOMPARE(appeared.readAll(), QByteArray("keep this existing file"));
        QVERIFY(fixture.press("annotationRemove1"));
        QTRY_VERIFY(fixture.visible("confirmRemoveAnnotation"));
        QVERIFY(fixture.press("confirmRemoveAnnotation"));
        QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    }
    QVERIFY(fixture.press("marksSort"));
    for (const auto *name : { "bookmarkList", "marksSortPopup", "modalCard", "marksSort_newest" }) {
        auto *probe = fixture.widget(name);
        QVERIFY(probe);
        if (QString::fromLatin1(name) == "marksSortPopup")
            continue;
        QCOMPARE(probe->palette().color(QPalette::Window), QColor(dark ? Qt::black : Qt::white));
        QCOMPARE(probe->palette().color(QPalette::WindowText),
                 QColor(dark ? Qt::white : Qt::black));
    }
    QVERIFY(fixture.press("marksSort_newest"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("marks_sort").toString(),
                 QString("newest"));
    QTRY_VERIFY(!fixture.widget("marksSortPopup"));
    if (!dark && !pickerExport) {
        // The new order stays active without replacing an unsupported file.
        const auto path = fixture.paths.preferences();
        const auto saved = storage::readJson(path);
        const QJsonObject unsupported{ { "schema", 999 } };
        QVERIFY(storage::writeJson(path, unsupported));
        QVERIFY(fixture.press("marksSort") && fixture.press("marksSort_oldest"));
        QTRY_VERIFY(fixture.visible("settingsWriteErrorConfirm"));
        QCOMPARE(storage::readJson(path), unsupported);
        QVERIFY(storage::writeJson(path, saved));
        QVERIFY(fixture.press("settingsWriteErrorConfirm"));
        QTRY_VERIFY(!fixture.widget("marksSortPopup"));
    }
    QVERIFY(fixture.press("bookmarksTab"));
    QTRY_VERIFY(fixture.visible("bookmark0"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(bookmarksTab->isChecked());
    QVERIFY(fixture.press("marksSort"));
    const auto selectedSort = !dark && !pickerExport ? "marksSort_oldest" : "marksSort_newest";
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget(selectedSort))->isChecked());
    QVERIFY(fixture.press("marksSort_newest"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("marks_sort").toString(),
                 QString("newest"));
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(fixture.visible("annotationRemove0"));
    QVERIFY(fixture.press("annotationRemove0"));
    QTRY_VERIFY(fixture.visible("keepAnnotation"));
    const auto savedPassage = fixture.stored("highlights.json", "highlights")
                                      .first()
                                      .toObject()
                                      .value("text")
                                      .toString();
    auto *removeDetail = qobject_cast<QLabel *>(fixture.widget("removeAnnotationDetail"));
    QVERIFY(removeDetail);
    QVERIFY(removeDetail->text().contains(savedPassage.left(40)));
    // The list and the dialog count from the main text, which starts on the fourth page.
    const auto shown = fixture.state();
    const auto savedPage =
            strings::get("search_panel.page_number")
                    .arg((shown.contains("book_fraction") ? shown.value("rough_page").toInt()
                                                          : shown.value("page").toInt() + 1)
                         - 3);
    QVERIFY2(removeDetail->text().startsWith(savedPage + " "), qPrintable(removeDetail->text()));
    QVERIFY2(fixture.widget("annotation0")->accessibleName().startsWith(savedPage + ","),
             qPrintable(fixture.widget("annotation0")->accessibleName()));
    QVERIFY(!removeDetail->text().contains("will be removed"));
    QVERIFY(fixture.press("keepAnnotation"));
    QTRY_VERIFY(!fixture.visible("removeAnnotation"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QVERIFY(fixture.press("annotationRemove0"));
    QTRY_VERIFY(fixture.visible("confirmRemoveAnnotation"));
    QVERIFY(fixture.press("confirmRemoveAnnotation"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 0);
    QVERIFY(fixture.visible("bookmarkListEmpty"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(bookmarksTab->isChecked());
    QTRY_VERIFY(fixture.visible("bookmark0"));
    QVERIFY(fixture.bookmarkAction("bookmarkDelete"));
    QTRY_VERIFY(fixture.visible("confirmRemoveBookmark"));
    QVERIFY(fixture.press("confirmRemoveBookmark"));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 0);
    QVERIFY(fixture.press("bookmarkListClose"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(bookmarksTab->isChecked());
    QVERIFY(fixture.visible("bookmarkListEmpty"));
    const auto other = fixture.directory.path() + "/other-marks.epub";
    QVERIFY(createBook(fixture.directory.path(), "other-marks.epub"));
    int expectedOpens = opened.count();
    for (const auto &path : { other, book }) {
        ++expectedOpens;
        fixture.window.openBook(path);
        QTRY_COMPARE(opened.count(), expectedOpens);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
        QVERIFY(fixture.press("readingMenuBookmarks"));
        QVERIFY(fixture.press("marksSort"));
        const auto expected = path == other ? "marksSort_newest" : "marksSort_oldest";
        QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget(expected))->isChecked());
        QVERIFY(fixture.press("marksSort_oldest"));
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("marks_sort").toString(),
                     QString("oldest"));
    }
}

// Checks the Stats and Navigate default views with annotation mode on, without moving the position or the saved preference.
void DesktopTests::annotationDefaultView_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QString>("menuView");
    for (bool dark : { false, true })
        for (const auto *view : { "stats", "seek" })
            QTest::newRow(qPrintable(QString("%1-%2").arg(view, dark ? "dark" : "light")))
                    << dark << QString::fromLatin1(view);
}

void DesktopTests::annotationDefaultView()
{
    QFETCH(bool, dark);
    QFETCH(QString, menuView);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_menu_view"] = menuView;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *toggle = qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"));
    QVERIFY(page && toggle);
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(toggle->isChecked());
    for (int pass = 0; pass < 2; ++pass) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible(menuView == "stats" ? "chapterGraph" : "pageScrubber"));
        QVERIFY(toggle->isChecked());
        QCOMPARE(fixture.state().value("position"), position);
        QVERIFY(fixture.press("navigationChapters"));
        QTRY_VERIFY(fixture.visible("choices"));
        QVERIFY(!fixture.visible("chapterGraph"));
        QVERIFY(!fixture.visible("pageScrubber"));
        QVERIFY(fixture.press("contentsClose"));
        QTRY_VERIFY(!fixture.visible("choices"));
        QTRY_VERIFY(fixture.visible(menuView == "stats" ? "chapterGraph" : "pageScrubber"));
        if (menuView == "seek") {
            auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
            QVERIFY(scrubber);
            QTRY_VERIFY(scrubber->previewReady());
            QVERIFY(fixture.click(scrubber, scrubber->previewBounds().center()));
        } else {
            QVERIFY(fixture.press("readingPage"));
        }
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
        QCOMPARE(fixture.state().value("position"), position);
        QVERIFY(toggle->isChecked());
        const auto currentWord = fixture.wordPoint(0);
        QVERIFY(currentWord.x() >= 0);
        QVERIFY(fixture.selectWord(page, currentWord));
        QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
        QVERIFY(!fixture.visible("chapterGraph"));
        QVERIFY(!fixture.visible("choices"));
        QVERIFY(!fixture.visible("dictionary"));
        QTRY_VERIFY(fixture.visible("annotationCancel"));
        QVERIFY(fixture.press("annotationCancel"));
        QTRY_VERIFY(page->annotationHandleRect(true).isEmpty());
        QCOMPARE(fixture.state().value("position"), position);
    }
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("default_menu_view").toString(),
             menuView);
}
