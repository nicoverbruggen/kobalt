#pragma once
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/panel.h"
#include <QPaintEvent>

class PaintCountingButton : public kobalt::ui::Button
{
public:
    using Button::Button;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        Button::paintEvent(event);
    }
};

class PaintCountingCaptionButton : public kobalt::ui::CaptionButton
{
public:
    using CaptionButton::CaptionButton;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        CaptionButton::paintEvent(event);
    }
};

class PaintCountingOption : public kobalt::ui::DescribedOption
{
public:
    using DescribedOption::DescribedOption;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        DescribedOption::paintEvent(event);
    }
};

class PaintCountingListRow : public kobalt::ui::ListRow
{
public:
    using ListRow::ListRow;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        ListRow::paintEvent(event);
    }
};

class StyleCountingObserver : public QObject
{
public:
    int changes = 0;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::StyleChange)
            ++changes;
        return false;
    }
};

class PaintCountingObserver : public QObject
{
public:
    int paints = 0;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint)
            ++paints;
        return false;
    }
};

class PaintCountingPanel : public kobalt::ui::Panel
{
public:
    QRegion painted;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        painted += event->region();
        Panel::paintEvent(event);
    }
};

// Checks the production controls in pixels: geometry, borders, themes, labels, sliders, dictionary rendering and paging.
// Releases dismissed content while preserving fonts, temporary hides and fresh reopening.
