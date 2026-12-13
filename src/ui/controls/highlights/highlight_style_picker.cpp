#include "ui/controls/labels/interface_label.h"
#include "highlight_style_picker.h"

namespace kobalt::ui {
HighlightStylePicker::HighlightStylePicker(const QString &selected,
                                           std::function<void(QString)> changed, QWidget *parent)
    : QWidget(parent)

{
    setObjectName("annotationStyles");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *row = new QHBoxLayout;
    layout->addLayout(row);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    for (const auto &style : { "shaded", "underline", "dotted" }) {
        const auto label = QString(style) == "shaded" ? strings::get("annotations.style_shaded")
                : QString(style) == "underline"       ? strings::get("annotations.style_underline")
                                                      : strings::get("annotations.style_dotted");
        auto *button = new HighlightStyleSample(style, label, QString(style) == "dotted", this);
        button->setChecked(selected == style);
        row->addWidget(button);
        connect(button, &QAbstractButton::clicked, this, [this, changed, style] {
            setSelectedStyle(QString::fromLatin1(style));
            changed(QString::fromLatin1(style));
        });
    }
    error = new kobalt::ui::InterfaceLabel(this);
    error->setObjectName("annotationStyleError");
    error->setFont(interfaceFont(px(23)));
    error->setWordWrap(true);
    error->setContentsMargins(px(20), px(4), px(20), px(12));
    layout->addWidget(error);
    error->hide();
    setFixedHeight(HighlightStyleSample::height());
}

void HighlightStylePicker::setSelectedStyle(const QString &selected)
{
    for (auto *button : findChildren<QAbstractButton *>())
        button->setChecked(button->objectName() == "annotationStyle_" + selected);
}

void HighlightStylePicker::setColor(const QString &color)
{
    for (auto *button : findChildren<QAbstractButton *>())
        if (auto *sample = dynamic_cast<HighlightStyleSample *>(button))
            sample->setColor(color);
}

void HighlightStylePicker::setError(const QString &message, const QString &selected)
{
    setSelectedStyle(selected);
    error->setText(message);
    error->show();
    setFixedHeight(HighlightStyleSample::height()
                   + qMax(error->sizeHint().height(), error->heightForWidth(qMax(1, width()))));
}
} // namespace kobalt::ui
