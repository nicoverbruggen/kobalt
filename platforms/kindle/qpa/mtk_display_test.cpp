#include "framebuffer.h"
#include <QCoreApplication>
#include <QByteArray>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <cerrno>
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool value, const char *message)
{
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}
} // namespace

int main(int argc, char **argv)
{
    // The real QPA allocates this before QGuiApplication can provide fonts.
    const auto initial = kindle::display::initialFrame(QSize(5, 4));
    check(initial.format() == QImage::Format_Grayscale8 && initial.constScanLine(0)[0] == 255,
          "Framebuffer initialization requires an application or is not white");
    QCoreApplication app(argc, argv);
    using namespace kindle::display;
    QByteArray header(0x51, '\0');
    header.replace(0, 4, "TEST");
    header[0x50] = 0x59;
    check(supportsSwipe(header, "TEST"), "Matching TL waveform not detected");
    check(!supportsSwipe(header, "OTHER") && !supportsSwipe(header.left(0x50), "TEST")
                  && !supportsSwipe(header, {}),
          "Unverified waveform capability accepted");
    header[0x50] = 0x58;
    check(!supportsSwipe(header, "TEST"), "Non-TL waveform advertised swipe");
    Layout layout{ 5, 4, 8, 32, false };
    QImage pixels(5, 4, QImage::Format_Grayscale8);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 5; ++x)
            pixels.scanLine(y)[x] = uchar(y * 10 + x);
    QByteArray memory(40, char(0x77));
    const auto original = memory;
    const QRect area(1, 1, 3, 2);
    check(copyPixels(reinterpret_cast<uchar *>(memory.data()), layout, pixels, area),
          "Valid copy rejected");
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 8; ++x)
            check(uchar(memory[y * 8 + x]) == (area.contains(x, y) ? y * 10 + x : 0x77),
                  "Copy corrupted stride padding, untouched pixels or guard bytes");
    layout.inverted = true;
    check(copyPixels(reinterpret_cast<uchar *>(memory.data()), layout, pixels, area),
          "Inverted copy rejected");
    check(uchar(memory[9]) == 244 && uchar(memory[18]) == 233,
          "Firmware inversion not compensated");
    memory = original;
    layout.bytes = 31;
    check(!copyPixels(reinterpret_cast<uchar *>(memory.data()), layout, pixels, area)
                  && memory == original,
          "Short mapping accepted");
    layout.bytes = 32;
    check(!copyPixels(reinterpret_cast<uchar *>(memory.data()), layout, pixels, QRect(-1, 0, 5, 4)),
          "Negative damage accepted");
    check(!copyPixels(reinterpret_cast<uchar *>(memory.data()), layout, pixels, QRect(0, 0, 6, 4)),
          "Out-of-bounds damage accepted");
    check(!copyPixels(nullptr, layout, pixels, area), "Null mapping accepted");
    check(!copyPixels(reinterpret_cast<uchar *>(memory.data()), layout,
                      pixels.convertToFormat(QImage::Format_RGB32), area),
          "RGB buffer accepted as gray bytes");
    layout.stride = 4;
    check(!validLayout(layout), "Short scanline accepted");
    layout = { 8193, 1, 8193, 8193, false };
    check(!validLayout(layout), "Unbounded dimensions accepted");
    const auto full = makeUpdate(QRect(0, 0, 1236, 1648), true, 42, 1, true);
    check(full.mode == 1 && full.waveform == 2 && full.marker == 42 && !full.flags
                  && full.temperature == 0x1000,
          "Full refresh ABI incorrect");
    const auto forward = makeUpdate(QRect(2, 3, 1200, 1600), false, 43, 1, true);
    check(forward.flags == 0x10000 && forward.swipeDirection == 2 && forward.swipeSteps == 12
                  && forward.region.top == 3 && forward.region.left == 2 && forward.waveform == 257,
          "Forward swipe ABI incorrect");
    check(makeUpdate(QRect(0, 0, 1200, 1600), false, 44, -1, true).swipeDirection == 3,
          "Backward swipe direction incorrect");
    check(!makeUpdate(QRect(0, 0, 11, 1600), false, 44, 1, true).flags
                  && !makeUpdate(QRect(0, 0, 1200, 1600), false, 44, 1, false).flags
                  && !makeUpdate(QRect(0, 0, 1200, 1600), false, 44, 2, true).flags,
          "Unsafe or unsupported swipe accepted");
    // Compare against ABI facts recorded from an independent project's pinned
    // declarations. This does not compare waveform policy or execute KOReader.
    check(argc == 2, "Pass the pinned KOReader ABI fixture");
    QFile fixture(QString::fromLocal8Bit(argv[1]));
    check(fixture.open(QIODevice::ReadOnly), "Cannot open ABI fixture");
    const auto abi = QJsonDocument::fromJson(fixture.readAll()).object();
    const auto number = [&abi](const char *key) { return abi.value(key).toDouble(-1); };
    check(number("send_update") == double(sendUpdate)
                  && number("wait_complete") == double(waitComplete)
                  && number("update_bytes") == sizeof(Update)
                  && number("completion_bytes") == sizeof(Completion),
          "Driver requests differ from KOReader's ABI");
    const auto offsets = abi.value("offsets").toObject();
#define CHECK_OFFSET(field) \
    check(offsets.value(#field).toInt(-1) == offsetof(Update, field), "ABI offset: " #field)
    CHECK_OFFSET(region);
    CHECK_OFFSET(waveform);
    CHECK_OFFSET(mode);
    CHECK_OFFSET(marker);
    CHECK_OFFSET(temperature);
    CHECK_OFFSET(flags);
    CHECK_OFFSET(dither);
    CHECK_OFFSET(quantization);
    CHECK_OFFSET(alternateAddress);
    CHECK_OFFSET(alternateWidth);
    CHECK_OFFSET(alternateHeight);
    CHECK_OFFSET(alternateRegion);
    CHECK_OFFSET(swipeDirection);
    CHECK_OFFSET(swipeSteps);
    CHECK_OFFSET(histogramBlackWhite);
    CHECK_OFFSET(histogramGray);
    CHECK_OFFSET(timestampPxp);
    CHECK_OFFSET(timestampEpdc);
#undef CHECK_OFFSET
    check(full.waveform == number("gc16") && full.temperature == number("ambient")
                  && forward.waveform == number("auto") && forward.flags == number("swipe_flag")
                  && forward.swipeDirection == number("swipe_left")
                  && makeUpdate(QRect(0, 0, 1200, 1600), false, 1, -1, true).swipeDirection
                          == number("swipe_right"),
          "Waveform constants differ from KOReader's ABI");
    // The fake driver sees the same calls and payloads as the Linux ioctl path.
    auto request = makeUpdate(area, false, 99, 0, false);
    int calls = 0;
    const auto driver = [&calls, &request](unsigned long code, void *payload) {
        if (calls++ == 0) {
            check(code == sendUpdate, "Completion preceded submission");
            const auto &sent = *static_cast<Update *>(payload);
            check(sent.marker == 99 && sent.region.left == uint32_t(request.region.left)
                          && !sent.flags && !sent.swipeSteps,
                  "Driver received incorrect update payload");
        } else {
            check(calls == 2 && code == waitComplete, "Unexpected driver call");
            const auto &completion = *static_cast<Completion *>(payload);
            check(completion.marker == 99 && completion.collision == 0,
                  "Wait did not use the submitted marker");
        }
        return 0;
    };
    check(submitUpdate(request, driver, [] { return 0; }).ok && calls == 2,
          "Successful update did not complete");
    for (const int error : { EBUSY, EAGAIN, EINVAL, ENODEV }) {
        calls = 0;
        const auto result = submitUpdate(
                request,
                [&](unsigned long code, void *) {
                    ++calls;
                    check(code == sendUpdate, "Wait followed a rejected submission");
                    errno = error;
                    return -1;
                },
                [] { return 0; });
        check(!result.ok && result.fatal == (error != EBUSY && error != EAGAIN) && calls == 1,
              "Submission error classification changed");
    }
    calls = 0;
    auto result = submitUpdate(
            request, [&](unsigned long, void *) { return ++calls == 2 ? -1 : 0; },
            [] { return 0; });
    check(!result.ok && result.fatal && calls == 2, "Failed completion allowed buffer reuse");
    for (const qint64 delay : { 4899, 4900, 5000 }) {
        calls = 0;
        int ticks = 0;
        result = submitUpdate(request, driver, [&] { return ticks++ == 0 ? 2 : delay + 2; });
        check(result.ok == (delay < 4900) && result.fatal == (delay >= 4900),
              "Silent kernel timeout allowed buffer reuse");
    }
    auto rex = makeRexUpdate(area, false, 101);
    check(rex.mode == 0 && rex.waveform == 257 && rex.histogramBlackWhite == 1
                  && rex.histogramGray == 2 && rex.flags == 0,
          "Rex partial update has the wrong waveform fields");
    auto rexFull = makeRexUpdate(QRect(0, 0, 600, 800), true, 102);
    check(rexFull.mode == 1 && rexFull.waveform == 2 && rexFull.region.width == 600
                  && rexFull.region.height == 800 && rexFull.temperature == 4096,
          "Rex full update has the wrong waveform or geometry");
    calls = 0;
    result = submitUpdate(
            rex,
            [&](unsigned long code, void *payload) {
                if (++calls == 1) {
                    check(code == 1079002670 && payload == &rex, "Wrong Rex update ioctl");
                    return 0;
                }
                check(code == waitComplete && static_cast<Completion *>(payload)->marker == 101,
                      "Rex wait did not use the submitted marker");
                return 490;
            },
            [] { return 0; });
    check(result.ok && calls == 2, "Positive Rex completion was rejected");
    std::puts("Kindle MTK ABI, damage bounds, stride, inversion and swipe guards passed.");
}
