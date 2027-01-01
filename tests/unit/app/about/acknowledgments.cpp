#include "reader_inputs.h"
#include "ui/style/fonts.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "app/about/acknowledgments.h"
#include "app/about/license_text.h"
#include <QApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmap>
#include <QRegularExpression>
#include <QFontInfo>
#include <QStringList>
#include <cstdio>
#include <cstdlib>
#include "check.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    require(kobalt::test::readerAssets().available(),
            "Component assets failed manifest verification");
    require(kobalt::ui::initializeInterfaceFonts(kobalt::test::readerAssets()),
            "Cannot load verified UI font bytes");
    require(QFontInfo(kobalt::ui::interfaceFont()).family() == "IBM Plex Sans"
                    && QFontInfo(kobalt::ui::chromeFont()).family() == "IBM Plex Mono"
                    && QFontInfo(kobalt::ui::brandFont(32)).family() == "Instrument Serif",
            "Component font substitution");
    QFile manifest(":/kobalt/acknowledgments.json");
    require(manifest.open(QIODevice::ReadOnly), "Embedded credits are missing");
    QJsonParseError error;
    const auto entries = QJsonDocument::fromJson(manifest.readAll(), &error).array();
    require(error.error == QJsonParseError::NoError && !entries.isEmpty(),
            "Invalid credits manifest");
    // Groups are contiguous blocks, and the author's own projects form their own group.
    QStringList groups, author;
    for (const auto &entry : entries) {
        const auto group = entry.toObject().value("group").toString();
        require(QStringList({ "kobalt", "engine", "nickel", "fonts", "icons", "author" })
                        .contains(group),
                "Project has no known group");
        if (groups.isEmpty() || groups.last() != group) {
            require(!groups.contains(group), "A group is split across the list");
            groups.append(group);
        }
        if (group == "author")
            author.append(entry.toObject().value("name").toString());
    }
    require(author
                    == QStringList({ "NickelRotate", "NickelDissolve", "eBook Fonts",
                                     "Supplemental eBook Fonts" }),
            "The author's projects are not grouped");
    // Kobalt's own license terms come first, with both license texts.
    const auto kobalt = entries.first().toObject();
    const auto licenses = kobalt.value("notices").toArray();
    require(kobalt.value("group").toString() == "kobalt"
                    && kobalt.value("name").toString() == "Kobalt" && licenses.size() == 2
                    && licenses.at(0).toString() == "Kobalt-MIT"
                    && licenses.at(1).toString() == "AGPL-3",
            "Kobalt's own license is not listed first");
    for (const auto &entry : entries) {
        const auto notices = entry.toObject().value("notices").toArray();
        require(!notices.isEmpty(), "Project has no license notice");
        for (const auto &notice : notices) {
            QFile file(":/kobalt/notices/" + notice.toString());
            require(file.open(QIODevice::ReadOnly) && !file.readAll().trimmed().isEmpty(),
                    "Embedded notice is missing or empty");
        }
    }
    // The license page joins the lines of a paragraph and changes no words.
    const auto words = [](const QString &text) {
        return text.split(QRegularExpression("\\s+"), kobalt::qt::skipEmptyParts).join("");
    };
    for (const auto &entry : entries)
        for (const auto &notice : entry.toObject().value("notices").toArray()) {
            QFile file(":/kobalt/notices/" + notice.toString());
            require(file.open(QIODevice::ReadOnly), "Embedded notice cannot be read");
            const auto text = QString::fromUtf8(file.readAll());
            require(words(kobalt::licenseParagraphs(text)) == words(text),
                    "The license page changed the words of a notice");
        }
    const QString notice = "                 THE TITLE OF A LICENSE\n"
                           "\n"
                           "  This paragraph was broken after a word that was the last to\n"
                           "fit on a printed line, so the page has to join it again, non-\n"
                           "breaking words included.\n"
                           "\n"
                           "TERMS\n"
                           "=====\n"
                           "Copyright (c) 2001, 2002 by the first of the original authors\n"
                           "Copyright (c) 2003 by the second author\n"
                           "\n"
                           " 1. The first item is long enough to be broken over two lines\n"
                           "    of the notice.\n"
                           " 2. The second item.\n"
                           "\n"
                           "The First Font: Copyright 2022 The First Project Authors\n"
                           "The Second Font: Copyright 2022 The Second Project Authors\n";
    require(kobalt::licenseParagraphs(notice)
                    == "THE TITLE OF A LICENSE\n"
                       "\n"
                       "This paragraph was broken after a word that was the last to fit on a "
                       "printed line, so the page has to join it again, non-breaking words "
                       "included.\n"
                       "\n"
                       "TERMS\n"
                       "=====\n"
                       "Copyright (c) 2001, 2002 by the first of the original authors\n"
                       "Copyright (c) 2003 by the second author\n"
                       "\n"
                       "1. The first item is long enough to be broken over two lines of the "
                       "notice.\n"
                       "2. The second item.\n"
                       "\n"
                       "The First Font: Copyright 2022 The First Project Authors\n"
                       "The Second Font: Copyright 2022 The Second Project Authors\n",
            "License paragraphs kept their print layout");
    kobalt::Acknowledgments panel(nullptr);
    panel.resize(1072, 1448);
    panel.open();
    app.processEvents();
    auto button = [&](const char *name) {
        auto *found = panel.findChild<QPushButton *>(name);
        require(found != nullptr, "Navigation button missing");
        return found;
    };
    auto click = [&](const char *name) {
        button(name)->click();
        app.processEvents();
    };
    auto *counter = panel.findChild<QLabel *>("acknowledgmentsPage");
    auto *heading = panel.findChild<QLabel *>("acknowledgmentsGroup_kobalt");
    require(heading && heading->isVisibleTo(&panel)
                    && heading->text() == kobalt::strings::get("acknowledgments.group_kobalt"),
            "The first page does not start with the Kobalt heading");
    const auto engineHeadingShown = [&] {
        auto *engine = panel.findChild<QLabel *>("acknowledgmentsGroup_engine");
        return engine && engine->isVisibleTo(&panel)
                && engine->text() == kobalt::strings::get("acknowledgments.group_engine");
    };
    // Credits added to an earlier group can move this heading to another page.
    for (qsizetype page = 0; page < entries.size() && !engineHeadingShown(); ++page)
        click("acknowledgmentsNext");
    require(engineHeadingShown(), "The engine heading is missing from the project list");
    panel.open();
    app.processEvents();
    bool statement = false;
    for (auto *label : panel.findChildren<QLabel *>())
        statement |= label->isVisibleTo(&panel)
                && label->text().startsWith(kobalt::strings::get(
                        "acknowledgments.kobalt_is_distributed_under_the_gnu_agpl_v3_without_any_warranty"));
    require(statement, "The license and warranty statement is not shown");
    require(button("acknowledgmentsPrevious")->isEnabled(),
            "Previous cannot wrap on first list page");
    click("acknowledgmentsPrevious");
    const auto finalListPage = counter->text().split(" of ");
    require(finalListPage.first() == finalListPage.last(),
            "Acknowledgments did not wrap backwards");
    click("acknowledgmentsNext");
    require(counter->text().startsWith("1 of"), "Acknowledgments did not wrap forwards");
    auto *firstRow = button("acknowledgment0");
    click("acknowledgmentsNext");
    require(counter->text().startsWith("2 of"), "Project list did not advance");
    const auto project = firstRow->text();
    require(firstRow->isVisibleTo(&panel) && project != "Kobalt",
            "The first project row did not change on the second page");
    QString description;
    for (const auto &entry : entries)
        if (entry.toObject().value("name").toString() == project)
            description = entry.toObject().value("description").toString();
    firstRow->click();
    app.processEvents();
    auto *details = panel.findChild<QLabel *>("licenseDescription");
    require(details && !description.isEmpty() && details->text() == description,
            "Reused project row opened the wrong license details");
    click("acknowledgmentsBack");
    require(counter->text().startsWith("2 of"), "Back lost the second project page");
    click("acknowledgmentsPrevious");
    click("acknowledgment0");
    require(button("acknowledgmentsNext")->isEnabled(), "Long license was not paginated");
    auto *license = panel.findChild<QWidget *>("licenseText");
    require(QFontInfo(license->font()).fixedPitch(), "License font is not monospace");
    auto checkBottom = [&] {
        auto *text = panel.findChild<QWidget *>("licenseText");
        const auto image = text->grab().toImage();
        const auto paper = text->palette().color(QPalette::Window);
        for (int y = image.height() - 4; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                require(QColor::fromRgba(image.pixel(x, y)) == paper,
                        "License line reaches the screen cut-off");
    };
    checkBottom();
    click("acknowledgmentsNext");
    require(counter->text().startsWith("2 of"), "License did not advance");
    panel.resize(1448, 1072);
    app.processEvents();
    require(counter->text().startsWith("2 of"), "Rotation lost the license page");
    int turns = 0;
    while (button("acknowledgmentsNext")->isEnabled() && turns++ < 200) {
        click("acknowledgmentsNext");
        checkBottom();
    }
    require(turns < 200, "License paging did not stop at its end");
    click("acknowledgmentsBack");
    auto *title = panel.findChild<QLabel *>("acknowledgmentsTitle");
    require(title->text() == kobalt::strings::get("acknowledgments.acknowledgments"),
            "Back did not return to projects");
    // On a Libra Colour, a short notice fits on one page and its pager stays hidden.
    panel.resize(1264, 1680);
    app.processEvents();
    int index = -1;
    for (int i = 0; i < entries.size(); ++i)
        if (entries.at(i).toObject().value("name").toString() == "xxHash")
            index = i;
    require(index >= 0, "The short xxHash notice is missing");
    const auto name = QString("acknowledgment%1").arg(index).toUtf8();
    for (int turns = 0; !(panel.findChild<QPushButton *>(name.constData())
                          && panel.findChild<QPushButton *>(name.constData())->isVisible())
         && turns < 10;
         ++turns)
        click("acknowledgmentsNext");
    click(name.constData());
    require(title->text() == "xxHash" && !button("acknowledgmentsNext")->isVisibleTo(&panel),
            "A one-page notice shows a pager");
    click("acknowledgmentsBack");
    // On a narrow screen, a version and license too long for one line are not cut off.
    panel.resize(758, 1024);
    app.processEvents();
    index = 0;
    while (entries.at(index).toObject().value("name").toString() != "Qt")
        ++index;
    const auto qtName = QString("acknowledgment%1").arg(index).toUtf8();
    for (int turns = 0; !(panel.findChild<QPushButton *>(qtName.constData())
                          && panel.findChild<QPushButton *>(qtName.constData())->isVisible())
         && turns < 20;
         ++turns)
        click("acknowledgmentsNext");
    click(qtName.constData());
    for (const char *part : { "licenseVersion", "licenseName" }) {
        auto *label = panel.findChild<QLabel *>(part);
        require(label && label->isVisibleTo(&panel) && label->wordWrap() && !label->text().isEmpty()
                        && label->height() >= label->heightForWidth(label->width()),
                "A long version or license is cut off on a narrow screen");
    }
    require(!panel.findChild<QLabel *>("licenseVersion")
                     ->geometry()
                     .intersects(panel.findChild<QLabel *>("licenseName")->geometry()),
            "The version and license overlap on a narrow screen");
    click("acknowledgmentsBack");
    bool finished = false;
    panel.finished = [&] { finished = true; };
    click("acknowledgmentsBack");
    require(finished, "Back did not return to settings");
    std::puts("PASS: embedded notices, project and license paging, rotation and back navigation");
}
