#pragma once
#include <QJsonObject>
#include <QSize>
#include <functional>
#include <memory>

namespace kobalt {
class ReaderSession;
class SourceLease;

enum class ValidationResult { Opened, Failed, Interrupted };

// Give the sample a new session, no checkpoint and no paths into the user's
// profile. Only the reader's appearance defaults come from settings.
void openValidationBook(ReaderSession &session, QSize screen, const QJsonObject &settings,
                        const std::shared_ptr<SourceLease> &lease,
                        std::function<void(ValidationResult)> done);
} // namespace kobalt
