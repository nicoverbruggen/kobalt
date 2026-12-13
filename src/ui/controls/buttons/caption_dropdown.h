#pragma once
#include "button.h"

namespace kobalt::ui {
// A list strip's caption that opens choices: the choice's name in capitals
// and a chevron, as the Library's sort. Busy shows scan progress beside it;
// plain names the view, with no choices to open.
class CaptionDropdown : public Button
{
public:
    explicit CaptionDropdown(QWidget *parent);
    enum class Mode { Choices, Plain, Scanning };
    void setLabel(const QString &text);
    void setCaption(Mode mode, const QString &value, bool choicesAllowed = true);
    bool reserveProgress(int width);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Mode mode = Mode::Choices;
    QString label;
    int progressWidth = 0;
    bool fitsBeside(int progress) const;
    static QFont labelFont();
};
} // namespace kobalt::ui
