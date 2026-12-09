#pragma once
#include <QElapsedTimer>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <functional>

class QObject;
class QWidget;

namespace kobalt::ui {
// Times a panel from the input that opens it until its first paint has
// finished, and writes one "panel-open" diagnostics event. Stages record the
// time since the previous stage, so an asynchronous lookup and the synchronous
// open call can be told apart. Nothing is recorded while diagnostics are off.
class PanelTiming
{
public:
    explicit PanelTiming(const QString &panel);
    void stage(const char *name);
    void field(const char *name, double value);
    // Ends the "open" stage and reports once the panel has painted.
    void finish(QWidget *panel);

private:
    QElapsedTimer total, step;
    QJsonObject fields;
    bool active;
};

// Calls `painted` once `widget` has finished its next paint, including the
// layout that painting can trigger. Nothing is called if it hides first.
void afterNextPaint(QWidget *widget, std::function<void()> painted);

// Gives a control's change a frame of its own before slow work: once the
// current event returns, paints the visible `widgets` now, which flushes them
// to the screen, then runs `call` in a later turn. Nothing runs once
// `context` is gone.
void repaintThen(QObject *context, const QVector<QWidget *> &widgets, std::function<void()> call);
} // namespace kobalt::ui
