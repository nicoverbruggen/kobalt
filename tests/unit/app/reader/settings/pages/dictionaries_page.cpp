#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_header.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/popup_window.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/look.h"
#include "assets/font_catalog.h"
#include "app/reader/settings/appearance_preview.h"
#include "support/percentage_text.h"
#include <QLabel>
#include "storage/reader_storage.h"
#include "ui/style/metrics.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "app/reader/panels/choice_screen.h"
#include <QApplication>
#include <QVariant>
#include <QPointer>
#include <QtMath>
#include "check.h"
#include "../../../../ui/paint_observers.h"

void checkDictionariesPage(QApplication &app)
{
    {
        QWidget owner;
        kobalt::ui::styleRoot(&owner);
        owner.resize(1100, 650);
        owner.show();
        kobalt::reader::DictionariesPage page(&owner);
        page.resize(owner.size());
        page.show();
        QVector<kobalt::DownloadDictionary> entries;
        for (const auto &id :
             { "en-fr", "ar-en", "en-en", "ar-ar", "de-de", "de-en", "el-el", "cs-cs" }) {
            kobalt::DownloadDictionary entry;
            entry.id = id;
            entry.language = entry.id.section('-', 0, 0);
            entry.target = entry.id.section('-', 1, 1);
            entry.name = entry.id;
            entry.size = 3500000;
            entries.append(entry);
        }
        page.setLanguage("en-US");
        page.setCatalog(entries);
        page.setState({ "en-en", "ar-ar" }, false, {});
        page.setStorage({ { "en-en", 92000000 }, { "ar-ar", 3500000 } }, 1000000000);
        app.processEvents();
        auto *first = page.findChild<QWidget *>("dictionaryRow0");
        require(first && first->property("dictionary_id").toString() == "en-en",
                "Book-language monolingual dictionary is not first");
        QSet<QString> seen;
        int actionWidth = -1, pageCount = 0;
        do {
            app.processEvents();
            ++pageCount;
            QVector<QWidget *> blocks;
            for (auto *child : page.findChildren<QWidget *>()) {
                if (!child->isVisible())
                    continue;
                if (child->objectName().startsWith("dictionaryRow")
                    || child->objectName().startsWith("dictionarySection")
                    || child->objectName().startsWith("dictionaryLanguage"))
                    blocks.append(child);
                if (child->objectName().startsWith("dictionaryAction")) {
                    if (actionWidth < 0)
                        actionWidth = child->width();
                    require(child->width() == actionWidth,
                            "Dictionary actions have different widths");
                    require(child->height() == kobalt::ui::px(66),
                            "Dictionary action borders must fit inside the button");
                }
            }
            std::sort(blocks.begin(), blocks.end(),
                      [](QWidget *left, QWidget *right) { return left->y() < right->y(); });
            require(!blocks.isEmpty()
                            && blocks.first()->objectName().startsWith("dictionarySection"),
                    "Continued dictionary page lacks a section caption");
            require(blocks.last()->objectName().startsWith("dictionaryRow"),
                    "Dictionary page ends with an orphan caption");
            for (auto *block : blocks)
                if (block->objectName().startsWith("dictionaryRow")) {
                    const auto id = block->property("dictionary_id").toString();
                    require(!seen.contains(id),
                            "Dictionary repeated between installed and available sections");
                    seen.insert(id);
                }
            auto *next = page.findChild<QPushButton *>("dictionariesNext");
            const auto fraction =
                    page.findChild<QLabel *>("dictionariesPage")->text().split(" of ");
            if (fraction.first() == fraction.last())
                break;
            next->click();
        } while (pageCount < 20);
        require(seen.size() == entries.size() && pageCount > 1, "Dictionary paging lost entries");
        auto *catalogCounter = page.findChild<QLabel *>("dictionariesPage");
        const auto finalCatalogPage = catalogCounter->text();
        page.findChild<QPushButton *>("dictionariesNext")->click();
        require(catalogCounter->text().startsWith("1 of "),
                "Dictionary list did not wrap forwards");
        page.findChild<QPushButton *>("dictionariesPrevious")->click();
        require(catalogCounter->text() == finalCatalogPage,
                "Dictionary list did not wrap backwards");
        page.setLanguage("zz");
        page.setState({}, false, {});
        app.processEvents();
        for (auto *label : page.findChildren<QLabel *>())
            if (label->isVisible())
                require(!label->text().contains("other languages")
                                && !label->text().contains("for this book"),
                        "Unknown language retains book-specific captions");
        auto resetPage = [&] {
            auto *previous = page.findChild<QPushButton *>("dictionariesPrevious");
            for (int turn = 0; turn < 20
                 && !page.findChild<QLabel *>("dictionariesPage")->text().startsWith("1 of ");
                 ++turn)
                previous->click();
            app.processEvents();
        };
        QVector<kobalt::DownloadDictionary> english;
        for (const auto &id : { "en-fr", "en-en", "en-de", "en-ar" }) {
            kobalt::DownloadDictionary entry;
            entry.id = id;
            entry.language = "en";
            entry.target = entry.id.section('-', 1, 1);
            entry.name = entry.id == "en-en" ? "English monolingual" : "English to " + entry.target;
            entry.license = "CC-BY-SA-4.0";
            entry.size = 3500000;
            english.append(entry);
        }
        page.resize(1100, 470);
        page.setLanguage("en");
        page.setCatalog(english);
        page.setState({}, false, {});
        resetPage();
        page.setState({}, false, {}, { "en-en" });
        require(!page.findChild<QPushButton *>("dictionaryAction0")->isEnabled()
                        && page.findChild<QPushButton *>("dictionaryAction1")->isEnabled(),
                "Only the dictionary being removed should disable Get");
        page.setState({}, false, {});
        require(page.findChild<QPushButton *>("dictionaryAction0")->isEnabled(),
                "Get stayed disabled after dictionary removal");
        QStringList ordered;
        do {
            for (int i = 0;
                 auto *row = page.findChild<QWidget *>(QString("dictionaryRow%1").arg(i)); ++i)
                ordered.append(row->property("dictionary_id").toString());
            auto *next = page.findChild<QPushButton *>("dictionariesNext");
            const auto fraction =
                    page.findChild<QLabel *>("dictionariesPage")->text().split(" of ");
            if (fraction.first() == fraction.last())
                break;
            next->click();
        } while (ordered.size() < 10);
        require(ordered == QStringList({ "en-en", "en-ar", "en-fr", "en-de" }),
                "Available dictionaries are not monolingual-first then target-language ordered");
        page.setLanguage("zz");
        resetPage();
        page.findChild<QPushButton *>("dictionariesNext")->click();
        app.processEvents();
        auto *continuedLanguage = dynamic_cast<kobalt::ui::ListHeader *>(
                page.findChild<QWidget *>("dictionaryLanguage0"));
        require(continuedLanguage && continuedLanguage->leftLabel()->text() == "English",
                "Language subcaption is not repeated on a continued page");
        page.setLanguage("en");
        resetPage();
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            page.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                             + "/downloads.png");
        int starts = 0, stops = 0;
        page.installRequested = [&](const QString &id) {
            ++starts;
            page.setTransfer({ id, 2000000, 3500000 });
            page.setState({}, true, {});
        };
        page.cancelRequested = [&] {
            ++stops;
            page.setTransfer({});
            page.setState({}, false, kobalt::DictionaryDownloadResult::Cancelled);
        };

        struct WifiAttempt : kobalt::SyncNetwork
        {
            bool connected() const override { return false; }

            void prepare(bool interactive, std::function<void(bool)> done) override
            {
                require(interactive, "Dictionary Wi-Fi needs an explicit user request");
                finish = std::move(done);
            }

            void cancel() override { finish = {}; }

            std::function<void(bool)> finish;
        };

        std::function<void(bool)> late;
        {
            kobalt::reader::DictionariesPage transient(&owner);
            transient.resize(owner.size());
            transient.show();
            transient.installRequested = [&](const QString &) { ++starts; };
            auto waiting = std::make_unique<WifiAttempt>();
            auto *network = waiting.get();
            transient.offerWifiDownload("en-en", std::move(waiting));
            auto *confirm = transient.findChild<QPushButton *>("dictionaryWifiConfirm");
            require(confirm, "Missing Wi-Fi action before settings teardown");
            confirm->click();
            late = std::move(network->finish);
        }
        require(bool(late), "Missing pending Wi-Fi completion");
        late(true);
        require(starts == 0, "A removed dictionary page started a late download");

        auto firstWifi = std::make_unique<WifiAttempt>();
        auto *firstAttempt = firstWifi.get();
        page.offerWifiDownload("en-fr", std::move(firstWifi));
        auto *stale = dynamic_cast<kobalt::ui::ChoiceModal *>(
                owner.findChild<QWidget *>("dictionaryWifi"));
        require(stale, "Missing first Wi-Fi offer");
        auto *staleConfirm = stale->primaryButton();
        staleConfirm->click();
        const auto cancelled = firstAttempt->finish;
        require(bool(cancelled), "Missing first Wi-Fi completion");
        stale->secondaryButton()->click();

        auto wifi = std::make_unique<WifiAttempt>();
        auto *attempt = wifi.get();
        page.offerWifiDownload("en-en", std::move(wifi));
        auto *offer = dynamic_cast<kobalt::ui::ChoiceModal *>(
                owner.findChild<QWidget *>("dictionaryWifi"));
        require(offer && !attempt->finish && starts == 0, "Offering Wi-Fi must not start it");
        // Deliver an old click even though the original button is now disabled.
        emit staleConfirm->clicked();
        require(!attempt->finish && offer->primaryButton()->isEnabled(),
                "A dismissed offer started the replacement Wi-Fi request");
        offer->primaryButton()->click();
        require(attempt->finish && !offer->primaryButton()->isEnabled(),
                "Wi-Fi preparation must wait before downloading");
        cancelled(true);
        require(offer->isVisible() && attempt->finish && starts == 0,
                "A cancelled Wi-Fi request affected the replacement offer");
        stale->secondaryButton()->click();
        require(offer->isVisible() && attempt->finish,
                "The old Cancel button stopped the replacement Wi-Fi request");
        stale->dismissed();
        require(offer->isVisible() && attempt->finish,
                "Dismissing the old offer stopped the replacement Wi-Fi request");
        auto finish = std::move(attempt->finish);
        finish(false);
        require(offer->primaryButton()->isEnabled() && starts == 0,
                "Failed Wi-Fi preparation must allow retry without downloading");
        offer->primaryButton()->click();
        offer->secondaryButton()->click();
        require(!attempt->finish && starts == 0, "Cancel must stop a pending Wi-Fi retry");
        QPointer<QPushButton> downloadAction = page.findChild<QPushButton *>("dictionaryAction0");
        downloadAction->click();
        auto *confirmation = dynamic_cast<kobalt::ui::ChoiceModal *>(
                owner.findChild<QWidget *>("dictionaryDownload"));
        app.processEvents();
        require(confirmation && confirmation->isVisible() && starts == 0,
                "Get must ask for confirmation before starting a download");
        require(confirmation->rect().contains(confirmation->card()->geometry()),
                "Download confirmation must fit a short settings viewport");
        require(confirmation->descriptionLabel()->text().contains("3.5 MB")
                        && confirmation->descriptionLabel()->text().contains("CC BY-SA 4.0"),
                "Download confirmation must show its actual size and license");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            owner.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                              + "/download-confirmation.png");
        confirmation->secondaryButton()->click();
        require(starts == 0 && !confirmation->isVisible(),
                "Cancel must dismiss confirmation without downloading");
        app.processEvents();
        downloadAction->click();
        owner.findChild<QPushButton *>("dictionaryDownloadConfirm")->click();
        require(starts == 1 && downloadAction
                        && downloadAction->text() == kobalt::strings::get("dictionaries.stop"),
                "Download action did not become Stop in place");
        downloadAction->click();
        require(stops == 1 && downloadAction && !downloadAction->icon().isNull(),
                "Cancelling did not restore the download icon and action in place");
        const auto failureShown = [&] {
            for (auto *label : page.findChildren<QLabel *>())
                if (label->isVisible()
                    && label->text() == kobalt::strings::get("dictionaries.download_failed"))
                    return true;
            return false;
        };
        require(!failureShown(), "A Stop request marked the download as failed");
        downloadAction->click();
        app.processEvents();
        owner.findChild<QPushButton *>("dictionaryDownloadConfirm")->click();
        require(starts == 2, "Reused dictionary action retained an outdated click handler");
        page.setState({}, true, {});
        page.setTransfer({ "en-en", 2000000, 3500000 });
        app.processEvents();
        auto *activeRow = page.findChild<QWidget *>("dictionaryRow0");
        auto *otherRow = page.findChild<QWidget *>("dictionaryRow1");
        require(otherRow, "Progress test needs a second dictionary row");
        PaintCountingObserver unrelatedPaints;
        otherRow->installEventFilter(&unrelatedPaints);
        for (auto *child : otherRow->findChildren<QWidget *>())
            child->installEventFilter(&unrelatedPaints);
        for (int received : { 2100000, 2200000, 2200000 }) {
            page.setStorage({}, 1000000000);
            page.setTransfer({ "en-en", received, 3500000 });
            page.setState({}, true, {});
            app.processEvents();
            require(page.findChild<QWidget *>("dictionaryRow0") == activeRow
                            && page.findChild<QWidget *>("dictionaryRow1") == otherRow,
                    "Download progress rebuilt dictionary rows");
        }
        require(unrelatedPaints.paints == 0,
                "Download progress repainted an unchanged dictionary row");
        auto *stopAction = page.findChild<QPushButton *>("dictionaryAction0");
        require(stopAction && !stopAction->icon().isNull()
                        && stopAction->iconSize().width() == kobalt::ui::px(28),
                "Transfer progress must use the Stop button's icon slot");
        require(page.findChild<QWidget *>("dictionaryRow0")->height()
                        == kobalt::ui::metrics::list::oneLine,
                "Downloading changed the dictionary row height");
        page.setTransfer({ "en-en", 3500000, 3500000 });
        const auto full = stopAction->icon().pixmap(stopAction->iconSize()).toImage();
        using Transfer = kobalt::DictionaryTransfer;
        for (auto phase : { Transfer::Extracting, Transfer::Indexing }) {
            page.setTransfer({ "en-en", 1, 4, phase });
            app.processEvents();
            const auto label = phase == Transfer::Extracting
                    ? kobalt::strings::get("dictionaries.extracting")
                    : kobalt::strings::get("dictionaries.indexing");
            require(page.findChild<QLabel *>("dictionarySize0")->text() == label,
                    "Installation still displays the completed download percentage");
            const auto partial = stopAction->icon().pixmap(stopAction->iconSize()).toImage();
            page.setTransfer({ "en-en", 3, 4, phase });
            require(stopAction->isEnabled() && partial != full
                            && stopAction->icon().pixmap(stopAction->iconSize()).toImage()
                                    != partial,
                    "Stop must show progress during extraction and indexing");
        }
        page.setTransfer({});
        page.setState({}, false, kobalt::DictionaryDownloadResult::Failed);
        app.processEvents();
        require(failureShown(), "Failed transfer lacks its row error");
        auto *retryAction = page.findChild<QPushButton *>("dictionaryAction0");
        require(retryAction && retryAction->toolTip().isEmpty()
                        && retryAction->accessibleDescription().isEmpty(),
                "Get retained the previous installation status");
        auto retryWifi = std::make_unique<WifiAttempt>();
        auto *retry = retryWifi.get();
        page.offerWifiDownload("en-en", std::move(retryWifi));
        owner.findChild<QPushButton *>("dictionaryWifiConfirm")->click();
        auto online = std::move(retry->finish);
        online(true);
        require(starts == 3 && !failureShown(), "A successful Wi-Fi retry must clear the failure");
        page.setTransfer({});
        page.setState({ "en-en" }, false, kobalt::DictionaryDownloadResult::Installed);
        require(!failureShown(), "An installed dictionary must not retain its Wi-Fi retry error");

        page.setState({}, false, {});
        page.installRequested = [](const QString &) { };
        page.findChild<QPushButton *>("dictionaryAction0")->click();
        app.processEvents();
        require(!failureShown(), "Next page action retained transfer failure");
        owner.findChild<QPushButton *>("dictionaryDownloadCancel")->click();
        app.processEvents();
        page.setState({ "en-en" }, false, {});
        resetPage();
        auto *installedHeader = dynamic_cast<kobalt::ui::ListHeader *>(
                page.findChild<QWidget *>("dictionarySection0"));
        require(installedHeader
                        && installedHeader->leftLabel()->text().startsWith(
                                "Installed for this book"),
                "Completed install did not move into the installed section");
        page.findChild<QPushButton *>("dictionariesPrevious")->click();
        page.setCatalog({ english[1] });
        page.setState({ "en-en" }, false, {});
        app.processEvents();
        require(!page.findChild<QPushButton *>("dictionariesPrevious")->isEnabled()
                        && !page.findChild<QPushButton *>("dictionariesNext")->isEnabled(),
                "Dictionary page did not clamp after the list shrank");
    }
}
