#include "transfer_qr.h"
#include "../../dependencies/qrcodegen/qrcodegen.h"
#include <QString>

namespace kobalt {
QImage transferQr(const QString &url)
{
    constexpr int version = 10;
    constexpr int border = 4;
    uint8_t scratch[qrcodegen_BUFFER_LEN_FOR_VERSION(version)];
    uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(version)];
    if (url.isEmpty()
        || !qrcodegen_encodeText(url.toUtf8().constData(), scratch, code, qrcodegen_Ecc_MEDIUM, 1,
                                 version, qrcodegen_Mask_AUTO, true))
        return {};
    const int size = qrcodegen_getSize(code);
    QImage image(size + 2 * border, size + 2 * border, QImage::Format_RGB32);
    image.fill(Qt::white);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            if (qrcodegen_getModule(code, x, y))
                image.setPixel(x + border, y + border, qRgb(0, 0, 0));
    return image;
}
} // namespace kobalt
