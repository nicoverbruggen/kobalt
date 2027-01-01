#include "epub_raster.h"
#include <avif/avif.h>
#include <cstdlib>
#include <cstring>
#include <jxl/decode.h>
#include <memory>

namespace kobalt::raster {
Format format(const uint8_t *bytes, size_t count)
{
    if (count < 8)
        return Format::Other;
    if ((bytes[0] == 0xff && bytes[1] == 0x0a) || std::memcmp(bytes, "\0\0\0\x0cJXL ", 8) == 0)
        return Format::Jxl;
    if (std::memcmp(bytes + 4, "ftyp", 4) == 0) {
        const avifROData data{ bytes, count };
        if (count < 12 || !std::memcmp(bytes + 8, "avif", 4) || !std::memcmp(bytes + 8, "avis", 4)
            || avifPeekCompatibleFileType(&data))
            return Format::Avif;
    }
    return Format::Other;
}

namespace {
struct Request
{
    Size &size;
    uint8_t *rgba;
    void (*checkpoint)();

    bool accept(uint32_t width, uint32_t height)
    {
        if (!width || !height || width > 32768 || height > 32768
            || uint64_t(width) * height > pixelLimit)
            return false;
        if (rgba)
            return size.width == width && size.height == height;
        size = { width, height };
        return true;
    }

    void check() const
    {
        if (checkpoint)
            checkpoint();
    }
};

// A prefix can end in the middle of any box. Tell libavif that more input
// can follow so it can distinguish that case from a malformed box.
avifResult readPrefix(avifIO *io, uint32_t, uint64_t offset, size_t length, avifROData *out)
{
    const auto &data = *static_cast<const avifROData *>(io->data);
    if (offset > data.size || length > data.size - offset)
        return AVIF_RESULT_WAITING_ON_IO;
    *out = { data.data + offset, length };
    return AVIF_RESULT_OK;
}

Status avif(const uint8_t *bytes, size_t count, Request request)
{
    avifROData data{ bytes, count };
    avifIO prefix{};
    std::unique_ptr<avifDecoder, decltype(&avifDecoderDestroy)> decoder(avifDecoderCreate(),
                                                                        avifDecoderDestroy);
    if (!decoder)
        return Status::Invalid;
    decoder->maxThreads = 1;
    decoder->imageSizeLimit = pixelLimit;
    decoder->imageDimensionLimit = 32768;
    decoder->imageCountLimit = 4096;
    decoder->ignoreExif = decoder->ignoreXMP = AVIF_TRUE;
    if (!request.rgba) {
        prefix.data = &data;
        prefix.read = readPrefix;
        prefix.persistent = AVIF_TRUE;
        prefix.sizeHint = fileLimit;
        avifDecoderSetIO(decoder.get(), &prefix);
    } else if (avifDecoderSetIOMemory(decoder.get(), bytes, count) != AVIF_RESULT_OK) {
        return Status::Invalid;
    }
    const auto status = avifDecoderParse(decoder.get());
    if (status == AVIF_RESULT_WAITING_ON_IO)
        return Status::More;
    if (status != AVIF_RESULT_OK || !request.accept(decoder->image->width, decoder->image->height))
        return Status::Invalid;
    if (!request.rgba)
        return Status::Ready;
    request.check();
    if (avifDecoderNextImage(decoder.get()) != AVIF_RESULT_OK
        || !request.accept(decoder->image->width, decoder->image->height))
        return Status::Invalid;
    request.check();
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, decoder->image);
    rgb.depth = 8;
    rgb.format = AVIF_RGB_FORMAT_RGBA;
    rgb.pixels = request.rgba;
    rgb.rowBytes = request.size.width * 4;
    return avifImageYUVToRGB(decoder->image, &rgb) == AVIF_RESULT_OK ? Status::Ready
                                                                     : Status::Invalid;
}

// JPEG XL needs temporary planes in addition to the output raster. The
// decoder runs on one thread and owns each allocation until it calls free.
struct JxlBudget
{
    size_t available;

    struct alignas(std::max_align_t) Block
    {
        size_t bytes;
    };

    static void *allocate(void *context, size_t bytes)
    {
        auto &budget = *static_cast<JxlBudget *>(context);
        if (budget.available < sizeof(Block) || bytes > budget.available - sizeof(Block))
            return nullptr;
        auto *block = static_cast<Block *>(std::malloc(sizeof(Block) + bytes));
        if (!block)
            return nullptr;
        block->bytes = sizeof(Block) + bytes;
        budget.available -= block->bytes;
        return block + 1;
    }

    static void release(void *context, void *memory)
    {
        if (!memory)
            return;
        auto *block = static_cast<Block *>(memory) - 1;
        static_cast<JxlBudget *>(context)->available += block->bytes;
        std::free(block);
    }
};

Status jxl(const uint8_t *bytes, size_t count, Request request)
{
    JxlBudget budget{ request.rgba ? 128u * 1024 * 1024 : 4u * 1024 * 1024 };
    const JxlMemoryManager memory{ &budget, JxlBudget::allocate, JxlBudget::release };
    std::unique_ptr<JxlDecoder, decltype(&JxlDecoderDestroy)> decoder(JxlDecoderCreate(&memory),
                                                                      JxlDecoderDestroy);
    if (!decoder || JxlDecoderSetUnpremultiplyAlpha(decoder.get(), JXL_TRUE) != JXL_DEC_SUCCESS
        || JxlDecoderSubscribeEvents(decoder.get(), JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE)
                != JXL_DEC_SUCCESS
        || JxlDecoderSetInput(decoder.get(), bytes, count) != JXL_DEC_SUCCESS)
        return Status::Invalid;
    if (request.rgba)
        JxlDecoderCloseInput(decoder.get());
    const auto status = JxlDecoderProcessInput(decoder.get());
    if (status == JXL_DEC_NEED_MORE_INPUT)
        return Status::More;
    JxlBasicInfo info;
    if (status != JXL_DEC_BASIC_INFO
        || JxlDecoderGetBasicInfo(decoder.get(), &info) != JXL_DEC_SUCCESS
        || !request.accept(info.xsize, info.ysize))
        return Status::Invalid;
    if (!request.rgba)
        return Status::Ready;
    request.check();
    const JxlPixelFormat pixels{ 4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
    if (JxlDecoderProcessInput(decoder.get()) != JXL_DEC_NEED_IMAGE_OUT_BUFFER
        || JxlDecoderSetImageOutBuffer(decoder.get(), &pixels, request.rgba,
                                       size_t(info.xsize) * info.ysize * 4)
                != JXL_DEC_SUCCESS)
        return Status::Invalid;
    request.check();
    return JxlDecoderProcessInput(decoder.get()) == JXL_DEC_FULL_IMAGE ? Status::Ready
                                                                       : Status::Invalid;
}

Status read(const uint8_t *bytes, size_t count, Request request)
{
    switch (format(bytes, count)) {
    case Format::Avif:
        return avif(bytes, count, request);
    case Format::Jxl:
        return jxl(bytes, count, request);
    default:
        return Status::Invalid;
    }
}
} // namespace

Status probe(const uint8_t *bytes, size_t count, Size &size)
{
    const auto status =
            read(bytes, count < headerLimit ? count : headerLimit, { size, nullptr, nullptr });
    return status == Status::More && count >= headerLimit ? Status::Invalid : status;
}

bool decode(const uint8_t *bytes, size_t count, Size expected, uint8_t *rgba, void (*checkpoint)())
{
    return rgba && count <= fileLimit
            && read(bytes, count, { expected, rgba, checkpoint }) == Status::Ready;
}
} // namespace kobalt::raster
