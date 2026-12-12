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
    const QByteArray malbecFixture("SYNTHETIC_MALBEC_HWTCON_V2_EMULATOR_ONLY");
    auto fixtureHeader = header;
    fixtureHeader.replace(0, malbecFixture.size(), malbecFixture);
    check(!supportsSwipe(fixtureHeader, malbecFixture), "Known failing PW5 waveform accepted");
    for (const int mode : { 0x71, 0xff }) {
        header[0x50] = char(mode);
        check(supportsSwipe(header, "TEST", true) && !supportsSwipe(header, "TEST")
                      && !supportsSwipe(header, "OTHER", true),
              "Colorsoft swipe capability requires a matching waveform");
    }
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
    Layout colorsoft{ 5, 4, 24, 96, false, 4 };
    QByteArray rgbx(96, char(0x77));
    auto colors = initialFrame(pixels.size(), true);
    check(colors.pixel(0, 0) == qRgb(255, 255, 255), "Color frame did not start white");
    colors.fill(qRgb(17, 83, 201));
    for (bool blueFirst : { false, true }) {
        colorsoft.blueFirst = blueFirst;
        for (bool inverted : { false, true }) {
            colorsoft.inverted = inverted;
            check(copyPixels(reinterpret_cast<uchar *>(rgbx.data()), colorsoft, colors, area),
                  "Colorsoft RGB copy failed");
            const int mask = inverted ? 255 : 0;
            const int channels[] = { (blueFirst ? 201 : 17) ^ mask, 83 ^ mask,
                                     (blueFirst ? 17 : 201) ^ mask, 255 };
            for (int y = 0; y < 4; ++y)
                for (int byte = 0; byte < 24; ++byte)
                    check(uchar(rgbx[y * 24 + byte])
                                  == (area.contains(byte / 4, y) ? channels[byte % 4] : 0x77),
                          "Colorsoft channel order, inversion or padding incorrect");
        }
    }
    bool colorDamage = false;
    colors.fill(qRgb(32, 32, 32));
    check(copyPixels(reinterpret_cast<uchar *>(rgbx.data()), colorsoft, colors, area, &colorDamage)
                  && colorDamage,
          "Erasing color requires a color waveform");
    check(copyPixels(reinterpret_cast<uchar *>(rgbx.data()), colorsoft, colors, area, &colorDamage)
                  && colorDamage,
          "Retry lost the color waveform after the framebuffer was already gray");
    colorDamage = false; // The color refresh completed.
    check(copyPixels(reinterpret_cast<uchar *>(rgbx.data()), colorsoft, colors, area, &colorDamage)
                  && !colorDamage,
          "Grayscale repaint requested a color waveform");
    const auto fullColor = makeUpdate(area, true, 10, 0, false, true);
    const auto partialColor = makeUpdate(area, false, 11, 1, true, true);
    check(fullColor.mode == 1 && partialColor.mode == 1 && !partialColor.flags,
          "Incorrect CFA refresh");
    const QRect page(0, 0, 1272, 1696);
    for (int direction : { -1, 1 }) {
        const auto grayTurn = makeUpdate(page, false, 12, direction, true, false);
        const auto colorTurn = makeUpdate(page, false, 13, direction, true, true);
        check(grayTurn.swipeSteps == 12 && grayTurn.flags == 0x10000 && colorTurn.waveform == 15
                      && !colorTurn.flags && !colorTurn.swipeSteps,
              "Color updates must keep their CFA waveform during animated page turns");
    }
    colorsoft.stride = 19;
    check(!validLayout(colorsoft), "Colorsoft accepted a truncated scanline");
    const auto wario = makeWarioUpdate(QRect(1061, 21, 11, 24), 1072, false, 55);
    check(sendWarioUpdate == 1078478382 && wario.region.left == 1056 && wario.region.width == 16
                  && wario.region.top == 21 && wario.region.height == 24 && wario.marker == 55
                  && wario.waveform == 257 && !wario.mode && wario.histogramBlackWhite == 1
                  && wario.histogramGray == 3 && wario.temperature == 0x1000,
          "Incorrect Paperwhite 3 update layout or alignment");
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
    const char *swipes[] = { "swipe_left", "swipe_up", "swipe_right", "swipe_down" };
    for (int turn = 0; turn < 4; ++turn) {
        for (int direction : { -1, 1 }) {
            const auto update = makeUpdate(page, false, 44, direction, true, false, turn * 90);
            check(update.flags
                          && update.swipeDirection
                                  == number(swipes[(turn + (direction < 0 ? 2 : 0)) % 4]),
                  "Rotated page turn uses the wrong panel direction");
        }
    }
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
    check(fullColor.waveform == number("gcc16") && partialColor.waveform == number("glrc16")
                  && full.waveform == number("gc16") && full.temperature == number("ambient")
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
    const auto zeldaABI = abi.value("zelda").toObject();
    const auto zeldaOffsets = zeldaABI.value("offsets").toObject();
    check(offsetof(ZeldaUpdate, request) == 0
                  && zeldaABI.value("update_bytes").toInt() == sizeof(ZeldaUpdate)
                  && zeldaABI.value("send_update").toInteger() == sendZeldaUpdate,
          "Zelda request header differs from the independent fixture");
#define ZELDA_FIELD(name)                                                 \
    check(zeldaOffsets.value(#name).toInt() == offsetof(RexUpdate, name), \
          "Wrong Zelda offset: " #name)
    ZELDA_FIELD(region);
    ZELDA_FIELD(waveform);
    ZELDA_FIELD(mode);
    ZELDA_FIELD(marker);
    ZELDA_FIELD(temperature);
    ZELDA_FIELD(flags);
    ZELDA_FIELD(dither);
    ZELDA_FIELD(quantization);
    ZELDA_FIELD(alternateAddress);
    ZELDA_FIELD(alternateWidth);
    ZELDA_FIELD(alternateHeight);
    ZELDA_FIELD(alternateRegion);
    ZELDA_FIELD(histogramBlackWhite);
    ZELDA_FIELD(histogramGray);
#undef ZELDA_FIELD
    check(zeldaOffsets.value("timestampPxp").toInt() == offsetof(ZeldaUpdate, timestampPxp)
                  && zeldaOffsets.value("timestampEpdc").toInt()
                          == offsetof(ZeldaUpdate, timestampEpdc),
          "Wrong Zelda timestamp offsets");
    for (const int waitResult : { -1, 0, 490 }) {
        auto zelda = makeZeldaUpdate(area, true, 103);
        check(zelda.request.mode == 1 && zelda.request.waveform == 2 && !zelda.request.flags
                      && zelda.timestampPxp == 0 && zelda.timestampEpdc == 0,
              "Zelda full update has wrong waveform, flags or timestamps");
        calls = 0;
        int ticks = 0;
        result = submitUpdate(
                zelda,
                [&](unsigned long code, void *payload) {
                    if (++calls == 1) {
                        check(code == sendZeldaUpdate && payload == &zelda,
                              "Zelda did not send its complete request");
                        return 0;
                    }
                    const auto *done = static_cast<Completion *>(payload);
                    check(code == waitComplete && done->marker == 103 && !done->collision,
                          "Zelda did not wait for the submitted marker");
                    return waitResult;
                },
                [&] { return ticks++ == 0 ? 0 : 5100; });
        check(calls == 2 && result.ok == (waitResult >= 0) && result.fatal == (waitResult < 0),
              "Zelda mishandled its completion result");
    }
    std::puts("Kindle MTK ABI, damage bounds, stride, inversion and swipe guards passed.");
}
