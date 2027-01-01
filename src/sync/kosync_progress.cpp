#include "kosync_progress.h"
#include "kosync_position.h"
#include "support/document_title.h"
#include "support/qt_compat.h"
#include <QCryptographicHash>
#include <QFileInfo>
#include <QIODevice>
#include <cmath>

namespace kobalt::kosync {
QByteArray documentDigest(QIODevice &file)
{
    if (!file.isOpen() || file.isSequential())
        return {};
    const auto original = file.pos();
    QCryptographicHash hash(QCryptographicHash::Md5);
    bool ok = true;
    for (int sample = 0; sample < 12; ++sample) {
        // Lua's negative bit shift for the first sample places it at byte zero.
        const qint64 offset = sample == 0 ? 0 : qint64(1024) << (2 * (sample - 1));
        if (offset >= file.size())
            break;
        if (!file.seek(offset)) {
            ok = false;
            break;
        }
        const auto bytes = file.read(1024);
        if (bytes.isEmpty()) {
            ok = false;
            break;
        }
        hash.addData(bytes);
    }
    if (!file.seek(original))
        ok = false;
    return ok ? hash.result().toHex() : QByteArray();
}

QByteArray filenameDigest(const QString &path)
{
    const auto name = QFileInfo(path).fileName();
    return name.isEmpty()
            ? QByteArray()
            : QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Md5).toHex();
}

bool parseProgress(const QJsonObject &object, Progress *progress)
{
    *progress = {};
    if (object.isEmpty())
        return true;
    const auto position = object.value("progress"), percent = object.value("percentage");
    const auto timestamp = object.value("timestamp");
    // Grimmory can have a book-progress row before it has any KOSync state.
    // A percentage or timestamp means there is remote state we must not replace.
    if (position.isNull() && percent.isNull() && timestamp.isNull()
        && detail::hexDigest(object.value("document").toString().toLatin1())
        && object.value("device").isString() && object.value("device_id").isString())
        return true;
    if (!position.isString() || position.toString().isEmpty() || position.toString().size() > 4096
        || !percent.isDouble() || !std::isfinite(percent.toDouble()) || percent.toDouble() < 0
        || percent.toDouble() > 1 || !object.value("device").isString()
        || (!object.value("device_id").isUndefined() && !object.value("device_id").isString())
        || (!timestamp.isUndefined() && !timestamp.isNull()
            && (!timestamp.isDouble() || !std::isfinite(timestamp.toDouble())
                || timestamp.toDouble() < 0 || timestamp.toDouble() > 1e12)))
        return false;
    progress->position = position.toString();
    progress->percentage = percent.toDouble();
    progress->device = object.value("device").toString();
    progress->deviceId = object.value("device_id").toString();
    progress->timestamp = qint64(timestamp.toDouble());
    progress->found = true;
    return true;
}

Reconciler::Action Reconciler::observe(const Progress &remote, const QString &position,
                                       const QString &deviceId, bool smartSync)
{
    if (pending())
        return Action::Choose;
    const bool changed = remote.found
            && (!observed_.found || remote.position != observed_.position
                || remote.deviceId != observed_.deviceId
                || remote.timestamp != observed_.timestamp);
    const bool same = remote.found && samePosition(remote.position, position);
    // Smart sync also compares a position saved by this reader or seen on
    // the previous tap. Respect an explicit Stay here for that exact update.
    if (smartSync && remote.found && !same && (changed || !keptLocal_))
        return Action::Compare;
    if (changed && remote.deviceId != deviceId && !same) {
        offer(remote);
        return Action::Choose;
    }
    observed_ = remote;
    // A GET is not an acknowledgement of the PUT. Retain the choice if
    // the same remote update comes back after a failed upload.
    if (changed || !remote.found || same)
        keptLocal_ = false;
    // The Android worker may have uploaded a different position on pause.
    if (!remote.found || (changed && !same))
        uploaded_.clear();
    else if (same)
        uploaded_ = position;
    return position.isEmpty() || position == uploaded_ ? Action::Current : Action::Upload;
}

void Reconciler::uploaded(const QString &position)
{
    // The PUT superseded the previous GET. A later write can restore that
    // position even on a server that does not return timestamps.
    if (observed_.found && !samePosition(observed_.position, position))
        observed_ = {};
    uploaded_ = position;
    keptLocal_ = false;
}

QJsonObject Reconciler::deferredBaseline() const
{
    return qt::object({ { "found", observed_.found },
                        { "position", observed_.position },
                        { "device_id", observed_.deviceId },
                        { "timestamp", double(observed_.timestamp) },
                        // The Android job compares this with what the server holds.
                        { "uploaded", uploadPosition(uploaded_) },
                        { "pending", pending() } });
}

namespace detail {
bool hexDigest(const QByteArray &value)
{
    if (value.size() != 32)
        return false;
    for (const char ch : value)
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
            return false;
    return true;
}

bool validUpload(const Progress &progress)
{
    return !progress.position.isEmpty() && progress.position.size() <= 4096
            && std::isfinite(progress.percentage) && progress.percentage >= 0
            && progress.percentage <= 1;
}

QJsonObject encodeProgress(const QByteArray &document, const Progress &progress,
                           const QString &device, const QString &deviceId, const Metadata *metadata)
{
    QJsonObject object;
    object["document"] = QString::fromLatin1(document);
    object["progress"] = uploadPosition(progress.position);
    object["percentage"] = progress.percentage;
    object["device"] = device;
    object["device_id"] = deviceId;
    // The same object as KOReader's "Send document metadata". Missing values
    // are left out, as KOReader leaves out nil fields, and so is an empty object.
    if (metadata) {
        QJsonObject fields;
        if (!metadata->filename.isEmpty())
            fields["filename"] = metadata->filename;
        // KOReader sends its display title: the book's title, or the file
        // name without its extension when the book has none.
        const auto title = metadata->title.isEmpty() && !metadata->filename.isEmpty()
                ? documentTitle(metadata->filename)
                : metadata->title;
        if (!title.isEmpty())
            fields["title"] = title;
        if (!metadata->authors.isEmpty())
            fields["authors"] = metadata->authors;
        if (!fields.isEmpty())
            object["metadata"] = fields;
    }
    return object;
}

bool acknowledgesProgress(const QJsonObject &response, const QByteArray &document)
{
    // Grimmory confirms the write with a status message. If a
    // document is present, it must still match the uploaded digest.
    return response.contains("document")
            ? response.value("document").toString().toLatin1() == document
            : response.size() == 1 && response.value("status").toString() == "progress updated";
}

bool missingProgress(const QJsonObject &object)
{
    const bool missing = object.size() == 1 && object.value("status").toString() == "not found";
    // Grimmory distinguishes an existing book without progress
    // from a missing book or route. Only the former permits a PUT.
    const bool grimmoryMissing = object.size() == 3 && object.value("status").isDouble()
            && object.value("status").toDouble() == 404
            && object.value("message").toString() == "No progress found for user and book"
            && object.value("timestamp").isString()
            && !object.value("timestamp").toString().isEmpty();
    return missing || grimmoryMissing;
}
} // namespace detail
} // namespace kobalt::kosync
