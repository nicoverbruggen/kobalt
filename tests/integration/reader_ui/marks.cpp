#include "reader_ui.h"
#include "app/reader/annotations/bookmark_list.h"
#include "app/reader/annotations/note_editor.h"
#include "support/strings.h"
#include "ui/controls/highlights/highlight_swatch.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QDateTime>
#include <QDir>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QTest>
#include <QTextEdit>
#include <QLineEdit>
#include "reading/crosspoint.h"

using namespace kobalt;

// Checks that the colour swatch labels keep their descenders inside the swatch.
void ReaderUiTests::annotationSwatchLabelsFit_data()
{
    variants();
}

void ReaderUiTests::annotationSwatchLabelsFit()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    host.setPalette(ui::readerPalette(host.palette(), dark));
    // The phone's narrow swatches and the wider e-reader swatches.
    for (int width : { ui::px(110), ui::px(160) }) {
        ui::HighlightSwatch swatch("gray", "Gray", &host);
        swatch.resize(width, swatch.height());
        const auto image = swatch.grab().toImage();
        const auto paper = image.pixelColor(ui::px(4), ui::px(4));
        const auto inked = [&](int y) {
            for (int x = 0; x < image.width(); ++x)
                if (qAbs(qGray(image.pixel(x, y)) - paper.lightness()) > 100)
                    return true;
            return false;
        };
        // The label sits in the lower third, below the colour chip. A label
        // cut off by the swatch's edge leaves ink on its last row.
        bool label = false;
        for (int y = image.height() * 2 / 3; y < image.height() - 1; ++y)
            label = label || inked(y);
        QVERIFY2(label, "The swatch label is missing");
        QVERIFY2(!inked(image.height() - 1), "The swatch cuts off its label");
    }
}

void ReaderUiTests::noteEditorPassageLines()
{
    ui::setDensity(300);
    QWidget host;
    host.resize(1072, 1448);
    host.show();
    QFont font = ui::interfaceFont();
    font.setPixelSize(ui::metrics::search::excerptText);
    const auto lineCount = [&](const QString &text) {
        // The previous editor's card is deleted later; let it go first.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        NoteEditor editor(&host, {}, QStringLiteral("Add note"),
                          { text, QStringLiteral("Prologue"), QStringLiteral("shaded"),
                            QStringLiteral("yellow"), font },
                          QString());
        QCoreApplication::processEvents();
        auto *quote = host.findChild<QLabel *>("noteQuote");
        auto *box = host.findChild<QWidget *>("noteText");
        if (!quote || !box)
            return -1;
        const int pitch = qMax(int(ui::px(44)), QFontMetrics(quote->font()).lineSpacing());
        // The passage ends before the text box, so nothing below it is cut.
        const int quoteBottom = quote->mapTo(&host, QPoint(0, quote->height())).y();
        if (quoteBottom > box->mapTo(&host, QPoint()).y())
            return -2;
        return quote->height() % pitch ? -3 : quote->height() / pitch;
    };
    QCOMPARE(lineCount(QStringLiteral("had")), 1);
    QString longPassage;
    for (int i = 0; i < 40; ++i)
        longPassage += QStringLiteral("the remarkable optimism of someone who had never ");
    QCOMPARE(lineCount(longPassage), 3);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    NoteEditor editor(&host, {}, "Add note", { "word", "Chapter", "shaded", "yellow", font }, {},
                      crosspoint::policy);
    auto *box = host.findChild<QTextEdit *>("noteText");
    auto *warning = host.findChild<QLabel *>("noteError");
    auto *save = host.findChild<QPushButton *>("noteSave");
    QVERIFY(box && warning && save);
    const QString limit(2048, QChar(0xe9));
    box->setPlainText(limit);
    QVERIFY(!warning->isVisible());
    box->setPlainText(limit + "x");
    QVERIFY(warning->isVisible() && save->isEnabled());
    QCOMPARE(warning->text(), strings::get("crosspoint.size"));
    box->setPlainText(limit);
    QVERIFY(!warning->isVisible());
}

void ReaderUiTests::marksSortingAndAnnotationRows_data()
{
    variants();
}

void ReaderUiTests::marksSortingAndAnnotationRows()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget owner;
    kobalt::ui::WidgetTheme::setDark(&owner, dark);
    auto colors = owner.palette();
    colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    colors.setColor(QPalette::ButtonText, dark ? Qt::white : Qt::black);
    owner.setPalette(colors);
    ui::styleRoot(&owner);
    owner.resize(ui::px(1072), ui::px(1448));
    BookmarkList list(&owner);
    list.setExcerptFont(QStringLiteral("Libron"));
    list.setGeometry(owner.rect());
    const auto early = QDateTime::fromString("2026-10-20T09:12:00Z", Qt::ISODate);
    const auto late = early.addDays(1);
    BookmarkRow a{ "first", "Chapter One",
                   QStringLiteral(
                           "A lengthy quotation with enough words to wrap across several lines. ")
                           .repeated(5),
                   late, 2 };
    a.sourceOrder = 0;
    a.style = "dotted";
    a.color = "blue";
    const auto sampleFont = ui::interfaceFont(ui::px(32));
    QImage wrapped(300, 8 * ui::px(44), QImage::Format_RGB32);
    wrapped.fill(Qt::white);
    {
        QPainter painter(&wrapped);
        painter.setFont(sampleFont);
        painter.setPen(Qt::black);
        QVector<QRect> lines;
        ui::drawWrappedInterfaceText(painter, wrapped.rect(), a.excerpt,
                                     Qt::AlignLeft | Qt::AlignTop, 2, ui::px(44), &lines);
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines[1].top() - lines[0].top(), int(ui::px(44)));
    }
    for (int y = 2 * ui::px(44) + 2; y < wrapped.height(); ++y)
        for (int x = 0; x < wrapped.width(); ++x)
            QCOMPARE(wrapped.pixelColor(x, y), QColor(Qt::white));
    BookmarkRow b{ "second", "Chapter One", "Second passage", early, 2 };
    b.sourceOrder = 1;
    b.style = "underline";
    b.color = "green";
    BookmarkRow c{ "third", "Chapter Two", "Later in the book", late.addSecs(60), 8 };
    // The strip names the sort order, as the Library's strip does.
    auto *sortCaption = list.findChild<QPushButton *>("marksSort");
    QVERIFY(sortCaption);
    list.showAnnotations({ a, b });
    QCOMPARE(sortCaption->text(), strings::get("marks.sort_position"));
    list.setSortOrder("newest");
    QCOMPARE(sortCaption->text(), strings::get("marks.sort_newest"));
    list.setSortOrder("position");
    QString selected, changed;
    list.selected = [&](const BookmarkRow &row) { selected = row.position; };
    list.sortRequested = [&](const QString &value) { changed = value; };
    owner.show();
    list.showAnnotations({ c, b, a });
    QCoreApplication::processEvents();
    const auto row = [&]() {
        return static_cast<ui::ListRow *>(list.findChild<QWidget *>("annotation0"));
    };
    QVERIFY(row());
    row()->click();
    QCOMPARE(selected, QString("first"));
    const auto checkNames = [&](const QString &prefix, const QString &actionPrefix,
                                const QString &title, const QString &actionLabel) {
        QStringList names;
        for (int i = 0; i < 2; ++i) {
            auto *entry = list.findChild<QWidget *>(prefix + QString::number(i));
            auto *action = list.findChild<QWidget *>(actionPrefix + QString::number(i));
            QVERIFY(entry && action);
            const auto name = entry->accessibleName();
            QVERIFY2(name.contains("Page 3"), qPrintable(name));
            QVERIFY(name.contains(i ? b.chapter : title));
            QVERIFY(name.contains(i ? b.excerpt : QStringLiteral("A lengthy quotation")));
            QVERIFY(!name.contains(a.excerpt));
            QVERIFY(action->accessibleName().contains(actionLabel));
            QVERIFY(action->accessibleName().contains(name));
            names.append(name);
        }
        QVERIFY(names[0] != names[1]);
    };
    checkNames("annotation", "annotationRemove", a.chapter, strings::get("annotations.remove"));
    QCOMPARE(row()->detailLabel()->text(), a.excerpt);
    QVERIFY(row()->titleLabel()->font().pixelSize() < row()->detailLabel()->font().pixelSize());
    // A small gap separates the chapter from the excerpt.
    QVERIFY(row()->detailLabel()->y() - row()->titleLabel()->geometry().bottom() >= ui::px(6));
    QVERIFY(row()->detailLabel()->wordWrap());
    QVERIFY(row()->detailLabel()->height()
            > 2 * QFontMetrics(row()->detailLabel()->font()).height());
    QVERIFY(!row()->captionLabel()->text().contains("Dotted underline"));
    QVERIFY(row()->captionLabel()->text().contains(
            QLocale().toString(late.toLocalTime(), "HH:mm")));
    const int annotationHeight = row()->height();
    const auto annotationImage = row()->grab().toImage();
    auto pinned = a;
    pinned.pinName = "Reference";
    pinned.pinIcon = "map";
    list.showBookmarks({ pinned, b });
    checkNames("bookmark", "bookmarkMore", pinned.pinName, strings::get("bookmarks.actions"));
    list.canSyncPinName = [](const QString &name) { return crosspoint::policy.acceptsName(name); };
    auto *more = list.findChild<QPushButton *>("bookmarkMore0");
    QVERIFY(more);
    more->click();
    auto *modify = owner.findChild<QPushButton *>("bookmarkPin");
    QVERIFY(modify);
    modify->click();
    auto *input = owner.findChild<QLineEdit *>("pinName");
    auto *warning = owner.findChild<QLabel *>("pinSyncWarning");
    auto *cancel = owner.findChild<QPushButton *>("pinCancel");
    QVERIFY(input && warning && cancel);
    input->setText(QString(65, QChar(0xe9)));
    QVERIFY(warning->isVisible());
    input->setText(QString(64, QChar(0xe9)));
    QVERIFY(!warning->isVisible());
    cancel->click();
    list.showAnnotations({ c, b, a });
    QCoreApplication::processEvents();
    QCOMPARE(row()->grab().toImage(), annotationImage);
    // Sort is the strip's caption below the tabs, at its left edge, as in
    // the Library. Its name is drawn in ink.
    auto *sortControl = list.findChild<QPushButton *>("marksSort");
    auto *tab = list.findChild<QPushButton *>("annotationsTab");
    QCOMPARE(sortControl->x(), 0);
    QVERIFY(sortControl->y() > tab->geometry().bottom());
    QVERIFY(sortControl->width() > list.width() / 2);
    const auto sortImage = sortControl->grab().toImage();
    const auto ink = colors.color(QPalette::WindowText);
    int captionPixels = 0;
    for (int y = 0; y < sortImage.height(); ++y)
        for (int x = 0; x < sortImage.width() / 2; ++x)
            captionPixels += sortImage.pixelColor(x, y) == ink;
    QVERIFY(captionPixels > 10);
    QVector<QImage> appearances;
    for (const auto *style : { "shaded", "underline", "dotted" }) {
        auto item = a;
        item.style = style;
        list.showAnnotations({ item });
        QCoreApplication::processEvents();
        appearances.append(row()->detailLabel()->grab().toImage());
    }
    QVERIFY(appearances[0] != appearances[1]);
    QVERIFY(appearances[1] != appearances[2]);
    QVERIFY(appearances[0] != appearances[2]);
    list.showAnnotations({ c, b, a });
    auto *shortRow = list.findChild<QWidget *>("annotation1");
    QVERIFY(shortRow && shortRow->height() < annotationHeight);
    const auto shortSample = static_cast<ui::ListRow *>(shortRow)->detailLabel()->grab().toImage();
    bool hasGreenUnderline = false;
    for (int y = 0; y < shortSample.height() && !hasGreenUnderline; ++y)
        for (int x = 0; x < shortSample.width(); ++x)
            hasGreenUnderline =
                    hasGreenUnderline || shortSample.pixelColor(x, y) == QColor("#b8d2aa");
    QVERIFY(hasGreenUnderline);
    const auto captureRoot = qEnvironmentVariable("KOBALT_CAPTURE_MARKS");
    if (!captureRoot.isEmpty()) {
        QVERIFY(QDir().mkpath(captureRoot));
        QVERIFY(owner.grab().save(
                captureRoot
                + QString("/annotations-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi)));
    }
    list.findChild<QPushButton *>("marksSort")->click();
    QCoreApplication::processEvents();
    if (!captureRoot.isEmpty())
        QVERIFY(owner.grab().save(
                captureRoot + QString("/sort-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi)));
    QCOMPARE(list.findChild<QWidget *>("modalCard")->palette().color(QPalette::Window),
             colors.color(QPalette::Window));
    auto *newestOption = list.findChild<QAbstractButton *>("marksSort_newest");
    QCOMPARE(newestOption->palette().color(QPalette::Window), colors.color(QPalette::Window));
    QCOMPARE(newestOption->palette().color(QPalette::WindowText),
             colors.color(QPalette::WindowText));
    QVERIFY(!newestOption->accessibleDescription().isEmpty());
    list.findChild<QAbstractButton *>("marksSort_newest")->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(changed, QString("newest"));
    row()->click();
    QCOMPARE(selected, QString("third"));
    list.findChild<QPushButton *>("marksSort")->click();
    QCoreApplication::processEvents();
    list.findChild<QAbstractButton *>("marksSort_oldest")->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    row()->click();
    QCOMPARE(selected, QString("second"));
    list.showAnnotations({ a, c, b });
    QCOMPARE(list.sortOrder(), QString("oldest"));
    row()->click();
    QCOMPARE(selected, QString("second"));
    list.setSortOrder("position");
    list.showBookmarks({ c, b, a });
    auto *bookmark = static_cast<ui::ListRow *>(list.findChild<QWidget *>("bookmark0"));
    QVERIFY(bookmark);
    bookmark->click();
    QCOMPARE(selected, QString("first"));
    QVERIFY(bookmark->detailLabel()->wordWrap());
    // Annotation rows leave 6 pixels below the chapter, bookmarks 4.
    QCOMPARE(bookmark->height(), annotationHeight - (int(ui::px(6)) - int(ui::px(4))));
    QCOMPARE(bookmark->titleLabel()->font().pixelSize(), int(ui::px(24)));
    QVERIFY(bookmark->detailLabel()->y() - bookmark->titleLabel()->geometry().bottom()
            >= ui::px(4));
    if (!captureRoot.isEmpty())
        QVERIFY(owner.grab().save(
                captureRoot
                + QString("/bookmarks-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi)));
    QVERIFY(bookmark->captionLabel()->text().contains(
            QLocale().toString(late.toLocalTime(), "HH:mm")));
    QVector<BookmarkRow> many;
    for (int i = 0; i < 24; ++i) {
        auto item = i % 2 ? a : b;
        item.position = QString::number(i);
        item.page = i;
        many.append(item);
    }
    list.showAnnotations(many);
    QSet<QString> visited;
    for (int turn = 0; turn < 24 && visited.size() < many.size(); ++turn) {
        for (auto *button : list.findChildren<QPushButton *>()) {
            const auto name = button->objectName();
            bool numberedRow = false;
            const int index = name.mid(QStringLiteral("annotation").size()).toInt(&numberedRow);
            if (!button->isVisible() || !name.startsWith("annotation") || !numberedRow || index < 0)
                continue;
            button->click();
            QVERIFY(!visited.contains(selected));
            visited.insert(selected);
        }
        if (visited.size() < many.size())
            list.findChild<QPushButton *>("bookmarkListNext")->click();
    }
    QCOMPARE(visited.size(), many.size());
    // Two named bookmarks share the current page beyond the first list screen.
    auto shared = many;
    shared[22].current = shared[23].current = true;
    shared[22].pinName = "Index";
    shared[23].pinName = "Glossary";
    shared[22].localId = "index-id";
    shared[23].localId = "glossary-id";
    shared[23].pinIcon = "star";
    shared[23].position = shared[22].position;
    shared[23].page = shared[22].page;
    list.showBookmarks(shared);
    list.revealCurrentBookmark();
    auto *target = list.findChild<QPushButton *>("bookmarkMore22");
    QVERIFY(target && target->isVisible());
    // The later item comes first on a shared page because its sourceOrder is 0.
    QVERIFY(target->accessibleName().contains("Glossary"));
    QString requested;
    list.pinRequested = [&](const QString &id, const QString &name, const QString &icon) {
        if (name.isEmpty() && icon.isEmpty())
            requested = id;
        return true;
    };
    target->click();
    auto *unpinTarget = owner.findChild<QPushButton *>("bookmarkUnpin");
    QVERIFY(unpinTarget && unpinTarget->isVisible());
    unpinTarget->click();
    QCOMPARE(requested, QString("glossary-id"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    requested.clear();
    list.removeRequested = [&](const QString &id) { requested = id; };
    target->click();
    auto *removeTarget = owner.findChild<QPushButton *>("bookmarkDelete");
    QVERIFY(removeTarget && removeTarget->isVisible());
    removeTarget->click();
    QCOMPARE(requested, QString("glossary-id"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    // Sorting moves this short middle row without changing its contents
    // or height, because the preceding long row becomes a short row.
    a.page = 0;
    b.page = 1;
    b.localId = "second-id";
    c.page = 2;
    auto d = a;
    d.position = "fourth";
    d.page = 3;
    a.created = early.addSecs(20);
    b.created = early.addSecs(30);
    c.created = early.addSecs(40);
    d.created = early.addSecs(10);
    QString removed;
    list.removeRequested = [&](const QString &id) { removed = id; };
    for (bool annotations : { true, false }) {
        list.setSortOrder("position");
        if (annotations)
            list.showAnnotations({ a, b, c, d });
        else
            list.showBookmarks({ a, b, c, d });
        QCoreApplication::processEvents();
        const QString prefix = annotations ? "annotation" : "bookmark";
        auto *middle = list.findChild<QWidget *>(prefix + "1");
        const QString actionPrefix = prefix + (annotations ? "Remove" : "More");
        auto *removeMiddle = list.findChild<QPushButton *>(actionPrefix + "1");
        QVERIFY(middle && removeMiddle);
        const int middleY = middle->y(), middleHeight = middle->height();
        for (const auto &order :
             { QStringLiteral("newest"), QStringLiteral("oldest"), QStringLiteral("position") }) {
            list.setSortOrder(order);
            QCoreApplication::processEvents();
            for (int index = 0; index < 4; ++index) {
                auto *item = list.findChild<QWidget *>(prefix + QString::number(index));
                auto *remove = list.findChild<QWidget *>(actionPrefix + QString::number(index));
                QVERIFY(item && remove && item->isVisible() && remove->isVisible());
                QCOMPARE(remove->geometry(),
                         QRect(item->geometry().right() + 1 - ui::metrics::chrome::cellWidth,
                               item->y(), ui::metrics::chrome::cellWidth, item->height()));
            }
            if (order == "newest") {
                QVERIFY(middle->y() < middleY);
                QCOMPARE(middle->height(), middleHeight);
                removed.clear();
                removeMiddle->click();
                if (!annotations) {
                    auto *remove = owner.findChild<QPushButton *>("bookmarkDelete");
                    QVERIFY(remove && remove->isVisible());
                    remove->click();
                }
                QCOMPARE(removed, annotations ? QString("second") : QString("second-id"));
            }
        }
    }
    // A list that has already laid out these excerpts must paginate exactly
    // like a fresh list after each change to text or wrapping metrics.
    auto geometry = [&](BookmarkList &panel, const QVector<BookmarkRow> &entries) {
        QStringList result;
        QString activated;
        QSet<QString> seen;
        panel.selected = [&](const BookmarkRow &row) { activated = row.position; };
        panel.hide();
        panel.showAnnotations(entries);
        for (int turn = 0; turn < entries.size() && seen.size() < entries.size(); ++turn) {
            for (int index = 0; index < entries.size(); ++index) {
                auto *button = static_cast<ui::ListRow *>(
                        panel.findChild<QWidget *>("annotation" + QString::number(index)));
                if (!button || !button->isVisible())
                    continue;
                button->click();
                if (seen.contains(activated))
                    break;
                seen.insert(activated);
                const auto bounds = button->geometry();
                result.append(QString("%1:%2:%3,%4,%5,%6:%7")
                                      .arg(turn)
                                      .arg(activated)
                                      .arg(bounds.x())
                                      .arg(bounds.y())
                                      .arg(bounds.width())
                                      .arg(bounds.height())
                                      .arg(button->detailLabel()->height()));
            }
            if (seen.size() < entries.size())
                panel.findChild<QPushButton *>("bookmarkListNext")->click();
        }
        panel.selected = {};
        return result;
    };
    auto cachedRows = many;
    QString family = "Libron", ordering = "position";
    for (int change = 0; change < 7; ++change) {
        if (change == 1)
            ordering = "newest";
        if (change == 2)
            cachedRows[0].excerpt = a.excerpt + "Changed long excerpt";
        if (change == 3)
            cachedRows[1].excerpt = "Changed short excerpt";
        if (change == 4)
            list.resize(ui::px(420), owner.height());
        if (change == 5)
            family = ui::interfaceFont().family();
        if (change == 6)
            cachedRows.remove(0, 7);
        list.setExcerptFont(family);
        list.setSortOrder(ordering);
        const auto warm = geometry(list, cachedRows);
        QCOMPARE(warm.size(), cachedRows.size());
        BookmarkList fresh(&owner);
        fresh.setGeometry(list.geometry());
        fresh.setExcerptFont(family);
        fresh.setSortOrder(ordering);
        const auto cold = geometry(fresh, cachedRows);
        QCOMPARE(warm, cold);
    }
}

void ReaderUiTests::annotationDetailsOnlyLoadVisiblePage_data()
{
    variants();
}

void ReaderUiTests::annotationDetailsOnlyLoadVisiblePage()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget owner;
    kobalt::ui::WidgetTheme::setDark(&owner, dark);
    ui::styleRoot(&owner);
    owner.resize(ui::px(1072), ui::px(1448));
    BookmarkList list(&owner);
    list.setGeometry(owner.rect());
    QVector<BookmarkRow> compact;
    const auto date = QDateTime::fromString("2026-10-20T09:12:00Z", Qt::ISODate);
    for (int i = 0; i < 2000; ++i) {
        BookmarkRow row;
        row.position = QString::number(i);
        row.page = row.sourceOrder = i;
        row.created = date.addSecs(i);
        row.style = "dotted";
        row.color = "blue";
        compact.append(row);
    }
    QVector<QStringList> requests;
    bool fail = false, wrongId = false;
    const auto excerpt = [](const QString &id) {
        return id
                + QStringLiteral(" A long quotation with enough words to fill two lines. ")
                          .repeated(6);
    };
    list.annotationDetails = [&](const QStringList &ids, QVector<BookmarkRow> &details) {
        requests.append(ids);
        if (details.size() != ids.size())
            return false;
        for (int i = 0; i < ids.size(); ++i) {
            auto &row = details[i];
            const auto &id = ids[i];
            if (row.position != id || row.page != id.toInt())
                return false;
            if (wrongId)
                row.position = "wrong-id";
            row.chapter = "Chapter " + id;
            row.excerpt = excerpt(id);
            row.style.clear();
            row.color.clear();
        }
        return !fail;
    };
    QString selected, removed;
    list.selected = [&](const BookmarkRow &row) { selected = row.position; };
    list.removeRequested = [&](const QString &id) { removed = id; };
    list.showAnnotations(compact);
    QVERIFY(requests.isEmpty()); // The parent has not been shown.
    owner.show();
    QCoreApplication::processEvents();
    QVERIFY(!requests.isEmpty());
    auto displayed = [&]() {
        QStringList ids;
        for (auto *button : list.findChildren<QPushButton *>()) {
            const auto name = button->objectName();
            bool numberedRow = false;
            const int index = name.mid(QStringLiteral("annotation").size()).toInt(&numberedRow);
            if (!button->isVisible() || !name.startsWith("annotation") || !numberedRow || index < 0)
                continue;
            button->click();
            ids.append(selected);
        }
        return ids;
    };
    const auto first = requests.last();
    QVERIFY(first.size() > 0 && first.size() < 20);
    QCOMPARE(displayed(), first);
    for (int i = 0; i < first.size(); ++i)
        QCOMPARE(first[i], QString::number(i));
    auto *firstRow = static_cast<ui::ListRow *>(list.findChild<QWidget *>("annotation0"));
    QVERIFY(firstRow);
    QCOMPARE(firstRow->detailLabel()->text(), excerpt("0"));
    // The compact row still supplies the style and color when details omit them.
    BookmarkList full(&owner);
    full.setGeometry(list.geometry());
    auto complete = compact.first();
    complete.chapter = "Chapter 0";
    complete.excerpt = excerpt("0");
    full.showAnnotations({ complete });
    QCoreApplication::processEvents();
    auto *fullRow = static_cast<ui::ListRow *>(full.findChild<QWidget *>("annotation0"));
    QVERIFY(fullRow);
    QCOMPARE(firstRow->detailLabel()->grab().toImage(), fullRow->detailLabel()->grab().toImage());
    full.hide();
    requests.clear();
    list.findChild<QPushButton *>("bookmarkListNext")->click();
    QCOMPARE(requests.size(), 1);
    QCOMPARE(displayed(), requests.last());
    QVERIFY(!requests.last().contains(first.first()));
    for (auto *label : list.findChildren<QLabel *>())
        QVERIFY(label->text() != excerpt("0"));
    requests.clear();
    list.setSortOrder("newest");
    QCOMPARE(requests.size(), 1);
    QCOMPARE(displayed(), requests.last());
    for (int i = 0; i < requests.last().size(); ++i)
        QCOMPARE(requests.last()[i], QString::number(1999 - i));
    requests.clear();
    list.setExcerptFont("Libron");
    QVERIFY(requests.isEmpty());
    list.resize(ui::px(650), owner.height());
    QVERIFY(requests.isEmpty());
    list.resize(ui::px(650), ui::px(900));
    QCOMPARE(requests.size(), 1);
    QCOMPARE(displayed(), requests.last());
    list.hide();
    requests.clear();
    list.setSortOrder("oldest");
    list.setExcerptFont(ui::interfaceFont().family());
    list.resize(owner.size());
    QVERIFY(requests.isEmpty());
    for (auto *label : list.findChildren<QLabel *>())
        QVERIFY(!label->text().contains("A long quotation"));
    list.showAnnotations(compact, true);
    QVERIFY(requests.isEmpty());
    list.showAnnotations(compact);
    QCOMPARE(requests.size(), 1);
    for (int failure = 0; failure < 2; ++failure) {
        fail = failure == 0;
        wrongId = failure == 1;
        selected.clear();
        removed.clear();
        requests.clear();
        list.showAnnotations(compact);
        QCOMPARE(requests.size(), 1);
        auto *row = static_cast<ui::ListRow *>(list.findChild<QWidget *>("annotation0"));
        auto *remove = list.findChild<QPushButton *>("annotationRemove0");
        QVERIFY(row && remove && !row->isEnabled() && !remove->isEnabled());
        QVERIFY(row->accessibleName().contains("Page 1"));
        QVERIFY(row->accessibleName().contains(strings::get("annotations.load_failed")));
        QVERIFY(remove->accessibleName().contains(row->accessibleName()));
        QCOMPARE(row->detailLabel()->text(), strings::get("annotations.load_failed"));
        row->click();
        remove->click();
        QVERIFY(selected.isEmpty() && removed.isEmpty());
    }
    fail = wrongId = false;
    list.showAnnotations(compact);
    QVERIFY(firstRow->isEnabled());
    firstRow->click();
    QCOMPARE(selected, QString("0"));
    requests.clear();
    list.showBookmarks({ complete });
    QVERIFY(requests.isEmpty());
}
