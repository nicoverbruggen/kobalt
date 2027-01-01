#include "platform/api/keyboard_state.h"
#include "ui/controls/buttons/caption_button.h"
#include "suite.h"

#include "fixture.h"
#include "composition.h"
#include <QPointer>

using namespace desktop_tests;

void DesktopTests::annotationNotes()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto word = fixture.wordPoint(3);
    QVERIFY(word.x() >= 0);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    const auto storedNote = [&] {
        const auto rows = fixture.stored("highlights.json", "highlights");
        return rows.size() == 1 ? rows.first().toObject().value("note").toString() : QString();
    };
    const auto editorText = [&] { return qobject_cast<QTextEdit *>(fixture.widget("noteText")); };
    // Other panels own hidden keyboards with the same name.
    const auto keyboardShown = [&] {
        for (auto *panel : fixture.window.readerWindow()->findChildren<QWidget *>("widgetKeyboard"))
            if (panel->isVisible())
                return true;
        return false;
    };

    // With the menu open, a press near a handle, outside its dot and the
    // card, still drags it. A handle adjustment leaves the menu closed.
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationAddNote"));
    const QRect endBefore = page->annotationHandleRect(false);
    QVERIFY(!endBefore.isEmpty());
    const QPoint nearEnd = endBefore.center() - QPoint(0, int(ui::px(32)));
    const QPoint farther = fixture.wordPoint(6);
    QVERIFY(farther.x() >= 0);
    QVERIFY(fixture.drag(page, nearEnd, farther));
    QTRY_VERIFY(page->annotationHandleRect(false).center().x() != endBefore.center().x()
                || page->annotationHandleRect(false).center().y() != endBefore.center().y());
    QVERIFY(!fixture.visible("annotationPopover"));
    // After a pause the menu reopens, with one full cleanup refresh.
    auto *reader = fixture.window.readerWindow();
    platform::takeScreenCleanup(reader);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("annotationCancel"), 5000);
    QVERIFY(platform::screenCleanupPending(reader));
    QVERIFY(fixture.press("annotationCancel"));
    QTRY_VERIFY(page->annotationHandleRect(true).isEmpty());

    // Add note on a new selection saves the highlight, then opens the editor.
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    // The menu opens when the finger lifts.
    QTRY_VERIFY(fixture.visible("annotationAddNote"));
    QVERIFY(fixture.press("annotationAddNote"));
    QTRY_VERIFY(fixture.visible("noteEditor") && editorText());
    QCOMPARE(labelText(fixture, "modalTitle"), strings::get("annotations.add_note_title"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QVERIFY(keyboardShown());
    QVERIFY(editorText()->toPlainText().isEmpty());
    QVERIFY(!editorText()->inputMethodHints().testFlag(Qt::ImhMultiLine));
    QVERIFY(!qobject_cast<QLabel *>(fixture.widget("noteQuote"))->text().isEmpty());

    // Cancel leaves the highlight without a note.
    QVERIFY(fixture.press("noteCancel"));
    QTRY_VERIFY(!fixture.visible("noteEditor"));
    QVERIFY(!keyboardShown());
    QVERIFY(storedNote().isEmpty());

    // A highlight without a note keeps its choices and offers Add note.
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationAddNote"));
    QVERIFY(fixture.visible("annotationApply") && fixture.visible("annotationEdit")
            && fixture.visible("annotationRemove"));
    QVERIFY(!fixture.visible("annotationEditNote"));
    QVERIFY(fixture.press("annotationAddNote"));
    QTRY_VERIFY(fixture.visible("noteEditor") && editorText());
    QPointer<QTextEdit> retryEditor = editorText();
    const QString note = QStringLiteral("Named on a whim.\nCompare chapter 3.");
    editorText()->setPlainText(note.left(note.size() - 2));
    editorText()->moveCursor(QTextCursor::End);
    composeText(editorText(), "3.");
    const auto changeSql = [&](const QString &statement) {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            return QSqlQuery(db).exec(statement);
        });
    };
    QVERIFY(changeSql("CREATE TRIGGER refuse_note BEFORE INSERT ON entries "
                      "BEGIN SELECT RAISE(ABORT,'test'); END"));
    QVERIFY(fixture.press("noteSave"));
    QTRY_VERIFY(fixture.visible("noteError"));
    QVERIFY(changeSql("DROP TRIGGER refuse_note"));
    QVERIFY(retryEditor && retryEditor.data() == editorText());
    QCOMPARE(editorText()->toPlainText(), note);
    QVERIFY(!editorText()->isReadOnly());
    QVERIFY(storedNote().isEmpty());
    QTest::keyClick(editorText(), Qt::Key_Return);
    QTRY_VERIFY(!fixture.visible("noteEditor"));
    QTRY_VERIFY(retryEditor.isNull());
    QTRY_COMPARE(storedNote(), note);

    // The second row looks up the passage or removes the highlight.
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationEditNote"));
    QVERIFY(fixture.visible("annotationAppearance") && fixture.visible("annotationEdit")
            && fixture.visible("annotationRemove"));
    QVERIFY(!fixture.visible("annotationPalette") && !fixture.visible("annotationStyles"));
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("annotationNoteText"))->text(), note);
    const auto top = [&](const char *name) { return fixture.widget(name)->y(); };
    for (const auto *name : { "annotationAppearance", "annotationEdit" })
        QCOMPARE(top(name), top("annotationEditNote"));
    QVERIFY(fixture.visible("selectionLookup"));
    QVERIFY(top("selectionLookup") > top("annotationEditNote"));
    QCOMPARE(top("selectionLookup"), top("annotationRemove"));
    QCOMPARE(fixture.widget("selectionLookup")->geometry().left(),
             fixture.widget("annotationEditNote")->geometry().left());
    QCOMPARE(fixture.widget("annotationRemove")->geometry().right(),
             fixture.widget("annotationEdit")->geometry().right());
    const auto noted = fixture.stored("highlights.json", "highlights");
    QVERIFY(fixture.press("selectionLookup"));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QCOMPARE(labelText(fixture, "dictionaryWord"),
             noted.first().toObject().value("text").toString());
    QVERIFY(fixture.dismissDictionary());
    QCOMPARE(fixture.stored("highlights.json", "highlights"), noted);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationAppearance"));

    // Color opens the choices. Discard drops them and returns to the note.
    QVERIFY(fixture.press("annotationAppearance"));
    QTRY_VERIFY(fixture.visible("annotationDiscard"));
    QVERIFY(fixture.visible("annotationStyles") && fixture.visible("annotationApply"));
    QVERIFY(!fixture.visible("annotationEditNote"));
    QVERIFY(fixture.press("annotationStyle_dotted"));
    QVERIFY(fixture.press("annotationDiscard"));
    QTRY_VERIFY(fixture.visible("annotationEditNote"));
    QCOMPARE(fixture.stored("highlights.json", "highlights")
                     .first()
                     .toObject()
                     .value("style")
                     .toString(),
             QStringLiteral("shaded"));
    QVERIFY(fixture.press("annotationAppearance"));
    QTRY_VERIFY(fixture.visible("annotationApply"));
    QVERIFY(fixture.press("annotationStyle_dotted"));
    QVERIFY(fixture.press("annotationApply"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights")
                         .first()
                         .toObject()
                         .value("style")
                         .toString(),
                 QStringLiteral("dotted"));
    QCOMPARE(storedNote(), note);

    // Adjusting the range offers the note after Apply changes, and Discard
    // in place of Clear selection.
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationEdit"));
    QVERIFY(fixture.press("annotationEdit"));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    QVERIFY(fixture.click(page, word));
    QTRY_VERIFY(fixture.visible("annotationEditNote"));
    const auto left = [&](const char *name) {
        return fixture.widget(name)->mapTo(fixture.window.readerWindow(), QPoint()).x();
    };
    QVERIFY(left("annotationSave") < left("annotationEditNote"));
    QVERIFY(left("annotationEditNote") < left("annotationCancel"));
    QCOMPARE(qobject_cast<QAbstractButton *>(fixture.widget("annotationCancel"))->text(),
             strings::get("annotations.discard"));
    QVERIFY(fixture.press("annotationEditNote"));
    QTRY_VERIFY(fixture.visible("noteEditor") && editorText());
    QCOMPARE(editorText()->toPlainText(), note);
    QVERIFY(fixture.press("noteCancel"));
    QTRY_VERIFY(!fixture.visible("noteEditor"));
    QCOMPARE(storedNote(), note);

    // Shift+Return adds a line. The keyboard's Save key saves the whole note.
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationEditNote"));
    QVERIFY(fixture.press("annotationEditNote"));
    QTRY_VERIFY(fixture.visible("noteEditor") && editorText());
    QCOMPARE(editorText()->toPlainText(), note);
    QTest::keyClick(editorText(), Qt::Key_Return, Qt::ShiftModifier);
    QVERIFY(fixture.visible("noteEditor"));
    editorText()->insertPlainText(QStringLiteral("Another line"));
    // Without the focus the note hides its cursor.
    auto *key = fixture.widget("noteEditor")->findChild<QPushButton *>("widgetKey1_1");
    QVERIFY(key && fixture.click(key));
    QVERIFY(editorText()->toPlainText().endsWith("Another linew"));
    QVERIFY2(fixture.window.readerWindow()->focusWidget() == editorText(),
             "Tapping a key takes the focus from the note");
    editorText()->textCursor().deletePreviousChar();
    auto *done = fixture.widget("noteEditor")->findChild<QPushButton *>("widgetKeyboardDone");
    QVERIFY(done);
    QCOMPARE(done->text(), strings::get("common.save"));
    QCOMPARE(done->accessibleName(), done->text());
    QVERIFY(fixture.click(done));
    QTRY_VERIFY(!fixture.visible("noteEditor"));
    const auto multiline = note + QStringLiteral("\nAnother line");
    QTRY_COMPARE(storedNote(), multiline);

    // Reopening loads the note on demand. Check both the popover and the editor.
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.startAnnotation(page, word));
    QTRY_VERIFY(fixture.visible("annotationEditNote"));
    QCOMPARE(labelText(fixture, "annotationNoteText"), multiline);
    // Deleting names the note as well.
    const auto deletePrompt = [&] {
        auto *dialog = fixture.widget("removeAnnotation");
        auto *title = dialog ? dialog->findChild<QLabel *>("modalTitle") : nullptr;
        return title ? title->text() : QString();
    };
    QVERIFY(fixture.press("annotationRemove"));
    QTRY_COMPARE(deletePrompt(), strings::get("annotations.remove_noted_prompt"));
    QVERIFY(fixture.press("keepAnnotation"));
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationEditNote"));
    QVERIFY(fixture.press("annotationEditNote"));
    QTRY_VERIFY(fixture.visible("noteEditor") && editorText());
    QCOMPARE(editorText()->toPlainText(), multiline);

    // Keypad Enter saves an empty note to remove it.
    editorText()->clear();
    QTest::keyClick(editorText(), Qt::Key_Enter, Qt::KeypadModifier);
    QTRY_VERIFY(!fixture.visible("noteEditor"));
    QTRY_VERIFY(storedNote().isEmpty());
    QCOMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("annotationAddNote"));
    QVERIFY(!fixture.visible("annotationEditNote"));
    QVERIFY(fixture.press("annotationRemove"));
    QTRY_COMPARE(deletePrompt(), strings::get("annotations.remove_prompt"));
    QVERIFY(fixture.press("keepAnnotation"));

    if (annotationDatabaseEnabled()) {
        // Reopen with compact metadata, then make the pending detail read fail.
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(fixture.window.idle());
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 3);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        QVERIFY(fixture.startAnnotation(page, word));
        QTRY_VERIFY(fixture.visible("annotationAddNote"));
        const auto state = fixture.state();
        HighlightStore store(fixture.paths.annotations(), state.value("book").toString(),
                             state.value("fingerprint").toString().toLatin1(), "Fixture",
                             fixture.paths.database());
        QVERIFY(store.load());
        QCOMPARE(store.highlights().size(), 1);
        store.setHighlights({});
        QVERIFY(store.save());
        QPointer<QPushButton> action =
                qobject_cast<QPushButton *>(fixture.widget("annotationAddNote"));
        QVERIFY(action);
        QSignalSpy delivered(action, &QPushButton::clicked);
        action->click();
        QVERIFY(fixture.visible("annotationLoadError"));
        QCOMPARE(delivered.count(), 1);
        QTRY_VERIFY(action.isNull());
    }
}

void DesktopTests::annotationNoteSurvivesExit_data()
{
    QTest::addColumn<bool>("submitted");
    QTest::addColumn<bool>("cancelClose");
    QTest::newRow("draft") << false << false;
    QTest::newRow("submitted") << true << false;
    QTest::newRow("cancel-close") << true << true;
}

// Checks that closing the reader or connecting USB saves the text of an open note.
void DesktopTests::annotationNoteSurvivesExit()
{
    QFETCH(bool, submitted);
    QFETCH(bool, cancelClose);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    const auto openEditor = [&](const char *action) {
        const auto count = opened.count();
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), count + 1, 10000);
        QTRY_VERIFY(fixture.readingReady());
        if (!count)
            openPrologueBody(fixture);
        auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        const auto word = fixture.wordPoint(3);
        QVERIFY(word.x() >= 0);
        QVERIFY(fixture.startAnnotation(page, word));
        QTRY_VERIFY(fixture.visible(action));
        QVERIFY(fixture.press(action));
        QTRY_VERIFY(fixture.visible("noteEditor"));
    };
    const auto type = [&](const QString &text) {
        qobject_cast<QTextEdit *>(fixture.widget("noteText"))->setPlainText(text);
    };
    const auto storedNote = [&] {
        const auto rows = fixture.stored("highlights.json", "highlights");
        return rows.size() == 1 ? rows.first().toObject().value("note").toString() : QString();
    };
    openEditor("annotationAddNote");
    if (QTest::currentTestFailed())
        return;
    type("Typed before closing");
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    QCOMPARE(storedNote(), QStringLiteral("Typed before closing"));

    openEditor("annotationEditNote");
    if (QTest::currentTestFailed())
        return;
    const QString note = submitted ? QStringLiteral("Submitted before connecting USB")
                                   : QString(HighlightStore::maxNoteUnits + 1, 'n');
    type(note);
    if (submitted) {
        const auto sql = [&](const QString &statement) {
            return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
                return QSqlQuery(db).exec(statement);
            });
        };
        QVERIFY(sql("CREATE TRIGGER refuse_note BEFORE INSERT ON entries "
                    "BEGIN SELECT RAISE(ABORT,'test'); END"));
        auto *save = qobject_cast<QPushButton *>(fixture.widget("noteSave"));
        QVERIFY(save && save->isEnabled());
        save->click();
        // Queue behind the failed write without processing its GUI callback.
        storage::RecordWriter writer;
        QVERIFY(writer.writeNow([&] { return sql("DROP TRIGGER refuse_note"); }));
        if (cancelClose) {
            fixture.window.readerWindow()->close();
            QTRY_VERIFY(fixture.visible("closeSaveReturn"));
            QVERIFY(fixture.press("closeSaveReturn"));
            QTRY_VERIFY(!fixture.visible("closeSaveError"));
            // The session owns the retry. A second editor must not offer to discard it.
            QVERIFY(!fixture.visible("noteEditor"));
        }
    }
    bool released = false;
    fixture.window.readerWindow()->prepareUsb([&] { released = true; }, true);
    QTRY_VERIFY_WITH_TIMEOUT(released, 10000);
    QCOMPARE(storedNote(), note.left(HighlightStore::maxNoteUnits));
}

// Checks that a tap or swipe outside the note editor asks before it drops unsaved text.
void DesktopTests::annotationNoteDiscardQuestion()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto word = fixture.wordPoint(3);
    QVERIFY(word.x() >= 0);
    auto *reader = fixture.window.readerWindow();
    const auto field = [&] { return qobject_cast<QTextEdit *>(fixture.widget("noteText")); };
    const auto keyboardShown = [&] { return !platform::keyboardBounds(reader).isEmpty(); };
    const auto tapOutside = [&](const char *dialog) {
        return fixture.click(fixture.widget(dialog), QPoint(8, 8));
    };
    const auto storedNote = [&] {
        const auto rows = fixture.stored("highlights.json", "highlights");
        return rows.size() == 1 ? rows.first().toObject().value("note").toString() : QString();
    };
    const auto openEditor = [&](const char *action) {
        return fixture.selectWord(page, word)
                && QTest::qWaitFor([&] { return fixture.visible(action); }) && fixture.press(action)
                && QTest::qWaitFor([&] { return fixture.visible("noteEditor") && field(); });
    };
    QVERIFY(fixture.startAnnotation(page, word));
    QTRY_VERIFY(fixture.visible("annotationAddNote"));
    QVERIFY(fixture.press("annotationAddNote"));
    QTRY_VERIFY(fixture.visible("noteEditor") && field());

    // Nothing was typed, so the tap closes the editor.
    QVERIFY(tapOutside("noteEditor"));
    QTRY_VERIFY(!fixture.visible("noteEditor"));
    QVERIFY(!fixture.visible("noteDiscardQuestion"));

    // Keep editing leaves the text, cursor and keyboard as they were.
    QVERIFY(openEditor("annotationAddNote"));
    const QPointer<QTextEdit> editor = field();
    const auto typed = QStringLiteral("Typed text");
    editor->setPlainText(typed);
    auto cursor = editor->textCursor();
    cursor.setPosition(5);
    editor->setTextCursor(cursor);
    const auto unchanged = [&] {
        return editor && editor == field() && fixture.visible("noteEditor")
                && editor->toPlainText() == typed && editor->textCursor().position() == 5
                && editor->hasFocus() && !editor->isReadOnly() && keyboardShown();
    };
    QVERIFY(unchanged());
    QVERIFY(tapOutside("noteEditor"));
    QTRY_VERIFY(fixture.visible("noteDiscardQuestion"));
    QVERIFY(!editor->hasFocus());
    QVERIFY(fixture.press("noteKeepEditing"));
    QTRY_VERIFY(!fixture.visible("noteDiscardQuestion"));
    QVERIFY(unchanged());

    // A swipe asks as well. A tap outside the question keeps the text.
    QVERIFY(fixture.drag(fixture.widget("noteEditor"), QPoint(4, 40), QPoint(160, 40)));
    QTRY_VERIFY(fixture.visible("noteDiscardQuestion"));
    QVERIFY(tapOutside("noteDiscardQuestion"));
    QTRY_VERIFY(!fixture.visible("noteDiscardQuestion"));
    QVERIFY(unchanged());

    // The question survives sleep and rotation, above the keyboard.
    QVERIFY(tapOutside("noteEditor"));
    QTRY_VERIFY(fixture.visible("noteDiscardQuestion"));
    reader->sleepReader();
    reader->sleepViewReady();
    QTRY_VERIFY(!reader->isVisible());
    reader->prepareWake();
    reader->wakeReader();
    QTRY_VERIFY(fixture.visible("noteDiscardQuestion"));
    const auto size = reader->size();
    fixture.window.findChild<QAction *>("desktopRotateDevice")->trigger();
    QTRY_VERIFY(reader->size() != size && fixture.readingReady());
    QTRY_VERIFY(fixture.visible("noteDiscardQuestion"));
    const auto *card =
            static_cast<ui::ModalOverlay *>(fixture.widget("noteDiscardQuestion"))->card();
    const QRect shown(card->mapTo(reader, QPoint()), card->size());
    QVERIFY(reader->rect().contains(shown));
    QVERIFY(shown.bottom() < platform::keyboardBounds(reader).top());
    fixture.window.findChild<QAction *>("desktopRotateDevice")->trigger();
    QTRY_VERIFY(reader->size() == size && fixture.readingReady());
    QVERIFY(fixture.press("noteKeepEditing"));
    QTRY_VERIFY(!fixture.visible("noteDiscardQuestion"));
    QVERIFY(unchanged());

    QVERIFY(tapOutside("noteEditor"));
    QTRY_VERIFY(fixture.visible("noteDiscardQuestion"));
    QVERIFY(fixture.press("noteDiscard"));
    QTRY_VERIFY(!fixture.visible("noteDiscardQuestion") && !fixture.visible("noteEditor"));
    QVERIFY(!keyboardShown());
    QVERIFY(storedNote().isEmpty());

    // Cancel closes without a question.
    QVERIFY(openEditor("annotationAddNote"));
    field()->setPlainText(typed);
    QVERIFY(fixture.press("noteCancel"));
    QTRY_VERIFY(!fixture.visible("noteEditor"));
    QVERIFY(!fixture.visible("noteDiscardQuestion"));
    QVERIFY(storedNote().isEmpty());

    // Closing the book while the question is open saves the text.
    QVERIFY(openEditor("annotationAddNote"));
    field()->setPlainText(typed);
    QVERIFY(tapOutside("noteEditor"));
    QTRY_VERIFY(fixture.visible("noteDiscardQuestion"));
    reader->close();
    QTRY_VERIFY(fixture.window.idle());
    QCOMPARE(storedNote(), typed);
}

void DesktopTests::quickAnnotations_data()
{
    QTest::addColumn<bool>("zen");
    QTest::newRow("regular") << false;
    QTest::newRow("zen") << true;
}

void DesktopTests::quickAnnotations()
{
    QFETCH(bool, zen);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *annotate = qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"));
    QVERIFY(annotate);

    // Toggleable annotation mode is the default.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QTRY_VERIFY(fixture.visible("settingsAnnotationInteraction"));
    QVERIFY(fixture.press("settingsAnnotationInteraction"));
    QTRY_VERIFY(fixture.visible("settingsAnnotationInteraction_quick"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("settingsAnnotationInteraction_toggle"))
                    ->isChecked());
    QVERIFY(fixture.press("settingsAnnotationInteraction_quick"));
    QTRY_VERIFY(!fixture.visible("settingsAnnotationInteractionPopup"));
    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains("annotation_interaction"));
    if (zen) {
        QVERIFY(fixture.press("settingsDisplay"));
        QTRY_VERIFY(fixture.visible("settingsZenMode"));
        QVERIFY(fixture.press("settingsZenMode"));
    }
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("annotation_interaction"),
             QJsonValue("quick"));
    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    if (zen) {
        QVERIFY(fixture.visible("navigationBookmarks"));
        QVERIFY(!fixture.visible("navigationAnnotate"));
    }
    QVERIFY(!fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press(zen ? "navigationBookmarks" : "readingMenuBookmarks"));
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(fixture.visible("bookmarkListEmptyHint"));
    QCOMPARE(labelText(fixture, "bookmarkListEmptyHint"),
             strings::get("annotations.quick_empty_hint"));
    QVERIFY(fixture.press("bookmarkListClose"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));

    // Hold and drag selects several words, and release opens the menu.
    const auto points = fixture.wordPoints(4);
    QCOMPARE(points.size(), 4);
    const auto first = points[0], fourth = points[3];
    QVERIFY(first.x() >= 0 && fourth.x() >= 0);
    QVERIFY(fixture.drag(page, first, fourth, true));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    for (const auto *name : { "annotationAddNote", "selectionLookup", "annotationCancel" })
        QVERIFY(fixture.visible(name));
    QVERIFY(!fixture.visible("annotationModeNotice"));
    QVERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QVERIFY(fixture.stored("highlights.json", "highlights")
                    .first()
                    .toObject()
                    .value("text")
                    .toString()
                    .contains(' '));
    // Saving ends the selection and leaves annotation mode.
    QTRY_VERIFY(!annotate->isChecked() && !fixture.visible("annotationPopover"));

    // Clear selection also leaves the mode.
    const QPoint later = fixture.wordPoint(7);
    QVERIFY(later.x() >= 0);
    QVERIFY(fixture.selectWord(page, later));
    QTRY_VERIFY(fixture.visible("annotationCancel"));
    QVERIFY(annotate->isChecked());
    QVERIFY(fixture.press("annotationCancel"));
    QTRY_VERIFY(!annotate->isChecked());

    // Look up opens the dictionary for the selection, outside annotation mode.
    QVERIFY(fixture.selectWord(page, later));
    QTRY_VERIFY(fixture.visible("selectionLookup"));
    QVERIFY(fixture.press("selectionLookup"));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(!annotate->isChecked());
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").size(), 1);

    // Holding the saved highlight opens its actions.
    QVERIFY(fixture.selectWord(page, first));
    QTRY_VERIFY(fixture.visible("annotationApply"));
    QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
    QTRY_VERIFY(!fixture.visible("annotationPopover") && !annotate->isChecked());

    if (!zen) {
        // Dismissing page actions ends a quick selection just like the marking menu.
        for (int i = 0; i < 3; ++i) {
            QVERIFY(fixture.turnPage(1));
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
        }
        const auto edges = fixture.pageEdges();
        QVERIFY(edges.continuesAfter && !edges.last.rectangles.isEmpty());
        const auto word = edges.last.rectangles.last().center();
        QVERIFY(fixture.selectWord(page, word + QPoint(0, page->topHeight())));
        QTRY_VERIFY(fixture.visible("annotationSave"));
        QTRY_VERIFY(page->annotationHandleRect(false).width()
                    > page->annotationHandleRect(true).width());
        QVERIFY(fixture.click(page, page->annotationHandleRect(false).center()));
        QTRY_VERIFY(fixture.visible("annotationExtendNextPage"));
        QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
        QTRY_VERIFY(!fixture.visible("annotationPopover") && !annotate->isChecked());
        QVERIFY(page->annotationHandleRect(false).isEmpty());
    }
}

// Holding the initial drag past the last word keeps one editable selection.
static void checkImmediateHighlightPageTurn(Fixture &fixture, ReadingPage *page, bool quick)
{
    const auto highlights = [&] { return fixture.stored("highlights.json", "highlights"); };
    const auto before = highlights();
    for (int i = 0; i < 3; ++i) {
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    const int origin = fixture.state().value("page").toInt();
    const auto edges = fixture.pageEdges();
    QVERIFY(edges.continuesAfter && edges.end.visible);
    const auto start = fixture.wordPoint();
    const auto pastEnd = [&](const AnnotationPageEdges &bounds) {
        return (bounds.end.first + bounds.end.last) / 2 + bounds.end.outward * ui::px(20)
                + QPoint(0, page->topHeight());
    };
    // Try both the end of the last line and the bottom corner below it.
    const auto beyond = quick
            ? QPoint(page->width() - ui::px(10), page->height() - page->bottomHeight() - ui::px(10))
            : pastEnd(edges);
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    auto *reader = fixture.window.readerWindow();
    const auto map = [&](QPoint point) { return canvas->mapFromScene(page->mapTo(reader, point)); };
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, map(start));
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    // Move within the corner before the worker can resolve the first point.
    const auto gate = holdEngine();
    if (quick)
        QTest::mouseMove(canvas->viewport(), map(beyond) - QPoint(2, 0));
    QTest::mouseMove(canvas->viewport(), map(beyond));
    gate->release.release();
    const bool turned = QTest::qWaitFor([&] {
        return fixture.state().value("page").toInt() == origin + 1
                && !fixture.state().value("busy").toBool()
                && !fixture.state().value("annotation_dragging").toBool();
    });
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, map(beyond));
    QVERIFY(turned);
    QCOMPARE(highlights(), before);
    const auto destination = fixture.pageEdges();
    QVERIFY(!destination.first.rectangles.isEmpty());
    const auto firstWord = destination.first.rectangles.first().center();
    QTRY_VERIFY(page->annotationContains(firstWord));
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    if (quick)
        QTRY_VERIFY(fixture.visible("annotationSave"));
    const auto grip = page->annotationHandleRect(false).center();
    const auto offset =
            grip - fixture.selectionHandleTarget(firstWord + QPoint(0, page->topHeight()), false);
    const auto laterWord = fixture.wordPoint(1) - QPoint(0, page->topHeight());
    QVERIFY(fixture.drag(page, grip, fixture.wordPoint(3) + offset));
    QTRY_VERIFY(page->annotationContains(laterWord));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(highlights().size(), before.size() + 1);
    const auto passage = highlights().last().toObject().value("text").toString();
    QVERIFY(passage.contains(edges.last.text));
    QVERIFY(passage.contains(destination.first.text));
    QTRY_VERIFY(page->annotationHandleRect(false).isEmpty());

    // A quick release in the same margin still saves through the last word.
    QVERIFY(destination.continuesAfter && destination.end.visible);
    if (quick) {
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier,
                          map(fixture.wordPoint(12)));
        QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
        const auto pending = holdEngine();
        QTest::mouseMove(canvas->viewport(), map(beyond));
        QTest::mouseMove(canvas->viewport(), map(pastEnd(destination)));
        QTest::mouseMove(canvas->viewport(), map(beyond));
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, map(beyond));
        pending->release.release();
    } else {
        QVERIFY(fixture.drag(page, fixture.wordPoint(12), pastEnd(destination), true));
    }
    QTRY_COMPARE(highlights().size(), before.size() + 2);
    QCOMPARE(fixture.state().value("page").toInt(), origin + 1);
    QCOMPARE(highlights().last().toObject().value("end").toString(), destination.last.end);
    QVERIFY(!fixture.visible("annotationPopover"));
}

void DesktopTests::annotationImmediatelySaveHighlight_data()
{
    QTest::addColumn<bool>("quick");
    QTest::newRow("toggle") << false;
    QTest::newRow("quick") << true;
}

void DesktopTests::annotationImmediatelySaveHighlight()
{
    QFETCH(bool, quick);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *annotate = qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"));
    QVERIFY(annotate);
    const auto points = fixture.wordPoints(11);
    QCOMPARE(points.size(), 11);
    const auto first = points[0], later = points[7], last = points[10];
    QVERIFY(first.x() >= 0 && later.x() >= 0 && last.x() >= 0);
    const auto highlights = [&] { return fixture.stored("highlights.json", "highlights"); };

    QVERIFY(fixture.startAnnotation(page, first));
    QCOMPARE(highlights().size(), 0);
    QVERIFY(fixture.press("annotationStyle_dotted"));
    QVERIFY(fixture.press("annotationColor_blue"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(highlights().size(), 1);
    const auto manual = highlights().first().toObject();
    QCOMPARE(manual.value("style"), QJsonValue("dotted"));
    QCOMPARE(manual.value("color"), QJsonValue("blue"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!annotate->isChecked());

    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    if (quick) {
        QVERIFY(fixture.press("settingsControls"));
        QVERIFY(revealSettingsOption(fixture, "settingsAnnotationInteraction"));
        QVERIFY(fixture.press("settingsAnnotationInteraction"));
        QVERIFY(fixture.press("settingsAnnotationInteraction_quick"));
        QTRY_VERIFY(!fixture.visible("settingsAnnotationInteractionPopup"));
        if (!fixture.visible("settingsSystem"))
            QVERIFY(fixture.press("settingsBack"));
    }
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsImmediatelySaveHighlight"));
    auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsImmediatelySaveHighlight"));
    QVERIFY(option && option->isVisible() && !option->isChecked());
    QVERIFY(fixture.press("settingsImmediatelySaveHighlight"));
    QTRY_VERIFY(option->isChecked());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value(appearance::immediatelySaveHighlightKey),
                 QJsonValue(true));

    if (!quick) {
        QVERIFY(fixture.selectWord(page, later));
        QTRY_VERIFY(fixture.visible("dictionary"));
        QVERIFY(!fixture.visible("annotationSave"));
        QCOMPARE(highlights().size(), 1);
        QVERIFY(fixture.dismissDictionary());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuAnnotate"));
    }

    QVERIFY(fixture.drag(page, later, last, true));
    QTRY_COMPARE(highlights().size(), 2);
    QTRY_VERIFY(page->annotationHandleRect(false).isEmpty() && annotate->isChecked() != quick);
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(!fixture.visible("dictionary"));
    const auto saved = highlights();
    const auto automatic = saved.last().toObject();
    QVERIFY(automatic.value("text").toString().contains(' '));
    QCOMPARE(automatic.value("color"), manual.value("color"));
    QCOMPARE(automatic.value("style"), manual.value("style"));

    // Lookup uses the whole saved passage without applying a pending style change.
    QVERIFY(fixture.selectWord(page, later));
    QTRY_VERIFY(fixture.visible("selectionLookup"));
    QVERIFY(fixture.press("annotationStyle_underline"));
    QVERIFY(fixture.press("selectionLookup"));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QCOMPARE(fixture.widget("dictionary")->accessibleName(),
             strings::get("dictionary_panel.definition_for")
                     .arg(automatic.value("text").toString().simplified()));
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.dismissDictionary());
    QTRY_COMPARE(annotate->isChecked(), !quick);
    QVERIFY(page->annotationHandleRect(false).isEmpty());
    QCOMPARE(highlights(), saved);

    QVERIFY(fixture.selectWord(page, later));
    QTRY_VERIFY(fixture.visible("annotationEdit"));
    QVERIFY(fixture.press("annotationEdit"));
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const auto handle = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, handle, handle + later - last));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QCOMPARE(highlights(), saved);
    QVERIFY(fixture.press("annotationCancel"));
    QCOMPARE(highlights(), saved);

    // A single held word also saves immediately, with lookup on the next hold.
    const auto single = fixture.wordPoint(3);
    QVERIFY(single.x() >= 0);
    QVERIFY(fixture.selectWord(page, single));
    QTRY_COMPARE(highlights().size(), 3);
    QTRY_COMPARE(annotate->isChecked(), !quick);
    const auto words = highlights();
    QVERIFY(fixture.selectWord(page, single));
    QTRY_VERIFY(fixture.visible("selectionLookup"));
    QVERIFY(fixture.press("selectionLookup"));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QCOMPARE(labelText(fixture, "dictionaryWord"),
             words.last().toObject().value("text").toString());
    QVERIFY(fixture.dismissDictionary());
    QCOMPARE(highlights(), words);

    checkImmediateHighlightPageTurn(fixture, page, quick);
    QTRY_COMPARE(annotate->isChecked(), !quick);
}

void DesktopTests::annotationSelection_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("resolution");
    for (int resolution : { 300, 0 })
        for (bool dark : { false, true })
            QTest::newRow(qPrintable(QString("%1-%2").arg(resolution).arg(dark ? "dark" : "light")))
                    << dark << resolution;
}

void DesktopTests::annotationSelection()
{
    QFETCH(bool, dark);
    QFETCH(int, resolution);
    Fixture fixture(dark);
    auto *resolutionPicker = fixture.window.findChild<QComboBox *>("desktopResolutionPicker");
    QVERIFY(resolutionPicker);
    resolutionPicker->setCurrentIndex(resolutionPicker->findData(resolution));
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto points = fixture.wordPoints(8);
    QCOMPARE(points.size(), 8);
    const auto first = points[0], second = points[1], fourth = points[3], later = points[7];
    QVERIFY(first.x() >= 0 && second.x() >= 0 && fourth.x() >= 0 && later.x() >= 0);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!fixture.visible("annotationHeader"));
    const int bodyPage = fixture.state().value("page").toInt();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    latePageTap(page, QPoint(page->width() * 3 / 4, page->height() / 2));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("page").toInt(), bodyPage);
    QVERIFY(fixture.turnPage(-1));
    QTRY_VERIFY(fixture.state().value("page").toInt() < bodyPage
                && !fixture.state().value("busy").toBool());
    const auto words = fixture.wordRects({ "division", "published", "through" });
    const auto division = words[0], published = words[1], through = words[2];
    QVERIFY(!division.isEmpty() && !published.isEmpty() && !through.isEmpty());
    QVERIFY(fixture.selectWord(page, division.center()));
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const QPoint divisionHandle = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, divisionHandle,
                         divisionHandle
                                 + QPoint(published.right() - division.right() + 20,
                                          published.center().y() - division.center().y())));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QVERIFY2(page->annotationContains(published.center() - QPoint(0, page->topHeight())),
             "Dragging past the line's final word must include published");
    const QPoint divisionStart = page->annotationHandleRect(true).center();
    QVERIFY(fixture.drag(page, divisionStart,
                         divisionStart
                                 + QPoint(through.left() - division.left() - 20,
                                          through.center().y() - division.center().y())));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QVERIFY2(page->annotationContains(through.center() - QPoint(0, page->topHeight())),
             "Dragging before the line's first word must include through");
    latePageTap(page, division.center());
    QTRY_VERIFY(fixture.visible("annotationCancel"));
    QVERIFY(page->annotationContains(through.center() - QPoint(0, page->topHeight())));
    QVERIFY(fixture.press("annotationCancel"));
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(fixture.state().value("page").toInt() == bodyPage
                && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.selectWord(page, first));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                && !page->annotationHandleRect(false).isEmpty());
    const auto originalStart = page->annotationHandleRect(true);
    const auto end = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, end, end + fourth - first));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(page->annotationHandleRect(false).center() != end);
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.stored("highlights.json", "highlights").isEmpty());
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(page->annotationHandleRect(true), originalStart);
    QVERIFY(page->annotationHandleRect(false).center() != end);

    const auto fixedEnd = page->annotationHandleRect(false);
    const auto start = page->annotationHandleRect(true).center();
    QVERIFY(fixture.drag(page, start, start + second - first));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(page->annotationHandleRect(true) != originalStart);
    QVERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(page->annotationHandleRect(false), fixedEnd);
    QVERIFY(page->annotationHandleRect(true) != originalStart);
    QVERIFY(fixture.stored("highlights.json", "highlights").isEmpty());

    const auto extend = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, extend, extend + later - fourth));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(page->annotationHandleRect(false) != fixedEnd);
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.click(page, fourth));
    QTRY_VERIFY(fixture.visible("annotationStyle_underline"));
    auto *shaded = fixture.widget("annotationStyle_shaded");
    auto *underline = fixture.widget("annotationStyle_underline");
    auto *dotted = fixture.widget("annotationStyle_dotted");
    auto *cancel = fixture.widget("annotationCancel");
    QVERIFY(!fixture.widget("annotationDismiss"));
    auto *save = fixture.widget("annotationSave");
    const auto frame = [page](QWidget *widget) {
        auto *reader = page->window();
        return QRect(widget->mapTo(reader, QPoint()) - page->mapTo(reader, QPoint()),
                     widget->size());
    };
    QCOMPARE(frame(shaded).right() + 1, frame(underline).left());
    QCOMPARE(frame(underline).right() + 1, frame(dotted).left());
    // A new selection offers Add note between Mark text and Clear selection.
    auto *addNote = fixture.widget("annotationAddNote");
    QVERIFY(addNote && addNote->isVisible());
    QCOMPARE(frame(save).right() + 1, frame(addNote).left());
    QCOMPARE(frame(addNote).right() + 1, frame(cancel).left());
    // The choices have no section captions.
    for (const auto *name :
         { "annotationColorSection", "annotationStyleSection", "annotationActionsSection" })
        QVERIFY(!fixture.widget(name));
    if (auto *palette = fixture.widget("annotationPalette")) {
        QCOMPARE(frame(palette).bottom() + 1, frame(shaded).top());
        const auto swatches = palette->findChildren<QAbstractButton *>();
        QCOMPARE(swatches.size(), 5);
        int circleTop = -1;
        for (auto *swatch : swatches) {
            const auto image = swatch->grab().toImage();
            const auto paper = swatch->palette().color(QPalette::Window);
            QRect content, color;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    if (pixel != paper)
                        content |= QRect(x, y, 1, 1);
                    if (qMax(pixel.red(), qMax(pixel.green(), pixel.blue()))
                                - qMin(pixel.red(), qMin(pixel.green(), pixel.blue()))
                        > 30)
                        color |= QRect(x, y, 1, 1);
                }
            }
            QVERIFY(!content.isEmpty());
            QVERIFY(qAbs(content.top() - (image.height() - 1 - content.bottom())) <= ui::px(10));
            if (!color.isEmpty()) {
                if (circleTop >= 0)
                    QCOMPARE(color.top(), circleTop);
                circleTop = color.top();
            }
        }
    }
    QCOMPARE(frame(shaded).bottom() + 1, frame(cancel).top());
    QCOMPARE(frame(shaded).left(), frame(fixture.widget("annotationSave")).left());
    QCOMPARE(frame(dotted).right(), frame(cancel).right());
    for (const auto *name : { "annotationSave", "annotationAddNote", "annotationCancel" }) {
        auto *button = dynamic_cast<ui::CaptionButton *>(fixture.widget(name));
        QVERIFY(button && button->isIconAboveLabel());
        QCOMPARE(ui::elideInterfaceText(button->text(), button->font(),
                                        button->width() - 2 * ui::px(16)),
                 button->text());
        QVERIFY(ui::metrics::chrome::cellIcon + ui::px(8) + QFontMetrics(button->font()).height()
                        + 2 * ui::px(8)
                <= button->height());
    }
    const auto paper = shaded->palette().color(QPalette::Window);
    const auto selectedSample = shaded->grab().toImage();
    QCOMPARE(selectedSample.pixelColor(selectedSample.width() / 2,
                                       selectedSample.height() - ui::px(6)),
             paper);

    QVERIFY2(cancel->height() >= QFontMetrics(cancel->font()).height() + 2 * ui::px(20),
             qPrintable(QString("Action height %1, font height %2, font pixels %3, padding %4")
                                .arg(cancel->height())
                                .arg(QFontMetrics(cancel->font()).height())
                                .arg(cancel->font().pixelSize())
                                .arg(ui::px(20))));

    const QRect selection =
            page->annotationHandleRect(true).united(page->annotationHandleRect(false));
    auto *card = fixture.widget("annotationStyles")->parentWidget();
    const auto cardBounds = QRect(page->mapFromGlobal(card->mapToGlobal(QPoint())), card->size());
    QVERIFY(cardBounds.bottom() <= selection.top() || cardBounds.top() >= selection.bottom());
    QVERIFY(fixture.stored("highlights.json", "highlights").isEmpty());
    QVERIFY(fixture.press("annotationStyle_underline"));
    // The check sits right of the centered sample, centered on it.
    const QRect check(shaded->width() / 2 + ui::px(38) + ui::px(10),
                      shaded->height() / 2 - ui::px(10), ui::px(20), ui::px(20));
    QVERIFY(selectedSample.copy(check) != shaded->grab().toImage().copy(check));
    const auto selectedUnderline = underline->grab().toImage();
    QCOMPARE(selectedUnderline.pixelColor(selectedUnderline.width() / 2,
                                          selectedUnderline.height() - ui::px(6)),
             paper);
    QVERIFY(fixture.visible("annotationPopover"));
    QVERIFY(fixture.stored("highlights.json", "highlights").isEmpty());
    // A tap on the selection dismisses the open card instead of rebuilding it.
    QVERIFY(fixture.click(page, fourth));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.click(page, fourth));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("annotationStyle_underline"))
                    ->isChecked());
    for (const auto *name :
         { "annotationPalette", "annotationStyles", "annotationSave", "annotationCancel" }) {
        auto *item = fixture.widget(name);
        if (!item)
            continue; // Grayscale omits the color palette.
        QVERIFY(item->isVisible());
        QVERIFY(item->visibleRegion().contains(item->rect()));
        QVERIFY(card->rect().contains(QRect(item->mapTo(card, QPoint()), item->size())));
    }
    QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.click(page, fourth));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    const auto saved = fixture.stored("highlights.json", "highlights").first().toObject();
    QCOMPARE(saved.value("style").toString(), QString("underline"));
    QVERIFY(saved.value("text").toString().split(' ').size() >= 4);
    QVERIFY(page->annotationHandleRect(true).isEmpty()
            && page->annotationHandleRect(false).isEmpty());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    // Outside annotation mode, saved passages use ordinary word lookup.
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.selectWord(page, second));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(!fixture.visible("annotationEdit"));
    QVERIFY(!fixture.visible("annotationSave"));
    QVERIFY(fixture.dismissDictionary());
    QVERIFY(page->annotationHandleRect(true).isEmpty()
            && page->annotationHandleRect(false).isEmpty());
    QTRY_VERIFY(!fixture.visible("annotationPopover"));

    const auto previousPage = fixture.state().value("page").toInt();
    QVERIFY(fixture.drag(page, first, first - QPoint(qMax(120, page->width() / 4), 0)));
    QTRY_VERIFY(fixture.state().value("page").toInt() != previousPage);
    QVERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").first().toObject(), saved);
    QVERIFY(fixture.turnPage(-1));
    QTRY_VERIFY(fixture.state().value("page").toInt() == previousPage
                && !fixture.state().value("busy").toBool());
    test::skipPageTurnWindow();
    QVERIFY(fixture.drag(page, QPoint(page->width() - 10, page->height() / 2),
                         QPoint(page->width() / 2, page->height() / 2)));
    QTRY_VERIFY(fixture.state().value("page").toInt() != previousPage);
    QVERIFY(!fixture.visible("annotationPopover"));
}
