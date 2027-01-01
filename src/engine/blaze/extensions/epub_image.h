// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../../publication/epub_raster.h"
#include "koblaze.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <new>

namespace blaze {
class EpubImage final : public LVNodeImageSource
{
public:
    EpubImage(ldomNode *node, LVStreamRef stream) : LVNodeImageSource(node, stream) { }

    bool Decode(LVImageDecoderCallback *callback) override
    {
        namespace raster = kobalt::raster;
        const auto length = _stream->GetSize();
        if (!length || length > raster::fileLimit)
            return false;
        _stream->SetPos(0);
        // Layout normally needs a few hundred bytes. Grow the prefix only
        // when there are more boxes before the dimensions.
        const size_t limit = callback ? length : std::min<size_t>(length, raster::headerLimit);
        std::unique_ptr<uint8_t[]> bytes;
        size_t used = 0;
        raster::Size size;
        while (used < limit) {
            const size_t next = callback ? limit : std::min(limit, used ? used * 2 : 4096);
            std::unique_ptr<uint8_t[]> input(new (std::nothrow) uint8_t[next]);
            if (!input)
                return false;
            if (used)
                std::memcpy(input.get(), bytes.get(), used);
            bytes = std::move(input);
            while (used < next) {
                if (callback)
                    koblazeCheckCancel();
                lvsize_t count = 0;
                if (_stream->Read(bytes.get() + used, std::min<size_t>(next - used, 65536), &count)
                            != LVERR_OK
                    || !count)
                    return false;
                used += count;
            }
            const auto status = raster::probe(bytes.get(), used, size);
            if (status == raster::Status::Invalid)
                return false;
            if (status == raster::Status::Ready)
                break;
        }
        if (!size.width || !size.height || (_width && _width != int(size.width))
            || (_height && _height != int(size.height)))
            return false;
        _width = int(size.width);
        _height = int(size.height);
        if (!callback)
            return true;

        std::unique_ptr<lUInt32[]> pixels(new (std::nothrow) lUInt32[size_t(_width) * _height]);
        if (!pixels || !raster::decode(bytes.get(), used, size,
                                       reinterpret_cast<uint8_t *>(pixels.get()), koblazeCheckCancel))
            return false;
        koblazeCheckCancel();
        callback->OnStartRasterDecode(this, _width, _height);
        for (int y = 0; y < _height; ++y) {
            auto *row = pixels.get() + size_t(y) * _width;
            const auto *p = reinterpret_cast<const uint8_t *>(row);
            for (int x = 0; x < _width; ++x, p += 4)
                row[x] = (lUInt32(255 - p[3]) << 24) | (p[0] << 16) | (p[1] << 8) | p[2];
            if (!callback->OnLineDecoded(this, y, row)) {
                callback->OnEndDecode(this, true);
                return false;
            }
        }
        callback->OnEndDecode(this, false);
        return true;
    }
};
} // namespace blaze
