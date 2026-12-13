#include "reader_ui.h"
#include "app/reader/settings/controls/connections_cell.h"
#include "app/reader/settings/connections.h"
#include "platform/api/reader_host_services.h"
#include "support/strings.h"
#include "ui/controls/options/described_option.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/panel_timing.h"
#include "ui/style/scale.h"
#include <QImage>
#include <QTest>

using namespace kobalt;

// Connections rows stay busy until the host reports, the header cell shows three Wi-Fi states,
// and only firmware 4 couples the radios.
void ReaderUiTests::connectionsBusyState()
{
    QList<QPair<QByteArray, bool>> switches;
    bool bluetoothPaintFinished = false;
    bool bluetoothPaintFinishedAtSwitch = false;
    bool accept = true;
    RadioCapabilities capabilities{ true, true, true };
    ReaderHostServices services;
    services.hardware.radios = [&] { return capabilities; };
    services.hardware.setWifi = [&](bool on) {
        switches.append({ "wifi", on });
        return accept;
    };
    services.hardware.setBluetooth = [&](bool on) {
        bluetoothPaintFinishedAtSwitch = bluetoothPaintFinished;
        switches.append({ "bluetooth", on });
        return accept;
    };
    QWidget window;
    window.resize(ui::px(1072), ui::px(1448));
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    reader::Connections connections(&window, services.hardware.radioControls());
    connections.deadlineMs = 100;
    WifiStatus wifiOn;
    wifiOn.enabled = true;
    const auto reported = [&](bool wifi, bool bluetooth) {
        connections.wifiChanged(wifi ? wifiOn : WifiStatus{});
        connections.bluetoothChanged({ bluetooth, false });
    };
    // Neither class has Q_OBJECT, so findChild() looks for widgets.
    const auto findSheet = [&] {
        return dynamic_cast<ui::ModalOverlay *>(window.findChild<QWidget *>("connectionsSheet"));
    };
    const auto findRow = [](QWidget *sheet, const char *name) {
        return dynamic_cast<ui::DescribedOption *>(sheet->findChild<QWidget *>(name));
    };
    ui::DescribedOption *wifiRow = nullptr, *bluetoothRow = nullptr;
    const auto openSheet = [&] {
        connections.open(&window);
        auto *sheet = findSheet();
        QVERIFY(sheet);
        wifiRow = findRow(sheet, "connectionsWifi");
        bluetoothRow = findRow(sheet, "connectionsBluetooth");
        QVERIFY(wifiRow && bluetoothRow);
        QCoreApplication::processEvents();
    };
    // The header cell draws each radio off, on without a network or
    // device, and connected differently.
    reader::ConnectionsCell cell(&window);
    connections.attach(&cell);
    cell.resize(cell.sizeHint());
    cell.show();
    const auto distinct = [](const QVector<QImage> &states) {
        return states[0] != states[1] && states[1] != states[2] && states[0] != states[2];
    };
    QVector<QImage> wifiStates, bluetoothStates;
    reported(false, false);
    wifiStates.append(cell.grab().toImage());
    bluetoothStates.append(wifiStates.first());
    for (const bool connected : { false, true }) {
        WifiStatus status = wifiOn;
        status.connected = connected;
        connections.wifiChanged(status);
        wifiStates.append(cell.grab().toImage());
        connections.wifiChanged({});
        connections.bluetoothChanged({ true, connected });
        bluetoothStates.append(cell.grab().toImage());
        connections.bluetoothChanged({});
    }
    QVERIFY(distinct(wifiStates) && distinct(bluetoothStates));
    cell.hide();

    // Firmware 4: Bluetooth on turns Wi-Fi on too, so both rows are busy
    // until each radio reports.
    reported(false, false);
    const auto closedCell = cell.grab().toImage();
    openSheet();
    QCOMPARE(bluetoothRow->descriptionText(), strings::get("connections.bluetooth_turns_on_wifi"));
    // The rows are busy before the host is asked, because the host can
    // block the GUI thread while it switches.
    QTest::mouseClick(bluetoothRow, Qt::LeftButton);
    QVERIFY(switches.isEmpty());
    QVERIFY(bluetoothRow->busy() && wifiRow->busy());
    ui::afterNextPaint(bluetoothRow, [&] { bluetoothPaintFinished = true; });
    QTRY_COMPARE(switches, (QList<QPair<QByteArray, bool>>{ { "bluetooth", true } }));
    QVERIFY(bluetoothPaintFinishedAtSwitch);
    QVERIFY(bluetoothRow->busy() && wifiRow->busy());
    QVERIFY(bluetoothRow->isChecked() && wifiRow->isChecked());
    QCOMPARE(wifiRow->descriptionText(), strings::get("connections.turning_on"));
    // A tap on a busy row starts nothing.
    QTest::mouseClick(bluetoothRow, Qt::LeftButton);
    QTest::mouseClick(wifiRow, Qt::LeftButton);
    QCoreApplication::processEvents();
    QCOMPARE(switches.size(), 1);
    reported(true, false);
    QVERIFY(!wifiRow->busy() && wifiRow->isChecked());
    QVERIFY(bluetoothRow->busy());
    reported(true, true);
    QVERIFY(!bluetoothRow->busy() && bluetoothRow->isChecked());
    QCOMPARE(bluetoothRow->descriptionText(), strings::get("connections.bluetooth_not_connected"));
    QCOMPARE(cell.grab().toImage(), closedCell);
    connections.dismiss();
    QVERIFY(cell.grab().toImage() != closedCell);
    QTRY_VERIFY(!findSheet());
    openSheet();

    // Wi-Fi off leaves Bluetooth alone. A change that the host never
    // reports ends at the deadline and shows the reported state.
    switches.clear();
    QTest::mouseClick(wifiRow, Qt::LeftButton);
    QVERIFY(wifiRow->busy() && !wifiRow->isChecked() && !bluetoothRow->busy());
    QTRY_COMPARE(switches, (QList<QPair<QByteArray, bool>>{ { "wifi", false } }));
    QTRY_VERIFY(!wifiRow->busy());
    QVERIFY(wifiRow->isChecked());

    // A switch that the host refuses ends at once.
    accept = false;
    QTest::mouseClick(wifiRow, Qt::LeftButton);
    QTRY_VERIFY(!wifiRow->busy() && wifiRow->isChecked());
    reported(false, false);
    QTest::mouseClick(bluetoothRow, Qt::LeftButton);
    QTRY_VERIFY(!bluetoothRow->busy() && !bluetoothRow->isChecked());
    QVERIFY(!wifiRow->busy() && !wifiRow->isChecked());
    accept = true;

    // Firmware 6: the radios are separate. New capabilities rebuild the sheet.
    capabilities.bluetoothTurnsOnWifi = false;
    connections.refresh();
    QTRY_VERIFY(!findSheet());
    openSheet();
    QCOMPARE(bluetoothRow->descriptionText(), strings::get("common.off"));
    switches.clear();
    QTest::mouseClick(bluetoothRow, Qt::LeftButton);
    QTRY_COMPARE(switches, (QList<QPair<QByteArray, bool>>{ { "bluetooth", true } }));
    QVERIFY(bluetoothRow->busy() && !wifiRow->busy() && !wifiRow->isChecked());

    // Without Bluetooth the sheet has only the Wi-Fi row.
    capabilities = { true, false, false };
    connections.refresh();
    QTRY_VERIFY(!findSheet());
    connections.open(&window);
    auto *sheet = findSheet();
    QVERIFY(sheet && findRow(sheet, "connectionsWifi"));
    QVERIFY(!findRow(sheet, "connectionsBluetooth"));
    connections.dismiss();
    QTRY_VERIFY(!findSheet());

    // A host may advertise both radios but lack a switch for one of them.
    capabilities = { true, true, false };
    auto noWifi = services.hardware.radioControls();
    noWifi.setWifi = {};
    reader::Connections unavailable(&window, noWifi);
    QVERIFY(!unavailable.available());
    unavailable.open(&window);
    QVERIFY(!findSheet());

    auto noBluetooth = services.hardware.radioControls();
    noBluetooth.setBluetooth = {};
    reader::Connections wifiOnly(&window, noBluetooth);
    QVERIFY(wifiOnly.available());
    wifiOnly.open(&window);
    sheet = findSheet();
    QVERIFY(sheet && findRow(sheet, "connectionsWifi"));
    QVERIFY(!findRow(sheet, "connectionsBluetooth"));
}
