#pragma once
#include <QWidget>
#include <QVector>
#include <functional>

namespace kobalt::reader {
class MenuProgressStrip final : public QWidget
{
public:
    explicit MenuProgressStrip(QWidget *parent);

    void setPosition(const QString &page, int progress, double fraction,
                     const QVector<double> &ticks, int actionsHeight);

    int stripHeight() const;

    int actionsBottom() const;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    static int trackHeight();

    static int markerOverhang();

    int trackTop() const;

    static QFont captionFont();

    QString pageLabel, percentLabel;
    double bookFraction = 0;
    QVector<double> chapterTicks;
    int actionHeight = 0;
};
} // namespace kobalt::reader
