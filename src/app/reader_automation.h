#pragma once
#include <QJsonObject>
#include <QPoint>
#include <QString>
#include <functional>

namespace kobalt {
// Tests, scenarios and benchmarks borrow this interface from the current reader.
// A reload replaces the window, so obtain it again after each opening.
class ReaderAutomation
{
public:
    // Skip the rapid input filter so a sample measures the turn.
    virtual void scriptedPageButton(int direction) = 0;

    // After a panel closes, wait until the reader accepts taps over its close cell.
    virtual bool closeGuardActive() const { return false; }

    // Tapping the selection opens its actions instead of dismissing the dictionary.
    virtual bool selectionContains(QPoint) const { return false; }

    // A visible reader must paint its first page before it can settle. That
    // paint can start more work, such as drawing neighbouring pages.
    virtual bool busy() const { return false; }

    // Remains set after the transition exhausts its save retries, until the next request.
    virtual bool transitionSaveFailed() const { return false; }

    // Optional in-memory driver for a temporary benchmark session. Commands
    // use normal reader operations: 1 forward, 2 backward, 3 local page, 4 book start, 5 page anchor.
    virtual QJsonObject benchmarkState() const { return {}; }

    virtual bool benchmarkCommand(int, int, const QString & = {}) { return false; }

    // Read the current state report without waiting for a file.
    virtual QJsonObject inspect() { return {}; }

    // Find the first whole word, turn to its page and report its centre in the page widget.
    virtual void locateText(const QString &, std::function<void(QPoint)> found)
    {
        found({ -1, -1 });
    }

    // Report the centre of the link with this label on the current page, in the page widget.
    virtual void locateLink(const QString &, std::function<void(QPoint)> found)
    {
        found({ -1, -1 });
    }

protected:
    ~ReaderAutomation() = default;
};
} // namespace kobalt
