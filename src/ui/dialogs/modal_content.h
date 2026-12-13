#pragma once
#include <QBoxLayout>
#include <QImage>

#include "popup_card.h"

namespace kobalt::ui {
struct ModalContent
{
    QString description;
    QString title;
    QImage image;
    // The object name of the title label. Empty means "modalTitle".
    QString titleName = {};
};

PopupCard::Heading modalContent(PopupCard *card, const ModalContent &content);
} // namespace kobalt::ui
