#include "cmake/kobo/toolchains/nickelhook-qt6/NickelHook.h"
#include "hosts/kobo/display/framebuffer_driver.h"
#include "render/blue_noise.h"
#include "render/grayscale.h"
#include <QApplication>
#include <QBackingStore>
#include <QPainter>
#include <QWidget>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#  include "hosts/kobo/nickel-qt5/display_format.h"
using namespace kobalt::nickel_qt5;
constexpr auto widgetsLibrary = "libQt5Widgets.so.5";
#else
#  include "hosts/kobo/nickel-qt6/display_format.h"
using namespace kobalt::nickel_qt6;
constexpr auto widgetsLibrary = "libQt6Widgets.so.6";
#endif

// No plugin startup or firmware calls. Exercise the real import chain in
// this process only, against the SDK's QtWidgets and offscreen platform.
extern "C" {
struct nh NickelHook{};
void *nh_dlhook(void *, const char *, void *);
}

namespace {
void require(bool ok, const char *why)
{
    if (!ok) {
        std::fprintf(stderr, "%s\n", why);
        std::exit(1);
    }
}

using End = void (*)(QBackingStore *);
End endPaint;
QHash<QBackingStore *, QImage> frames;

void observe(QBackingStore *store)
{
    auto *device = store->paintDevice();
    require(device && device->devType() == QInternal::Image, "Expected raster paint");
    frames.insert(store, static_cast<QImage *>(device)->copy());
    endPaint(store);
}

class Cover : public QWidget
{
public:
    QColor color{ 192, 34, 96 };

    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), color); }
};

void checkFrames()
{
    Cover home, dialog;
    home.resize(60, 40);
    dialog.resize(30, 20);
    home.show();
    dialog.show();
    QApplication::processEvents();
    auto check = [&](bool gray) {
        require(systemGrayscaleEnabled() == gray, "Manage Kobalt sees the wrong display mode");
        QApplication::processEvents();
        for (auto *window : { &home, &dialog }) {
            const auto frame = frames.take(window->backingStore());
            require(frame.size() == window->size(), "Missing repaint on mode change");
            const int shade = qGray(window->color.rgb());
            const auto expected = gray ? qRgb(shade, shade, shade) : window->color.rgb();
            require(frame.pixel(5, 5) == expected, "Wrong window color");
        }
    };
    check(false);
    setSystemGrayscale(true);
    check(true);
    home.color = QColor(42, 75, 156);
    home.repaint(QRect(3, 3, 10, 10));
    auto frame = frames.take(home.backingStore());
    require(!frame.isNull() && qIsGray(frame.pixel(5, 5))
                    && qRed(frame.pixel(5, 5)) == qGray(home.color.rgb())
                    && qRed(frame.pixel(20, 20)) == qGray(dialog.color.rgb()),
            "Partial repaint changed the wrong pixels");
    setSystemGrayscale(false);
    check(false);
}

// Exercise the ARM path across tile boundaries and unaligned clipped edges.
void checkImageRows()
{
    for (bool color : { false, true }) {
        for (int offset = 0; offset < 16; ++offset) {
            unsigned original[280], row[280];
            for (unsigned i = 0; i < 280; ++i)
                row[i] = original[i] = i * 98765431U + offset;
            const int count = 256 + offset;
            kobalt::blueNoiseRow(row, count, offset, 127 + offset, color);
            for (int i = 0; i < 280; ++i) {
                const auto expected = i < count
                        ? kobalt::blueNoisePixel(original[i], offset + i, 127 + offset, color)
                        : original[i];
                require(row[i] == expected, "Image row disagrees with scalar blue noise");
            }
        }
    }
}

void checkPixels()
{
    for (auto format : { QImage::Format_RGB32, QImage::Format_ARGB32,
                         QImage::Format_ARGB32_Premultiplied, QImage::Format_RGBX8888,
                         QImage::Format_RGBA8888, QImage::Format_RGBA8888_Premultiplied }) {
        QImage image(11, 5, format);
        image.fill(QColor(160, 37, 93, 128));
        const auto original = image.copy();
        const auto before = image.pixel(0, 0);
        kobalt::render::grayscale(image, QRect(-3, 1, 7, 20));
        const int gray = qGray(before);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                require(image.pixel(x, y)
                                == (x < 4 && y >= 1 ? qRgba(gray, gray, gray, qAlpha(before))
                                                    : original.pixel(x, y)),
                        "Clipping, byte order or alpha changed");
        const auto shared = image;
        kobalt::render::grayscale(image, image.rect());
        require(image == shared && !image.isDetached(), "Detached shared pixels");
    }
    QImage unsupported(5, 6, QImage::Format_RGB16);
    unsupported.fill(Qt::red);
    const auto copy = unsupported.copy();
    kobalt::render::grayscale(unsupported, unsupported.rect());
    require(unsupported == copy, "Unsupported format changed");
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    for (const auto *name : { "spaColour", "spaKoboColour", "monza", "monzaKobo" }) {
        require(kobalt::colorKoboPanel(name, "hwtcon"), "Missing color model");
        require(!kobalt::colorKoboPanel(name, ""), "Unknown driver accepted");
    }
    for (const auto *name : { "", "spaKoboBW", "spaTolinoColour", "monzaTolino", "monzaUnknown" })
        require(!kobalt::colorKoboPanel(name, "hwtcon"), "Unexpected color model");
    checkImageRows();
    checkPixels();
    static nh_info info{};
    info.name = "pewter";
    NickelHook.info = &info;
    void *widgets = dlopen(widgetsLibrary, RTLD_LAZY | RTLD_NOLOAD);
    require(widgets, "QtWidgets unavailable");
    endPaint = reinterpret_cast<End>(
            nh_dlhook(widgets, "_ZN13QBackingStore8endPaintEv", reinterpret_cast<void *>(observe)));
    require(endPaint, "Missing endPaint import");
    require(installSystemGrayscale() && installSystemGrayscale(), "Paint hook installation failed");
    checkFrames();
    dlclose(widgets);
}
