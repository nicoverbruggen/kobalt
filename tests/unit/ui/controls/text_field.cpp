#include "ui/controls/text_field.h"
#include "ui/controls/text_box.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/private_text.h"
#include "assets/assets.h"
#include "check.h"
#include "reader_inputs.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QProxyStyle>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>
#include <cstdio>

using namespace kobalt;

namespace {
struct Sample
{
    const char *name, *text;
};

// One sample for each script that Kobalt has a font for, and mixed text.
const Sample samples[] = {
    { "Latin", "Café Dvořák Ưu ẹ̀" },
    { "Greek", "Ελληνικά" },
    { "Cyrillic", "Русский" },
    { "Japanese", "吾輩は猫である。名前" },
    { "Simplified Chinese", "红楼梦第一回" },
    { "Traditional Chinese", "紅樓夢第一回" },
    { "Korean", "한국어 글자" },
    { "Arabic", "مرحبا بالعالم" },
    { "Hebrew", "שָׁלוֹם עולם" },
    { "Thai", "ภาษาไทยที่นี่" },
    { "Mixed", "Kobo 読書 مرحبا 한글 3" },
};

QImage canvas(const QSize &size)
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(Qt::white);
    return image;
}

QRect ink(const QImage &image)
{
    QRect bounds;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qGray(image.pixel(x, y)) < 250)
                bounds |= QRect(x, y, 1, 1);
    return bounds;
}

void plain(QWidget *editor)
{
    auto palette = editor->palette();
    palette.setColor(QPalette::Base, Qt::white);
    palette.setColor(QPalette::Text, Qt::black);
    palette.setColor(QPalette::Highlight, Qt::black);
    palette.setColor(QPalette::HighlightedText, Qt::white);
    editor->setPalette(palette);
    editor->setFont(ui::interfaceFont(36));
}

QImage drawn(QWidget *editor)
{
    auto image = canvas(editor->size());
    editor->render(&image, {}, {}, QWidget::DrawChildren);
    return image;
}

QImage label(const QString &text, const QFont &font)
{
    const auto line = ui::renderPrivateText(text, font);
    require(!line.missingGlyphs, "A bundled font lacks a letter of the sample");
    auto image = canvas({ line.advance + 100, 120 });
    QPainter painter(&image);
    painter.drawImage(QPoint(50, 20 + line.lineAscent) + line.origin,
                      ui::tintedPrivateText(line.image, Qt::black));
    return image;
}

void press(QWidget *widget, const QPoint &position, Qt::KeyboardModifiers modifiers = {})
{
    QTest::mouseClick(widget, Qt::LeftButton, modifiers, position);
}

// Moves the pressed finger or button.
void drag(QWidget *widget, const QPoint &position)
{
    QMouseEvent move(QEvent::MouseMove, position, widget->mapToGlobal(position), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &move);
}

void compose(QWidget *editor, const QString &text, int cursor, const QString &commit = {})
{
    QList<QInputMethodEvent::Attribute> attributes;
    attributes.append({ QInputMethodEvent::Cursor, cursor, 1, QVariant() });
    QInputMethodEvent event(text, attributes);
    if (!commit.isNull())
        event.setCommitString(commit);
    QApplication::sendEvent(editor, &event);
}

class PaintLog : public QObject
{
public:
    QRegion region;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint)
            region += static_cast<QPaintEvent *>(event)->region();
        return false;
    }
};

// Checks that a field draws every script with the same letters as a label.
void checkScripts()
{
    ui::TextField field;
    field.setFrame(false);
    plain(&field);
    field.resize(900, 120);
    for (const auto &sample : samples) {
        const auto text = QString::fromUtf8(sample.text);
        field.setText(text);
        const auto actual = drawn(&field), expected = label(text, field.font());
        const auto box = ink(actual), wanted = ink(expected);
        if (wanted.isEmpty() || actual.copy(box) != expected.copy(wanted)) {
            std::fprintf(stderr, "%s: field ink %dx%d, label ink %dx%d\n", sample.name, box.width(),
                         box.height(), wanted.width(), wanted.height());
            require(false, "A field does not draw its text as a label does");
        }
    }
    // Missing letters all draw the same box, so two words of the same length
    // look equal without the font.
    field.setText(QString::fromUtf8("日本"));
    const auto first = drawn(&field);
    field.setText(QString::fromUtf8("中国"));
    require(first != drawn(&field), "Two Chinese words look the same");
}

// Checks that every cursor position stands at a letter's edge, and that a tap
// beside it finds it again.
void checkPositions()
{
    ui::TextField field;
    plain(&field);
    const auto tab = ui::privateTextCells("a\t", field.font());
    require(tab.size() == 2 && tab.last().left == tab.first().right
                    && tab.last().right == ui::measurePrivateText("        ", field.font()),
            "The cursor after a tab misses the tab stop");
    field.resize(900, 120);
    for (const auto &sample : samples) {
        const auto text = QString::fromUtf8(sample.text);
        field.setText(text);
        const auto cells = ui::privateTextCells(text, field.font());
        int covered = 0;
        for (const auto &cell : cells) {
            require(cell.start == covered && cell.end > cell.start && cell.right >= cell.left,
                    "The letters of a line leave a gap or overlap");
            covered = cell.end;
            if (cell.right - cell.left < 4)
                continue;
            // A quarter into the letter from its first edge is its start.
            const int left = field.cursorRectAt(0).x()
                    - qRound(cells.first().rightToLeft ? cells.first().right : cells.first().left);
            const qreal quarter = (cell.right - cell.left) / 4;
            const qreal start = cell.rightToLeft ? cell.right - quarter : cell.left + quarter;
            const qreal end = cell.rightToLeft ? cell.left + quarter : cell.right - quarter;
            require(field.offsetAt({ left + qRound(start), 60 }) == cell.start
                            && field.offsetAt({ left + qRound(end), 60 }) == cell.end,
                    "A tap finds another letter than the one drawn there");
        }
        require(covered == text.size(), "The letters of a line miss a part of the text");
    }
    field.setText(QString::fromUtf8("שלום"));
    require(field.cursorRectAt(0).x() > field.cursorRectAt(4).x(),
            "The cursor in Hebrew text does not move to the left");
    require(field.cursorRectAt(0).right() < field.width()
                    && field.cursorRectAt(0).x() > field.width() / 2,
            "Hebrew text does not start at the right edge");
    // A mark belongs to its letter: Qt's cursor steps over both at once.
    field.setText(QString::fromUtf8("e\u0301a"));
    require(field.offsetAt({ field.cursorRectAt(2).x(), 60 }) == 2
                    && ui::privateTextCells(field.text(), field.font()).size() == 2,
            "The cursor can stand between a letter and its mark");
}

// Checks tapping, extending, dragging, and selecting a word or everything.
void checkTaps()
{
    ui::TextField field;
    plain(&field);
    field.resize(900, 120);
    field.show();
    const auto text = QString::fromUtf8("one 吾輩は two");
    field.setText(text);
    const auto at = [&](int offset) { return QPoint(field.cursorRectAt(offset).x() + 1, 60); };
    press(&field, at(5));
    require(field.cursorPosition() == 5 && !field.hasSelectedText(),
            "A tap does not move the cursor to the letter under it");
    press(&field, at(1), Qt::ShiftModifier);
    require(field.selectedText() == text.mid(1, 4) && field.cursorPosition() == 1,
            "A tap with Shift does not extend the selection");
    press(&field, at(6), Qt::ShiftModifier);
    require(field.selectedText() == text.mid(5, 1) && field.cursorPosition() == 6,
            "Extending the selection past its start moves the wrong end");
    field.deselect();
    QTest::mousePress(&field, Qt::LeftButton, {}, at(2));
    drag(&field, at(6));
    QTest::mouseRelease(&field, Qt::LeftButton, {}, at(6));
    require(field.selectedText() == text.mid(2, 4), "Dragging does not select the text under it");
    QTest::mouseDClick(&field, Qt::LeftButton, {}, at(9));
    drag(&field, at(7));
    require(field.selectedText() == "two", "A double tap does not select the word");
    press(&field, at(9));
    require(field.selectedText() == text, "A third tap does not select everything");
    QTest::keyClicks(&field, "x");
    require(field.text() == "x", "Typing does not replace the selection");
    // The same word at the start of the text has no word before it.
    field.setText("one two");
    QTest::mouseDClick(&field, Qt::LeftButton, {}, at(0));
    require(field.selectedText() == "one", "A double tap on the first letter misses its word");
}

// Checks that a long line scrolls with the cursor and draws both of its ends.
void checkLongText()
{
    ui::TextField field;
    plain(&field);
    field.resize(400, 80);
    field.show();
    field.activateWindow();
    field.setFocus();
    const auto word = QString::fromUtf8("吾輩は猫である ");
    const auto text = word.repeated(256);
    require(text.size() == 2048, "The long sample has another length");
    field.setText(text);
    const auto shows = [&] {
        const auto cursor = field.cursorRectAt(field.cursorPosition());
        return field.contentsRect().contains(cursor);
    };
    require(field.cursorPosition() == text.size() && shows(),
            "The end of a long line does not show while typing");
    require(!ink(drawn(&field)).isEmpty(), "The end of a long line is blank");
    field.home(false);
    require(shows() && field.offsetAt({ 0, 40 }) == 0, "Home does not scroll to the start");
    field.setCursorPosition(1024);
    require(shows(), "Moving the cursor to the middle does not scroll to it");
    const auto edge = field.cursorRectAt(1024).x();
    field.cursorBackward(false);
    field.cursorForward(false);
    require(field.cursorRectAt(1024).x() == edge,
            "Moving the cursor inside the visible part scrolls the line");
    field.end(false);
    field.setText("short");
    require(field.cursorRectAt(0).x() < 20, "A short text keeps the scroll of the long one");
}

// Checks that a password shows only bullets, also while an input method
// composes a part of it.
void checkPasswords()
{
    class DelayedMask : public QProxyStyle
    {
        int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                      QStyleHintReturn *data) const override
        {
            return hint == SH_LineEdit_PasswordMaskDelay
                    ? 1000
                    : QProxyStyle::styleHint(hint, option, widget, data);
        }
    } style;

    ui::TextField field;
    field.setStyle(&style);
    plain(&field);
    field.resize(400, 80);
    field.setEchoMode(QLineEdit::Password);
    field.setText("secre");
    field.show();
    field.setFocus();
    field.insert("t");
    require(field.shownText() == QString(6, QChar(0x2022)), "A password does not show as bullets");
    const auto hidden = drawn(&field);
    field.setText("others");
    require(hidden == drawn(&field), "A masked password shows which letters it has");
    compose(&field, "ab", 2);
    require(field.shownText() == QString(8, QChar(0x2022)), "Composed password text is readable");
    compose(&field, {}, 0, "ab");
    require(field.text() == "othersab" && field.shownText() == QString(8, QChar(0x2022)),
            "A composed password is lost");
    compose(&field, "cd", 2);
    field.finishComposition();
    field.finishComposition();
    require(field.text() == "othersabcd" && field.shownText() == QString(10, QChar(0x2022)),
            "Finishing a password must preserve its value and mask it");
    field.setEchoMode(QLineEdit::Normal);
    require(field.shownText() == "othersabcd", "A revealed password stays masked");
}

// Checks composed text, and the positions that input methods ask for.
void checkInputMethod()
{
    ui::TextField field;
    plain(&field);
    field.resize(900, 120);
    field.show();
    field.setFocus();
    field.setText("ab");
    field.setCursorPosition(1);
    const auto before = drawn(&field);
    compose(&field, QString::fromUtf8("にほん"), 2);
    require(field.shownText() == QString::fromUtf8("aにほんb") && field.text() == "ab",
            "Composed text does not show at the cursor");
    require(before != drawn(&field), "Composed text is not drawn");
    require(field.inputMethodQuery(Qt::ImCursorRectangle).toRect() == field.cursorRectAt(3),
            "The input method gets the wrong cursor place while composing");
    compose(&field, {}, 0, QString::fromUtf8("日本"));
    require(field.text() == QString::fromUtf8("a日本b") && field.shownText() == field.text()
                    && field.cursorPosition() == 3,
            "Committed text is wrong");
    compose(&field, "x", 1);
    field.setText("new");
    require(field.shownText() == "new", "Replacing the text keeps old composed text");
    // Android asks through the meta object, with a point in the field.
    field.setText(QString::fromUtf8("吾輩は猫"));
    QVariant offset;
    require(QMetaObject::invokeMethod(
                    &field, "inputMethodQuery", Qt::DirectConnection,
                    Q_RETURN_ARG(QVariant, offset),
                    Q_ARG(Qt::InputMethodQuery, Qt::ImCursorPosition),
                    Q_ARG(QVariant, QVariant(QPointF(field.cursorRectAt(2).x() + 1, 60)))),
            "An input method cannot ask about a point");
    require(offset.toInt() == 2, "An input method finds another letter than a tap");
    field.setText("ab");
    field.setMaxLength(4);
    field.setCursorPosition(1);
    compose(&field, "xyz", 3);
    require(field.shownText() == "axyzb", "The pending text must appear between the letters");
    field.finishComposition();
    require(field.text() == "axyb",
            "A pending insertion must respect the limit and keep the suffix");
}

// Checks the placeholder and that the cursor shows only with the focus.
void checkEmptyField()
{
    ui::TextField field;
    plain(&field);
    field.resize(600, 80);
    QFocusEvent in(QEvent::FocusIn), out(QEvent::FocusOut);
    QApplication::sendEvent(&field, &out);
    const auto empty = drawn(&field);
    field.setPlaceholderText(QString::fromUtf8("本を検索"));
    const auto hint = drawn(&field);
    require(empty != hint, "The placeholder is not drawn");
    field.setText("a");
    field.clear();
    require(drawn(&field) == hint, "Clearing the field does not bring the placeholder back");
    field.setAlignment(Qt::AlignCenter);
    require(drawn(&field) != empty, "A centered field draws no placeholder");
    QApplication::sendEvent(&field, &in);
    const auto focused = drawn(&field);
    field.setPlaceholderText({});
    require(drawn(&field) == focused, "The cursor stands on a centered placeholder");
    field.setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    require(drawn(&field) != empty, "A field with the focus has no cursor");
    QApplication::sendEvent(&field, &out);
    require(drawn(&field) == empty, "A field without the focus keeps its cursor");
}

// Checks the notes box: wrapping, moving by row, taps, and repainting only
// around the row that changes.
void checkNotes()
{
    ui::TextBox box;
    box.setFrameShape(QFrame::NoFrame);
    box.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    plain(&box);
    box.resize(400, 400);
    box.show();
    box.setFocus();
    QApplication::processEvents();
    box.setPlainText(
            QString::fromUtf8("吾輩は猫である。名前はまだ無い。どこで生れたか\n한국어 two"));
    const auto value = box.toPlainText();
    const int second = value.indexOf('\n') + 1, height = box.cursorRectAt(0).height();
    require(box.cursorRectAt(second - 1).y() > box.cursorRectAt(0).y()
                    && box.cursorRectAt(second).y() == box.cursorRectAt(second - 1).y() + height,
            "A long Japanese paragraph does not wrap");
    for (int offset = 0; offset < value.size(); ++offset) {
        const auto cursor = box.cursorRectAt(offset);
        require(box.viewport()->rect().contains(cursor), "A letter stands outside the notes box");
        require(box.offsetAt(cursor.center() + QPoint(1, 0)) == offset,
                "A tap in the notes box finds another letter");
    }
    press(box.viewport(), box.cursorRectAt(second + 1).center() + QPoint(1, 0));
    require(box.textCursor().position() == second + 1, "A tap in the second row misses it");
    QTest::keyClick(&box, Qt::Key_Up);
    const int above = box.textCursor().position();
    require(box.cursorRectAt(above).y() == box.cursorRectAt(second).y() - height,
            "Up does not move one drawn row");
    QTest::keyClick(&box, Qt::Key_Down);
    require(box.textCursor().position() == second + 1, "Down does not return to the same place");
    QTest::keyClick(&box, Qt::Key_Home);
    require(box.textCursor().position() == second, "Home does not move to the start of the row");
    QTest::keyClick(&box, Qt::Key_Up);
    QTest::keyClick(&box, Qt::Key_Down);
    require(box.textCursor().position() == second, "Down restores the column from before Home");
    QTest::keyClick(&box, Qt::Key_End);
    require(box.textCursor().atEnd(), "End does not move to the end of the row");

    // The caret stays on the first row, but a selection includes its last letter.
    const QKeySequence selectEnd(QKeySequence::SelectEndOfLine);
    box.moveCursor(QTextCursor::Start);
    int firstEnd = 1;
    while (firstEnd < second && box.cursorRectAt(firstEnd).y() == box.cursorRectAt(0).y())
        ++firstEnd;
    QTest::keySequence(&box, QKeySequence(QKeySequence::MoveToEndOfLine));
    require(box.textCursor().position() == firstEnd - 1, "End left the wrapped row");
    box.moveCursor(QTextCursor::Start);
    QTest::keySequence(&box, selectEnd);
    require(box.textCursor().selectedText() == value.left(firstEnd),
            "Selecting a wrapped Japanese row missed its last letter");

    // One right-to-left letter with combining marks fills the row.
    const auto letterWithMarks = QString::fromUtf8("שָׁ");
    box.resize(ui::measurePrivateText(letterWithMarks, box.font()) + ui::editorCursorWidth(&box),
               400);
    box.setPlainText(letterWithMarks.repeated(2));
    box.moveCursor(QTextCursor::Start);
    QTest::keySequence(&box, selectEnd);
    require(box.textCursor().selectedText() == letterWithMarks,
            "Selecting a one-letter row missed part of the letter");

    // A space that hangs past the edge stays outside the selection.
    box.resize(ui::measurePrivateText("one", box.font()) + ui::editorCursorWidth(&box), 400);
    box.setPlainText("one two");
    box.moveCursor(QTextCursor::Start);
    QTest::keySequence(&box, selectEnd);
    require(box.textCursor().selectedText() == "one", "Selecting a row took the hanging space");
    box.resize(400, 400);
    box.setPlainText("one\ntwo\nthree\nfour\nfive");
    box.moveCursor(QTextCursor::Start);
    QApplication::processEvents();
    PaintLog log;
    box.viewport()->installEventFilter(&log);
    QTest::keyClicks(&box, "x");
    QApplication::processEvents();
    require(log.region.contains(QPoint(2, height / 2))
                    && !log.region.contains(QPoint(2, 7 * height / 2)),
            "Typing in the first row does not repaint only the rows around it");
    box.viewport()->removeEventFilter(&log);

    const auto letter = box.cursorRectAt(box.toPlainText().indexOf("two")).center();
    QTest::mouseDClick(box.viewport(), Qt::LeftButton, {}, letter);
    drag(box.viewport(), letter - QPoint(8, 0));
    require(box.textCursor().selectedText() == "two",
            "Moving the finger after a double tap changes the selected word");
    press(box.viewport(), letter);
    require(box.textCursor().selectedText() == "two",
            "A third tap in the notes box does not select just its paragraph");

    box.setPlainText(QString("line\n").repeated(40));
    box.moveCursor(QTextCursor::End);
    require(box.viewport()->rect().contains(box.cursorRectAt(box.toPlainText().size())),
            "The notes box does not scroll to the cursor");
    // Four whole rows, as in the note editor.
    box.resize(400, 4 * height);
    box.moveCursor(QTextCursor::End);
    QApplication::processEvents();
    QWheelEvent wheel({ 10, 10 }, box.viewport()->mapToGlobal(QPointF(10, 10)), {}, { 0, 12000 },
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(box.viewport(), &wheel);
    QApplication::processEvents();
    require(box.cursorRectAt(0).y() == 0, "The wheel does not scroll the notes box");
    log.region = {};
    box.viewport()->installEventFilter(&log);
    QTest::keyClick(&box, Qt::Key_Left);
    QApplication::processEvents();
    require(log.region.contains(QPoint(2, 2)),
            "Moving the cursor after the wheel leaves old rows on the screen");
    box.viewport()->removeEventFilter(&log);
    box.moveCursor(QTextCursor::Start);
    require(box.cursorRectAt(0).y() == 0, "The notes box does not scroll back to its start");
    QTest::mousePress(box.viewport(), Qt::LeftButton, {}, QPoint(2, height / 2));
    const QPoint below(2, box.viewport()->height() + 1);
    drag(box.viewport(), below);
    const int first = box.textCursor().position();
    require(QTest::qWaitFor([&] { return box.textCursor().position() > first; }),
            "Selection stops when the pointer rests below the notes box");
    QTest::mouseRelease(box.viewport(), Qt::LeftButton, {}, below);
    // The keyboard can leave the box lower than one row while a panel is laid out.
    box.resize(400, height / 2);
    box.moveCursor(QTextCursor::End);
    require(box.cursorRectAt(box.toPlainText().size()).y() == 0,
            "A box lower than one row does not show the cursor's row");
    box.resize(400, 400);
    box.setPlainText("ab");
    box.moveCursor(QTextCursor::End);
    compose(&box, QString::fromUtf8("にほ"), 2);
    require(box.shownText() == QString::fromUtf8("abにほ") && box.toPlainText() == "ab",
            "Composed text does not show in the notes box");
    compose(&box, {}, 0, QString::fromUtf8("日本"));
    require(box.toPlainText() == QString::fromUtf8("ab日本")
                    && box.shownText() == box.toPlainText(),
            "The notes box commits the wrong text");
}

// Checks that a font that fails to load once leaves no boxes, wrong cursor
// places or wrong line breaks behind after it loads.
void checkFontLoadedLate()
{
    const auto text = QString::fromUtf8("吾輩は猫である。名前はまだ無い。どこで生れたか");
    ui::TextField field;
    plain(&field);
    field.resize(1200, 120);
    ui::TextBox box;
    box.setFrameShape(QFrame::NoFrame);
    plain(&box);
    box.resize(400, 400);
    // A hidden box has not placed its viewport yet.
    box.show();
    QApplication::processEvents();
    field.setText(text);
    box.setPlainText(text);
    const int end = text.size();
    const auto fieldImage = drawn(&field), boxImage = drawn(box.viewport());
    const auto fieldCursor = field.cursorRectAt(end), boxCursor = box.cursorRectAt(end);

    // Fonts load from a copy, whose CJK file is away at first.
    QTemporaryDir copy;
    const auto &assets = test::readerAssets();
    const QString cjk = copy.path() + "/fonts/NotoSerifCJK-Regular.ttc";
    require(copy.isValid() && QDir(copy.path()).mkdir("fonts")
                    && QFile::copy(assets.root() + "/manifest.json",
                                   copy.path() + "/manifest.json"),
            "Cannot copy the manifest");
    for (const auto &path : ui::privateInterfaceFontFiles())
        require(QFile::copy(path, copy.path() + "/fonts/" + QFileInfo(path).fileName()),
                "Cannot copy a font");
    const AssetBundle copied(copy.path(), QStringLiteral(KOBALT_VERSION));
    require(ui::initializePrivateInterfaceText(copied, true) && QFile::rename(cjk, cjk + ".away"),
            "Cannot use the copied fonts");
    require(drawn(&field) != fieldImage && drawn(box.viewport()) != boxImage
                    && field.cursorRectAt(end) != fieldCursor,
            "The CJK font still draws while its file is away");

    require(QFile::rename(cjk + ".away", cjk), "Cannot put the CJK font back");
    // Any new text loads the font, here a label.
    require(!ui::renderPrivateText(QString::fromUtf8("別"), field.font()).missingGlyphs,
            "The CJK font does not load after it failed once");
    require(field.cursorRectAt(end) == fieldCursor && drawn(&field) == fieldImage,
            "A field keeps the places it measured without the font");
    require(box.cursorRectAt(end) == boxCursor && drawn(box.viewport()) == boxImage,
            "The notes box keeps the lines it wrapped without the font");
    require(ui::initializeInterfaceFonts(assets), "Cannot restore the interface fonts");
}
} // namespace

// Checks the text fields: every script, taps, scrolling, passwords, composed text and notes.
int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    auto &assets = test::readerAssets();
    require(assets.available() && ui::initializeInterfaceFonts(assets),
            "Cannot load the interface fonts");
    checkScripts();
    checkPositions();
    checkTaps();
    checkLongText();
    checkPasswords();
    checkInputMethod();
    checkEmptyField();
    checkNotes();
    checkFontLoadedLate();
    std::puts("PASS: text fields");
}
