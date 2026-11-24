#pragma once
#include <QWidget>
#include <QVector>

class QPushButton;

namespace kobalt {

// The same build information and content in reader Settings and the Library.
class AboutPage final : public QWidget
{
public:
    explicit AboutPage(QWidget *parent = nullptr);
    static QString versionText(Qt::TextFormat format = Qt::PlainText);
    int actionsTop() const;
    QVector<int> pageStarts(int availableHeight) const;
    QPushButton *acknowledgmentsButton;

private:
    QWidget *buildStart;
};

} // namespace kobalt
