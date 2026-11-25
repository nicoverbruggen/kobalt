#pragma once
class QWidget;

namespace kobalt::platform {
enum class RefreshIntent {
    UiText,
    Cover,
    ReadingPage,
    ReadingText,
    CleanPage,
};

// Applies the widget policy before Qt paints. The selected platform translates
// the request using its display and theme. Qt supplies the actual flush damage.
void requestRefresh(QWidget *widget, RefreshIntent intent);
void setReaderRefreshWindow(QWidget *widget);

inline void textRefresh(QWidget *widget)
{
    requestRefresh(widget, RefreshIntent::UiText);
}

inline void coverRefresh(QWidget *widget)
{
    requestRefresh(widget, RefreshIntent::Cover);
}
} // namespace kobalt::platform
