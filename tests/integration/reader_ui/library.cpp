#include "reader_ui.h"
#include "build_info.h"
#include "input_helpers.h"
#include "app/about/about_page.h"
#include "app/about/update_settings_modal.h"
#include "app/library/book_pages.h"
#include "app/library/library_view.h"
#include "app/library/library_settings.h"
#include "app/library/transfer_dialog.h"
#include "library/transfer_server.h"
#include "app/about/acknowledgments.h"
#include "library/arrangement.h"
#include "library/library_store.h"
#include "hosts/shared/canvas.h"
#include "hosts/shared/start_screen.h"
#include "hosts/shared/window_geometry.h"
#include "support/diagnostics.h"
#include "settings/preferences.h"
#include "model/appearance.h"
#include "support/strings.h"
#include "tests/support/host_presentation.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/loading.h"
#include "ui/dialogs/action_menu.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include <QDialog>
#include <QDir>
#include <QGraphicsProxyWidget>
#include <QLabel>
#include <QHostAddress>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QPainter>
#include <QPushButton>
#include <QCheckBox>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedLayout>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QtMath>
#include <memory>

using namespace kobalt;
using test::Canvas;

void ReaderUiTests::libraryFolderPicker_data()
{
    variants();
}

void ReaderUiTests::libraryFolderPicker()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    library::Index index;
    auto *view = new library::LibraryView(index, {});
    view->setDark(dark);
    Canvas canvas(view, QSize(ui::px(1072), ui::px(1448)));
    canvas.resize(view->size());
    canvas.show();
    QCoreApplication::processEvents();
    for (const auto &name : { "libraryChooseFolder", "libraryOpenBook", "libraryFoldersAdd",
                              "libraryMoreAddFolder", "libraryMoreOpenBook" }) {
        if (QString::fromLatin1(name).startsWith("libraryMore")
            || QString::fromLatin1(name) == "libraryFoldersAdd") {
            view->findChild<QPushButton *>("libraryMore")->click();
            if (QString::fromLatin1(name) == "libraryFoldersAdd")
                view->findChild<QPushButton *>("libraryMoreFolders")->click();
        }
        auto *button = view->findChild<QPushButton *>(name);
        QVERIFY(button && button->isVisible());
        QCoreApplication::processEvents();
        const QRect area(button->mapTo(view, QPoint()), button->size());
        const auto before = view->grab().toImage().copy(area);
        const bool remainsVisible = !QString::fromLatin1(name).startsWith("libraryMore");
        bool entered = false, updatesEnabled = false;
        QImage during;
        const auto pickerAction = [&] {
            // File pickers run a nested event loop inside the host callback.
            // Use a plain dialog so this check remains fully headless.
            QDialog picker(&canvas);
            QTimer::singleShot(0, &picker, [&] {
                entered = true;
                updatesEnabled = button->updatesEnabled();
                if (remainsVisible)
                    during = view->grab().toImage().copy(area);
                picker.reject();
            });
            picker.exec();
        };
        view->addFolder = pickerAction;
        view->openFile = pickerAction;
        QVERIFY(click(canvas, button));
        QTRY_VERIFY(entered);
        QVERIFY2(updatesEnabled, "The folder button cannot paint while the native picker is open");
        if (remainsVisible) {
            QCOMPARE(during, before);
            QVERIFY(button->isVisible());
            QCOMPARE(view->grab().toImage().copy(area), before);
        }
        if (QString::fromLatin1(name) == "libraryFoldersAdd")
            view->findChild<QPushButton *>("libraryFoldersBack")->click();
    }
}

void ReaderUiTests::libraryTransferLiveUpload()
{
    QTemporaryDir shelf;
    QVERIFY(shelf.isValid());
    QWidget owner;
    owner.resize(900, 1100);
    owner.show();
    library::TransferDialog dialog(&owner, true);
    dialog.show();

    library::TransferStatus state;
    library::TransferServer server;
    server.changed = [&](const auto &status) {
        state = status;
        dialog.updateStatus(status);
    };
    dialog.done = [&] { server.stop(library::TransferServer::StopReason::EndedByUser); };
    server.start("127.0.0.1", shelf.path());
    QTRY_VERIFY(state.failed || !state.url.isEmpty());
    QVERIFY(!state.failed);
    const QUrl endpoint(state.url);
    const auto token = QUrl(state.qrUrl).fragment().toUtf8();
    auto *finish = dialog.findChild<QPushButton *>("transferDone");
    QVERIFY(finish);

    const QDir staging(shelf.filePath(".kobalt-transfer"));
    const QByteArray text =
            QByteArray("One chapter opens.\n\nThen another follows.\n\n").repeated(4000);
    constexpr int firstBlock = 64 * 1024;
    const auto begin = [&](QTcpSocket &socket, const QByteArray &name) {
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(QHostAddress::LocalHost, endpoint.port(80));
        QTRY_COMPARE(socket.state(), QAbstractSocket::ConnectedState);
        const QByteArray header = "POST /upload HTTP/1.1\r\nHost: " + endpoint.authority().toUtf8()
                + "\r\nAuthorization: Bearer " + token + "\r\nX-Kobalt-Name: " + name
                + "\r\nContent-Length: " + QByteArray::number(text.size()) + "\r\n\r\n";
        QCOMPARE(socket.write(header + text.left(firstBlock)), header.size() + firstBlock);
        QTRY_COMPARE(state.receiving, QString::fromUtf8(name));
        QVERIFY(state.uploadActive && state.uploadActive->load());
        QTRY_COMPARE(socket.bytesToWrite(), 0);
    };
    const auto prompt = [&]() -> ui::ChoiceModal * {
        finish->click();
        for (auto *widget : dialog.findChildren<QWidget *>("transferTermination"))
            if (widget->isVisible())
                return dynamic_cast<ui::ChoiceModal *>(widget);
        return nullptr;
    };
    QTcpSocket first;
    begin(first, "Complete.txt");
    auto *question = prompt();
    QVERIFY(question);
    question->secondaryButton()->click();
    QVERIFY(!question->isVisible());
    QCOMPARE(first.write(text.mid(firstBlock)), text.size() - firstBlock);
    QTRY_COMPARE(state.received, 1);
    QTRY_COMPARE(first.state(), QAbstractSocket::UnconnectedState);
    const auto response = first.readAll();
    QVERIFY(response.startsWith("HTTP/1.1 201 "));
    QVERIFY(response.endsWith("Complete.txt"));

    QTcpSocket second;
    begin(second, "Incomplete.txt");
    question = prompt();
    QVERIFY(question);
    question->primaryButton()->click();
    QTRY_VERIFY(state.stopped);
    QTRY_COMPARE(second.state(), QAbstractSocket::UnconnectedState);
    QVERIFY(!second.readAll().contains("201 Created"));
    QFile complete(shelf.filePath("Complete.txt"));
    QVERIFY(complete.open(QIODevice::ReadOnly));
    QCOMPARE(complete.readAll(), text);
    QVERIFY(!QFileInfo::exists(shelf.filePath("Incomplete.txt")));
    QVERIFY(staging.entryList(QDir::Files | QDir::Hidden).isEmpty());
}

void ReaderUiTests::libraryTransfer_data()
{
    variants();
}

void ReaderUiTests::libraryTransfer()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    library::Index index;
    library::LibraryView view(index, {}, nullptr, "/mnt/onboard");
    view.resize(ui::px(1072), ui::px(1448));
    view.setDark(dark);
    view.show();
    bool connected = false;
    int stopped = 0;
    library::TransferDialog *dialog = nullptr;
    view.transfer.disabledReason = [&] {
        return connected ? QString() : strings::get("transfer.offline");
    };
    view.transfer.show = [&](QWidget *owner) {
        const auto scale = ui::textScale();
        if (dark)
            ui::setTextScale(ui::largeTextScale(1.25));
        dialog = new library::TransferDialog(owner, true);
        ui::setTextScale(scale);
        dialog->done = [&] { ++stopped; };
        dialog->show();
        return dialog;
    };
    const auto entry = [&] {
        view.findChild<QPushButton *>("libraryMore")->click();
        for (auto *button : view.findChildren<QPushButton *>("libraryMoreTransfer"))
            if (button->isVisible())
                return button;
        return static_cast<QPushButton *>(nullptr);
    };
    auto *button = entry();
    QVERIFY(button && !button->isEnabled());
    QVERIFY(!ui::controlIcon(ui::ControlIcon::WifiHigh, Qt::black).isNull());
    QCOMPARE(button->accessibleDescription(), strings::get("transfer.offline"));
    connected = true;
    view.refreshTransferAvailability();
    QVERIFY(button->isVisible() && button->isEnabled());
    QVERIFY(button->accessibleDescription().isEmpty());
    view.refreshTransferAvailability(false);
    QVERIFY(button->isVisible() && !button->isEnabled());
    QVERIFY(view.dismiss());
    button = entry();
    QVERIFY(button && button->isEnabled());
    button->click();
    QVERIFY(dialog && dialog->isVisible() && !view.canCaptureForSleep());
    library::TransferStatus state;
    state.url = "http://192.168.100.101:44973";
    state.qrUrl = state.url + "/#0123456789abcdef0123456789abcdef";
    state.code = "0123";
    dialog->updateStatus(state);
    QVERIFY(!dialog->findChild<QCheckBox *>("transferDownloads"));
    auto *qr = dialog->findChild<QLabel *>("transferQr");
    auto *code = dialog->findChild<QLabel *>("transferCode");
    auto *address = dialog->findChild<QLabel *>("transferAddress");
    auto *finish = dialog->findChild<QPushButton *>("transferDone");
    auto *destination = dialog->findChild<QLabel *>("transferDestination");
    auto *divider = dialog->findChild<QLabel *>("transferOr");
    auto *alternative = dialog->findChild<QLabel *>("transferAlternative");
    QVERIFY(qr && code && address && finish && destination && divider && alternative);
    QVERIFY(divider->isVisible());
    QCOMPARE(divider->text(), strings::get("transfer.or"));
    QVERIFY(!alternative->isVisible());
    auto *scan = dialog->findChild<QLabel *>("transferScan");
    auto *manual = dialog->findChild<QLabel *>("transferManual");
    auto *status = dialog->findChild<QLabel *>("transferStatus");
    QVERIFY(scan && manual && status);
    QCOMPARE(scan->text(), strings::get("transfer.scan"));
    QCOMPARE(manual->text(), strings::get("transfer.manual"));
    const bool stacked = manual->y() > qr->geometry().bottom();
    if (!stacked) {
        QCOMPARE(scan->geometry().center().y(), manual->geometry().center().y());
        QVERIFY(scan->x() < manual->x());
    }
    QVERIFY(!scan->font().bold() && !manual->font().bold());
    QVERIFY(!dialog->findChild<QLabel *>("modalTitle"));
    auto *instructions = dialog->findChild<QLabel *>("modalDescription");
    QVERIFY(instructions && !instructions->font().bold() && instructions->wordWrap());
    QCOMPARE(instructions->text(), strings::get("transfer.instructions"));
    QVERIFY(qr->isVisible() && !qr->pixmap().isNull());
    QCOMPARE(qr->pixmap().toImage().pixelColor(0, 0), QColor(Qt::white));
    QCOMPARE(address->text(), state.url);
    auto *shortcut = dialog->findChild<QLabel *>("transferShortcut");
    QVERIFY(shortcut && !shortcut->isVisible());
    state.localUrl = "http://kobalt.local:44973";
    dialog->updateStatus(state);
    QVERIFY(shortcut->isVisible());
    QCOMPARE(shortcut->text(), state.localUrl);
    auto *noPin = dialog->findChild<QLabel *>("transferNoPin");
    QVERIFY(noPin);
    if (!stacked) {
        QTRY_COMPARE(noPin->geometry().center().y(), code->geometry().center().y());
        auto bounds = shortcut->geometry().united(address->geometry());
        bounds.translate(address->parentWidget()->pos());
        QVERIFY(qAbs(bounds.center().y() - qr->geometry().center().y()) <= 1);
    }
    QCOMPARE(address->text(), state.url);
    QCOMPARE(code->text(), state.code);
    QVERIFY(!code->font().bold());
    QCOMPARE(code->font().family(), ui::interfaceFont().family());
    QVERIFY(alternative->isVisible() && alternative->font().italic());
    QCOMPARE(alternative->text(), strings::get("transfer.alternative"));
    QVERIFY(shortcut->font().bold() && !address->font().bold());
    const auto checkStableTransfer = [&] {
        const auto geometry = [&] {
            QCoreApplication::processEvents();
            QList<QRect> result{ dialog->card()->geometry(), qr->pixmap().rect() };
            const QList<QWidget *> widgets{
                instructions, scan,        manual,  divider, qr,
                noPin,        shortcut,    address, code,    status->parentWidget(),
                status,       destination, finish
            };
            for (auto *widget : widgets)
                result.append(QRect(widget->mapTo(dialog, QPoint()), widget->size()));
            return result;
        };
        const auto idle = geometry();
        auto transfer = state;
        transfer.receiving = "Novel.epub";
        dialog->updateStatus(transfer);
        QCOMPARE(geometry(), idle);
        QCOMPARE(destination->text(), strings::get("transfer.private"));
        transfer.receiving.clear();
        transfer.received = 1;
        transfer.bytes = 2300000;
        dialog->updateStatus(transfer);
        QCOMPARE(geometry(), idle);
        QVERIFY(status->text().contains("2.3 MB"));
        QCOMPARE(destination->text(), strings::get("transfer.private"));
        dialog->updateStatus(state);
        QCOMPARE(geometry(), idle);
        QVERIFY(status->isVisible() && destination->isVisible());
        QCOMPARE(status->text(), strings::get("transfer.waiting"));
        QCOMPARE(destination->text(), strings::get("transfer.directions"));
    };
    checkStableTransfer();
    QVERIFY(view.rect().contains(dialog->card()->geometry()));
    view.resize(ui::px(760), ui::px(1280));
    QTRY_VERIFY(manual->y() > qr->geometry().bottom());
    QVERIFY(shortcut->isVisible());
    checkStableTransfer();
    state.localUrl.clear();
    dialog->updateStatus(state);
    QVERIFY(!shortcut->isVisible() && !alternative->isVisible());
    QVERIFY(divider->isVisible() && divider->width() > divider->height());
    QVERIFY(address->font().bold());
    QVERIFY(address->isVisible() && code->isVisible());
    QCOMPARE(address->text(), state.url);
    QVERIFY(view.rect().contains(dialog->card()->geometry()));
    view.resize(ui::px(1448), ui::px(1072));
    QCOMPARE(dialog->size(), view.size());
    QTRY_VERIFY(divider->isVisible() && divider->height() > divider->width());
    QCOMPARE(scan->geometry().center().y(), manual->geometry().center().y());
    QVERIFY(view.rect().contains(dialog->card()->geometry()));
    QVERIFY(qr->pixmap().width() >= 2 * 41);
    QVERIFY(finish->isVisible());
    QCOMPARE(finish->text(), strings::get("transfer.end"));
    state.uploadActive = std::make_shared<std::atomic_bool>(true);
    state.receiving = "Novel.epub";
    dialog->updateStatus(state);
    QCOMPARE(finish->text(), strings::get("transfer.stop"));
    QVERIFY(status->isVisible());
    QCOMPARE(status->text(), strings::get("transfer.receiving"));
    const auto prompt = [&]() -> ui::ChoiceModal * {
        finish->click();
        for (auto *widget : dialog->findChildren<QWidget *>("transferTermination"))
            if (widget->isVisible())
                return dynamic_cast<ui::ChoiceModal *>(widget);
        return nullptr;
    };
    auto *question = prompt();
    QCOMPARE(stopped, 0);
    QVERIFY(question);
    question->secondaryButton()->click();
    QVERIFY(!question->isVisible() && finish->isEnabled());
    question = prompt();
    QVERIFY(question);
    QTest::keyClick(question, Qt::Key_Escape);
    QVERIFY(!question->isVisible());
    question = prompt();
    QVERIFY(question);
    QVERIFY(view.dismiss());
    QVERIFY(!question->isVisible());
    QCOMPARE(stopped, 0);

    // Completing while the question is open must disarm even a delayed
    // confirmation, including when the next upload has the same name.
    question = prompt();
    QVERIFY(question);
    auto completed = state;
    completed.receiving.clear();
    completed.uploadActive.reset();
    completed.received = 1;
    dialog->updateStatus(completed);
    QVERIFY(!question->isVisible());
    dialog->updateStatus(state);
    question->primaryButton()->click();
    QCOMPARE(stopped, 0);
    question = prompt();
    QVERIFY(question);
    // The server can finish before the GUI receives its queued status.
    state.uploadActive->store(false);
    question->primaryButton()->click();
    QCOMPARE(stopped, 0);
    state.uploadActive = std::make_shared<std::atomic_bool>(true);
    dialog->updateStatus(state);
    question = prompt();
    QVERIFY(question);
    dialog->updateStatus(state, true);
    QVERIFY(!question->isVisible());
    question->primaryButton()->click();
    QCOMPARE(stopped, 0);
    dialog->updateStatus(state);
    question = prompt();
    QVERIFY(question);
    question->primaryButton()->click();
    question->primaryButton()->click();
    finish->click();
    QCOMPARE(stopped, 1);
    state.receiving.clear();
    state.received = 1;
    state.bytes = 2300000;
    dialog->updateStatus(state);
    QCOMPARE(finish->text(), strings::get("transfer.end"));
    state.stopped = true;
    dialog->updateStatus(state, true);
    QCOMPARE(finish->text(), strings::get("common.done"));
    QVERIFY(!divider->isVisible());
    QVERIFY(qr->pixmap().isNull() && address->text().isEmpty() && code->text().isEmpty());
    QVERIFY(dialog->findChild<QLabel *>("modalDescription")->text().contains("2.3 MB"));
    dialog->importing();
    QVERIFY(!finish->isEnabled());
    dialog->importFailed();
    QVERIFY(finish->isEnabled());
    bool hidden = false;
    dialog->hidden = [&] { hidden = true; };
    dialog->hide();
    QVERIFY(hidden);
    delete dialog;
    QVERIFY(view.canCaptureForSleep());
}

// Checks that a scan or reorder cannot redirect a press to a different book.
void ReaderUiTests::libraryPressKeepsBookIdentity()
{
    ui::setDensity(300);
    library::Index index;
    index.settings.view = library::View::List;
    index.settings.sort = library::Sort::Title;
    library::Book first, second;
    first.key = "a";
    first.title = "First";
    second.key = "b";
    second.title = "Second";
    index.books.insert(first.key, first);
    index.books.insert(second.key, second);
    library::LibraryView view(index, {});
    view.resize(ui::px(1072), ui::px(1448));
    view.show();
    auto *pages = view.findChild<QWidget *>("libraryPages");
    QVERIFY(pages && pages->isVisible());
    QStringList opened;
    view.openBook = [&](const QString &key) { opened.append(key); };
    const QPoint row(ui::px(40), ui::px(30));
    QTest::mouseClick(pages, Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(opened, QStringList{ first.key });

    QTest::mousePress(pages, Qt::LeftButton, Qt::NoModifier, row);
    index.books[first.key].title = "Third";
    view.refresh();
    pages->grab();
    QTest::mouseRelease(pages, Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(opened, QStringList{ first.key });
    QTest::mouseClick(pages, Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(opened, (QStringList{ first.key, second.key }));

    QTest::mousePress(pages, Qt::LeftButton, Qt::NoModifier, row);
    view.setScanning(true, 0);
    index.removeBook(second.key);
    view.refresh();
    pages->grab();
    QTest::mouseRelease(pages, Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(opened, (QStringList{ first.key, second.key }));

    // Changing the active folder replaces the old rows immediately, even mid-scan.
    index.restrictedFolder = "/books";
    index.books.clear();
    first.key = "/books/series/one.epub";
    index.books.insert(first.key, first);
    view.refresh();
    QTest::mouseClick(pages, Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(opened.last(), first.key);

    // Count catalogue rebuilds separately from repaints. A scanner update
    // must cost one rebuild even if several turns arrive before its timeout.
    QTemporaryDir diagnostics;
    QVERIFY(diagnostics.isValid());
    initializeDiagnostics(diagnostics.path(), false);
    pauseDiagnostics(false);
    int rebuilds = 0;
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "operation-start"
            && event.value("operation") == "library-list-layout")
            ++rebuilds;
    });
    const auto stop = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    view.setScanning(false, 0);
    index.restrictedFolder.clear();
    index.books.clear();
    for (int i = 0; i < 2000; ++i) {
        library::Book book;
        book.key = QString::number(i);
        book.title = QString("Book %1").arg(i);
        index.books.insert(book.key, book);
    }
    view.refresh();
    auto *counter = view.findChild<QLabel *>("libraryPage");
    QVERIFY(counter && counter->isVisible());
    const auto initial = counter->text();
    QVERIFY(rebuilds > 0);
    rebuilds = 0;
    for (int i = 0; i < 12; ++i) {
        view.pageButton(1);
        QVERIFY(counter->text() != initial);
        view.pageButton(-1);
        QCOMPARE(counter->text(), initial);
    }
    QCOMPARE(rebuilds, 0);
    // A turn uses the displayed snapshot until the scanner signals a change.
    view.setScanning(true, 2000);
    view.refresh();
    view.pageButton(1);
    const auto kept = index.books.first();
    index.books.clear();
    index.books.insert(kept.key, kept);
    view.pageButton(-1);
    QCOMPARE(counter->text(), initial);
    view.setScanning(true, 2001);
    view.pageButton(1);
    QCOMPARE(rebuilds, 1);
    QVERIFY(counter->isVisible());
    QVERIFY(counter->text() != initial);
    QTest::mousePress(pages, Qt::LeftButton, Qt::NoModifier, row);
    view.setScanning(true, 1);
    view.refresh();
    view.pageButton(1);
    QCOMPARE(rebuilds, 2);
    QVERIFY(!counter->isVisible());
    pages->grab();
    const int count = opened.size();
    QTest::mouseRelease(pages, Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(opened.size(), count);
}

static void enableLibrarySettings(library::LibraryView &view)
{
    view.createSettings = [&view] { return new library::LibrarySettings(view, {}, {}, {}); };
}

// Checks the Library action buttons and More menu: frames, labels in each state, icons, accessible names, dismissal and callbacks.
void ReaderUiTests::libraryActionButtons_data()
{
    variants();
}

void ReaderUiTests::libraryActionButtons()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    library::Index index;
    library::LibraryView view(index, {});
    enableLibrarySettings(view);
    view.resize(ui::px(1072), ui::px(1448));
    view.setDark(dark);
    view.show();
    int added = 0, opened = 0, rescanned = 0;
    view.addFolder = [&] { ++added; };
    view.openFile = [&] { ++opened; };
    view.rescan = [&] { ++rescanned; };
    const QColor ink = dark ? Qt::white : Qt::black;
    const QColor paper = dark ? Qt::black : Qt::white;
    const auto checkButton = [&](const char *name, bool primary) {
        auto *button = view.findChild<QPushButton *>(name);
        QVERIFY(button);
        QVERIFY(button->isVisible());
        QCoreApplication::processEvents();
        const auto image = button->grab().toImage();
        // Separate actions have a complete frame, unlike footer cells.
        const QColor border(ui::themeColors(dark).outline);
        QCOMPARE(image.pixelColor(0, image.height() / 2), border);
        QCOMPARE(image.pixelColor(image.width() - 1, image.height() / 2), border);
        QCOMPARE(image.pixelColor(image.width() / 2, image.height() - 1), border);
        QCOMPARE(image.pixelColor(image.width() / 2, ui::px(8)), primary ? ink : paper);
        QVERIFY(button->height() >= QFontMetrics(button->font()).height() + ui::px(16));
        const auto checkLabel = [&](const char *state) {
            const auto labeled = button->grab().toImage();
            const auto labelArea =
                    labeled.rect().adjusted(ui::px(12), ui::px(4), -ui::px(12), -ui::px(4));
            const auto label = button->text();
            button->setText({});
            const auto blank = button->grab().toImage();
            button->setText(label);
            QVERIFY2(labeled.copy(labelArea) != blank.copy(labelArea),
                     qPrintable(QString("Button label is invisible: %1 (%2)").arg(name, state)));
        };
        checkLabel("normal");
        button->setDown(true);
        checkLabel("pressed");
        button->setDown(false);
        button->setEnabled(false);
        checkLabel("disabled");
        button->setEnabled(true);
        button->click();
    };
    const auto capture = [&](const QString &scene) {
        const auto directory = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
        if (directory.isEmpty())
            return;
        QVERIFY(QDir().mkpath(directory));
        QVERIFY(view.grab().save(
                directory
                + QString("/library-%1-%2-%3.png").arg(scene, dark ? "dark" : "light").arg(ppi)));
    };
    QCoreApplication::processEvents();
    capture("empty");
    QCOMPARE(view.findChild<QPushButton *>("libraryChooseFolder")->text(),
             strings::get("library.add_folder"));
    checkButton("libraryChooseFolder", false);
    checkButton("libraryOpenBook", true);
    QVERIFY(!view.findChild<QPushButton *>("libraryLeave"));
    QTRY_COMPARE(added, 1);
    QTRY_COMPARE(opened, 1);
    library::Book book;
    book.key = "overflow-test";
    book.title = "The Lantern Keeper";
    index.books.insert(book.key, book);
    view.refresh();
    const auto libraryImage = view.grab().toImage();
    view.findChild<QPushButton *>("libraryMore")->click();
    auto *menu = dynamic_cast<ui::ActionMenu *>(view.findChild<QWidget *>("libraryMoreSheet"));
    QVERIFY(menu && menu->inputBarrier());
    QCOMPARE(menu->geometry(), view.rect());
    QVERIFY(view.rect().contains(menu->card()->geometry()));
    const QRect backdrop(0, 0, ui::px(24), view.height());
    QVERIFY(view.grab().toImage().copy(backdrop) != libraryImage.copy(backdrop));
    for (const auto &item : { qMakePair("libraryMoreAddFolder", ui::ControlIcon::FolderPlus),
                              qMakePair("libraryMoreOpenBook", ui::ControlIcon::Dictionary),
                              qMakePair("libraryMoreFolders", ui::ControlIcon::Folders) }) {
        auto *row = menu->action(item.first);
        QVERIFY(row && row->isVisible());
        const int side = ui::metrics::control::iconSize;
        const QRect iconArea(ui::metrics::chrome::inset, (row->height() - side) / 2, side, side);
        QImage expected(side, side, QImage::Format_ARGB32);
        expected.fill(paper);
        {
            QPainter painter(&expected);
            ui::controlIcon(item.second, ink).paint(&painter, expected.rect());
        }
        QImage empty(side, side, QImage::Format_ARGB32);
        empty.fill(paper);
        QVERIFY(expected != empty);
        const auto labeled = row->grab().toImage();
        QCOMPARE(labeled.copy(iconArea).convertToFormat(QImage::Format_ARGB32), expected);
        const auto text = row->text();
        QVERIFY(!text.isEmpty());
        QCOMPARE(row->accessibleName(), text);
        row->setText({});
        const auto blank = row->grab().toImage();
        row->setText(text);
        const int labelLeft = iconArea.right() + 1 + ui::metrics::chrome::selectorGap;
        const QRect labelArea(labelLeft, 0, row->width() - labelLeft, row->height());
        QVERIFY(labeled.copy(labelArea) != blank.copy(labelArea));
        QCOMPARE(labeled.copy(0, 0, labelLeft, row->height()),
                 blank.copy(0, 0, labelLeft, row->height()));
    }
    // A descender must not move the rest of the label above the icon.
    auto *settings = menu->action("libraryMoreSettings");
    QVERIFY(settings && settings->isVisible());
    const auto image = settings->grab().toImage();
    const int left = ui::metrics::chrome::inset + ui::metrics::control::iconSize
            + ui::metrics::chrome::selectorGap;
    QRect initial;
    for (int y = settings->height() / 4; y < 3 * settings->height() / 4; ++y)
        for (int x = left; x < left + ui::metrics::chrome::labelText / 2; ++x)
            if (qAbs(qGray(image.pixel(x, y)) - paper.red()) > 96)
                initial |= QRect(x, y, 1, 1);
    QVERIFY(!initial.isEmpty());
    QVERIFY(qAbs(initial.top() + initial.bottom() + 1 - settings->height()) <= 3);
    capture("more");
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                      QPoint(ui::px(8), view.height() - ui::px(8)));
    QVERIFY(!menu->isVisible());
    QCOMPARE(added, 1);
    QCOMPARE(opened, 1);
    view.findChild<QPushButton *>("libraryMore")->click();
    QVERIFY(menu->isVisible());
    view.resize(ui::px(1448), ui::px(1072));
    QCoreApplication::processEvents();
    QCOMPARE(menu->geometry(), view.rect());
    QVERIFY(view.rect().contains(menu->card()->geometry()));
    view.findChild<QPushButton *>("libraryMoreFolders")->click();
    QVERIFY(!menu->isVisible());
    capture("folders");
    checkButton("libraryFoldersAdd", true);
    auto *scan = view.findChild<QPushButton *>("libraryFoldersRescan");
    QCOMPARE(scan->text(), strings::get("library.check_books"));
    checkButton("libraryFoldersRescan", false);
    QTRY_COMPARE(added, 2);
    QCOMPARE(rescanned, 1);
    index.books.clear();
    view.refresh();
    QVERIFY(!scan->isVisible());
    index.folders.append(library::Folder{ "/books", "Books" });
    view.refresh();
    QVERIFY(scan->isVisible());
    QCOMPARE(scan->text(), strings::get("library.rescan"));
    view.findChild<QPushButton *>("libraryFoldersBack")->click();

    // The question and explanation share a header that cannot be paged.
    view.resize(ui::px(1480), ui::px(720));
    book.folder = "/books";
    book.title = QString("The Lantern Keeper and the Forgotten Shore ").repeated(30);
    index.books.insert(book.key, book);
    view.refresh();
    auto *pages = dynamic_cast<library::BookPages *>(view.findChild<QWidget *>("libraryPages"));
    QVERIFY(pages);
    pages->holdRequested(book.key);
    auto *remove = view.findChild<QPushButton *>("libraryBookMenuRemove");
    QVERIFY(remove);
    remove->click();
    auto *confirm = view.findChild<QPushButton *>("libraryRemoveConfirm");
    QVERIFY(confirm);
    auto *modal = dynamic_cast<ui::ChoiceModal *>(confirm->parentWidget()->parentWidget());
    QVERIFY(modal && modal->isVisible());
    capture("remove-long-title");
    QVERIFY(modal->titleLabel()->text().contains("The Lantern Keeper"));
    for (auto *button : { modal->secondaryButton(), modal->primaryButton() }) {
        const QRect bounds(button->mapTo(modal, QPoint()), button->size());
        QVERIFY(button->isVisible());
        QVERIFY2(modal->rect().contains(bounds),
                 qPrintable(QString("%1 spans %2..%3 on a %4 px overlay")
                                    .arg(button->objectName())
                                    .arg(bounds.top())
                                    .arg(bounds.bottom())
                                    .arg(modal->height())));
    }
}

void ReaderUiTests::librarySettingsCaptions()
{
    library::Index index;
    library::LibraryView view(index, {});
    enableLibrarySettings(view);
    view.setReaderPreferences({ { "slightly_larger_text", true }, { "default_font_face", "" } });
    view.resize(1072, 1448);
    view.show();
    const auto click = [&](const char *name) {
        auto *button = view.findChild<QAbstractButton *>(name);
        QVERIFY2(button && button->isVisible(), name);
        button->click();
    };
    click("libraryMore");
    click("libraryMoreSettings");
    auto *size =
            dynamic_cast<ui::CaptionButton *>(view.findChild<QPushButton *>("settingsTextSize"));
    QVERIFY(size && size->caption().contains("115"));
    click("settingsSystem");
    auto *sleep =
            dynamic_cast<ui::CaptionButton *>(view.findChild<QPushButton *>("settingsSleepScreen"));
    QVERIFY(sleep && !sleep->isEnabled());
    QCOMPARE(sleep->caption(), strings::get("settings.unsupported_caption"));
    click("settingsTheming");
    auto *dictionary = dynamic_cast<ui::CaptionButton *>(
            view.findChild<QPushButton *>("settingsDictionaryFont"));
    QVERIFY(dictionary);
    QCOMPARE(dictionary->typefacePreview(), QString(defaultFontFace));
    QVERIFY(view.dismiss());
    auto *settings =
            dynamic_cast<library::LibrarySettings *>(view.findChild<QWidget *>("librarySettings"));
    QVERIFY(settings);
    QJsonObject saved;
    settings->save = [&](const QJsonObject &, const QJsonObject &next,
                         std::function<void(bool)> done) {
        saved = next;
        done(true);
    };
    click("settingsDefaults");
    click("settingsRestoreDefaults");
    click("settingsConfirmDefaults");
    auto *bookReset = view.findChild<QAbstractButton *>("settingsRestoreBookDefaults");
    QVERIFY(bookReset && !bookReset->isEnabled());
    click("settingsClose");
    QVERIFY(!saved.isEmpty());
    QVERIFY(!saved.contains("slightly_larger_text"));
    QVERIFY(!saved.contains(appearance::interfaceTextSizeKey));
}

// A trial has no channel picker. Scheduling a check leaves the regular channel alone.
void ReaderUiTests::libraryTrialUpdates()
{
    library::Index index;
    library::LibraryView view(index, {});
    enableLibrarySettings(view);
    QJsonObject preferences{ { "update_channel", "beta" } };
    view.updatePreference = updatePreferencesFor(
            [&] { return preferences; },
            [&](QString key, QJsonValue value) { preferences.insert(key, value); });
    view.updatePreference.trial = true;
    int checked = 0;
    view.checkForUpdate = [&](UpdateChannel channel, UpdateCheckMode mode, UpdateOffer offer) {
        QCOMPARE(channel, UpdateChannel::Trial);
        QCOMPARE(mode, UpdateCheckMode::Manual);
        ++checked;
        offer(QStringLiteral("Current"), {});
    };
    view.resize(1072, 1448);
    view.show();
    const auto click = [&](const char *name) {
        auto *button = view.findChild<QAbstractButton *>(name);
        QVERIFY2(button && button->isVisible(), name);
        button->click();
    };
    click("libraryMore");
    click("libraryMoreSettings");
    click("settingsAbout");
    auto *badge = view.findChild<QLabel *>("aboutOtaTrial");
    QVERIFY(badge && badge->isVisible());
    QCOMPARE(badge->text(), QStringLiteral("OTA TRIAL"));
    click("manageUpdates");
    QVERIFY(!view.findChild<QWidget *>("updateChannels"));
    auto *channel = view.findChild<QWidget *>("trialChannel");
    QVERIFY(channel && channel->isVisible()
            && channel->testAttribute(Qt::WA_TransparentForMouseEvents));
    click("automaticUpdateChecks");
    click("automaticUpdatesDaily");
    QVERIFY(view.updatePreference.automatic());
    click("checkForUpdate");
    QCOMPARE(checked, 1);
    QCOMPARE(preferences.value("update_channel").toString(), QStringLiteral("beta"));
}

void ReaderUiTests::libraryUpdateSettings()
{
    const auto channel = [](const QString &version, const QString &saved = {}) {
        QJsonObject settings;
        if (!saved.isNull())
            settings.insert("update_channel", saved);
        return updateChannelFromPreferences(settings, version);
    };
    QCOMPARE(channel("v1.0-beta.12"), UpdateChannel::Beta);
    QCOMPARE(channel("v1.0-RC.1"), UpdateChannel::Stable);
    QCOMPARE(channel("v1.0-RC.1", "unknown"), UpdateChannel::Stable);
    QCOMPARE(channel("v1.0-RC.1", "beta"), UpdateChannel::Beta);
    QCOMPARE(channel("v1.0-RC.1", "nightly"), UpdateChannel::Nightly);
    QCOMPARE(channel("v1.0-nightly.1992"), UpdateChannel::Beta);
    QCOMPARE(channel("v1.0"), UpdateChannel::Stable);
    QCOMPARE(channel("v1.0.1", "unknown"), UpdateChannel::Stable);
    QCOMPARE(channel("v1.0", "beta"), UpdateChannel::Beta);
    QCOMPARE(channel("v1.0", "nightly"), UpdateChannel::Nightly);
    QCOMPARE(channel("v1.0-RC.1", "stable"), UpdateChannel::Stable);
    QCOMPARE(channel("v1.1-RC.1"), UpdateChannel::Stable);
    QCOMPARE(channel("v1.1-beta.1"), UpdateChannel::Beta);
    QCOMPARE(channel("v1.1-RC.1", "stable"), UpdateChannel::Stable);

    library::Index index;
    library::LibraryView view(index, {});
    enableLibrarySettings(view);
    int installed = 0;
    int checked = 0;
    QJsonObject preferences;
    view.updatePreference = updatePreferencesFor(
            [&] { return preferences; },
            [&](QString key, QJsonValue value) { preferences.insert(key, value); });
    QVERIFY(!view.updatePreference.automatic());
    view.checkForUpdate = [&](UpdateChannel channel, UpdateCheckMode mode, UpdateOffer offer) {
        QCOMPARE(channel, UpdateChannel::Nightly);
        QCOMPARE(mode, UpdateCheckMode::Manual);
        ++checked;
        offer(QStringLiteral("Test APK"), [&] { ++installed; });
    };
    view.resize(1072, 1448);
    view.show();
    view.findChild<QPushButton *>("libraryMore")->click();
    auto *menu = dynamic_cast<ui::ActionMenu *>(view.findChild<QWidget *>("libraryMoreSheet"));
    QVERIFY(menu);
    menu->actions().last()->click();
    view.findChild<QPushButton *>("settingsAbout")->click();
    auto *manage = view.findChild<QPushButton *>("manageUpdates");
    QVERIFY(manage);
    manage->click();
    auto *modal = view.findChild<QWidget *>("updateSettings");
    QVERIFY(modal && modal->isVisible());
    const auto click = [&](const char *name) {
        auto *button = modal->findChild<QAbstractButton *>(name);
        QVERIFY2(button && button->isVisible(), name);
        button->click();
    };
    click("updateChannels");
    const bool stable = view.updatePreference.read() == UpdateChannel::Stable;
    auto *selected = modal->findChild<QAbstractButton *>(stable ? "updateStable" : "updateBeta");
    QVERIFY(selected && selected->isChecked());
    click(stable ? "updateStable" : "updateBeta");
    QCOMPARE(preferences.value("update_channel").toString(),
             stable ? QString("stable") : QString("beta"));
    click("updateChannels");
    click("updateNightly");
    QCOMPARE(preferences.value("update_channel").toString(), QStringLiteral("nightly"));
    click("checkForUpdate");
    QCOMPARE(checked, 1);
    QCOMPARE(installed, 0);
    click("updateNow");
    QCOMPARE(installed, 1);
    QVERIFY(!modal->isVisible());
}

// About opens without a book, keeps its metadata and controls reachable, and unwinds nested Back actions.
void ReaderUiTests::libraryAbout_data()
{
    variants();
}

void ReaderUiTests::libraryAbout()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    for (qreal scale : { 1.0, 1.5 }) {
        ui::setLargeText(scale);
        const auto resetScale = qScopeGuard([] { ui::setLargeText(1); });
        library::Index index;
        library::LibraryView view(index, {});
        enableLibrarySettings(view);
        view.setDark(dark);
        view.resize(ui::px(1072), ui::px(1448));
        view.show();
        int opened = 0;
        view.openBook = [&](const QString &) { ++opened; };
        view.openFile = [&] { ++opened; };
        if (dark)
            view.providerIds = QStringList{ "cbz", "example.reader", "zeta" };
        const auto showAbout = [&] {
            view.findChild<QPushButton *>("libraryMore")->click();
            auto *menu =
                    dynamic_cast<ui::ActionMenu *>(view.findChild<QWidget *>("libraryMoreSheet"));
            QVERIFY(menu);
            QVERIFY(!menu->action("libraryMoreAbout"));
            QCOMPARE(menu->actions().last()->objectName(), QString("libraryMoreSettings"));
            QCOMPARE(menu->actions().last()->accessibleName(), strings::get("settings.title"));
            menu->actions().last()->click();
            QVERIFY(!menu->isVisible());
            view.findChild<QPushButton *>("settingsAbout")->click();
        };
        showAbout();
        auto *about = view.findChild<QWidget *>("librarySettings");
        QVERIFY(about && about->isVisible());
        const auto captureDirectory = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
        if (!captureDirectory.isEmpty() && scale == 1 && ppi == 300) {
            QVERIFY(QDir().mkpath(captureDirectory));
            QVERIFY(view.grab().save(captureDirectory
                                     + (dark ? "/about-dark.png" : "/about-light.png")));
        }
        QWidget referenceHost;
        ui::styleRoot(&referenceHost);
        AboutPage reference(&referenceHost);
        QVERIFY(!reference.findChild<QWidget *>("aboutProvidersHeading"));
        QVERIFY(!reference.findChild<QWidget *>("aboutProvidersBottom"));
        const auto *heading = about->findChild<QLabel *>("aboutProvidersHeading");
        QCOMPARE(bool(heading), dark);
        QCOMPARE(bool(about->findChild<QWidget *>("aboutProvidersBottom")), dark);
        QStringList lines;
        for (auto *line : about->findChildren<QLabel *>("aboutProviderIds"))
            lines.append(line->text());
        QCOMPARE(lines.join(" · "), view.providerIds.join(" · "));
        if (heading)
            QCOMPARE(heading->text(), strings::get("about.providers"));
        const auto version = about->findChild<QLabel *>("aboutVersion")->text();
        QVERIFY(!version.contains("(nightly "));
        if (kobaltCommit[0] != '\0' && kobaltBuildNumber[0] != '\0') {
            auto *details = about->findChild<QLabel *>("aboutCommit");
            QVERIFY(details);
            QCOMPARE(details->text(),
                     QString::fromLatin1(kobaltCommit) + (KOBALT_COMMIT_MODIFIED ? "* · " : " · ")
                             + strings::get("about.build_number")
                                       .arg(QString::fromLatin1(kobaltBuildNumber)));
        }
        AboutPage longId(&referenceHost, {}, { QString(96, 'a') });
        QString displayed;
        for (auto *line : longId.findChildren<QLabel *>("aboutProviderIds")) {
            QVERIFY(line->sizeHint().width() <= ui::metrics::about::ruleWidth);
            displayed += line->text();
        }
        QCOMPARE(displayed, QString(96, 'a'));
        reference.ensurePolished();
        for (const auto *name : { "aboutVersion", "aboutPlatform", "aboutCommit" }) {
            auto *shown = about->findChild<QLabel *>(name);
            auto *expected = reference.findChild<QLabel *>(name);
            QVERIFY(shown && expected);
            QCOMPARE(shown->text(), expected->text());
            QCOMPARE(shown->font(), expected->font());
        }
        for (const auto size :
             { QSize(1072, 1448), QSize(1448, 1072), QSize(600, 1000), QSize(1000, 600) }) {
            view.resize(ui::px(size.width()), ui::px(size.height()));
            QCoreApplication::processEvents();
            QCOMPARE(about->geometry(), view.rect());
            auto *hit = view.childAt(view.rect().center());
            QVERIFY2(hit && (hit == about || about->isAncestorOf(hit)),
                     "About must remain above the empty Library after resizing");
            QCOMPARE(about->palette().color(QPalette::Window), QColor(ui::themeColors(dark).paper));
            auto *body = about->findChild<QWidget *>("about");
            QVERIFY(body);
            auto *clip = about->findChild<QWidget *>("settingsPageClip");
            QVERIFY(clip);
            const auto exposed = [clip](QWidget *widget) {
                return clip->rect().contains(QRect(widget->mapTo(clip, QPoint()), widget->size()));
            };
            auto *next = about->findChild<QPushButton *>("settingsOptionsNext");
            auto *previous = about->findChild<QPushButton *>("settingsOptionsPrevious");
            while (previous->isVisible() && previous->isEnabled())
                previous->click();
            bool versionSeen = false, commitSeen = false, actionSeen = false, buildSeen = false;
            bool providersSeen = !heading;
            for (int turns = 0; turns < 20; ++turns) {
                if (heading)
                    providersSeen |= exposed(about->findChild<QWidget *>("aboutProvidersHeading"))
                            && exposed(about->findChild<QWidget *>("aboutProviderIds"));
                versionSeen |= exposed(about->findChild<QWidget *>("aboutVersion"));
                commitSeen |= exposed(about->findChild<QWidget *>("aboutCommit"));
                actionSeen |= exposed(about->findChild<QWidget *>("openAcknowledgments"));
                buildSeen |= exposed(about->findChild<QWidget *>("aboutVersion"))
                        && exposed(about->findChild<QWidget *>("aboutCommit"));
                if (!next->isVisible() || !next->isEnabled())
                    break;
                view.pageButton(1);
            }
            QVERIFY2(
                    versionSeen && commitSeen && actionSeen && buildSeen && providersSeen,
                    qPrintable(
                            QString("%1x%2 scale %3: version %4, commit %5, action %6; body %7x%8, clip %9x%10")
                                    .arg(size.width())
                                    .arg(size.height())
                                    .arg(scale)
                                    .arg(versionSeen)
                                    .arg(commitSeen)
                                    .arg(actionSeen)
                                    .arg(body->width())
                                    .arg(body->height())
                                    .arg(clip->width())
                                    .arg(clip->height())));
        }
        view.resize(ui::px(1072), ui::px(1448));
        QCoreApplication::processEvents();
        about->findChild<QPushButton *>("openAcknowledgments")->click();
        auto *acknowledgments = about->findChild<QWidget *>("acknowledgments");
        QVERIFY(acknowledgments);
        QVERIFY(acknowledgments->isVisible());
        view.resize(ui::px(1000), ui::px(600));
        QCoreApplication::processEvents();
        acknowledgments->findChild<QPushButton *>("acknowledgment0")->click();
        QVERIFY(acknowledgments->findChild<QWidget *>("licenseText")->isVisible());
        view.resize(ui::px(1072), ui::px(1448));
        QCoreApplication::processEvents();
        view.resize(ui::px(1000), ui::px(600));
        QCoreApplication::processEvents();
        QVERIFY(view.dismiss());
        QVERIFY(acknowledgments->isVisible());
        QVERIFY(!acknowledgments->findChild<QWidget *>("licenseText")->isVisible());
        QVERIFY(view.dismiss());
        QVERIFY(!acknowledgments->isVisible());
        QVERIFY(about->isVisible());
        QVERIFY(about->findChild<QPushButton *>("settingsBack")->isVisible());
        QVERIFY(view.dismiss());
        QVERIFY(about->findChild<QPushButton *>("settingsAbout")->isVisible());
        QVERIFY(view.dismiss());
        QVERIFY(!about->isVisible());
        QVERIFY(!view.dismiss());
        QCOMPARE(opened, 0);
        QVERIFY(index.books.isEmpty() && index.folders.isEmpty());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        showAbout();
        about = view.findChild<QWidget *>("librarySettings");
        about->findChild<QPushButton *>("settingsClose")->click();
        QVERIFY(!about->isVisible());
    }
}

// Checks the list layout: toolbar-to-pager bounds, even row dividers, hit targets to each row's last pixel and the pager's space as books change.
void ReaderUiTests::libraryListFillsPage_data()
{
    variants();
}

void ReaderUiTests::libraryListFillsPage()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    library::Index index;
    index.settings.view = library::View::List;
    for (int i = 0; i < 40; ++i) {
        library::Book book;
        book.key = QString("book-%1").arg(i);
        book.title = QString("An invented book %1").arg(i);
        book.author = "Aven Teral";
        book.series = "The Neralis Cycle";
        index.books.insert(book.key, book);
    }
    library::LibraryView view(index, {});
    view.setDark(dark);
    view.show();
    auto *pages = view.findChild<QWidget *>("libraryPages");
    auto *counter = view.findChild<QLabel *>("libraryPage");
    QVERIFY(pages && counter);
    auto *pager = counter->parentWidget();
    QString opened;
    view.openBook = [&](const QString &key) { opened = key; };
    for (const auto size : { QSize(1072, 1448), QSize(1448, 1072), QSize(1072, 1451) }) {
        view.resize(ui::px(size.width()), ui::px(size.height()));
        QCoreApplication::processEvents();
        QCOMPARE(pages->y(),
                 int(ui::metrics::chrome::actionHeight)
                         + int(ui::metrics::chrome::toolStripHeight));
        QVERIFY(pager->isVisible());
        QCOMPARE(pages->geometry().bottom() + 1, pager->y());
        const auto image = pages->grab().toImage();
        const auto divider = ui::dividerColor(pages);
        QVector<int> boundaries{ 0 };
        for (int y = 0; y < image.height(); ++y)
            if (image.pixelColor(0, y) == divider
                && (y + 1 == image.height() || image.pixelColor(0, y + 1) != divider))
                boundaries.append(y + 1);
        QVERIFY(boundaries.size() > 2);
        QCOMPARE(boundaries.last(), image.height());
        int shortest = image.height(), tallest = 0;
        for (int i = 1; i < boundaries.size(); ++i) {
            const int height = boundaries[i] - boundaries[i - 1];
            shortest = qMin(shortest, height);
            tallest = qMax(tallest, height);
            opened.clear();
            // Even the final pixel of each row belongs to that row.
            QTest::mouseClick(pages, Qt::LeftButton, Qt::NoModifier, QPoint(1, boundaries[i] - 1));
            QVERIFY(!opened.isEmpty());
        }
        QVERIFY(tallest - shortest <= 1);
        const auto directory = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(view.grab().save(directory
                                     + QString("/library-list-%1-%2-%3x%4.png")
                                               .arg(dark ? "dark" : "light")
                                               .arg(ppi)
                                               .arg(size.width())
                                               .arg(size.height())));
        }
    }
    // A landscape phone pages four books at a time. Every cell, including
    // the right column, opens its own book in reading order.
    view.resize(ui::px(1480), ui::px(720));
    QCoreApplication::processEvents();
    QCOMPARE(counter->text(), strings::get("navigation.page_count").arg(1).arg(10));
    const auto sorted = library::arrange(index, { index.settings.sort, library::Filter::All, {} });
    for (int page = 0; page < 2; ++page) {
        for (int i = 0; i < 4; ++i) {
            opened.clear();
            QTest::mouseClick(pages, Qt::LeftButton, Qt::NoModifier,
                              QPoint((2 * (i % 2) + 1) * pages->width() / 4,
                                     (2 * (i / 2) + 1) * pages->height() / 4));
            QCOMPARE(opened, sorted.at(page * 4 + i)->key);
        }
        if (page == 0)
            view.pageButton(1);
    }
    // Five rows fit without a pager here, but not with its old space
    // still reserved. Removing books must reclaim that space immediately.
    view.resize(ui::px(1072), ui::px(1400));
    while (index.books.size() > 5) {
        auto last = index.books.end();
        index.books.erase(--last);
    }
    view.refresh();
    QTRY_VERIFY(!pager->isVisible());
    QCOMPARE(pages->geometry().bottom(), view.height() - 1);
    library::Book sixth;
    sixth.key = "another-book";
    sixth.title = "Another invented book";
    index.books.insert(sixth.key, sixth);
    view.refresh();
    QTRY_VERIFY(pager->isVisible());
    QCOMPARE(counter->text(), strings::get("navigation.page_count").arg(1).arg(2));
    QCOMPARE(pages->geometry().bottom() + 1, pager->y());
}

// Checks that the startup widget and system-bar bands follow the Library palette through repeated theme changes.
void ReaderUiTests::libraryThemeSurface_data()
{
    variants();
}

void ReaderUiTests::libraryThemeSurface()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    QWidget host;
    host.setAutoFillBackground(true);
    host.setPalette(ui::readerPalette(host.palette(), !dark));
    host.resize(600, 800);
    host.setContentsMargins(0, 60, 0, 40);
    shell::StartScreen start(test::makeHostPresentation, store, {}, &host);
    start.setGeometry(host.contentsRect());
    host.show();
    start.show();
    for (bool next : { dark, !dark, dark }) {
        start.setDark(next);
        const auto paper = ui::themeColors(next).paper;
        QCOMPARE(start.library()->palette().color(QPalette::Window), paper);
        QCOMPARE(start.palette().color(QPalette::Window), paper);
        host.setPalette(start.palette());
        QCoreApplication::processEvents();
        QCOMPARE(host.grab().toImage().pixelColor(2, 2), paper);
        QCOMPARE(host.grab().toImage().pixelColor(2, host.height() - 2), paper);
    }
}

// A resize burst repairs the current canvas once and keeps explicit disables.
void ReaderUiTests::libraryCanvasChildUpdates()
{
    QWidget host, original, replacement;
    QWidget inherited(&replacement), disabled(&replacement), nested(&disabled);
    // Reproduce an inherited disable left over after the parent resumed.
    inherited.setAttribute(Qt::WA_UpdatesDisabled);
    disabled.setUpdatesEnabled(false);
    QVERIFY(!inherited.updatesEnabled() && !nested.updatesEnabled());

    bool pending = false;
    bool pendingAtLookup = true;
    int calls = 0;
    QWidget *current = &original;
    const auto resolve = [&] {
        pendingAtLookup = pending;
        ++calls;
        return current;
    };
    shell::deferChildUpdateRepair(&host, pending, resolve);
    shell::deferChildUpdateRepair(&host, pending, resolve);
    QVERIFY(pending);
    QCOMPARE(calls, 0);
    current = &replacement;
    QTRY_VERIFY(inherited.updatesEnabled());
    QCOMPARE(calls, 1);
    QVERIFY(!pendingAtLookup);
    QVERIFY(!pending);
    QVERIFY(!disabled.updatesEnabled() && !nested.updatesEnabled());

    current = nullptr;
    shell::deferChildUpdateRepair(&host, pending, resolve);
    QTRY_VERIFY(!pending);
    QCOMPARE(calls, 2);
}

// Checks that window size, safe-area margins, the Library canvas and its system-bar rules follow portrait, landscape and cutout surfaces.
void ReaderUiTests::libraryCanvasFollowsViewport_data()
{
    variants();
}

void ReaderUiTests::libraryCanvasFollowsViewport()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    QWidget window;
    window.setWindowFlag(Qt::ExpandedClientAreaHint);
    auto *layout = new QStackedLayout(&window);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *start = new shell::StartScreen(test::makeHostPresentation, store, {}, nullptr, {},
                                         QGraphicsItem::NoCache);
    start->setDark(dark);
    start->setLibrarySystemBarBorders(true);
    layout->addWidget(start);
    // Reproduce a landscape Qt window inside a portrait Android surface.
    window.show();
    window.resize(1680, 1264);
    auto *canvas = start->libraryCanvas();
    auto *view = start->library();
    QCOMPARE(view->graphicsProxyWidget()->cacheMode(), QGraphicsItem::NoCache);
    canvas->setRasterScale(.5);
    canvas->setRasterScale(1);
    QCOMPARE(view->graphicsProxyWidget()->cacheMode(), QGraphicsItem::NoCache);
    for (const auto pixels :
         { QSize(1264, 1680), QSize(1680, 1264), QSize(1264, 1680), QSize(600, 400) }) {
        const int side = pixels.width() > pixels.height() ? 84 : 0;
        const bool rightCutout = side && pixels.width() == 600;
        const QMargins safePixels(rightCutout ? 0 : side, 84, rightCutout ? side : 0, 78);
        shell::fitWindowToSurface(window, pixels, safePixels);
        const auto ratio = window.devicePixelRatioF();
        QCOMPARE(window.size(),
                 QSize(qRound(pixels.width() / ratio), qRound(pixels.height() / ratio)));
        QCOMPARE(window.contentsMargins(),
                 QMargins(qCeil(side / ratio), qCeil(84 / ratio), qCeil(side / ratio),
                          qCeil(78 / ratio)));
        QVERIFY(!window.testAttribute(Qt::WA_ContentsMarginsRespectsSafeArea));
        QVERIFY(shell::contentFitsSurface(window, pixels - QSize(2 * side, 84 + 78)));
        QVERIFY(!shell::contentFitsSurface(window, pixels));
        QWidget readerWindow;
        shell::fitWindowToSurface(readerWindow, pixels, QMargins(side, 0, side, 0));
        QCOMPARE(window.contentsRect().left(), readerWindow.contentsRect().left());
        QCOMPARE(window.contentsRect().right(), readerWindow.contentsRect().right());
        QCoreApplication::processEvents();
        QCOMPARE(start->geometry(), window.contentsRect());
        QTRY_COMPARE(view->size(), canvas->pixelSize());
        QVERIFY(canvas->viewport()->y() > 0);
        QVERIFY(canvas->viewport()->geometry().bottom() < canvas->height() - 1);
        const auto frame = canvas->grab().toImage();
        const int paper = qGray(view->palette().color(QPalette::Window).rgb());
        const int rule = qGray(view->palette().color(QPalette::Mid).rgb());
        const int bottomRows =
                qCeil((canvas->height() - canvas->viewport()->geometry().bottom() - 1)
                      * frame.devicePixelRatio());
        // Qt antialiases the frame at fractional display scales. Every
        // pixel must still carry the rule across the whole header width.
        for (int x = 0; x < frame.width(); ++x) {
            QVERIFY(qAbs(qGray(frame.pixel(x, 0)) - paper) >= qAbs(rule - paper) / 2);
            // The final image row can cover only part of a logical pixel.
            // Measure the rule within the actual bottom frame strip.
            int contrast = 0;
            for (int y = frame.height() - bottomRows; y < frame.height(); ++y)
                contrast = qMax(contrast, qAbs(qGray(frame.pixel(x, y)) - paper));
            QVERIFY(contrast >= qAbs(rule - paper) / 2);
        }
        QCOMPARE(canvas->sceneRect().size().toSize(), canvas->pixelSize());
        const auto *more = view->findChild<QWidget *>("libraryMore");
        QVERIFY(more);
        QVERIFY(view->rect().contains(more->geometry()));
        const auto visible = QRectF(QPointF(), canvas->viewport()->size());
        // Fractional display scales round the scene to a physical pixel.
        const auto pixel = 1.0 / ratio;
        QVERIFY(visible.adjusted(-pixel, -pixel, pixel, pixel)
                        .contains(canvas->viewportTransform().mapRect(QRectF(more->geometry()))));
        const auto *button = view->findChild<QPushButton *>("libraryChooseFolder");
        QVERIFY(button);
        const QRect area(button->mapTo(view, QPoint()), button->size());
        QVERIFY(area.left() >= 0 && area.right() < view->width());
        const auto *empty = view->findChild<QScrollArea *>("libraryEmpty");
        QVERIFY(empty);
        const auto center = empty->viewport()->mapTo(view, empty->viewport()->rect().center());
        QVERIFY(qAbs(area.center().x() - center.x()) <= 1);
    }
    // Insets change when entering/leaving a book even if surface size stays
    // the same. Cold launch must reserve them without a fullscreen toggle.
    const auto pixels = QSize(1264, 1680);
    shell::fitWindowToSurface(window, pixels, {});
    QCOMPARE(window.contentsMargins(), QMargins());
    QCoreApplication::processEvents();
    QCOMPARE(start->geometry(), window.rect());
    shell::fitWindowToSurface(window, pixels, QMargins(0, 84, 0, 78));
    QCoreApplication::processEvents();
    QCOMPARE(start->geometry(), window.contentsRect());
    QVERIFY(start->y() > 0);
    const auto previous = window.size();
    shell::fitWindowToSurface(window, QSize(0, 1680));
    shell::fitWindowToSurface(window, QSize(-1, -1));
    QCOMPARE(window.size(), previous);
    start->showOpening();
    QVERIFY(!canvas->isVisible());
    QCOMPARE(start->openingCanvas()->scene()->items().last()->cacheMode(), QGraphicsItem::NoCache);
    start->showLibrary();
    QVERIFY(canvas->isVisible());
    start->setLibrarySystemBarBorders(false);
    QTRY_COMPARE(canvas->viewport()->y(), 0);
    QCOMPARE(canvas->viewport()->height(), canvas->height());
}

// Checks that onboarding heading ink clears the label edges, with scrolling only on short screens.
void ReaderUiTests::libraryOnboardingLayout_data()
{
    variants();
}

void ReaderUiTests::libraryOnboardingLayout()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    library::Index index;
    library::LibraryView view(index, {});
    view.setDark(dark);
    view.show();
    auto *empty = view.findChild<QScrollArea *>("libraryEmpty");
    QVERIFY(empty);
    for (const auto size : { QSize(1072, 1448), QSize(1448, 1072), QSize(600, 400) }) {
        view.resize(ui::px(size.width()), ui::px(size.height()));
        QCoreApplication::processEvents();
        if (size.height() >= 1072)
            QTRY_COMPARE(empty->verticalScrollBar()->maximum(), 0);
        else
            QTRY_VERIFY(empty->verticalScrollBar()->maximum() > 0);
        QCOMPARE(empty->horizontalScrollBar()->maximum(), 0);
        auto *heading = view.findChild<QLabel *>("libraryEmptyTitle");
        QVERIFY(heading);
        const auto headingImage = heading->grab().toImage().convertToFormat(QImage::Format_RGB32);
        const QColor paper = dark ? Qt::black : Qt::white;
        // Italic ink can extend past its advance and line metrics. Keep
        // a clear edge around the label so its glyphs cannot be clipped.
        const int guard = qMax(1, ui::px(2));
        for (int y = 0; y < headingImage.height(); ++y)
            for (int x = 0; x < headingImage.width(); ++x)
                if (x < guard || x >= headingImage.width() - guard || y < guard
                    || y >= headingImage.height() - guard)
                    QCOMPARE(headingImage.pixelColor(x, y), paper);
        for (const auto *name : { "libraryOpenBook", "libraryChooseFolder" }) {
            auto *button = view.findChild<QPushButton *>(name);
            QVERIFY(button && button->isVisible());
            QVERIFY(button->width()
                    >= QFontMetrics(button->font()).horizontalAdvance(button->text()) + ui::px(24));
            QVERIFY(button->parentWidget()->rect().contains(button->geometry()));
        }
        const auto directory = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(view.grab().save(directory
                                     + QString("/library-onboarding-%1-%2-%3x%4.png")
                                               .arg(dark ? "dark" : "light")
                                               .arg(ppi)
                                               .arg(size.width())
                                               .arg(size.height())));
        }
    }
}

// A book whose file is gone is labelled in both views and can still be opened or removed.
void ReaderUiTests::libraryUnavailableBook()
{
    ui::setDensity(300);
    library::Index index;
    library::Book book;
    book.key = "/stick/book.epub";
    book.title = "Invented River";
    book.author = "A. Writer";
    book.opened = 1;
    book.percent = 40;
    index.books.insert(book.key, book);
    const auto capture = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
    for (const auto mode : { library::View::List, library::View::Grid }) {
        index.settings.view = mode;
        QImage images[2];
        for (const bool unavailable : { false, true }) {
            index.books[book.key].unavailable = unavailable;
            library::LibraryView view(index, {});
            view.resize(ui::px(1072), ui::px(1448));
            view.show();
            auto *pages = view.findChild<QWidget *>("libraryPages");
            QVERIFY(pages && pages->isVisible());
            images[unavailable] = pages->grab().toImage();
            if (unavailable && !capture.isEmpty())
                QVERIFY(view.grab().save(capture
                                         + (mode == library::View::List
                                                    ? "/library-unavailable-list.png"
                                                    : "/library-unavailable-grid.png")));
        }
        QVERIFY(images[0] != images[1]);
    }
    index.books[book.key].unavailable = true;
    const QWidget theme;
    const auto header = library::BookPages::menuHeader(index.books[book.key], {}, &theme);
    QVERIFY(header.caption.contains(strings::get("library.status_unavailable")));
}

// Checks that the scan caption never overlaps the six-square indicator or its trailing gap.
void ReaderUiTests::libraryScanCaption_data()
{
    variants();
}

void ReaderUiTests::libraryScanCaption()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    library::Index index;
    library::LibraryView view(index, {});
    view.resize(ui::px(1072), ui::px(1448));
    view.setDark(dark);
    view.show();
    view.setScanning(true, 4);
    QCoreApplication::processEvents();
    auto *progress =
            dynamic_cast<ui::LoadingIndicator *>(view.findChild<QWidget *>("libraryScanProgress"));
    auto *sort = view.findChild<QPushButton *>("librarySort");
    QVERIFY(progress && sort);
    QTRY_VERIFY(progress->isVisible() && sort->isVisible());
    const auto image = sort->grab().toImage();
    const QColor paper = dark ? Qt::black : Qt::white;
    // The scan caption is enough while the first rows are still pending.
    // The grid paints its own empty-folder message outside the onboarding panel.
    auto *pages = view.findChild<QWidget *>("libraryPages");
    QVERIFY(pages && pages->isVisible());
    const auto grid = pages->grab().toImage();
    auto blank = grid;
    blank.fill(paper);
    QVERIFY(grid == blank);
    // Render the caption without its sibling indicator. The indicator and
    // the padding after it must contain no caption pixels in any frame.
    const int right = progress->geometry().right() + ui::px(24);
    int inkAfter = 0;
    for (int y = ui::px(8); y < image.height() - ui::px(8); ++y)
        for (int x = 0; x < image.width(); ++x) {
            if (x <= right)
                QCOMPARE(image.pixelColor(x, y), paper);
            else
                inkAfter += image.pixelColor(x, y) != paper;
        }
    QVERIFY(inkAfter > 20);
    view.setScanning(false, 99);
    QVERIFY(!progress->isVisible());
    QVERIFY(pages->grab().toImage() != blank);
    const auto directory = qEnvironmentVariable("KOBALT_CAPTURE_MODALS");
    if (!directory.isEmpty()) {
        view.setScanning(true, 99);
        QTRY_VERIFY(progress->isVisible());
        QTest::qWait(50);
        QVERIFY(QDir().mkpath(directory));
        QVERIFY(view.grab().save(
                directory
                + QString("/library-scan-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi)));
    }
}
