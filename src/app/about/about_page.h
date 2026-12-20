#pragma once
#include "platform/api/reader_update.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include <QWidget>
#include <QVector>

class QPushButton;

namespace kobalt {
// The same build information and content in reader Settings and the Library.
class AboutPage final : public QWidget
{
public:
    explicit AboutPage(QWidget *parent = nullptr, std::function<void()> manageUpdates = {},
                       const QStringList &providerIds = {}, bool otaTrial = false);
    static QString versionText(Qt::TextFormat format = Qt::PlainText);
    QVector<int> pageStarts(int availableHeight) const;
    QMetaObject::Connection onAcknowledgments(QObject *context, std::function<void()> open);

private:
    QPushButton *acknowledgmentsButton;
    QWidget *buildStart;
    QWidget *providersHeading = nullptr;
};
} // namespace kobalt
