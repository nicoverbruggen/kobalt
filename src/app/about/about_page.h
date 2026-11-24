#pragma once
#include "platform/api/reader_update.h"
#include <QWidget>
#include <QVector>

class QPushButton;

namespace kobalt {

// The same build information and content in reader Settings and the Library.
class AboutPage final : public QWidget
{
public:
    explicit AboutPage(QWidget *parent = nullptr, CheckForUpdate check = {},
                       UpdateChannelPreference preference = {});
    static QString versionText(Qt::TextFormat format = Qt::PlainText);
    int actionsTop() const;
    QVector<int> pageStarts(int availableHeight) const;
    QPushButton *acknowledgmentsButton;

private:
    std::function<void()> installUpdate;
    unsigned checkGeneration = 0;
    UpdateChannel selectedChannel = UpdateChannel::Beta;
    QWidget *buildStart;
};

} // namespace kobalt
