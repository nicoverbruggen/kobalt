#pragma once
#include "pages/styling_page.h"
#include "reading/style_sample_cache.h"
#include <QMap>
#include <QObject>

namespace kobalt {
class ReaderSession;

namespace reader {
// One per reader or Library settings panel. Settings can be rebuilt while a cancelled render is finishing.
class StylingSamples final : public QObject
{
public:
    void show(SettingsPanel &panel, StylingPage::Feature feature, const ReaderSession &session,
              QSize page, bool landscape, bool dark, const QJsonObject &fallbackFaces);
    void showJustification(SettingsPanel &panel, const EngineFontInputs &fonts, bool dark);
    void cancel();

    // A cancelled job still counts until its reply reaches the GUI thread.
    bool busy() const { return pending > 0; }

private:
    void render(SettingsPanel &panel, StylingPage::Feature feature, const EngineFontInputs &fonts,
                StyleSampleRequest request, bool landscape);
    StyleSampleCache cache;
    QMap<StylingPage::Feature, std::shared_ptr<std::atomic_bool>> renders;
    int pending = 0;
};
} // namespace reader
} // namespace kobalt
