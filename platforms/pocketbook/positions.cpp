#include "positions.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include <lvdocview.h>

namespace kobalt::pocketbook {
namespace {
QString string(const lString32 &value)
{
    return QString::fromUtf8(UnicodeToUtf8(value).c_str());
}

} // namespace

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
        if (!engine.engine_)
            return {};
        auto pointer = engine.engine_->getDocument()->createXPointer(
                Utf8ToUnicode(engine.anchor_.toUtf8().constData()));
        if (pointer.isNull())
            return {};
        const auto cfi = string(ldomEPubCFI(pointer).toString());
        const auto location = QStringLiteral("pbr:/webkit?##") + cfi;
        // A synthetic element, changed XML text or nonstandard OPF layout
        // can produce a plausible CFI for a different passage.
        const auto anchor = decode(other, location, nullptr);
        if (anchor.isEmpty() || anchor != string(pointer.toString()))
            return {};
        return location;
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
