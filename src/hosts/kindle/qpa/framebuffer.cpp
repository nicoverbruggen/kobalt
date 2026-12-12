#include "framebuffer.h"
#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cstring>
#include <cerrno>
#ifdef __linux__
#  include <fcntl.h>
#  include <linux/fb.h>
#  include <sys/ioctl.h>
#  include <sys/mman.h>
#  include <sys/mount.h>
#  include <unistd.h>
#  include <zlib.h>
#endif

namespace kindle::display {
#ifdef __linux__
namespace {
QByteArray readWaveformHeader(const QByteArray &path)
{
    const auto read = [](const QByteArray &file) {
        QByteArray header;
        if (auto *waveform = gzopen(file.constData(), "rb")) {
            header.resize(0x51);
            const int count = gzread(waveform, header.data(), unsigned(header.size()));
            gzclose(waveform);
            if (count != header.size())
                header.clear();
        }
        return header;
    };
    if (QFile::exists(QString::fromLocal8Bit(path)))
        return read(path);
    if (!path.startsWith("/mnt/wfm/"))
        return {};
    const auto relative = path.mid(9);
    if (relative.isEmpty() || relative.startsWith('/') || relative.split('/').contains(".."))
        return {};
    // Firmware unmounts its waveform volume after loading it. Read the header
    // through a private, read-only mount. Do not call wfm_mount: that stock
    // helper formats the partition when mounting fails.
    // The supervisor owns this directory and can unmount it after SIGKILL.
    const auto runDirectory = qEnvironmentVariable("KOBALT_KINDLE_RUN_DIR");
    if (!QDir::isAbsolutePath(runDirectory) || !QFileInfo(runDirectory).isDir())
        return {};
    QTemporaryDir directory(QDir(runDirectory).filePath(QStringLiteral("waveform-XXXXXX")));
    if (!directory.isValid())
        return {};
    const auto point = QFile::encodeName(directory.path());
    if (::mount("/dev/mmcblk0p2", point.constData(), "vfat",
                MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr)
        < 0)
        return {};
    auto header = read(point + '/' + relative);
    if (::umount2(point.constData(), 0) < 0 && ::umount2(point.constData(), MNT_DETACH) < 0) {
        directory.setAutoRemove(false);
        qCritical("kindle: could not detach read-only waveform mount %s", point.constData());
        header.clear();
    }
    return header;
}
} // namespace
#endif
QImage initialFrame(const QSize &size, bool color)
{
    QImage image(size, color ? QImage::Format_RGB32 : QImage::Format_Grayscale8);
    // QPA construction precedes font initialization. The QColor overload uses
    // a painter for grayscale images and cannot run at this point.
    image.fill(color ? 0xffffffffu : 255u);
    return image;
}

bool supportsSwipe(const QByteArray &header, const QByteArray &loadedName, bool supportsJbAndTest)
{
    if (header.size() < 0x51 || loadedName.isEmpty() || loadedName.size() >= 0x50)
        return false;
    // This PW5 fixture times out in the driver with both AUTO and GLR16 swipes.
    if (loadedName == "SYNTHETIC_MALBEC_HWTCON_V2_EMULATOR_ONLY")
        return false;
    const auto end = header.indexOf('\0');
    if (end != loadedName.size() || header.left(end) != loadedName)
        return false;
    const auto version = uchar(header[0x50]);
    // The Colorsoft and Scribe V5 drivers also accept JB and TEST waveforms.
    return version == 0x59 || (supportsJbAndTest && (version == 0x71 || version == 0xff));
}

bool validLayout(const Layout &layout)
{
    return layout.width > 0 && layout.height > 0 && layout.width <= 8192 && layout.height <= 8192
            && (layout.pixelBytes == 1 || layout.pixelBytes == 4)
            && layout.stride >= size_t(layout.width) * layout.pixelBytes && layout.stride <= 65536
            && layout.bytes >= layout.stride * size_t(layout.height);
}

bool copyPixels(unsigned char *destination, const Layout &layout, const QImage &pixels,
                const QRect &area, bool *colorDamage)
{
    bool colorChanged = colorDamage && *colorDamage;
    if (!destination || !validLayout(layout)
        || pixels.format()
                != (layout.pixelBytes == 4 ? QImage::Format_RGB32 : QImage::Format_Grayscale8)
        || pixels.size() != QSize(layout.width, layout.height) || area.isEmpty()
        || !pixels.rect().contains(area))
        return false;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        auto *out =
                destination + size_t(y) * layout.stride + size_t(area.left()) * layout.pixelBytes;
        const auto *in = pixels.constScanLine(y) + size_t(area.left()) * layout.pixelBytes;
        if (layout.pixelBytes == 4) {
            const auto *colors = reinterpret_cast<const QRgb *>(in);
            for (int x = 0; x < area.width(); ++x) {
                const QRgb color = colors[x] ^ (layout.inverted ? 0x00ffffffu : 0u);
                // Clearing a colored pixel also needs a color waveform.
                colorChanged =
                        colorChanged || !qIsGray(color) || out[0] != out[1] || out[1] != out[2];
                out[0] = layout.blueFirst ? qBlue(color) : qRed(color);
                out[1] = qGreen(color);
                out[2] = layout.blueFirst ? qRed(color) : qBlue(color);
                out[3] = 255;
                out += 4;
            }
        } else if (layout.inverted) {
            // Preserve the firmware's global grayscale mode. The driver will
            // invert this buffer in night mode; pixels already include theme.
            for (int x = 0; x < area.width(); ++x)
                out[x] = 255 - in[x];
        } else {
            std::memcpy(out, in, size_t(area.width()));
        }
    }
    if (colorDamage)
        *colorDamage = colorChanged;
    return true;
}

Update makeUpdate(const QRect &area, bool full, uint32_t marker, int direction, bool swipeAvailable,
                  bool colorDamage, int angle)
{
    Update update{};
    update.region = { uint32_t(area.y()), uint32_t(area.x()), uint32_t(area.width()),
                      uint32_t(area.height()) };
    update.waveform = full ? 2 : 257; // GC16 or firmware AUTO.
    update.mode = full ? 1 : 0;
    update.marker = marker;
    update.temperature = 0x1000; // Ambient sensor.
    if (colorDamage) {
        // AUTO does not select a CFA waveform. Both color modes use a full
        // drive sequence within the submitted rectangle.
        update.waveform = full ? 14 : 15; // GCC16 or GLRC16
        update.mode = 1;
        return update;
    }
    if (!full && swipeAvailable && (direction == -1 || direction == 1) && area.width() >= 12
        && area.height() >= 12) {
        update.flags = 0x10000;
        // Panel coordinates, clockwise from a forward (leftward) page turn.
        constexpr unsigned swipe[] = { 2, 1, 3, 0 }; // Left, up, right, down.
        const unsigned turns = static_cast<unsigned>(angle / 90);
        update.swipeDirection = swipe[(turns + (direction < 0 ? 2 : 0)) % 4];
        update.swipeSteps = 12;
    }
    return update;
}

WarioUpdate makeWarioUpdate(const QRect &area, int screenWidth, bool full, uint32_t marker)
{
    WarioUpdate update{};
    const int left = area.left() & ~7;
    const int end = qMin(screenWidth, (area.right() + 8) & ~7);
    update.region = { uint32_t(area.top()), uint32_t(left), uint32_t(end - left),
                      uint32_t(area.height()) };
    update.waveform = full ? 2 : 257;
    update.mode = full ? 1 : 0;
    update.marker = marker;
    update.temperature = 0x1000;
    update.histogramBlackWhite = 1;
    update.histogramGray = 3;
    return update;
}

RexUpdate makeRexUpdate(const QRect &area, bool full, uint32_t marker)
{
    RexUpdate update{};
    update.region = { uint32_t(area.y()), uint32_t(area.x()), uint32_t(area.width()),
                      uint32_t(area.height()) };
    update.waveform = full ? 2 : 257; // GC16 or AUTO.
    update.mode = full ? 1 : 0;
    update.marker = marker;
    update.temperature = 0x1000;
    update.histogramBlackWhite = 1; // DU.
    update.histogramGray = 2; // GC16.
    return update;
}

ZeldaUpdate makeZeldaUpdate(const QRect &area, bool full, uint32_t marker)
{
    return { makeRexUpdate(area, full, marker), 0, 0 };
}

Display::Display() = default;

namespace {
RefreshResult submit(unsigned long request, void *update, uint32_t marker, const Rect &region,
                     unsigned mode, unsigned swipe, unsigned direction,
                     const std::function<int(unsigned long, void *)> &call,
                     const std::function<qint64()> &clock)
{
    if (call(request, update) < 0) {
        const int error = errno;
        return { false, error != EBUSY && error != EAGAIN,
                 QStringLiteral("Kindle refresh submission failed: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(error))) };
    }
    const auto submitted = clock();
    Completion completion{ marker, 0 };
    const int result = call(waitComplete, &completion);
    const auto finished = clock();
    if (qEnvironmentVariableIsSet("KOBALT_KINDLE_DISPLAY_TRACE"))
        qInfo("kindle: refresh marker=%u full=%u area=%ux%u swipe=%u direction=%u submit=%lldms wait=%lldms",
              marker, mode, region.width, region.height, swipe, direction,
              static_cast<long long>(submitted), static_cast<long long>(finished - submitted));
    // MediaTek firmware can return zero after its five-second timeout.
    // Zelda returns ETIMEDOUT, or zero when the marker already completed.
    if (result < 0 || (request != sendZeldaUpdate && finished - submitted >= 4900))
        return { false, true, QStringLiteral("Kindle refresh completion is uncertain") };
    return {};
}

} // namespace

RefreshResult submitUpdate(Update &update, const std::function<int(unsigned long, void *)> &call,
                           const std::function<qint64()> &clock)
{
    return submit(sendUpdate, &update, update.marker, update.region, update.mode, update.swipeSteps,
                  update.swipeDirection, call, clock);
}

RefreshResult submitUpdate(RexUpdate &update, const std::function<int(unsigned long, void *)> &call,
                           const std::function<qint64()> &clock)
{
    return submit(sendRexUpdate, &update, update.marker, update.region, update.mode, 0, 0, call,
                  clock);
}

RefreshResult submitUpdate(ZeldaUpdate &update,
                           const std::function<int(unsigned long, void *)> &call,
                           const std::function<qint64()> &clock)
{
    const auto &request = update.request;
    return submit(sendZeldaUpdate, &update, request.marker, request.region, request.mode, 0, 0,
                  call, clock);
}

Display::~Display()
{
#ifdef __linux__
    if (mapping)
        ::munmap(mapping, layout_.bytes);
    if (fd >= 0)
        ::close(fd);
#endif
}

bool Display::open(const QByteArray &profile, bool inspectOnly)
{
#ifdef __linux__
    const bool scribeV5 = profile == "scribe300" || profile == "scribecolor300";
    if (fd >= 0)
        return mapping != nullptr;
    if (profile == "rex167" || profile == "rex300")
        driver_ = Driver::Rex;
    else if (profile == "wario212" || profile == "wario300")
        driver_ = Driver::Wario;
    else if (profile == "zelda300")
        driver_ = Driver::Zelda;
    else if (scribeV5 || profile.isEmpty() || profile == "mtk300" || profile == "colorsoft300")
        driver_ = Driver::MediaTek;
    else {
        error_ = QStringLiteral("Unknown Kindle display profile");
        return false;
    }
    dpi_ = profile == "rex167" ? 167 : (profile == "wario212" ? 212 : 300);
    const bool mediaTek = driver_ == Driver::MediaTek;
    const char *controller = scribeV5 ? "hwtcon" : mediaTek ? "hwtcon_v2" : "mxc_epdc_fb";
    fd = ::open("/dev/fb0", (inspectOnly ? O_RDONLY : O_RDWR) | O_CLOEXEC);
    fb_var_screeninfo variable{};
    fb_fix_screeninfo fixed{};
    if (fd < 0 || ::ioctl(fd, FBIOGET_VSCREENINFO, &variable) < 0
        || ::ioctl(fd, FBIOGET_FSCREENINFO, &fixed) < 0) {
        error_ = QStringLiteral("Cannot inspect Kindle framebuffer: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }
    const bool colorsoft = profile == "colorsoft300" || profile == "scribecolor300";
    const bool rgbx = variable.bits_per_pixel == 32 && variable.red.length == 8
            && variable.green.length == 8 && variable.blue.length == 8 && !variable.red.msb_right
            && !variable.green.msb_right && !variable.blue.msb_right && variable.green.offset == 8
            && ((variable.red.offset == 0 && variable.blue.offset == 16)
                || (variable.red.offset == 16 && variable.blue.offset == 0))
            && (!variable.transp.length
                || (variable.transp.length == 8 && variable.transp.offset == 24));
    const bool gray8 =
            variable.bits_per_pixel == 8 && (variable.grayscale == 1 || variable.grayscale == 2);
    layout_ = { int(variable.xres),
                int(variable.yres),
                fixed.line_length,
                fixed.smem_len,
                variable.grayscale == (colorsoft ? 3u : 2u),
                colorsoft ? 4u : 1u,
                colorsoft && variable.blue.offset == 0 };
    rotation_ = variable.rotate;
    if (std::strncmp(fixed.id, controller, sizeof(fixed.id)) != 0 || !(colorsoft ? rgbx : gray8)
        || variable.xoffset || variable.yoffset || fixed.type != FB_TYPE_PACKED_PIXELS
        || rotation_ > 3 || !validLayout(layout_)) {
        error_ = QStringLiteral("Unsupported framebuffer layout; expected %1, %2, first plane")
                         .arg(QString::fromLatin1(controller),
                              colorsoft ? QStringLiteral("32-bit RGBX or BGRX")
                                        : QStringLiteral("8-bit grayscale"));
        return false;
    }
    if (inspectOnly) {
        qInfo("kindle: %s %dx%d %u bpp stride=%zu grayscale=%u rotation=%u", controller,
              layout_.width, layout_.height, variable.bits_per_pixel, layout_.stride,
              variable.grayscale, rotation_);
        ::close(fd);
        fd = -1;
        return true;
    }
    void *memory = ::mmap(nullptr, layout_.bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) {
        error_ = QStringLiteral("Cannot map Kindle framebuffer: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }
    mapping = static_cast<unsigned char *>(memory);
    // Match the file header to the waveform the kernel actually loaded. A
    // controller name alone does not prove that swipe waveforms are available.
    QFile pathFile(QStringLiteral("/sys/module/%1/parameters/waveform_path")
                           .arg(QString::fromLatin1(controller)));
    QFile nameFile(QStringLiteral("/proc/eink/waveform/human_version"));
    // The V5 Scribe driver panicked in its LUT pipeline on a native swipe.
    if (mediaTek && !scribeV5 && pathFile.open(QIODevice::ReadOnly)
        && nameFile.open(QIODevice::ReadOnly)) {
        const auto path = pathFile.read(4096).trimmed();
        const auto loadedName = nameFile.read(256).trimmed();
        if (path.startsWith('/') && !path.contains('\0')) {
            swipeAvailable_ = supportsSwipe(readWaveformHeader(path), loadedName, colorsoft);
        }
    }
    qInfo("kindle: native %s %dx%d stride=%zu rotation=%u inverted=%d swipe=%d", controller,
          layout_.width, layout_.height, layout_.stride, rotation_, layout_.inverted,
          swipeAvailable_);
    return true;
#else
    Q_UNUSED(profile);
    Q_UNUSED(inspectOnly);
    error_ = QStringLiteral("Kindle framebuffer requires Linux");
    return false;
#endif
}

RefreshResult Display::present(const RefreshFrame &frame)
{
#ifdef __linux__
    const auto area = frame.full ? frame.pixels.rect()
                                 : frame.damage.boundingRect().intersected(frame.pixels.rect());
    if (!copyPixels(mapping, layout_, frame.pixels, area, &pendingColorRefresh))
        return { false, true, QStringLiteral("Invalid framebuffer snapshot or damage") };
    if (!++marker)
        ++marker;
    QElapsedTimer elapsed;
    elapsed.start();
    const auto call = [this](unsigned long request, void *data) {
        return ::ioctl(fd, request, data);
    };
    const auto clock = [&elapsed] { return elapsed.elapsed(); };
    if (driver_ == Driver::Wario) {
        auto update = makeWarioUpdate(area, layout_.width, frame.full, marker);
        return submit(sendWarioUpdate, &update, marker, update.region, update.mode, 0, 0, call,
                      clock);
    }
    if (driver_ == Driver::Zelda) {
        auto update = makeZeldaUpdate(area, frame.full, marker);
        return submitUpdate(update, call, clock);
    }
    if (driver_ == Driver::Rex) {
        auto update = makeRexUpdate(area, frame.full, marker);
        return submitUpdate(update, call, clock);
    }
    auto update = makeUpdate(area, frame.full, marker, frame.animationDirection, swipeAvailable_,
                             pendingColorRefresh, frame.animationAngle);
    const auto result = submitUpdate(update, call, clock);
    if (result.ok)
        pendingColorRefresh = false;
    return result;
#else
    Q_UNUSED(frame);
    return { false, true, QStringLiteral("Kindle framebuffer requires Linux") };
#endif
}
} // namespace kindle::display
