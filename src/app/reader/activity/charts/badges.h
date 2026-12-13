#pragma once
#include "reading/reading_activity.h"
#include <QPair>
#include <QWidget>

class QPainter;

namespace kobalt::activity_ui {
// Milestones in a grid. `named` puts the kind under each shape; a page that
// groups them by kind leaves it out. A milestone ahead shows its progress.
class Badges final : public QWidget
{
public:
    explicit Badges(QWidget *parent, const QString &name = QStringLiteral("activityMilestones"));
    // A badge's column: room for the shape and for the widest count below it, so
    // counts never run together at a large text size.
    static int columnWidth(const QVector<activity::Milestone> &milestones);
    void setMilestones(const QVector<activity::Milestone> &values, int columnCount, bool names);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<activity::Milestone> milestones;
    int columns = 4;
    bool named = true;
};
} // namespace kobalt::activity_ui
