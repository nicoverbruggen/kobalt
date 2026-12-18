#pragma once
#include "platform/api/reader_update.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include <QWidget>
#include <QVector>

class QPushButton;

namespace kobalt {
ui::ChoiceModal *makeUpdateOffer(QWidget *parent, const QString &version);

UpdateChannel updateChannelFromPreferences(const QJsonObject &preferences);
UpdateChannel updateChannelFromPreferences(const QJsonObject &preferences, const QString &version);
UpdateChannelPreference updatePreferencesFor(std::function<QJsonObject()> read,
                                             std::function<void(QString, QJsonValue)> write);

class UpdateSettingsModal final : public ui::ModalOverlay
{
public:
    UpdateSettingsModal(QWidget *parent, CheckForUpdate check, UpdateChannelPreference preference);

private:
    void showResult(ui::ModalOverlay *modal, QPushButton *focus);
    UpdateChannel selectedChannel = UpdateChannel::Beta;
};
} // namespace kobalt
