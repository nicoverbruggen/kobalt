#include "validation_book.h"
#include "publication/zip_resource.h"
#include "reading/appearance_settings.h"
#include "reading/open_request.h"
#include "reading/reader_session.h"

namespace kobalt {
void openValidationBook(ReaderSession &session, QSize screen, const QJsonObject &settings,
                        const std::shared_ptr<SourceLease> &lease,
                        std::function<void(ValidationResult)> done)
{
    // Qt resources have no file descriptor to pin. Read each member directly
    // from the immutable bundle and check its CRC before accepting the page.
    const auto path = QStringLiteral(":/kobalt/validation-book");
    const ResourceFactory resources = [path, lease](const QMap<QString, qint64> &sizes,
                                                    const QString &,
                                                    std::shared_ptr<std::atomic_bool> cancelled) {
        const auto read = [path, lease](const QString &name, const ResourceCache::Sink &sink,
                                        QString *) {
            ZipResource member;
            if (!member.open(path, name))
                return false;
            while (!member.finished() && member.valid() && !lease->revoked()) {
                const auto bytes = member.next();
                if (!bytes.isEmpty() && !sink(bytes.constData(), bytes.size()))
                    return false;
            }
            return member.finished() && member.valid() && !lease->revoked();
        };
        return std::make_shared<ResourceCache>(sizes.keys(), read, cancelled);
    };
    session.setScreenSize(screen);
    OpenRequest request{
        QStringLiteral("validation-book"), path, screen, {}, {}, lease, resources
    };
    request.appearanceDefaults = appearance::bookDefaults(
            appearance::readerPreferences(settings, {}), session.marginLimit());
    session.open(
            std::move(request), [&session, done = std::move(done)](const OpeningResult &result) {
                if (result.ready()) {
                    const bool shown = session.pages() > 0 && !session.image().isNull();
                    done(shown ? ValidationResult::Opened : ValidationResult::Failed);
                    return;
                }
                const auto kind = result.failure()->kind;
                done(kind == OpeningFailureKind::Cancelled || kind == OpeningFailureKind::Revoked
                             ? ValidationResult::Interrupted
                             : ValidationResult::Failed);
            });
}
} // namespace kobalt
