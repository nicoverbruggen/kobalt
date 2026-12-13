#pragma once
class QWidget;
class QVBoxLayout;

namespace kobalt::reader {
// The sheet's pages, in this order. Header and footer is a full-screen view;
// the reader supplies its rows in AppearanceLayout.
enum class AppearancePage { Typography, Layout };

struct AppearanceLayout
{
    QWidget *typography = nullptr, *pageLayout = nullptr, *headerFooter = nullptr;
    QVBoxLayout *typeRows = nullptr, *pageRows = nullptr, *headerFooterRows = nullptr;
};
} // namespace kobalt::reader
