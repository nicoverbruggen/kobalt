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
QImage initialFrame(const QSize &size)
{
    QImage image(size, QImage::Format_Grayscale8);
    // QPA construction precedes font initialization. The QColor overload uses
    // a painter for grayscale images and cannot run at this point.
    image.fill(uint(255));
    return image;
}

bool supportsSwipe(const QByteArray &header, const QByteArray &loadedName)
{
    if (header.size() < 0x51 || loadedName.isEmpty() || loadedName.size() >= 0x50)
        return false;
    const auto end = header.indexOf('\0');
    return end == loadedName.size() && header.left(end) == loadedName
            && uchar(header[0x50]) == 0x59;
}

bool validLayout(const Layout &layout)
{
    return layout.width > 0 && layout.height > 0 && layout.width <= 8192 && layout.height <= 8192
            && layout.stride >= size_t(layout.width) && layout.stride <= 65536
            && layout.bytes >= layout.stride * size_t(layout.height);
}

bool copyPixels(unsigned char *destination, const Layout &layout, const QImage &pixels,
                const QRect &area)
{
    if (!destination || !validLayout(layout) || pixels.format() != QImage::Format_Grayscale8
        || pixels.size() != QSize(layout.width, layout.height) || area.isEmpty()
        || !pixels.rect().contains(area))
        return false;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        auto *out = destination + size_t(y) * layout.stride + size_t(area.left());
        const auto *in = pixels.constScanLine(y) + area.left();
        if (layout.inverted) {
            // Preserve the firmware's global grayscale mode. The driver will
            // invert this buffer in night mode; pixels already include theme.
            for (int x = 0; x < area.width(); ++x)
                out[x] = 255 - in[x];
        } else {
            std::memcpy(out, in, size_t(area.width()));
        }
    }
    return true;
}

Update makeUpdate(const QRect &area, bool full, uint32_t marker, int direction, bool swipeAvailable)
{
    Update update{};
    update.region = { uint32_t(area.y()), uint32_t(area.x()), uint32_t(area.width()),
                      uint32_t(area.height()) };
    update.waveform = full ? 2 : 257; // GC16 or firmware AUTO.
    update.mode = full ? 1 : 0;
    update.marker = marker;
    update.temperature = 0x1000; // Ambient sensor.
    if (!full && swipeAvailable && (direction == -1 || direction == 1) && area.width() >= 12
        && area.height() >= 12) {
        update.flags = 0x10000;
        update.swipeDirection = direction > 0 ? 2 : 3; // Logical left/right; kernel rotates.
        update.swipeSteps = 12;
    }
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
    // This firmware returns zero even when its five-second wait expires.
    // Never overwrite the buffer after an uncertain completion.
    if (result < 0 || finished - submitted >= 4900)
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

Display::~Display()
{
#ifdef __linux__
    if (mapping)
        ::munmap(mapping, layout_.bytes);
    if (fd >= 0)
        ::close(fd);
#endif
}

bool Display::open(const QByteArray &profile)
{
#ifdef __linux__
    if (fd >= 0)
        return mapping != nullptr;
    rex_ = profile == "rex167" || profile == "rex300";
    if (!rex_ && !profile.isEmpty() && profile != "mtk300") {
        error_ = QStringLiteral("Unknown Kindle display profile");
        return false;
    }
    dpi_ = profile == "rex167" ? 167 : 300;
    const char *controller = rex_ ? "mxc_epdc_fb" : "hwtcon_v2";
    fd = ::open("/dev/fb0", O_RDWR | O_CLOEXEC);
    fb_var_screeninfo variable{};
    fb_fix_screeninfo fixed{};
    if (fd < 0 || ::ioctl(fd, FBIOGET_VSCREENINFO, &variable) < 0
        || ::ioctl(fd, FBIOGET_FSCREENINFO, &fixed) < 0) {
        error_ = QStringLiteral("Cannot inspect Kindle framebuffer: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }
    layout_ = { int(variable.xres), int(variable.yres), fixed.line_length, fixed.smem_len,
                variable.grayscale == 2 };
    rotation_ = variable.rotate;
    if (std::strncmp(fixed.id, controller, sizeof(fixed.id)) != 0 || variable.bits_per_pixel != 8
        || (variable.grayscale != 1 && variable.grayscale != 2) || variable.xoffset
        || variable.yoffset || fixed.type != FB_TYPE_PACKED_PIXELS || rotation_ > 3
        || !validLayout(layout_)) {
        error_ =
                QStringLiteral(
                        "Unsupported framebuffer layout; expected %1, 8-bit grayscale, first plane")
                        .arg(QString::fromLatin1(controller));
        return false;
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
    QFile pathFile(QStringLiteral("/sys/module/hwtcon_v2/parameters/waveform_path"));
    QFile nameFile(QStringLiteral("/proc/eink/waveform/human_version"));
    if (!rex_ && pathFile.open(QIODevice::ReadOnly) && nameFile.open(QIODevice::ReadOnly)) {
        const auto path = pathFile.read(4096).trimmed();
        const auto loadedName = nameFile.read(256).trimmed();
        if (path.startsWith('/') && !path.contains('\0')) {
            swipeAvailable_ = supportsSwipe(readWaveformHeader(path), loadedName);
        }
    }
    qInfo("kindle: native %s %dx%d stride=%zu rotation=%u inverted=%d swipe=%d", controller,
          layout_.width, layout_.height, layout_.stride, rotation_, layout_.inverted,
          swipeAvailable_);
    return true;
#else
    Q_UNUSED(profile);
    error_ = QStringLiteral("Kindle framebuffer requires Linux");
    return false;
#endif
}

RefreshResult Display::present(const RefreshFrame &frame)
{
#ifdef __linux__
    const auto area = frame.full ? frame.pixels.rect()
                                 : frame.damage.boundingRect().intersected(frame.pixels.rect());
    if (!copyPixels(mapping, layout_, frame.pixels, area))
        return { false, true, QStringLiteral("Invalid framebuffer snapshot or damage") };
    if (!++marker)
        ++marker;
    QElapsedTimer elapsed;
    elapsed.start();
    const auto call = [this](unsigned long request, void *data) {
        return ::ioctl(fd, request, data);
    };
    const auto clock = [&elapsed] { return elapsed.elapsed(); };
    if (rex_) {
        auto update = makeRexUpdate(area, frame.full, marker);
        return submitUpdate(update, call, clock);
    }
    auto update = makeUpdate(area, frame.full, marker, frame.animationDirection, swipeAvailable_);
    return submitUpdate(update, call, clock);
#else
    Q_UNUSED(frame);
    return { false, true, QStringLiteral("Kindle framebuffer requires Linux") };
#endif
}
} // namespace kindle::display
