#pragma once
#include "style_sample_sheet.h"
#include <QPointer>
#include <QVector>
#include <functional>

class QGridLayout;
class QVBoxLayout;

namespace kobalt::reader {
// Lines below text: a few lines of the book's text above a row for each choice,
// laid out like the Text and Layout panels.
class RuledLinesSheet final : public StyleSampleSheet
{
public:
    using Choice = StylingPage::RuledLines;
    RuledLinesSheet(QWidget *parent, const Choice &choice,
                    std::function<void(const Choice &)> chosen, bool showPreview = true);

    StylingPage::Feature feature() const override { return StylingPage::Feature::RuledLines; }

    void setSample(const StyleSample &sample) override;
    void retire() override;
    // The preview shows this many lines, or fewer when the text is large.
    static constexpr int previewLines = 3;
    static int previewWidth(const QWidget *parent);

private:
    class Preview;
    // Returns the row.
    QWidget *addSegments(QVBoxLayout *rows, const QString &name, const char *caption,
                         const QString &key, const QStringList &values, int current,
                         void (*choose)(Choice &, int));
    void addShade(QVBoxLayout *rows);
    void addOffset(QVBoxLayout *rows);
    void choose(const Choice &next);
    void showChoice();
    void arrange(bool columns);
    void fit();
    Choice choice;
    std::function<void(const Choice &)> chosen;
    QPointer<Preview> preview;
    QGridLayout *grid = nullptr;
    QWidget *lines = nullptr, *position = nullptr;
    // Rows that have no effect without lines.
    QVector<QWidget *> dependent;
};
} // namespace kobalt::reader
