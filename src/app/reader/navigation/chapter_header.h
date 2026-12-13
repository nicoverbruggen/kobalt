#pragma once
#include <QPushButton>

namespace kobalt::reader {
// Input and accessibility target only. The cached header image supplies its
// pixels and invalidates only the part whose text changed.
class ChapterHeader : public QPushButton
{
public:
    explicit ChapterHeader(QWidget *parent);
};
} // namespace kobalt::reader
