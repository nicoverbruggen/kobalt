#include "column_view.h"
#include "reader_source.h"
#include "engine_document.h"
#include "platform/api/position_codec.h"
#include "support/strings.h"
#include "engine/engine_activity.h"
#include <lvdocview.h>

namespace kobalt {
namespace {
lString32 cre(const QString &s)
{
    return Utf8ToUnicode(s.toUtf8().constData());
}

int compareAnchors(ldomDocument *doc, const QString &local, const QString &remote, QString *error)
{
    const ldomXPointerEx current(doc->createXPointer(cre(local)));
    const ldomXPointerEx incoming(doc->createXPointer(cre(remote)));
    if (current.isNull() || incoming.isNull()) {
        if (error)
            *error = strings::get("error.cannot_compare_the_reading_positions");
        return 0;
    }
    return incoming.compare(current);
}

} // namespace

QString EngineDocument::decodePosition(const PositionCodec &codec, const QString &location,
                                       QString *error)
{
    if (!codec) {
        if (error)
            *error = strings::get("error.no_supported_native_reading_position");
        return {};
    }
    const auto anchor = codec.decode(*this, location, error);
    if (!anchor.isEmpty() || windowFirst_ < 0)
        return anchor;
    // An unloaded chapter has a fragment in the DOM but no text. Its native
    // chapter start identifies the spine item without changing the visible page.
    QString chapter;
    if (codec.chapterAnchor) {
        chapter = codec.chapterAnchor(*this, location);
    } else {
        const auto start = codec.chapterStart(location);
        if (start.isEmpty() || start == location)
            return {};
        chapter = codec.decode(*this, start, nullptr);
    }
    const int item = spineItemIndex(chapter);
    if (item < 0 || (item >= windowFirst_ && item <= windowLast_))
        return {};
    auto *document = documentFor(item);
    return document ? codec.decode(*document, location, error) : QString();
}

bool EngineDocument::goToPlatform(const PositionCodec &codec, const QString &location,
                                  QString *error)
{
    const auto anchor = decodePosition(codec, location, error);
    if (anchor.isEmpty())
        return false;
    if (!goTo(anchor)) {
        if (error)
            *error = strings::get("error.cannot_select_the_native_text_position");
        return false;
    }
    nativeLocation_ = location;
    return true;
}

EngineDocument::PositionTarget EngineDocument::goToPlatformNearest(const PositionCodec &codec,
                                                                   const QString &location,
                                                                   QString *error)
{
    if (goToPlatform(codec, location, error))
        return PositionTarget::Exact;
    if (!codec)
        return PositionTarget::Unavailable;
    // A location without a fragment names the start of its chapter.
    const auto chapter = codec.chapterStart(location);
    if (!chapter.isEmpty() && goToPlatform(codec, chapter, nullptr))
        return PositionTarget::Chapter;
    if (codec.chapterAnchor) {
        const auto anchor = codec.chapterAnchor(*this, location);
        if (!anchor.isEmpty() && goTo(anchor))
            return PositionTarget::Chapter;
    }
    return goToFraction(0) ? PositionTarget::Book : PositionTarget::Unavailable;
}

OpeningResult EngineDocument::restoreSavedPosition(const QString &requested,
                                                   const QString &noteReference)
{
    const auto position = source_ ? source_->mapPosition(requested) : requested;
    const auto item = spineItemIndex(position);
    if (item < spineItemCount_ && goTo(position, noteReference))
        return {};
    OpeningResult result;
    result.recoveredPosition = true;
    if (resourceError().isEmpty() && item >= 0 && item < spineItemCount_
        && goTo(QString("/body/DocFragment[%1]").arg(item + 1)))
        return result;
    if (resourceError().isEmpty() && goToFraction(0))
        return result;
    const auto detail = resourceError();
    return detail.isEmpty()
            ? OpeningResult::failed(OpeningFailureKind::InvalidContent,
                                    strings::key("error.saved_reading_position_no_longer_exists"))
            : OpeningResult::failed(OpeningFailureKind::Io, "opening.resource-read", detail);
}

int EngineDocument::comparePlatformPosition(const PositionCodec &codec, const QString &location,
                                            QString *error)
{
    if (!engine_) {
        if (error)
            *error = strings::get("error.no_supported_native_reading_position");
        return 0;
    }
    const auto anchor = decodePosition(codec, location, error);
    return anchor.isEmpty() ? 0 : comparePosition(anchor, error);
}

int EngineDocument::comparePosition(const QString &requested, QString *error) const
{
    if (!engine_) {
        if (error)
            *error = strings::get("error.cannot_compare_the_reading_positions");
        return 0;
    }
    const auto anchor = source_->mapPosition(requested);
    const int item = spineItemIndex(anchor);
    if (windowFirst_ >= 0 && item >= 0 && item < spineItemCount_
        && (item < windowFirst_ || item > windowLast_))
        return item < windowFirst_ ? -1 : 1;
    return compareAnchors(engine_->getDocument(), anchor_, anchor, error);
}

int EngineDocument::describePosition(const QString &requested, QString *chapter, int *page,
                                     QString *error, const std::function<bool()> &current)
{
    const auto position = source_ ? source_->mapPosition(requested) : requested;
    const int item = spineItemIndex(position);
    const bool outside =
            windowFirst_ >= 0 && item >= 0 && (item < windowFirst_ || item > windowLast_);
    auto *document = outside ? documentFor(item, current) : this;
    if (!document || !document->engine_ || (current && !current())
        || document->engine_->getDocument()->createXPointer(cre(position)).isNull()) {
        *error = strings::get("error.cannot_compare_the_reading_positions");
        return 0;
    }
    *chapter = document->chapterTitle(position);
    const int number = bookPages({ position }, current).value(0, -1);
    *page = number > 0 ? number - 1 : -1;
    if (outside)
        return item < windowFirst_ ? -1 : 1;
    // The note text may live at the end of the book. Keep its exact location
    // for resume, but order sync progress at the passage that cites it.
    if (position == anchor_)
        return 0;
    return compareAnchors(engine_->getDocument(), chapterAnchor(), position, error);
}

QString EngineDocument::platformPosition(const PositionCodec &codec, QString *error) const
{
    if (codec)
        return codec.encode(*this, error);
    if (error)
        *error = strings::get("error.no_supported_native_reading_position");
    return {};
}

ResolvedChapters resolveChapterTargets(const Engine &engine, const PositionCodec &codec,
                                       const QVector<ChapterTarget> &contents,
                                       const QVector<ChapterTarget> &graph)
{
    if (!codec)
        return {};
    QMap<QString, QString> anchors;
    auto resolve = [&](const QVector<ChapterTarget> &targets) {
        QVector<ChapterLink> links;
        for (const auto &target : targets) {
            if (links.size() >= maximumChapterEntries)
                break;
            engineActivity().checkpoint();
            if (!anchors.contains(target.location))
                anchors.insert(target.location, codec.decode(engine, target.location, nullptr));
            links.append({ target.title, anchors.value(target.location), -1, target.depth,
                           target.words });
        }
        return links;
    };
    auto resolvedContents = resolve(contents);
    return { std::move(resolvedContents), resolve(graph) };
}
} // namespace kobalt
