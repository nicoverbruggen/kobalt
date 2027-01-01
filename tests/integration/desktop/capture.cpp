#include "ui/dialogs/modal_overlay.h"
#include "fixture.h"
#include "support/screenshot_gallery.h"

namespace desktop_tests {
QString screenshotDevice(int preset)
{
    return preset ? test::screenshotDevices().at(preset - 1) : QString("fill");
}

void screenshotVariants()
{
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("dark");
    const bool all = !captureDirectory.isEmpty()
            || qEnvironmentVariableIntValue("KOBALT_TEST_ALL_VARIANTS") == 1;
    const QStringList representative{
        "1-light", "1-large", "2-dark", "3-light", "4-dark", "5-light"
    };
    for (int preset : { 1, 2, 3, 4, 5 })
        for (const auto &theme : test::screenshotThemes(screenshotDevice(preset))) {
            const auto tag = QString::number(preset) + '-' + theme;
            if (all || representative.contains(tag))
                QTest::newRow(qPrintable(tag)) << preset << (theme == "dark");
        }
}

QString screenshotTheme(bool dark)
{
    return largeTextVariant() ? "large" : dark ? "dark" : "light";
}

QSize screenshotSize(int preset)
{
    // The phone keeps its camera band outside the reader in landscape.
    return preset == 2    ? QSize(1264, 1680)
            : preset == 3 ? QSize(720, 1600)
            : preset == 4 ? QSize(1448, 1072)
            : preset == 5 ? QSize(1480, 720)
                          : QSize(1072, 1448);
}

QSize librarySize(int preset)
{
    return screenshotSize(preset) - QSize(0, preset == 3 ? 60 : 0);
}

QString screenshotVariant(int preset, bool dark)
{
    return screenshotDevice(preset) + '-' + screenshotTheme(dark);
}

bool hasText(const QImage &source)
{
    const auto image = source.convertToFormat(QImage::Format_ARGB32);
    int paper = 0, ink = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(row[x]) != 255) {
                continue;
            }
            paper += qGray(row[x]) > 180;
            ink += qGray(row[x]) < 80;
        }
    }
    return paper > 100 && ink > 100;
}

QRect returnInkBounds(const QImage &image, const QRect &area, bool lightInk)
{
    QRect bounds;
    const auto clipped = area.intersected(image.rect());
    for (int y = clipped.top(); y <= clipped.bottom(); ++y)
        for (int x = clipped.left(); x <= clipped.right(); ++x) {
            const auto pixel = image.pixel(x, y);
            if (qAlpha(pixel) > 128 && (lightInk ? qGray(pixel) > 128 : qGray(pixel) < 128))
                bounds |= QRect(x, y, 1, 1);
        }
    return bounds;
}

bool visibleReturnCaption(const QImage &button, const QLabel *title, const QColor &color)
{
    const auto area = title->contentsRect().translated(title->pos()).intersected(button.rect());
    int ink = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            ink += button.pixelColor(x, y) == color;
    return ink > 4;
}

bool writeCaptureRecord()
{
    QSaveFile record(captureDirectory + "/part.json");
    const auto json = QJsonDocument(captures).toJson();
    return record.open(QIODevice::WriteOnly) && record.write(json) == json.size()
            && record.commit();
}

bool capture(Fixture &fixture, const QString &name, QWidget *nativeScreen, CaptureTiming timing)
{
    if (captureDirectory.isEmpty())
        return true;
    const auto parts =
            QRegularExpression(
                    "^(fill|six-inch|seven-inch|phone|six-inch-landscape|phone-landscape)-(light|dark|large)-(.*)$")
                    .match(name);
    if (!parts.hasMatch())
        return false;
    if (!captureOnly.isEmpty() && !captureOnly.contains(parts.captured(3))
        && !captureOnly.contains("@" + test::screenshotIdentity(parts.captured(3)).first))
        return true;
    // Activity's book lists load their covers in the background.
    for (const char *list : { "activityBooks", "activityHidden", "activityCopies" })
        if (auto *books = fixture.widget(list); books && books->isVisible()) {
            QElapsedTimer waited;
            waited.start();
            while (books->property("activity_covers_pending").toInt() > 0
                   && waited.elapsed() < 10000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            if (books->property("activity_covers_pending").toInt() > 0)
                return false;
        }
    // Stats loads the Activity row's summary in the background.
    if (auto *row = fixture.widget("graphActivity"); row && row->isVisible()) {
        QElapsedTimer waited;
        waited.start();
        while (row->accessibleDescription().isEmpty() && waited.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (row->accessibleDescription().isEmpty())
            return false;
    }
    // Model state and visibility can settle before queued layouts and proxy
    // cache updates. Deliver those updates before rendering the visible frame.
    if (timing == CaptureTiming::AfterEvents)
        QCoreApplication::processEvents();
    const auto destination = captureDirectory + '/' + name + ".png";
    QWidget *surface = nativeScreen ? nativeScreen : fixture.window.readerWindow();
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    // The start screen keeps its Library page current behind the reader.
    if (!nativeScreen && start && start->isVisible() && start->libraryShown())
        surface = start->library();
    int preset = fixture.window.findChild<QComboBox *>("desktopScreenPicker")->currentIndex();
    if (fixture.window.findChild<QAction *>("desktopRotateDevice")->isChecked()) {
        if (preset == 1)
            preset = 4;
        else if (preset == 3)
            preset = 5;
    }
    const QSize expected = screenshotSize(preset);
    // A turned phone letterboxes its camera side, as the phone landscape profile does.
    const QSize turned = preset == 3 ? screenshotSize(5) : expected.transposed();
    // The phone's Library starts below the camera band, as it starts below
    // Android's status bar. The capture shows the band in the Library's paper.
    const int band =
            start && surface == start->library() ? expected.height() - surface->height() : 0;
    if (!surface || !surface->isVisible() || (preset < 1 || preset > 5) || band < 0
        || (band && preset != 3)
        || (surface->size() + QSize(0, band) != expected && surface->size() != turned)) {
        qCritical() << "Screenshot surface does not have the native reader dimensions:" << name
                    << "actual" << (surface ? surface->size() : QSize()) << "expected" << expected
                    << "visible" << (surface && surface->isVisible());
        return false;
    }
    for (auto *child : surface->findChildren<QWidget *>()) {
        auto *modal = dynamic_cast<ui::ModalOverlay *>(child);
        if (!modal || !modal->isVisible())
            continue;
        auto *card = modal->card();
        if (!surface->rect().contains(QRect(card->mapTo(surface, QPoint()), card->size()))) {
            qCritical() << "Modal card extends outside the captured screen:" << name
                        << modal->objectName();
            return false;
        }
    }
    QImage pixels(surface->size() + QSize(0, band), QImage::Format_ARGB32_Premultiplied);
    pixels.fill(band ? surface->palette().color(QPalette::Window) : QColor(Qt::transparent));
    surface->render(&pixels, QPoint(0, band));
    if (auto *button = surface->findChild<QPushButton *>("readingMenuReturn")) {
        if (button->isVisible()
            && QRegularExpression(
                       "^(six-inch|seven-inch|phone|six-inch-landscape|phone-landscape)-(light|dark|large)-menu(-return-pressed)?$")
                       .match(name)
                       .hasMatch()) {
            auto *title = button->findChild<QLabel *>("readingMenuReturnTitle");
            const auto at = button->mapTo(surface, QPoint());
            const auto rendered = pixels.copy(QRect(at, button->size()));
            const auto &colors = ui::themeColors(button);
            const bool pressed = button->isDown();
            if (rendered.pixelColor(5, 5) != (pressed ? colors.ink : colors.paper) || !title
                || !visibleReturnCaption(rendered, title, pressed ? colors.paper : colors.ink)) {
                qCritical() << "Return control is not visible in the composed screenshot:" << name;
                return false;
            }
        }
    }
    // Density describes the saved screen. It must not change Qt's paint-device
    // metrics while rendering the already laid-out production widget.
    pixels.setDotsPerMeterX(qRound(300 / 0.0254));
    pixels.setDotsPerMeterY(qRound(300 / 0.0254));
    if (!pixels.save(destination))
        return false;
    const QImage image(destination);
    QFile file(destination);
    if (image.isNull() || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto identity = test::screenshotIdentity(parts.captured(3));
    if (test::screenshotTitle(identity.first, captureBook).isEmpty()) {
        qCritical().noquote() << "Screenshot has no gallery title:" << identity.first;
        return false;
    }
    for (const auto &value : captures)
        if (value.toObject()["file"].toString() == name + ".png")
            return false;
    static const auto generalBook = [] {
        QFile file(book);
        if (!file.open(QIODevice::ReadOnly))
            return QJsonObject{};
        return QJsonObject{
            { "title", "Trevelyan's Type Tester v1.2 with chapter-heading CSS fix" },
            { "sha256",
              QString::fromLatin1(
                      QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256)
                              .toHex()) }
        };
    }();
    captures.append(QJsonObject{
            { "file", name + ".png" },
            { "width", image.width() },
            { "height", image.height() },
            { "device", parts.captured(1) },
            { "theme", parts.captured(2) },
            { "scene", parts.captured(3) },
            { "screen", identity.first },
            { "capture_page", identity.second },
            { "group", test::screenshotGroup(parts.captured(3)) },
            { "book", captureBook.isEmpty() ? generalBook : captureBook },
            { "capture", "screen" },
            { "ppi", 300 },
            { "sha256",
              QString::fromLatin1(
                      QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256)
                              .toHex()) },
            // The case lets a scene-filtered run find this scene without running the whole tour.
            { "case",
              QString::fromLatin1(QTest::currentTestFunction()) + ':'
                      + QString::fromLatin1(QTest::currentDataTag()) } });
    if (!captureOnly.isEmpty() && !captureOnly.first().startsWith('@')
        && captures.size() == captureOnly.size()) {
        // Every selected scene of this case is saved. The rest of the case
        // only leads to scenes that were not selected, so the worker ends here.
        std::fflush(nullptr);
        std::_Exit(writeCaptureRecord() ? 0 : 2);
    }
    return true;
}

void capturePages(Fixture &fixture, const QString &name, const char *prefix, int limit,
                  const std::function<bool()> &ready)
{
    auto *counter = qobject_cast<QLabel *>(fixture.widget(qPrintable(QString(prefix) + "Page")));
    auto *next = fixture.widget(qPrintable(QString(prefix) + "Next"));
    QSet<QString> seen;
    for (int i = 1; i <= limit; ++i) {
        QCoreApplication::processEvents();
        const auto text = counter ? counter->text() : QString();
        if (seen.contains(text))
            return;
        seen.insert(text);
        if (ready)
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
        QVERIFY(capture(fixture, name + (i == 1 ? QString() : '-' + QString::number(i))));
        if (!next || !next->isVisible() || !next->isEnabled())
            return;
        QVERIFY(fixture.click(next));
        if (i < limit)
            QTRY_VERIFY(!counter || counter->text() != text);
    }
    // Font choices deliberately sample three pages. Other inventories must
    // complete a cycle within their guard rather than silently truncate.
    QVERIFY(limit == 3 || !counter || seen.contains(counter->text()));
}

void captureReturnPressed(Fixture &fixture, const QString &name)
{
    if (!fixture.visible("readingMenuReturn"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    auto *button = qobject_cast<QPushButton *>(fixture.widget("readingMenuReturn"));
    auto *title = qobject_cast<QLabel *>(fixture.widget("readingMenuReturnTitle"));
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    QVERIFY(button && title && canvas);
    // Panel close briefly guards the same corner against an accidental exit.
    // The guard compares press times, and QTest clicks are 500 ms apart.
    const auto point = canvas->mapFromScene(
            title->mapTo(fixture.window.readerWindow(), title->rect().center()));
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(button->isDown());
    QVERIFY(visibleReturnCaption(button->grab().toImage(), title,
                                 button->palette().color(QPalette::Window)));
    QVERIFY(capture(fixture, name + "-menu-return-pressed"));
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(fixture.window.idle());
}
} // namespace desktop_tests
