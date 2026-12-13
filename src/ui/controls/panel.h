#pragma once
#include "ui/style/theme.h"
#include <QFrame>
#include <QLabel>

namespace kobalt::ui {
class Panel : public QFrame
{
public:
    explicit Panel(QWidget *parent = nullptr, Edges separators = {});

    void setEdges(Edges edges)
    {
        separators = edges;
        update();
    }

    void setEdgeWidth(int value)
    {
        edgeWidth = value;
        update();
    }

    void setSoftEdges(bool value)
    {
        softEdges = value;
        update();
    }

    // Density-scaled rules in the divider color, drawn after the separators.
    void setDividers(Edges edges)
    {
        dividers = edges;
        update();
    }

    // The palette role of the panel's paper. The theme sets the palette on
    // every widget, so a style sheet background would not last.
    void setFill(QPalette::ColorRole role)
    {
        fill = role;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Edges separators, dividers;
    bool softEdges = false;
    QPalette::ColorRole fill = QPalette::Window;
    int edgeWidth = 0; // Zero follows the current density; positive values are explicit widths.
};
} // namespace kobalt::ui
