#pragma once
#include "publication/local_resources.h"
#include "support/strings.h"

namespace kobalt {
// Opening producers supply stable reasons. Only the presentation boundary
// resolves copy. Legacy resource/parser detail keeps its existing wording
// until those lower-level APIs have structured errors of their own.
inline QString openingMessage(const OpeningResult &result)
{
    const auto *failure = result.failure();
    return !failure                      ? QString()
            : !failure->detail.isEmpty() ? failure->detail
                                         : strings::get(failure->reason.constData());
}

inline QString inspectionMessage(const BookInspection &source)
{
    // Adobe's protection leaves its rights file next to the encrypted content.
    if (source.publication.protectedBook()
        || source.publication.names().contains("META-INF/rights.xml"))
        return strings::get("opening.protected");
    const auto *failure = source.result.failure();
    if (failure && failure->kind == OpeningFailureKind::HostUnavailable)
        return openingMessage(source.result);
    // A cut-off file has no readable ZIP directory, or is too short for one.
    const bool damaged = !failure || failure->kind != OpeningFailureKind::Unsupported
            || failure->reason == "error.unsupported_publication_directory" || source.size < 22;
    return damaged ? strings::get("opening.damaged") : openingMessage(source.result);
}
} // namespace kobalt
