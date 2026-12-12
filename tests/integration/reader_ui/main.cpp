#include "reader_ui.h"
#include "tests/support/reader_inputs.h"
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QLocale>
#include <QTest>

using namespace kobalt;

void ReaderUiTests::variants()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("ppi");
    for (bool dark : { false, true })
        for (int ppi : { 300, 212 }) {
            const auto name = QString("%1-%2").arg(dark ? "dark" : "light").arg(ppi);
            QTest::newRow(qPrintable(name)) << dark << ppi;
        }
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    if (QGuiApplication::platformName() != "minimal")
        return 2;
    app.setStyle("Fusion");
    auto &assets = test::readerAssets();
    if (!assets.available() || !ui::initializeInterfaceFonts(assets))
        return 2;
    ui::setDensity(300);
    app.setFont(ui::interfaceFont());
    ReaderUiTests tests;
    return QTest::qExec(&tests, argc, argv);
}
