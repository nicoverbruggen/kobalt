#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/brand_icon.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/modal_content.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "support/strings.h"
#include "opening.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include <QResizeEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QLocale>
#include <QTimer>
#include "ui/style/metrics.h"
#include "platform/api/display_refresh.h"
#include "support/qt_compat.h"
#include <QApplication>
#include <QPointer>
#include <QProgressBar>
#include <QPainter>
#include <QFontMetricsF>
#include <QScreen>
#include <functional>
#include "support/reading_density.h"
#include "opening_dialog.h"

namespace kobalt {
namespace {
using opening::OpeningDialog;

class OpeningView final : public ReaderOpeningView
{
public:
    OpeningView(QWidget *background, const QJsonObject &preferences,
                PresentationFactory presentation, bool embedded = false, bool deferred = false,
                bool cancellable = true)
        : dialog(new OpeningDialog(background, preferences.value("dark_mode").toBool(false),
                                   std::move(presentation), embedded, cancellable))
    {
        if (!deferred)
            dialog->prepareControls(preferences);
        if (embedded)
            return;
        auto *screen = QGuiApplication::primaryScreen();
        dialog->setGeometry(screen->geometry());
        QObject::connect(screen, &QScreen::geometryChanged, dialog,
                         [window = dialog](const QRect &geometry) {
                             if (window)
                                 window->setGeometry(geometry);
                         });
    }

    ~OpeningView() override
    {
        if (dialog) {
            dialog->hide();
            dialog->deleteLater();
        }
    }

    QDialog *window() const override { return dialog; }

    void showFallback(OpeningFallback state, const QString &brand) override
    {
        if (dialog)
            dialog->showFallback(state, brand);
    }

    void setCover(const QImage &thumbnail) override
    {
        if (dialog)
            dialog->setCover(thumbnail);
    }

    void setProgress(int percent) override
    {
        if (dialog)
            dialog->setProgress(percent);
    }

    void showProgress(int percent) override
    {
        if (dialog)
            dialog->showProgress(percent);
    }

    void afterFirstPaint(std::function<void()> callback) override
    {
        if (dialog) {
            dialog->afterFirstPaint(std::move(callback));
        }
    }

    void setReopening() override
    {
        if (dialog)
            dialog->setReopening();
    }

    void prepareControls(const QJsonObject &preferences, OpeningControls controls) override
    {
        if (dialog)
            dialog->prepareControls(preferences, controls);
    }

    void refreshFonts() override
    {
        if (dialog) {
            dialog->refreshFonts();
        }
    }

private:
    QPointer<OpeningDialog> dialog;
};
} // namespace

std::unique_ptr<ReaderOpeningView>
createOpening(QWidget *background, const QJsonObject &preferences, PresentationFactory presentation)
{
    return std::make_unique<OpeningView>(background, preferences, std::move(presentation));
}

std::unique_ptr<ReaderOpeningView> createEmbeddedOpening(QWidget *parent,
                                                         PresentationFactory presentation,
                                                         bool deferred, bool cancellable)
{
    QJsonObject preferences;
    preferences["dark_mode"] = ui::darkTheme(parent);
    return std::make_unique<OpeningView>(parent, preferences, std::move(presentation), true,
                                         deferred, cancellable);
}

std::unique_ptr<ReaderOpeningView> createOpeningSurface(QWidget *parent, bool dark,
                                                        PresentationFactory presentation)
{
    QJsonObject preferences;
    preferences["dark_mode"] = dark;
    return std::make_unique<OpeningView>(parent, preferences, std::move(presentation), false, true);
}
} // namespace kobalt
