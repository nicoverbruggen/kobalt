#pragma once
#include "engine_fixtures.h"

namespace kobalt::test {
// 16 × 16 lossless red squares encoded with avifenc and libjxl. The right
// half has 50% opacity. The second frame of the animation is green.
inline BookFiles epubImages()
{
    const auto avif = QByteArray::fromBase64(
            "AAAAIGZ0eXBhdmlmAAAAAGF2aWZtaWYxbWlhZk1BMUEAAAGGbWV0YQAAAAAAAAAhaGRscgAAAAAAAAAAcGljdAAA"
            "AAAAAAAAAAAAAAAAAAAOcGl0bQAAAAAAAQAAACxpbG9jAAAAAEQAAAIAAQAAAAEAAAHDAAAAIgACAAAAAQAAAa4A"
            "AAAVAAAAQmlpbmYAAAAAAAIAAAAaaW5mZQIAAAAAAQAAYXYwMUNvbG9yAAAAABppbmZlAgAAAAACAABhdjAxQWxw"
            "aGEAAAAAGmlyZWYAAAAAAAAADmF1eGwAAgABAAEAAADDaXBycAAAAJ1pcGNvAAAAFGlzcGUAAAAAAAAAEAAAABAA"
            "AAAQcGl4aQAAAAADCAgIAAAADGF2MUOBIAAAAAAAE2NvbHJuY2x4AAEADQAAgAAAAA5waXhpAAAAAAEIAAAADGF2"
            "MUOBABwAAAAAOGF1eEMAAAAAdXJuOm1wZWc6bXBlZ0I6Y2ljcDpzeXN0ZW1zOmF1eGlsaWFyeTphbHBoYQAAAAAe"
            "aXBtYQAAAAAAAAACAAEEAQKDBAACBAEFhgcAAAA/bWRhdBIACgUYDP/YVDIKRAAAjKqoVSumgBIACgg4DP/YQENA"
            "CDIUEAAAABS5uMDf00UXignEqOTrt2M=");
    const auto jxl =
            QByteArray::fromBase64("/wpDwEoIABAAeABLGIsVANSIF4OkC4gA0Eng3eLfT0F0xZWQ+YdApwM=");
    const auto animation = QByteArray::fromBase64(
            "AAAADEpYTCANCocKAAAAFGZ0eXBqeGwgAAAAAGp4bCAAAAA6anhscAAAAAD/CkMETQBgTQgAIBkAAHgASxiLFQDU"
            "iBeDpAuIANBJ4N3i309BdMWVkPmHQKcDAAAANmp4bHCAAAABCAAgWQAAiABLGIsVABwQL8Z4kbwLiACgRlwAoEDk"
            "jwEg7B8nDNH6EKcA");
    return { { "art.avif", avif }, { "art.jxl", jxl }, { "animation.jxl", animation } };
}

inline BookFiles imageBook(const QString &name, const QByteArray &image, bool cover)
{
    const auto file = name.toUtf8();
    auto files =
            publisherPackage("en", "Illustration",
                             { { "c.xhtml", publisherHtml("<img src='" + file + "' alt='red'/>") },
                               { name, image } },
                             "<itemref idref='c.xhtml'/>");
    const auto mime = "image/" + file.mid(file.indexOf('.') + 1);
    files["book.opf"].replace("font/ttf", cover ? mime + "\" properties=\"cover-image" : mime);
    return files;
}
} // namespace kobalt::test
