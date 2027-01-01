#include "kobalt_settings.h"
#ifndef Q_MOC_RUN
#  include "app/library/transfer_dialog.h"
#endif
#include "native_font_scale.h"
#include "native_labels.h"
#include "native_network_state.h"
#include "native_symbol.h"
#include "library_tab.h"
#include "build_info.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QCoreApplication>
#include <QFontInfo>
#include <QEvent>
#include <QLabel>
#include <QMargins>
#include <QPointer>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionButton>
#include <cstring>
#include <new>
#include <utility>

namespace kobalt {
namespace nickel {
namespace {
// Nickel's own settings dialog and controls. The same symbols exist on 4.38,
// 4.46 and 6.0; N3Dialog::setLargeTitle takes a second string on 6.0.
struct SettingsApi
{
    // TouchCheckBox is 88 bytes on 4.46. The allocation leaves room for later
    // firmware; the native destructor frees it.
    static constexpr std::size_t checkBoxAllocation = 0x200;
    static constexpr std::size_t pagerAllocation = 0x400;
    void (*checkBox)(void *,
                     QWidget *) = symbol<decltype(checkBox)>("_ZN13TouchCheckBoxC1EP7QWidget");
    void (*paging)(void *,
                   QWidget *) = symbol<decltype(paging)>("_ZN15PagingContainerC1EP7QWidget");
    void (*addWidget)(QWidget *, QWidget *) =
            symbol<decltype(addWidget)>("_ZN15PagingContainer9addWidgetEP7QWidget");
    void (*setPage)(QWidget *, int) = symbol<decltype(setPage)>("_ZN15PagingContainer7setPageEi");
    void (*nextPage)(QWidget *) = symbol<decltype(nextPage)>("_ZN15PagingContainer8nextPageEv");
    void (*prevPage)(QWidget *) = symbol<decltype(prevPage)>("_ZN15PagingContainer8prevPageEv");
    void (*setGestureDelegate)(QWidget *, QObject *) = symbol<decltype(setGestureDelegate)>(
            "_ZN15PagingContainer18setGestureDelegateEP7QObject");
    QWidget *(*dialog)(QWidget *, bool) =
            symbol<decltype(dialog)>("_ZN15N3DialogFactory9getDialogEP7QWidgetb");
    void (*setTitle)(QWidget *, const QString &) =
            symbol<decltype(setTitle)>("_ZN8N3Dialog8setTitleERK7QString");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The second string names the heading for the screen reader.
    void (*setLargeTitle)(QWidget *, const QString &, const QString &) =
            symbol<decltype(setLargeTitle)>("_ZN8N3Dialog13setLargeTitleERK7QStringS2_");
#else
    void (*setLargeTitle)(QWidget *, const QString &) =
            symbol<decltype(setLargeTitle)>("_ZN8N3Dialog13setLargeTitleERK7QString");
#endif
    void (*enableBack)(QWidget *,
                       bool) = symbol<decltype(enableBack)>("_ZN8N3Dialog16enableBackButtonEb");

    bool valid() const
    {
        return checkBox && paging && addWidget && setPage && nextPage && prevPage
                && setGestureDelegate && dialog && setTitle && setLargeTitle && enableBack;
    }
};

const SettingsApi &settingsApi()
{
    static const SettingsApi api;
    return api;
}

const char *const installedProperty = "kobaltSettings";

// Nickel's label for a switch that is on. Its translations use this context.
QString onText()
{
    return QCoreApplication::translate("N3SettingsReadingView", "On");
}

// Nickel paints a fixed-size image in the indicator. A larger stylesheet
// rectangle alone only adds space around it. Scale the native image inside
// that rectangle and let the style draw the label at its usual text size.
class LargeIndicator final : public QObject
{
public:
    LargeIndicator(QCheckBox *check, qreal scale) : QObject(check), scale(scale)
    {
        check->ensurePolished();
        const int size = qRound(
                check->style()->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, check) * scale);
        check->setStyleSheet(
                QString("QCheckBox::indicator { width: %1px; height: %1px; }").arg(size));
        check->installEventFilter(this);
    }

private:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() != QEvent::Paint)
            return false;
        auto *check = static_cast<QCheckBox *>(object);
        QStyleOptionButton option;
        option.initFrom(check);
        option.state |= check->isChecked() ? QStyle::State_On : QStyle::State_Off;
        option.text = check->text();
        auto *style = check->style();
        QPainter painter(check);
        const auto indicator = style->subElementRect(QStyle::SE_CheckBoxIndicator, &option, check);
        option.rect = style->subElementRect(QStyle::SE_CheckBoxContents, &option, check);
        style->drawControl(QStyle::CE_CheckBoxLabel, &option, &painter, check);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.translate(indicator.topLeft());
        painter.scale(scale, scale);
        option.rect = QRect(QPoint(), indicator.size() / scale);
        style->drawPrimitive(QStyle::PE_IndicatorCheckBox, &option, &painter, check);
        return true;
    }

    qreal scale;
};

QCheckBox *nativeCheckBox(QWidget *parent)
{
    void *memory = ::operator new(SettingsApi::checkBoxAllocation);
    std::memset(memory, 0, SettingsApi::checkBoxAllocation);
    settingsApi().checkBox(memory, parent);
    auto *check = qobject_cast<QCheckBox *>(static_cast<QObject *>(memory));
    if (!check) {
        delete static_cast<QObject *>(memory);
        return nullptr;
    }
    check->setText(onText());
    const qreal scale = nativeFontScale();
    if (scale > 1)
        new LargeIndicator(check, scale);
    return check;
}

// How Nickel's Settings list sets out its rows: the font of its row labels,
// without their italics, and the margins of its paged content.
struct ListLook
{
    QString font, headingFont;
    int indent = 0;
    QMargins margins;
    int rowWidth = 0;
};

ListLook listLook(QWidget *list)
{
    ListLook look;
    if (auto *row = list->findChild<QLabel *>("about")) {
        // Nickel already scaled the Settings row. Give the stylesheet its
        // original pixel size so Kobo's Qt applies Large Print just once.
        auto font = row->font();
        if (font.pixelSize() > 0)
            font.setPixelSize(qMax(1, qRound(font.pixelSize() / nativeFontScale())));
        const auto size = font.pixelSize() > 0 ? QString("%1px").arg(font.pixelSize())
                                               : QString("%1pt").arg(font.pointSizeF());
        // A stylesheet, because Nickel's own rules set the font when it
        // polishes. Its rules for each row's name also add left padding.
        look.font = QString("font-family:\"%1\";font-size:%2;font-style:normal;"
                            "padding-left:%3px;")
                            .arg(font.family(), size)
                            .arg(row->contentsRect().left());
        // Nickel's rows set no indent. Qt's default adds half an x to a framed label.
        look.indent = row->indent();
        // Nickel's section headings use its sans family, at 0.74 of the row
        // font: measured against its Reading settings on 4.46 at 300 dpi.
        look.headingFont = QString("font-family:\"%1\";font-size:%2px;font-style:normal;"
                                   "padding-left:%3px;")
                                   .arg(libraryTab::systemFonts(font.family()).sans)
                                   .arg(qRound(QFontInfo(font).pixelSize() * 0.74))
                                   .arg(row->contentsRect().left());
    }
    look.rowWidth = list->width();
    if (auto *stack = list->findChild<QWidget *>("pagingStack"))
        look.rowWidth = stack->width();
    if (auto *pager = list->findChild<QWidget *>("pagingContainer")) {
        const QRect area(pager->mapTo(list, QPoint()), pager->size());
        look.margins = QMargins(area.left(), 0, list->width() - area.right() - 1, 0);
    }
    return look;
}

QLabel *label(QWidget *parent, const QString &text, const ListLook &look)
{
    auto *label = new RegularLabelVPadded(parent);
    label->setText(text);
    label->setWordWrap(true);
    // Kobalt's own grey for unavailable settings.
    label->setStyleSheet(
            QString("RegularLabelVPadded { %1 } RegularLabelVPadded:disabled { color: #8c8c8c; }")
                    .arg(look.font));
    label->setIndent(look.indent);
    return label;
}

// A section heading as in Nickel's Reading settings. Nickel's stylesheet
// draws the grey band for this class; its font rules name Nickel's own headings.
QLabel *heading(QWidget *parent, const QString &text, const ListLook &look)
{
    auto *heading = new MetaDataHeaderLabel(parent);
    heading->setText(text.toUpper());
    heading->setWordWrap(true);
    heading->setStyleSheet(look.headingFont);
    heading->setIndent(look.indent);
    return heading;
}

// A label with its value on the right, as in Nickel's Device information.
QWidget *valueRow(QWidget *parent, const QString &text, const QString &value, const char *name,
                  const ListLook &look)
{
    auto *row = new QWidget(parent);
    row->setObjectName(name);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(label(row, text + QLatin1Char(':'), look), 1);
    auto *shown = label(row, value, look);
    shown->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // Qt 5 can reserve a second line for a wrapped value even when the
    // whole row fits. Give the value its natural width when there is room.
    shown->setWordWrap(false);
    layout->addWidget(shown);
    if (row->sizeHint().width() > look.rowWidth)
        shown->setWordWrap(true);
    return row;
}

// A row as in Nickel's Reading settings: a label and a switch. Nickel's
// stylesheet styles both by class name.
QWidget *switchRow(QWidget *parent, const QString &text, QCheckBox *check, const char *name,
                   const ListLook &look)
{
    auto *row = new QWidget(parent);
    row->setObjectName(name);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    // Nickel's setting labels end with a colon.
    layout->addWidget(label(row, text + QLatin1Char(':'), look), 1);
    layout->addWidget(check, 0, Qt::AlignVCenter);
    return row;
}

QWidget *separator(QWidget *parent)
{
    auto *line = new QWidget(parent);
    line->setObjectName("kobaltSettingsSeparator");
    line->setAttribute(Qt::WA_StyledBackground);
    // Nickel's separators in its settings are one black pixel.
    line->setFixedHeight(1);
    line->setStyleSheet("#kobaltSettingsSeparator { background: black; }");
    return line;
}

// Use the same pager as Settings for gestures, the scrollbar and the page
// count in the dialog title. Nickel measures each item before placing it.
class SettingsPages final : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPages(const ListLook &look) : rowWidth(look.rowWidth)
    {
        setObjectName("kobaltSettingsContent");
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(look.margins);
        column->setSpacing(0);
        error = label(this, strings::get("native_ui.could_not_save_reader_preference"), look);
        error->setObjectName("kobaltSettingsError");
        error->hide();
        column->addWidget(error);
        void *memory = ::operator new(SettingsApi::pagerAllocation);
        std::memset(memory, 0, SettingsApi::pagerAllocation);
        settingsApi().paging(memory, this);
        pager = static_cast<QWidget *>(memory);
        pager->setObjectName("pagingContainer");
        column->addWidget(pager, 1);
    }

    void addRow(QWidget *widget) { rows.append(widget); }

    QVBoxLayout *addSection(QLabel *title)
    {
        auto *section = new QWidget(this);
        auto *column = new QVBoxLayout(section);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        column->addWidget(title);
        addRow(section);
        return column;
    }

    void populate(QWidget *dialog)
    {
        connect(pager, SIGNAL(pagesCounted(int)), dialog, SLOT(setTotalPages(int)));
        connect(pager, SIGNAL(pageChanged(int)), this, SLOT(pageChanged(int)));
        connect(this, SIGNAL(currentPage(int)), dialog, SLOT(setCurrentPage(int)));
        connect(dialog, SIGNAL(goToPage(int)), this, SLOT(goToPage(int)));
        connect(dialog, SIGNAL(nextPage()), this, SLOT(nextPage()));
        connect(dialog, SIGNAL(prevPage()), this, SLOT(prevPage()));
        settingsApi().setGestureDelegate(pager, dialog);
        for (auto *row : rows) {
            row->ensurePolished();
            const int height = row->heightForWidth(rowWidth);
            if (height > 0)
                row->setFixedHeight(height);
            settingsApi().addWidget(pager, row);
        }
    }

    void showError(bool shown) { error->setVisible(shown); }

signals:
    void currentPage(int page);

private slots:

    // The container counts from zero. The dialog counts from one.
    void pageChanged(int index) { emit currentPage(index + 1); }

    void goToPage(int page) { settingsApi().setPage(pager, page - 1); }

    // Nickel exports these as ordinary methods, not Qt slots.
    void nextPage() { settingsApi().nextPage(pager); }

    void prevPage() { settingsApi().prevPage(pager); }

private:
    int rowWidth;
    QWidget *pager;
    QLabel *error;
    QList<QWidget *> rows;
};
} // namespace

// Opens Kobalt's screen from the replaced row, and owns it while it shows.
class KobaltSettings final : public QObject
{
    Q_OBJECT
public:
    KobaltSettings(QWidget *settingsView, KobaltSettingsBindings bindings)
        : QObject(settingsView), view(settingsView), bindings(std::move(bindings))
    {
    }

    // Kobalt's screen is not a child of the Settings view, so it goes with
    // it here, as when a USB connect clears Nickel's stack.
    ~KobaltSettings() override
    {
        if (screen)
            screen->deleteLater();
    }

protected:
    // Waking, Nickel brings its Settings list to the front again. Kobalt's
    // screen follows once Nickel's sleep view has gone.
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Hide && object->isWidgetType()
            && object->inherits("AbstractPowerView") && screen) {
            QPointer<QWidget> shown = screen;
            qt::later(0, this, [shown] {
                if (shown)
                    shown->raise();
            });
        }
        return false;
    }

public slots:

    void open()
    {
        if (screen)
            return;
        auto *list = settingsDialog();
        if (!list || !list->parentWidget()) {
            diagnostic("kobalt-settings-unavailable", qt::object({ { "reason", "dialog" } }));
            return;
        }
        const auto &api = settingsApi();
        auto *content = buildContent(listLook(view));
        // A paged dialog creates the controller that setTotalPages needs.
        auto *dialog = content ? api.dialog(content, true) : nullptr;
        if (!dialog) {
            delete content;
            diagnostic("kobalt-settings-unavailable", qt::object({ { "reason", "factory" } }));
            return;
        }
        api.setTitle(dialog, nativeTitle(list));
        const auto title = strings::get("native_ui.manage_kobalt");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        api.setLargeTitle(dialog, title, title);
#else
        api.setLargeTitle(dialog, title);
#endif
        api.enableBack(dialog, true);
        // Nickel shows its dialogs through controllers that Kobalt cannot
        // create. Kobalt's screen lies over the Settings list instead, so Back
        // and Close uncover the list.
        dialog->setParent(list->parentWidget());
        dialog->setGeometry(list->geometry());
        connect(dialog, SIGNAL(backTapped()), this, SLOT(close()));
        connect(dialog, SIGNAL(closeTapped()), this, SLOT(close()));
        screen = dialog;
        qApp->installEventFilter(this);
        pages->populate(dialog);
        dialog->show();
        dialog->raise();
        diagnostic("kobalt-settings-opened");
    }

    void close()
    {
        qApp->removeEventFilter(this);
        grayscaleDialog = nullptr;
        if (screen)
            screen->deleteLater();
        screen = nullptr;
    }

    void libraryToggled(bool on) { save(librarySwitch, on, bindings.setShowKobaltLibrary); }

    void automaticToggled(bool on) { save(automaticSwitch, on, bindings.setAutomaticOpening); }

    void grayscaleToggled(bool on)
    {
        if (on && !bindings.grayscaleConfirmed()) {
            {
                const qt::SignalBlocker blocked(grayscaleSwitch);
                grayscaleSwitch->setChecked(false);
            }
            showGrayscaleConfirmation();
            return;
        }
        saveGrayscale(on);
    }

private:
    QPointer<ui::ChoiceModal> grayscaleDialog;

    void transferBooks(QPushButton *button, std::function<void(bool)> refresh)
    {
        if (!screen || !bindings.transferAvailable()) {
            refresh(false);
            return;
        }
        const auto readerScale = ui::textScale();
        ui::setTextScale(ui::largeTextScale(nativeFontScale()));
        auto *dialog = bindings.transferBooks(screen);
        ui::setTextScale(readerScale);
        if (dialog) {
            stylePrompt(dialog);
            dialog->fitCard();
            // A disconnect/reconnect can finish before the user dismisses
            // the transfer, while the coordinator still owns the listener.
            connect(dialog, &QObject::destroyed, button,
                    [button, refresh] { qt::later(0, button, [refresh] { refresh(true); }); });
        }
    }

    void stylePrompt(QWidget *dialog)
    {
        // Nickel can paint white behind the hatch and supply a serif font.
        ignoreNativeFontScale(dialog);
        const auto sans = libraryTab::systemFonts(view->font().family()).sans;
        dialog->setStyleSheet(QString("#%1 { background: transparent; }"
                                      "QLabel, QPushButton { font-family: \"%2\"; }")
                                      .arg(dialog->objectName(), sans));
        dialog->setProperty("kobalt_touch_window", true);
    }

    void showGrayscaleConfirmation()
    {
        if (!screen)
            return;
        if (!grayscaleDialog) {
            // Nickel can change Large Print after the reader was prepared.
            // The modal takes its text sizes at construction.
            const auto readerScale = ui::textScale();
            ui::setTextScale(ui::largeTextScale(nativeFontScale()));
            auto *dialog =
                    new ui::ChoiceModal(screen,
                                        { strings::get("settings.system_grayscale_warning"),
                                          strings::get("settings.system_grayscale_title"),
                                          {} },
                                        { strings::get("common.cancel"), "kobaltKeepColors" },
                                        { strings::get("settings.system_grayscale_confirm"),
                                          "kobaltConfirmGrayscale" });
            ui::setTextScale(readerScale);
            grayscaleDialog = dialog;
            dialog->setObjectName("kobaltGrayscaleConfirmation");
            stylePrompt(dialog);
            dialog->dismissed = [dialog] { dialog->hide(); };
            connect(dialog->secondaryButton(), &QPushButton::clicked, dialog, &QWidget::hide);
            connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, dialog] {
                if (dialog != grayscaleDialog || !dialog->isVisible() || !grayscaleSwitch)
                    return;
                dialog->hide();
                saveGrayscale(true);
            });
        }
        grayscaleDialog->show();
        grayscaleDialog->raise();
        grayscaleDialog->secondaryButton()->setFocus();
    }

    void saveGrayscale(bool on)
    {
        grayscaleSaving = true;
        grayscaleSwitch->setEnabled(false);
        // Back can destroy the page before the profile writer finishes. Update
        // the current switch if the user has already reopened Manage Kobalt.
        bindings.setSystemGrayscale(on, [owner = QPointer<KobaltSettings>(this)](bool saved) {
            if (!owner)
                return;
            owner->grayscaleSaving = false;
            if (!owner->grayscaleSwitch || !owner->pages)
                return;
            const qt::SignalBlocker blocked(owner->grayscaleSwitch);
            owner->grayscaleSwitch->setChecked(owner->bindings.systemGrayscale());
            owner->grayscaleSwitch->setEnabled(true);
            owner->pages->showError(!saved);
        });
    }

    QPointer<QWidget> view, screen;
    KobaltSettingsBindings bindings;
    QPointer<QCheckBox> librarySwitch, automaticSwitch, grayscaleSwitch;
    bool grayscaleSaving = false;
    QPointer<SettingsPages> pages;

    void save(QPointer<QCheckBox> toggle, bool on,
              const std::function<void(bool, std::function<void(bool)>)> &write)
    {
        toggle->setEnabled(false);
        write(on, [toggle, page = pages, on](bool saved) {
            if (!toggle || !page)
                return;
            if (!saved) {
                const qt::SignalBlocker blocked(toggle);
                toggle->setChecked(!on);
            }
            toggle->setEnabled(true);
            page->showError(!saved);
        });
    }

    QWidget *settingsDialog() const
    {
        for (auto *widget = view.data(); widget; widget = widget->parentWidget())
            if (widget->objectName() == QLatin1String("N3Dialog"))
                return widget;
        return nullptr;
    }

    QString nativeTitle(QWidget *list) const
    {
        auto *title = list->findChild<QLabel *>("title");
        return title ? title->text() : QString();
    }

    QWidget *buildContent(const ListLook &look)
    {
        auto *content = new SettingsPages(look);
        pages = content;

        automaticSwitch = nativeCheckBox(content);
        const bool supported = libraryTab::supported() && bindings.showKobaltLibrary
                && bindings.setShowKobaltLibrary;
        librarySwitch = supported ? nativeCheckBox(content) : nullptr;
        if (!automaticSwitch || !bindings.setAutomaticOpening || (supported && !librarySwitch)) {
            delete content;
            return nullptr;
        }

        auto *integration = content->addSection(
                heading(content, strings::get("settings.section_system_integration"), look));
        automaticSwitch->setObjectName("kobaltAutomaticOpening");
        automaticSwitch->setChecked(bindings.automaticOpening && bindings.automaticOpening());
        connect(automaticSwitch, SIGNAL(toggled(bool)), this, SLOT(automaticToggled(bool)));
        integration->addWidget(switchRow(content, strings::get("native_ui.open_books_in_kobalt"),
                                         automaticSwitch, "kobaltAutomaticOpeningRow", look));
        if (librarySwitch) {
            librarySwitch->setObjectName("kobaltShowLibrary");
            librarySwitch->setChecked(bindings.showKobaltLibrary());
            connect(librarySwitch, SIGNAL(toggled(bool)), this, SLOT(libraryToggled(bool)));
            integration->addWidget(separator(content));
            integration->addWidget(switchRow(content, strings::get("settings.show_kobalt_library"),
                                             librarySwitch, "kobaltShowLibraryRow", look));
        }

        if (bindings.systemGrayscale && bindings.grayscaleConfirmed
            && bindings.setSystemGrayscale) {
            grayscaleSwitch = nativeCheckBox(content);
            if (grayscaleSwitch) {
                grayscaleSwitch->setObjectName("kobaltSystemGrayscale");
                grayscaleSwitch->setChecked(bindings.systemGrayscale());
                grayscaleSwitch->setEnabled(!grayscaleSaving);
                connect(grayscaleSwitch, SIGNAL(toggled(bool)), this, SLOT(grayscaleToggled(bool)));
                integration->addWidget(separator(content));
                integration->addWidget(switchRow(content, strings::get("settings.system_grayscale"),
                                                 grayscaleSwitch, "kobaltSystemGrayscaleRow",
                                                 look));
            }
        }

        if (bindings.transferAvailable && bindings.transferBooks) {
            // A separate row lets Nickel move the action onto the next page
            // when the System Integration switches fill the first one.
            auto *row = new QWidget(content);
            auto *layout = new QVBoxLayout(row);
            const int margin = ui::px(24);
            layout->setContentsMargins(0, margin, 0, margin);
            layout->setSpacing(0);
            auto *button =
                    libraryTab::actionButton(row, strings::get("transfer.title"),
                                             libraryTab::systemFonts(view->font().family()).serif);
            button->setObjectName("kobaltTransferBooks");
            layout->addWidget(button, 0, Qt::AlignHCenter);
            auto *hint = label(row, strings::get("transfer.offline"), look);
            hint->setAlignment(Qt::AlignCenter);
            layout->addWidget(hint);
            // Nickel measures each page once. Leave room for either caption.
            hint->ensurePolished();
            const auto offlineHeight = hint->heightForWidth(look.rowWidth);
            hint->setText(strings::get("transfer.public"));
            hint->setFixedHeight(qMax(offlineHeight, hint->heightForWidth(look.rowWidth)));
            const auto refresh = [button, hint,
                                  available = bindings.transferAvailable](bool online) {
                const bool ready = online && available();
                button->setEnabled(ready);
                hint->setText(ready ? strings::get("transfer.public")
                                    : strings::get("transfer.offline"));
            };
            refresh(true);
            observeTransferWifi(button, refresh);
            connect(button, &QPushButton::clicked, this,
                    [this, button, refresh] { transferBooks(button, refresh); });
            content->addRow(row);
        }

        auto *about = content->addSection(heading(content, strings::get("library.about"), look));
        about->addWidget(valueRow(content, strings::get("debug.version"),
                                  QStringLiteral(KOBALT_VERSION), "kobaltVersionRow", look));
        // The build number and commit share a row. * marks uncommitted changes.
        QString commit = QString::fromLatin1(kobaltCommit);
        if (!commit.isEmpty() && KOBALT_COMMIT_MODIFIED)
            commit += QLatin1Char('*');
        QString build = QString::fromLatin1(kobaltBuildNumber);
        if (!build.isEmpty() && !commit.isEmpty())
            build += QString(" (%1)").arg(commit);
        else if (build.isEmpty())
            build = commit;
        if (!build.isEmpty()) {
            about->addWidget(separator(content));
            about->addWidget(valueRow(content, strings::get("native_ui.build"), build,
                                      "kobaltBuildRow", look));
        }
        about->addWidget(separator(content));
        about->addWidget(valueRow(content, strings::get("debug.qt"),
                                  QString::fromLatin1(qVersion()), "kobaltQtRow", look));

        return content;
    }
};

void installKobaltSettings(QWidget *settingsView, const KobaltSettingsBindings &bindings)
{
    auto *about = settingsView->findChild<QLabel *>("about");
    if (!about) {
        diagnostic("kobalt-settings-unavailable", qt::object({ { "reason", "row" } }));
        return;
    }
    if (settingsView->property(installedProperty).toBool()) {
        // Nickel may set the row's text again, for example after a language change.
        about->setText(strings::get("native_ui.manage_kobalt"));
        return;
    }
    // Check everything before touching the row, so a firmware without these
    // parts keeps a working About row.
    if (!settingsApi().valid()) {
        diagnostic("kobalt-settings-unavailable", qt::object({ { "reason", "symbols" } }));
        return;
    }
    // Nickel's touch labels signal tapped(bool) on 4.46 and 6.0.
    if (about->metaObject()->indexOfSignal("tapped(bool)") < 0) {
        diagnostic("kobalt-settings-unavailable", qt::object({ { "reason", "signal" } }));
        return;
    }
    settingsView->setProperty(installedProperty, true);
    about->setText(strings::get("native_ui.manage_kobalt"));
    auto *owner = new KobaltSettings(settingsView, bindings);
    // The row now opens Kobalt's screen instead of the About page.
    QObject::disconnect(about, SIGNAL(tapped(bool)), nullptr, nullptr);
    QObject::connect(about, SIGNAL(tapped(bool)), owner, SLOT(open()));
    diagnostic("kobalt-settings-installed");
}
} // namespace nickel
} // namespace kobalt

#include "kobalt_settings.moc"
