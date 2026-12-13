#include "ui/controls/buttons/back_button.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/theme.h"
#include "check.h"
#include <QApplication>

void checkExitButton(QApplication &app)
{
    {
        using namespace kobalt::ui;
        QWidget host;
        host.setFont(interfaceFont());
        styleRoot(&host);
        BackButton back("Exit Kobalt", &host);
        back.setObjectName("readingMenuReturn");
        back.setContentsMargins(0, 0, metrics::panel::exitLabelExtraRight, 0);
        // A late font change must not retain the width measured at construction.
        for (int pixels : { 40, 52 }) {
            setLook(&back, looks::brand(pixels));
            back.ensurePolished();
            back.resize(back.sizeHint().width(), 112);
            host.resize(600, 200);
            host.show();
            app.processEvents();
            const int available = back.width() - metrics::navigation::labelLeft
                    - metrics::navigation::labelRight - back.contentsMargins().right();
            require(back.fontMetrics().elidedText(back.text(), Qt::ElideRight, available)
                            == back.text(),
                    "Back button size hint truncates the Exit Kobalt caption");
        }
    }
}
