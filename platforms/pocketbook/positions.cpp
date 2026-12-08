#include "positions.h"
#include "engine/blaze/adapter/engine_document.h"

namespace kobalt::pocketbook {
class PocketBookPositionCodec
{
public:
    static QString resolvePassage(const Engine &other, const QString &location, bool chapterOnly)
    {
        const QString prefix = QStringLiteral("pbr:/webkit?##");
        if (qstrcmp(other.name(), "crengine") != 0 || !location.startsWith(prefix)
            || location.size() > 8192)
            return {};
        return static_cast<const EngineDocument &>(other).epubCfiAnchor(location.mid(prefix.size()),
                                                                        {}, chapterOnly);
    }

    static QString decode(const Engine &engine, const QString &location, QString *)
    {
        return resolvePassage(engine, location, false);
    }

    static QString encode(const Engine &other, QString *)
    {
        if (qstrcmp(other.name(), "crengine") != 0)
            return {};
        const auto &engine = static_cast<const EngineDocument &>(other);
        const auto cfi = engine.currentEpubCfi();
        return cfi.isEmpty() ? QString() : QStringLiteral("pbr:/webkit?##") + cfi;
    }
};

PositionCodec positionCodec()
{
    return { PocketBookPositionCodec::decode, PocketBookPositionCodec::encode,
             [](const QString &) { return QString(); },
             [](const Engine &engine, const QString &location) {
                 return PocketBookPositionCodec::resolvePassage(engine, location, true);
             } };
}
} // namespace kobalt::pocketbook
