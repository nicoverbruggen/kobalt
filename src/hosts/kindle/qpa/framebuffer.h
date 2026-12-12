#pragma once
#include "refresh_queue.h"
#include <cstddef>
#include <cstdint>
#include <functional>

namespace kindle::display {
// Linux userspace ABI, independently declared from Amazon's 5.19.2 source
// release (include/linux/hwtcon_ioctl_cmd.h). All fields are 32 bits on ARM.
// https://s3.amazonaws.com/kindledownloads/Kindle_src_5.19.2_4670760040.tar.gz
struct Rect
{
    uint32_t top, left, width, height;
};

struct Update
{
    Rect region;
    uint32_t waveform, mode, marker;
    int32_t temperature;
    uint32_t flags;
    int32_t dither, quantization;
    uint32_t alternateAddress, alternateWidth, alternateHeight;
    Rect alternateRegion;
    uint32_t swipeDirection, swipeSteps;
    uint32_t histogramBlackWhite, histogramGray, timestampPxp, timestampEpdc;
};

// On Wario, the histogram fields precede the temperature and alternate buffer.
struct WarioUpdate
{
    Rect region;
    uint32_t waveform, mode, marker, histogramBlackWhite, histogramGray;
    int32_t temperature;
    uint32_t flags, alternateAddress, alternateWidth, alternateHeight;
    Rect alternateRegion;
};

static_assert(sizeof(WarioUpdate) == 72 && offsetof(WarioUpdate, histogramBlackWhite) == 28
              && offsetof(WarioUpdate, temperature) == 36);
constexpr unsigned long sendWarioUpdate = 0x4048462e;
WarioUpdate makeWarioUpdate(const QRect &area, int screenWidth, bool full, uint32_t marker);

// Amazon's Rex EPDC update ABI. The prefix is shared with MediaTek,
// but Rex has no swipe or timestamp fields.
struct RexUpdate
{
    Rect region;
    uint32_t waveform, mode, marker;
    int32_t temperature;
    uint32_t flags;
    int32_t dither, quantization;
    uint32_t alternateAddress, alternateWidth, alternateHeight;
    Rect alternateRegion;
    uint32_t histogramBlackWhite, histogramGray;
};

// Zelda shares the Rex prefix and adds two driver timestamps.
struct ZeldaUpdate
{
    RexUpdate request;
    uint32_t timestampPxp, timestampEpdc;
};

struct Completion
{
    uint32_t marker, collision;
};

static_assert(sizeof(Update) == 96 && offsetof(Update, swipeDirection) == 72
              && offsetof(Update, histogramBlackWhite) == 80);
static_assert(sizeof(Completion) == 8);
constexpr unsigned long sendUpdate = 0x4060462e;
static_assert(sizeof(RexUpdate) == 80 && offsetof(RexUpdate, histogramBlackWhite) == 72);
constexpr unsigned long sendRexUpdate = 0x4050462e;
static_assert(sizeof(ZeldaUpdate) == 88 && offsetof(ZeldaUpdate, timestampPxp) == 80);
constexpr unsigned long sendZeldaUpdate = 0x4058462e;
constexpr unsigned long waitComplete = 0xc008462f;

struct Layout
{
    int width = 0, height = 0;
    size_t stride = 0, bytes = 0;
    bool inverted = false;
    size_t pixelBytes = 1;
    bool blueFirst = false;
};

bool validLayout(const Layout &layout);
QImage initialFrame(const QSize &size, bool color = false);
bool copyPixels(unsigned char *destination, const Layout &layout, const QImage &pixels,
                const QRect &area, bool *colorDamage = nullptr);
Update makeUpdate(const QRect &area, bool full, uint32_t marker, int direction, bool swipeAvailable,
                  bool colorDamage = false, int angle = 0);
RexUpdate makeRexUpdate(const QRect &area, bool full, uint32_t marker);
ZeldaUpdate makeZeldaUpdate(const QRect &area, bool full, uint32_t marker);
bool supportsSwipe(const QByteArray &header, const QByteArray &loadedName,
                   bool supportsJbAndTest = false);

// Keep the real submission/completion sequence available to a fake driver.
// The clock is elapsed milliseconds since this transaction started.
RefreshResult submitUpdate(Update &update, const std::function<int(unsigned long, void *)> &call,
                           const std::function<qint64()> &clock);

RefreshResult submitUpdate(RexUpdate &update, const std::function<int(unsigned long, void *)> &call,
                           const std::function<qint64()> &clock);

RefreshResult submitUpdate(ZeldaUpdate &update,
                           const std::function<int(unsigned long, void *)> &call,
                           const std::function<qint64()> &clock);

// One worker owns present(). Destruction follows RefreshQueue::stop(), so the
// mapping cannot disappear while the kernel is consuming its pixels.
class Display final
{
public:
    Display();
    ~Display();
    Display(const Display &) = delete;
    Display &operator=(const Display &) = delete;
    bool open(const QByteArray &profile, bool inspectOnly = false);
    RefreshResult present(const RefreshFrame &frame);

    const Layout &layout() const { return layout_; }

    QString error() const { return error_; }

    int dpi() const { return dpi_; }

    unsigned rotation() const { return rotation_; }

    bool swipeAvailable() const { return swipeAvailable_; }

private:
#ifdef __linux__
    int fd = -1;
    unsigned char *mapping = nullptr;
    uint32_t marker = 0;
    // A rejected update changes framebuffer memory but leaves color on the panel.
    bool pendingColorRefresh = false;
    enum class Driver { MediaTek, Rex, Zelda, Wario };
    Driver driver_ = Driver::MediaTek;
#endif
    Layout layout_;
    unsigned rotation_ = 0;
    int dpi_ = 300;
    bool swipeAvailable_ = false;
    QString error_;
};
} // namespace kindle::display
