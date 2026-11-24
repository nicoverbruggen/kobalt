#pragma once
#include "platform/api/reader_update.h"
#include "ui/dialogs/modals.h"
#include <QWidget>
#include <QVector>

class QPushButton;

namespace kobalt {

// The same build information and content in reader Settings and the Library.
class AboutPage final : public QWidget
{
public:
    explicit AboutPage(QWidget *parent = nullptr, std::function<void()> manageUpdates = {});
    static QString versionText(Qt::TextFormat format = Qt::PlainText);
    int actionsTop() const;
    QVector<int> pageStarts(int availableHeight) const;
    QPushButton *acknowledgmentsButton;

private:
    QWidget *buildStart;
};

class UpdateSettingsModal final : public ui::ModalOverlay
{
public:
    static bool stableChannelAvailable();
    UpdateSettingsModal(QWidget *parent, CheckForUpdate check, UpdateChannelPreference preference);

private:
    std::function<void()> installUpdate;
    unsigned checkGeneration = 0;
    UpdateChannel selectedChannel = UpdateChannel::Beta;
};

} // namespace kobalt
