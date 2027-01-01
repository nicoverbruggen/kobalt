#include "fixture.h"

namespace lifecycle {
QString shutdownPosition(const Engine &model, QString *error)
{
    if (delayShutdownEncoding) {
        QElapsedTimer held;
        held.start();
        while (!releaseShutdownEncoding && held.elapsed() < 10000)
            QThread::msleep(1);
        shutdownEncodingReturned = true;
    }
    return nickel::positionCodec().encode(model, error);
}

bool prepareTextBook(const QString &directory)
{
    textBook = directory + "/text.epub";
    return test::writeBook(directory, "text.epub", test::engineBook());
}

static bool writeCoverBook(const QString &directory)
{
    auto files = test::engineBook();
    QImage image(128, 64, QImage::Format_ARGB32);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 128; ++x)
            image.setPixel(x, y, qRgba(0, x < 64 ? 192 : 0, x < 64 ? 0 : 255, y < 32 ? 255 : 128));
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return false;
    // Keep the declared cover outside the first page and larger than a probe
    // block, as in the original deferred-cover fixture. It must be decoded later.
    const QByteArray text =
            QByteArray("Comment\0", 8) + QByteArray("cover fixture ").repeated(12000);
    const QByteArray payload = "tEXt" + text;
    QByteArray chunk(4, '\0');
    qToBigEndian<quint32>(text.size(), chunk.data());
    chunk += payload;
    char checksum[4];
    qToBigEndian<quint32>(
            crc32(0, reinterpret_cast<const Bytef *>(payload.constData()), payload.size()),
            checksum);
    chunk.append(checksum, 4);
    png.insert(33, chunk);
    files["OEBPS/colors.png"] = png;
    files["OEBPS/book.opf"].replace("</metadata>",
                                    "<meta name=\"cover\" content=\"colors\"/></metadata>");
    files["OEBPS/book.opf"].replace(
            "</manifest>",
            "<item id=\"colors\" href=\"colors.png\" media-type=\"image/png\"/></manifest>");
    return test::writeBook(directory, "deferred-cover.epub", files);
}

// Each test process owns one temporary book directory. Most never need artwork.
QString coverBook()
{
    static QString path;
    if (path.isEmpty()) {
        const auto directory = QFileInfo(textBook).absolutePath();
        if (!writeCoverBook(directory)) {
            QTest::qFail("Cannot create deferred-cover.epub", __FILE__, __LINE__);
            return {};
        }
        path = directory + "/deferred-cover.epub";
    }
    return path;
}

QDateTime testLocalTime(int milliseconds)
{
    return QDateTime(QDate(2026, 1, 15), QTime::fromMSecsSinceStartOfDay(milliseconds),
                     QTimeZone::UTC);
}

storage::Paths testPaths()
{
    storage::Paths paths{ profile };
    paths.stateReport = profile + "/state.json";
    return paths;
}

QString fixture()
{
    return QStringLiteral(KOBALT_TEST_BOOK);
}

QStringList activeReaderTimers(ReaderWindow *window)
{
    QStringList active;
    for (auto *timer : window->findChildren<QTimer *>())
        if (timer->isActive() && timer->objectName() != "clockTimer"
            && (timer->interval() < 60000 || !timer->isSingleShot()))
            active.append(QString("%1 (%2 ms%3)")
                                  .arg(timer->objectName().isEmpty() ? QString("unnamed")
                                                                     : timer->objectName())
                                  .arg(timer->interval())
                                  .arg(timer->isSingleShot() ? ", single shot" : ""));
    return active;
}

bool runKosyncDeadline(ReaderWindow *window, int interval)
{
    auto *deadline = window->findChild<QTimer *>("kosyncDeadline");
    if (!deadline || !deadline->isActive() || !deadline->isSingleShot()
        || deadline->interval() != interval)
        return false;
    deadline->stop();
    QMetaObject::invokeMethod(deadline, "timeout", Qt::DirectConnection);
    return true;
}

QTimer *transitionMappingDeadline(ReaderWindow *window)
{
    const auto deadlines = window->findChildren<QTimer *>("transitionMappingDeadline");
    if (deadlines.size() != 1 || !deadlines.last()->isSingleShot()
        || deadlines.last()->interval() != 2000)
        return nullptr;
    return deadlines.last();
}

bool panelVisible(QWidget *window, const char *name)
{
    const auto *panel = window->findChild<QWidget *>(name);
    return panel && panel->isVisible();
}

bool clickAt(Canvas &canvas, QPoint point)
{
    QCoreApplication::processEvents();
    const auto local = canvas.mapFromScene(point);
    if (!canvas.viewport()->rect().contains(local))
        return false;
    QTest::mouseClick(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, local);
    return true;
}

bool click(Canvas &canvas, QWidget *widget)
{
    QCoreApplication::processEvents();
    if (!widget || !widget->isVisible() || !widget->isEnabled())
        return false;
    const auto point = widget->mapTo(canvas.surface(), widget->rect().center());
    const auto *receiver = canvas.surface()->childAt(point);
    if (receiver != widget && (!receiver || !widget->isAncestorOf(receiver)))
        return false;
    return clickAt(canvas, point);
}

QWidget *openSettings(ReaderFixture &host, const char *section)
{
    if (auto *open = host.window()->findChild<QPushButton *>("readingMenuSettings"))
        open->click();
    // Tests without a canvas leave the window hidden, so ask the panel itself.
    auto *settings = host.window()->findChild<QWidget *>("settingsPanel");
    if (!settings || settings->isHidden())
        return nullptr;
    if (section) {
        auto *tab = settings->findChild<QPushButton *>(section);
        if (!tab)
            return nullptr;
        tab->click();
    }
    return settings;
}

bool buildKosyncPage(ReaderFixture &host)
{
    auto *settings = openSettings(host, "settingsKosync");
    auto *close = host.window()->findChild<QPushButton *>("settingsClose");
    if (!settings || !close)
        return false;
    close->click();
    return QTest::qWaitFor([&] { return settings->isHidden() && !host.session()->busy(); });
}

QPushButton *sizeStep(ReaderFixture &host)
{
    auto *slider = host.window()->findChild<QSlider *>("textSize");
    if (!slider)
        return nullptr;
    return host.window()->findChild<QPushButton *>(
            slider->value() == slider->maximum() ? "appearanceSmaller" : "appearanceLarger");
}

QJsonObject inspectReader(ReaderFixture &host)
{
    host.window()->checkpoint();
    return storage::readJson(testPaths().stateReport);
}

int sliderX(const QSlider *slider, int value)
{
    const int inset = ui::metrics::control::sliderInset;
    return inset
            + QStyle::sliderPositionFromValue(slider->minimum(), slider->maximum(), value,
                                              qMax(1, slider->width() - 2 * inset));
}

void drag(Canvas &canvas, QSlider *slider, int from, int to, const std::function<void()> &moved)
{
    QCoreApplication::processEvents();
    const auto at = [&](int value) {
        return canvas.mapFromScene(slider->mapTo(
                canvas.surface(), QPoint(sliderX(slider, value), slider->height() / 2)));
    };
    QTest::mousePress(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, at(from));
    QCoreApplication::processEvents();
    const int direction = to >= from ? 1 : -1;
    for (int value = from; value != to + direction; value += direction) {
        QTest::mouseMove(canvas.viewport(), at(value));
        QCoreApplication::processEvents();
        if (moved)
            moved();
    }
    QTest::mouseRelease(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, at(to));
}

void dragAcross(Canvas &canvas, QSlider *slider, qreal from, qreal to,
                const std::function<void()> &moved)
{
    const int inset = ui::metrics::control::sliderInset;
    const auto at = [&](qreal fraction) {
        const QPoint local(inset + qRound(fraction * (slider->width() - 2 * inset)),
                           slider->height() / 2);
        return canvas.mapFromScene(slider->mapTo(canvas.surface(), local));
    };
    QCoreApplication::processEvents();
    QTest::mousePress(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, at(from));
    QCoreApplication::processEvents();
    for (int step = 1; step <= 10; ++step) {
        QTest::mouseMove(canvas.viewport(), at(from + (to - from) * step / 10));
        QCoreApplication::processEvents();
        if (moved)
            moved();
    }
    QTest::mouseRelease(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, at(to));
}
} // namespace lifecycle
