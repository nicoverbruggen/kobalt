#include "reader_ui.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/dialogs/choice_sheet.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QCheckBox>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QScopeGuard>
#include <QTest>
#include <QVBoxLayout>

using namespace kobalt;

// Checks that only a backdrop tap closes a pop-up, not a tap on its card's title, padding or border.
void ReaderUiTests::modalClosesOnBackdropOnly()
{
    ui::setDensity(300);
    QWidget host;
    ui::styleRoot(&host);
    host.resize(ui::px(1072), ui::px(1448));
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    const auto sheet = ui::makeChoiceSheet(&host, "choiceSheetProbe", "Probe title", "Probe hint",
                                           "choiceSheetProbeTitle", "choiceSheetProbeHint");
    sheet.list->add("choiceSheetProbeOne", "One");
    sheet.list->add("choiceSheetProbeTwo", "Two");
    int dismissed = 0, chosen = -1;
    sheet.overlay->dismissed = [&] { ++dismissed; };
    sheet.list->chosen = [&](int index) { chosen = index; };
    ui::presentChoiceSheet(sheet.overlay, sheet.list);
    QCoreApplication::processEvents();
    QCOMPARE(sheet.overlay->objectName(), QString("choiceSheetProbePopup"));
    QCOMPARE(sheet.list->objectName(), QString("choiceSheetProbeChoices"));
    auto *card = sheet.overlay->card();
    auto *title = card->findChild<QLabel *>("choiceSheetProbeTitle");
    QVERIFY(title && title->isVisible() && card->findChild<QLabel *>("choiceSheetProbeHint"));
    QTest::mouseClick(title, Qt::LeftButton);
    QCOMPARE(dismissed, 0);
    // The heading's padding beside the title, then the card's border.
    QTest::mouseClick(title->parentWidget(), Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
    QCOMPARE(dismissed, 0);
    QTest::mouseClick(card, Qt::LeftButton, Qt::NoModifier, QPoint(0, card->height() / 2));
    QCOMPARE(dismissed, 0);
    // A row still answers, and does not close the sheet by itself.
    QTest::mouseClick(sheet.list->options().at(1), Qt::LeftButton);
    QCOMPARE(chosen, 1);
    QCOMPARE(dismissed, 0);
    QVERIFY(!card->geometry().contains(QPoint(4, 4)));
    QTest::mouseClick(sheet.overlay, Qt::LeftButton, Qt::NoModifier, QPoint(4, 4));
    QCOMPARE(dismissed, 1);
}

void ReaderUiTests::choiceSheetListFillsCard_data()
{
    QTest::addColumn<int>("ppi");
    QTest::newRow("212") << 212;
    QTest::newRow("300") << 300;
}

// Checks that a choice sheet's list fills the card inside its unscaled border, also at 212 ppi.
void ReaderUiTests::choiceSheetListFillsCard()
{
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    const auto restore = qScopeGuard([] { ui::setDensity(300); });
    QWidget host;
    ui::styleRoot(&host);
    host.resize(ui::px(1072), ui::px(1448));
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    const auto sheet = ui::makeChoiceSheet(&host, "choiceSheetProbe", "Probe title");
    sheet.list->add("choiceSheetProbeOne", "One",
                    "A description that is long enough to wrap onto a second line at the "
                    "width of the card, so that the row height depends on the width.");
    sheet.list->add("choiceSheetProbeTwo", "Two", "Short.");
    ui::presentChoiceSheet(sheet.overlay, sheet.list);
    QCoreApplication::processEvents();
    auto *card = sheet.overlay->card();
    QCOMPARE(sheet.list->x(), int(ui::metrics::notice::cardBorder));
    QCOMPARE(sheet.list->width(), card->width() - 2 * int(ui::metrics::notice::cardBorder));
    QCOMPARE(sheet.list->height(), sheet.list->heightForWidth(sheet.list->width()));
}

// Checks that a card that pages its rows fills each page when a row's fixed height differs from its size hint.
void ReaderUiTests::modalFillsPages()
{
    ui::setDensity(300);
    QWidget host;
    ui::styleRoot(&host);
    host.resize(ui::px(1072), ui::px(1448));
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    ui::ModalOverlay overlay(&host);
    overlay.setObjectName("modalPagesProbe");
    overlay.setGeometry(host.rect());
    auto *card = overlay.card();
    card->heading("Probe title");
    const int rowHeight = ui::px(154);
    QVector<QWidget *> rows;
    for (int i = 0; i < 12; ++i) {
        auto *row = new QCheckBox("Option", card);
        row->setFixedHeight(rowHeight);
        card->rows()->addWidget(row);
        rows.append(row);
    }
    card->fitToWidth(ui::px(1008));
    overlay.centerCard();
    overlay.show();
    QCoreApplication::processEvents();
    auto *next = overlay.findChild<QPushButton *>("modalPagesProbeNext");
    QVERIFY(next && next->isVisible() && next->isEnabled());
    int shown = 0;
    for (auto *row : rows)
        shown += row->isVisible();
    QVERIFY(shown > 0);
    const int room = host.height() - 2 * int(ui::metrics::notice::sideClearance);
    QVERIFY(card->height() <= room);
    QVERIFY2(card->height() + rowHeight > room, qPrintable(QString("%1 rows").arg(shown)));
}

void ReaderUiTests::modalListDividers_data()
{
    variants();
}

// Modal list boundaries have one divider, including the first visible row after paging.
void ReaderUiTests::modalListDividers()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    auto colors = host.palette();
    colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    host.setPalette(colors);
    ui::styleRoot(&host);
    host.resize(ui::px(1072), ui::px(1448));
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    ui::ChoiceModal modal(&host, { "Choose a folder.", "Resource folders", {} },
                          { "Cancel", "probeCancel" }, { "OK", "probeClose" });
    modal.setObjectName("modalListProbe");
    QVector<ui::ListRow *> rows;
    for (int i = 0; i < 5; ++i) {
        auto *row = new ui::ListRow(modal.card());
        row->setTitle(QString("Folder %1").arg(i));
        row->setFixedHeight(row->sizeHint().height());
        modal.card()->rows()->insertWidget(modal.card()->rows()->count() - 1, row);
        rows.append(row);
    }
    QCOMPARE(modal.card()->maximumWidth(), QWIDGETSIZE_MAX);
    modal.show();
    QCoreApplication::processEvents();
    const auto divider = ui::dividerColor(modal.card());
    const auto paper = modal.card()->palette().color(QPalette::Window);
    const int x = ui::px(10), border = ui::metrics::control::border;
    QCOMPARE(rows.first()->grab().toImage().pixelColor(x, 0), divider);
    QCOMPARE(rows.first()->grab().toImage().pixelColor(x, border), paper);
    QCOMPARE(rows[1]->grab().toImage().pixelColor(x, 0), paper);
    QCOMPARE(rows.first()->grab().toImage().pixelColor(x, rows.first()->height() - 1), divider);
    QCOMPARE(modal.primaryButton()->grab().toImage().pixelColor(x, 0), paper);
    QCOMPARE(modal.secondaryButton()->grab().toImage().pixelColor(x, 0), paper);
    modal.primaryButton()->setText(
            "Use this folder for dictionaries, reading fonts and custom bookmark icons");
    modal.fitCard();
    QCoreApplication::processEvents();
    QVERIFY(modal.primaryButton()->y() < modal.secondaryButton()->y());
    QCOMPARE(modal.primaryButton()->grab().toImage().pixelColor(x, 0), paper);
    QCOMPARE(modal.secondaryButton()->grab().toImage().pixelColor(x, 0), divider);
    modal.primaryButton()->setText("OK");
    host.resize(ui::px(1072), ui::px(600));
    modal.setGeometry(host.rect());
    modal.fitCard();
    auto *next = modal.findChild<QPushButton *>("modalListProbeNext");
    QVERIFY(next && next->isVisible());
    auto *pager = next->parentWidget();
    QCOMPARE(next->y(), 0);
    QCOMPARE(pager->grab().toImage().pixelColor(pager->width() / 2, 0), paper);
    QCOMPARE(modal.primaryButton()->grab().toImage().pixelColor(x, 0), divider);
    int pages = 0;
    do {
        QCoreApplication::processEvents();
        for (auto *row : rows) {
            if (!row->isVisible())
                continue;
            QCOMPARE(row->grab().toImage().pixelColor(x, 0), divider);
            break;
        }
        ++pages;
        if (!next->isEnabled())
            break;
        next->click();
    } while (pages < 10);
    QVERIFY(pages > 1 && pages < 10);
    modal.hide();
    host.resize(ui::px(1072), ui::px(1448));
    const auto sheet = ui::makeChoiceSheet(&host, "boundaryProbe", "Pick one");
    sheet.list->add("probeOne", "One");
    sheet.list->add("probeTwo", "Two");
    ui::presentChoiceSheet(sheet.overlay, sheet.list);
    QCoreApplication::processEvents();
    QCOMPARE(sheet.list->options().first()->grab().toImage().pixelColor(x, 0),
             ui::dividerColor(sheet.list));
    sheet.overlay->hide();
    // Construct the same nested header/list form used by settings, without caller borders.
    sheet.overlay->card()->rows()->removeWidget(sheet.list);
    auto *group = new QWidget(sheet.overlay->card());
    auto *layout = new QVBoxLayout(group);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *header = new ui::ListHeader(group);
    header->setCaptions("Options");
    header->setFixedHeight(header->sizeHint().height());
    layout->addWidget(header);
    layout->addWidget(sheet.list);
    sheet.overlay->card()->rows()->addWidget(group);
    ui::presentChoiceSheet(sheet.overlay, sheet.list);
    QCoreApplication::processEvents();
    QCOMPARE(header->grab().toImage().pixelColor(x, 0), ui::dividerColor(header));
    auto *first = sheet.list->options().first();
    QCOMPARE(first->grab().toImage().pixelColor(x, 0), first->palette().color(QPalette::Window));
    QCOMPARE(header->grab().toImage().pixelColor(x, header->height() - 1),
             ui::dividerColor(header));
    sheet.overlay->hide();
    // Some choosers reserve a full page, leaving a blank band after shorter pages.
    ui::NoticeModal padded(&host, { {}, "Padded choices", {} }, { "Close", "paddedClose" });
    auto *choices = new ui::RadioList(padded.card());
    choices->add("paddedOne", "One");
    choices->setFixedHeight(choices->heightForWidth(ui::px(700)) + ui::px(50));
    auto *paddedPager = new ui::PagerBar(padded.card(), "paddedProbe");
    paddedPager->setFixedHeight(ui::metrics::chrome::actionHeight);
    paddedPager->setPage(0, 2);
    padded.card()->rows()->insertWidget(1, choices);
    padded.card()->rows()->insertWidget(2, paddedPager);
    padded.setGeometry(host.rect());
    padded.fitCard();
    padded.show();
    QCoreApplication::processEvents();
    QCOMPARE(paddedPager->grab().toImage().pixelColor(paddedPager->width() / 2, 0),
             ui::dividerColor(paddedPager));
    QCOMPARE(paddedPager->next->y(), int(ui::metrics::control::border));
    padded.hide();
    ui::NoticeModal filled(&host, { {}, "Wrapped choices", {} }, { "Close", "filledClose" });
    auto *wrapped = new ui::RadioList(filled.card());
    wrapped->add(
            "wrappedOne", "One",
            "A description that wraps onto several lines in a narrow chooser, so its natural height changes with the available width.");
    wrapped->add("wrappedTwo", "Two",
                 "Another description that wraps when the chooser gets narrower.");
    filled.card()->rows()->insertWidget(1, wrapped);
    const int cardBorder = ui::metrics::notice::cardBorder;
    for (const int width : { int(ui::metrics::notice::cardWidth), ui::px(420) }) {
        filled.hide();
        wrapped->setFixedHeight(wrapped->heightForWidth(width - 2 * cardBorder));
        filled.card()->fitToWidth(width);
        filled.centerCard();
        filled.show();
        QCoreApplication::processEvents();
        QCOMPARE(wrapped->width(), width - 2 * cardBorder);
        QCOMPARE(wrapped->height(), wrapped->heightForWidth(wrapped->width()));
        QCOMPARE(filled.primaryButton()->grab().toImage().pixelColor(x, 0), paper);
    }
}

// The first visible frame fits the contents added after construction.
void ReaderUiTests::modalFitsCompletedContentsOnShow()
{
    QWidget host;
    host.resize(ui::px(540), ui::px(1100));
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    QImage image(40, 20, QImage::Format_RGB32);
    image.fill(Qt::gray);
    ui::NoticeModal notice(&host, { {}, "Font options", image }, { "Done", "close" });
    auto *card = notice.card();
    auto *art = card->rows()->itemAt(0)->widget();
    auto *artwork = qobject_cast<QLabel *>(art);
    QVERIFY(artwork);
    // Fitting scales the artwork. No copy is needed until the full contents exist.
    QVERIFY(artwork->pixmap().isNull());
    auto *body = card->message("Choose a font for the labels shown in the header and footer. "
                               "The preview uses the selected font at the current text size.");
    ui::setTreeLook(body, ui::looks::font(ui::px(28)));
    card->rows()->removeWidget(body);
    card->rows()->insertWidget(card->rows()->count() - 1, body);
    notice.show();
    const auto expectedWidth = [&] {
        return qMin<int>(ui::metrics::notice::cardWidth,
                         host.width() - 2 * ui::metrics::notice::sideClearance);
    };
    QCOMPARE(card->width(), expectedWidth());
    QVERIFY(!artwork->pixmap().isNull());
    QVERIFY(body->height() >= body->heightForWidth(body->width()));
    QVERIFY(body->geometry().bottom() < notice.primaryButton()->mapTo(card, QPoint()).y());
    QCOMPARE(card->geometry().center(), notice.rect().center());
    const auto geometry = card->geometry();
    const auto pixels = artwork->pixmap().cacheKey();
    QCoreApplication::processEvents();
    QCOMPARE(card->geometry(), geometry);
    QCOMPARE(artwork->pixmap().cacheKey(), pixels);

    const int narrowHeight = body->height();
    host.resize(ui::px(1100), ui::px(700));
    QTRY_COMPARE(card->width(), expectedWidth());
    QVERIFY(body->height() < narrowHeight);
    QCOMPARE(card->geometry().center(), notice.rect().center());
    const int wrappedHeight = body->height();
    body->setText("Updated");
    notice.fitCard();
    QVERIFY(body->height() < wrappedHeight);
    QVERIFY(card->rect().contains(notice.primaryButton()->mapTo(card, QPoint())));
    // A single wrapped row can need more width even on a card that prefers paging.
    const int wide = 2 * int(ui::metrics::notice::cardWidth);
    const int clearance = 2 * int(ui::metrics::notice::sideClearance);
    host.resize(wide + clearance, wide * 2);
    notice.preferPagingToWidening();
    body->setText(QStringLiteral("A translated explanation must stay on one page. ").repeated(18));
    card->fitToWidth(wide);
    const int room = card->height();
    card->fitToWidth(ui::metrics::notice::cardWidth);
    QVERIFY(card->height() > room);
    host.resize(wide + clearance, room + clearance);
    QTRY_COMPARE(card->width(), wide);
    QVERIFY(card->height() <= room);
    QVERIFY(body->isVisible());
    QVERIFY(card->rect().contains(notice.primaryButton()->mapTo(card, QPoint())));
    notice.hide();

    ui::ModalOverlay custom(&host);
    custom.card()->message("Narrow notice");
    const int customWidth = ui::px(400);
    custom.card()->fitToWidth(customWidth);
    custom.show();
    QCOMPARE(custom.card()->width(), customWidth);
    host.resize(ui::px(700), ui::px(1100));
    QTRY_COMPARE(custom.size(), host.size());
    QCOMPARE(custom.card()->width(), customWidth);
    QCOMPARE(custom.card()->geometry().center(), custom.rect().center());
}

void ReaderUiTests::connectedModalFooter_data()
{
    variants();
}

void ReaderUiTests::connectedModalFooter()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    kobalt::ui::WidgetTheme::setDark(&host, dark);
    auto colors = host.palette();
    const QColor paper = dark ? Qt::black : Qt::white;
    const QColor ink = dark ? Qt::white : Qt::black;
    colors.setColor(QPalette::Window, paper);
    colors.setColor(QPalette::WindowText, ink);
    host.setPalette(colors);
    ui::styleRoot(&host);
    host.resize(ui::px(1072), ui::px(1448));
    host.show();
    ui::ModalOverlay reference(&host);
    reference.setDimmed(true);
    reference.show();
    QCoreApplication::processEvents();
    const auto backdrop = reference.grab().toImage();
    reference.hide();
    ui::ChoiceModal choice(
            &host,
            { "The saved passage will be removed from this book.", "Delete this highlight?", {} },
            { "Cancel", "modalCancel" }, { "Delete", "modalDelete" });
    choice.show();
    QCoreApplication::processEvents();
    auto *card = choice.card();
    auto *cancel = choice.secondaryButton();
    auto *remove = choice.primaryButton();
    auto *heading = card->findChild<QLabel *>("modalTitle");
    auto *header = heading->parentWidget();
    QCOMPARE(header, choice.descriptionLabel()->parentWidget());
    QCOMPARE(header->layout()->contentsMargins().top(),
             int(ui::metrics::notice::cardMargins.top()));
    QCOMPARE(header->layout()->contentsMargins().left(), int(ui::metrics::chrome::inset));
    QCOMPARE(choice.descriptionLabel()->y() - heading->geometry().bottom() - 1,
             int(ui::metrics::notice::headingGap));
    QCOMPARE(cancel->y(), remove->y());
    QCOMPARE(cancel->geometry().right() + 1, remove->x());
    QCOMPARE(cancel->x(), 2);
    QCOMPARE(remove->geometry().right(), card->width() - 3);
    QCOMPARE(remove->geometry().bottom(), card->height() - 3);
    const auto frame = card->grab().toImage();
    QCOMPARE(frame.pixelColor(remove->geometry().center().x(), remove->y()),
             ui::dividerColor(card));
    QCOMPARE(frame.pixelColor(remove->x(), remove->y() + ui::px(10)), ui::dividerColor(card));
    QCOMPARE(frame.pixelColor(remove->x() + ui::px(10), remove->y() + ui::px(10)), paper);
    const auto actual = choice.grab().toImage();
    int stripes = 0;
    for (int y = 0; y < ui::px(100); ++y) {
        QCOMPARE(actual.pixelColor(0, y), backdrop.pixelColor(0, y));
        stripes += actual.pixelColor(0, y) != paper;
    }
    QVERIFY(stripes > 0);
    const auto captures = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        QVERIFY(choice.grab().save(
                captures + QString("/connected-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi)));
    }
    remove->setText("Use this reading font as the default for every new book");
    card->fitToWidth(ui::px(400));
    choice.centerCard();
    QCoreApplication::processEvents();
    QVERIFY(remove->y() < cancel->y());
    QCOMPARE(remove->geometry().bottom() + 1, cancel->y());
    QCOMPARE(remove->x(), cancel->x());
    QCOMPARE(remove->width(), cancel->width());
    const auto labelBounds =
            QFontMetrics(remove->font())
                    .boundingRect(QRect(0, 0,
                                        remove->width()
                                                - 2
                                                        * int(ui::metrics::control::
                                                                      outlinedHorizontalPadding
                                                              + ui::metrics::control::border),
                                        10000),
                                  Qt::TextWordWrap, remove->text());
    QVERIFY(remove->height() >= labelBounds.height()
                    + 2
                            * int(ui::metrics::control::outlinedVerticalPadding
                                  + ui::metrics::control::border));
    if (!captures.isEmpty())
        QVERIFY(choice.grab().save(
                captures + QString("/stacked-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi)));
    remove->hide();
    card->fitToWidth(ui::px(760));
    QCoreApplication::processEvents();
    QCOMPARE(cancel->width(), card->width() - 4);
    remove->show();
    remove->setText("Delete");
    card->fitToWidth(ui::px(760));
    QCoreApplication::processEvents();
    QCOMPARE(cancel->y(), remove->y());
    choice.hide();
    ui::NoticeModal notice(&host, { {}, "Formatting warning", {} }, { "OK", "modalOk" });
    notice.show();
    QCoreApplication::processEvents();
    QCOMPARE(notice.primaryButton()->width(), notice.card()->width() - 4);
    QCOMPARE(notice.primaryButton()->geometry().bottom(), notice.card()->height() - 3);
    QCOMPARE(notice.grab().toImage().pixelColor(0, 0), backdrop.pixelColor(0, 0));
}
