#pragma once
#include <QWidget>
#include <QVector>

namespace kobalt::reader {
class ZenStatsPanel final : public QWidget
{
public:
    struct Figure
    {
        QVector<QPair<QString, QString>> parts; // Each number with its unit.
        QString caption;
        bool approximate = false;

        bool operator==(const Figure &other) const
        {
            return parts == other.parts && caption == other.caption
                    && approximate == other.approximate;
        }
    };

    explicit ZenStatsPanel(QWidget *parent);

    void setFigures(const QVector<Figure> &next);

    // The figures' text, for checks and accessibility.
    QString text() const;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<Figure> figures;
};
} // namespace kobalt::reader
