#include "ui/controls/text.h"
#include "ui/controls/paging.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkPaging()
{
    {
        QWidget host;
        host.resize(600, 800);
        kobalt::ui::styleRoot(&host);
        kobalt::ui::PagerBar pager(&host, "test");
        for (int count : { 0, 1 }) {
            pager.setPage(0, count, {}, true);
            require(!pager.previous->isEnabled() && !pager.next->isEnabled(),
                    "Empty or single-page list enabled a turn");
            require(pager.turnTarget(-1) == 0 && pager.turnTarget(1) == 0,
                    "Empty or single-page list changed page");
        }
        pager.setPage(0, 3, {}, true);
        require(pager.previous->isEnabled() && pager.turnTarget(-1) == 2,
                "List previous did not wrap");
        pager.setPage(2, 3, {}, true);
        require(pager.next->isEnabled() && pager.turnTarget(1) == 0, "List next did not wrap");
        pager.setPage(2, 3);
        require(!pager.next->isEnabled() && pager.turnTarget(1) == 2,
                "Bounded content pager wrapped");
        auto *hint = host.findChild<QLabel *>("testContinuationHint");
        require(hint, "Paged list has no continuation hint");
        pager.setPage(0, 3);
        pager.setBlankArea({ 0, 500, 600, 100 });
        hint->ensurePolished();
        require(!hint->isHidden() && hint->font().italic(),
                "Paged list lost its italic continuation hint");
        require(hint->geometry() == QRect(0, 500, 600, 100),
                "Continuation hint escaped the blank area");
        require(hint->testAttribute(Qt::WA_TransparentForMouseEvents),
                "Continuation hint intercepts list taps");
        pager.setBlankArea({ 0, 500, 600, 1 });
        require(hint->isHidden(), "Continuation hint appeared in a short gap");
        pager.setBlankArea({ 0, 500, 1, 100 });
        require(hint->isHidden(), "Continuation hint appeared in a narrow gap");
        pager.setPage(2, 3, {}, true);
        pager.setBlankArea({ 0, 500, 600, 100 });
        require(hint->isHidden(), "Last list page promised more content");
        pager.setPage(0, 1);
        pager.setBlankArea({ 0, 500, 600, 100 });
        require(hint->isHidden(), "Single-page list promised more content");
        pager.setPage(0, 3);
        require(hint->isHidden(), "New list content reused a stale blank area");
    }
}
