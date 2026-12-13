#include "ui/controls/widget_traits.h"
#include "ui/style/look.h"
#include "hosts/kobo/common/browser_handoff.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkBrowserHandoff()
{
    {
        QWidget reader;
        reader.show();
        kobalt::BrowserHandoff handoff;
        bool suspended = false;
        handoff.begin(&reader, [&] { return !suspended; });
        QWidget wireless;
        wireless.setObjectName("N3Dialog");
        wireless.show();
        QApplication::processEvents();
        require(reader.isVisible(), "Unrelated native dialog hid the reader");
        wireless.hide();
        QApplication::processEvents();
        QWidget dialog;
        dialog.setObjectName("N3Dialog");
        QWidget browser(&dialog);
        browser.setObjectName("N3BrowserView");
        dialog.show();
        browser.show();
        QApplication::processEvents();
        require(reader.isHidden(), "Native browser did not hide the modal reader");
        require(kobalt::BrowserHandoff::activeFor(&reader),
                "Browser handoff did not block the visibility check from waking the reader");
        dialog.hide();
        QApplication::processEvents();
        require(reader.isVisible(), "Closing the native browser did not restore the reader");
        require(!kobalt::BrowserHandoff::activeFor(&reader),
                "Closed browser kept the reader wake blocked");
        handoff.begin(&reader, [&] { return !suspended; });
        dialog.show();
        browser.show();
        QApplication::processEvents();
        suspended = true;
        dialog.hide();
        QApplication::processEvents();
        require(reader.isHidden() && kobalt::BrowserHandoff::activeFor(&reader),
                "Sleeping the browser released its reader handoff");
        suspended = false;
        dialog.show();
        QApplication::processEvents();
        require(reader.isHidden(), "Waking the browser restored the reader above it");
        dialog.hide();
        QApplication::processEvents();
        require(reader.isVisible() && !kobalt::BrowserHandoff::activeFor(&reader),
                "Closing the resumed browser did not restore the reader");
        auto *removed = new QWidget;
        removed->setObjectName("N3Dialog");
        auto *removedBrowser = new QWidget(removed);
        removedBrowser->setObjectName("N3BrowserView");
        handoff.begin(&reader, [&] { return !suspended; });
        removed->show();
        QApplication::processEvents();
        suspended = true;
        delete removed;
        QApplication::processEvents();
        require(reader.isHidden() && !kobalt::BrowserHandoff::activeFor(&reader),
                "Destroyed browser left a suspended reader held indefinitely");
    }
    {
        // A reader in a page of Nickel's view stack hides with its page, before
        // the browser shows. It must already count as covered on that hide, or
        // it drops its dictionary lookup.
        struct PageReader final : QWidget
        {
            using QWidget::QWidget;
            bool coveredOnHide = false;
            int changes = 0;

            bool event(QEvent *event) override
            {
                if (event->type() == QEvent::DynamicPropertyChange)
                    ++changes;
                return QWidget::event(event);
            }

            void hideEvent(QHideEvent *event) override
            {
                coveredOnHide = kobalt::BrowserHandoff::activeFor(this);
                QWidget::hideEvent(event);
            }
        };

        QWidget page;
        auto *reader = new PageReader(&page);
        require(!kobalt::BrowserHandoff::activeFor(reader), "A new page has no browser");
        const int before = reader->changes;
        kobalt::platform::NativeBrowser::setActive(reader, false);
        kobalt::platform::NativeBrowser::setActive(reader, false);
        require(reader->changes == before + 1,
                "The first explicit false must notify the reader once");
        page.show();
        QApplication::processEvents();
        kobalt::BrowserHandoff handoff;
        handoff.begin(reader, [] { return true; });
        page.hide();
        QApplication::processEvents();
        require(reader->coveredOnHide,
                "A reader page hidden for the browser did not count as covered while hiding");
        require(!kobalt::BrowserHandoff::activeFor(&page),
                "A browser over an embedded reader marked its host window");
        QWidget dialog;
        dialog.setObjectName("N3Dialog");
        QWidget browser(&dialog);
        browser.setObjectName("N3BrowserView");
        dialog.show();
        QApplication::processEvents();
        dialog.hide();
        page.show();
        QApplication::processEvents();
        require(!kobalt::BrowserHandoff::activeFor(reader),
                "Closing the browser kept the reader page covered");
        handoff.begin(reader, [] { return true; });
        page.hide();
        page.show();
        QApplication::processEvents();
        require(!kobalt::BrowserHandoff::activeFor(reader),
                "A reader page shown again before any browser stayed covered");
    }
}
