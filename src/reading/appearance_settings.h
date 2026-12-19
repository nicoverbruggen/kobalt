#pragma once
#include "settings/preferences.h"
#include "settings/typography.h"
#include "support/reading_density.h"

namespace kobalt::appearance {
// Defaults for a book without saved typography, in the current screen density.
QJsonObject bookDefaults(const QJsonObject &preferences, int marginLimit = 120);
void applyBookDefaults(QJsonObject &saved, const QJsonObject &defaults);
// Records only text. Global layout and reading position stay separate.
void rememberTextLayout(QJsonObject &preferences, const QJsonObject &state);
// Capture the density with the text and convert margins to 300 ppi before queuing a write.
QJsonObject layoutMemory(const QJsonObject &state);
QJsonObject mergeLayoutMemory(QJsonObject preferences, const QJsonObject &memory,
                              const QJsonObject &previousMargins = {});
// Global layout takes precedence over legacy book values.
// Converts the legacy global Bionic Reading key unless Bold Reading is already set.
QJsonObject readerPreferences(const QJsonObject &global, const QJsonObject &book);
// The typography that Restore appearance defaults selects.
QJsonObject typographyDefaults();
// Reproducible typography for host-selected evaluation publications.
QJsonObject benchmarkTypography();
// Apply to the opening viewport and the reader's in-memory settings only.
void applyBenchmarkLayout(QJsonObject &preferences);
// A global default selects the override for new books, not Publisher Fonts.
// Existing saved book selections stay unchanged.
void applyFontDefault(QJsonObject &saved, const QJsonObject &preferences);
} // namespace kobalt::appearance
