#pragma once
#include <QString>
#include <functional>

class QWidget;

namespace kobalt {
namespace library {
class TransferDialog;

struct TransferAction
{
    std::function<TransferDialog *(QWidget *)> show;
    std::function<QString()> disabledReason;
};
} // namespace library
} // namespace kobalt
