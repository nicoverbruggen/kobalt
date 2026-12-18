#include "kobalt_settings.h"
#include "native_font_scale.h"
#include "native_labels.h"
#include "native_symbol.h"
#include "standalone_entry.h"
#ifndef Q_MOC_RUN
#  include "reader_host_services.h"
#endif
#include "build_info.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QApplication>
#include <QBoxLayout>
#include <QGridLayout>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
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
    QDialog *(*confirmation)(QWidget *) = symbol<decltype(confirmation)>(
            "_ZN25ConfirmationDialogFactory21getConfirmationDialogEP7QWidget");
    void (*confirmationTitle)(QDialog *, const QString &) =
            symbol<decltype(confirmationTitle)>("_ZN18ConfirmationDialog8setTitleERK7QString");
    void (*confirmationText)(QDialog *, const QString &) =
            symbol<decltype(confirmationText)>("_ZN18ConfirmationDialog7setTextERK7QString");
    void (*acceptText)(QDialog *, const QString &) =
            symbol<decltype(acceptText)>("_ZN18ConfirmationDialog19setAcceptButtonTextERK7QString");
    void (*rejectText)(QDialog *, const QString &) =
            symbol<decltype(rejectText)>("_ZN18ConfirmationDialog19setRejectButtonTextERK7QString");

    bool valid() const
    {
        return checkBox && paging && addWidget && setPage && nextPage && prevPage
                && setGestureDelegate && dialog && setTitle && setLargeTitle && enableBack
                && confirmation && confirmationTitle && confirmationText && acceptText
                && rejectText;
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
                                   .arg(standalone::systemFonts(font.family()).sans)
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

// What Standalone Mode changes, as a table with Off and On columns. Its
// cells are plain labels, without the row padding of Nickel's settings.
// Each value column has the width of Nickel's switch, so On lines up
// under the switch's own On.
QWidget *standaloneTable(QWidget *parent, const ListLook &look, int columnWidth)
{
    auto *table = new QWidget(parent);
    table->setObjectName("kobaltStandaloneTable");
    auto *grid = new QGridLayout(table);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(0);
    grid->setVerticalSpacing(0);
    // One black pixel, as Nickel's separators: a rule under every row and
    // one before each value column.
    const auto cell = [table, &look](const QString &text, int row, int column) {
        auto *label = new QLabel(text, table);
        label->setWordWrap(column == 0);
        label->setStyleSheet(look.font
                             + QString("font-style:%1;padding-top:6px;padding-bottom:6px;"
                                       "border:0 solid black;border-bottom-width:1px;"
                                       "border-left-width:%2px;")
                                       .arg(row == 0 ? "italic" : "normal")
                                       .arg(column == 0 ? 0 : 1));
        label->setIndent(look.indent);
        label->setAlignment((column == 0 ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::AlignVCenter);
        return label;
    };
    const auto yes = strings::get("native_ui.yes"), no = strings::get("native_ui.no");
    grid->addWidget(cell(QString(), 0, 0), 0, 0);
    grid->addWidget(cell(strings::get("native_ui.standalone_off"), 0, 1), 0, 1);
    grid->addWidget(cell(strings::get("native_ui.standalone_on"), 0, 2), 0, 2);

    const struct
    {
        const char *label;
        bool off, on;
    } rows[] = { { "native_ui.standalone_row_my_books", true, false },
                 { "native_ui.standalone_row_progress", true, false },
                 { "native_ui.standalone_row_activity", true, false } };

    int line = 1;
    for (const auto &row : rows) {
        grid->addWidget(cell(strings::get(row.label), line, 0), line, 0);
        grid->addWidget(cell(row.off ? yes : no, line, 1), line, 1);
        grid->addWidget(cell(row.on ? yes : no, line, 2), line, 2);
        ++line;
    }
    grid->setColumnStretch(0, 1);
    grid->setColumnMinimumWidth(1, columnWidth);
    grid->setColumnMinimumWidth(2, columnWidth);
    return table;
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
    layout->addWidget(shown);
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
        if (screen)
            screen->deleteLater();
        screen = nullptr;
    }

    void standaloneToggled(bool on)
    {
        // The switch shows the saved choice until the confirmation is accepted.
        {
            const qt::SignalBlocker blocked(standaloneSwitch);
            standaloneSwitch->setChecked(!on);
        }
        const auto &api = settingsApi();
        auto *dialog = api.confirmation(nullptr);
        if (!dialog)
            return;
        api.confirmationTitle(dialog,
                              strings::get(on ? "settings.standalone_mode_on_title"
                                              : "settings.standalone_mode_off_title"));
        api.confirmationText(dialog,
                             strings::get(on ? "settings.standalone_mode_on_description"
                                             : "settings.standalone_mode_off_description"));
        api.acceptText(dialog, strings::get("settings.restart_now"));
        api.rejectText(dialog, strings::get("common.cancel"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        pendingStandalone = on;
        connect(dialog, SIGNAL(accepted()), this, SLOT(applyStandalone()));
        dialog->setModal(true);
        dialog->show();
    }

    void applyStandalone()
    {
        // save() restarts the device when it succeeds.
        if (!standalone::save(pendingStandalone) && pages)
            pages->showError(true);
    }

    void automaticToggled(bool on)
    {
        if (bindings.setAutomaticOpening && bindings.setAutomaticOpening(on)) {
            pages->showError(false);
            return;
        }
        const qt::SignalBlocker blocked(automaticSwitch);
        automaticSwitch->setChecked(!on);
        pages->showError(true);
    }

private:
    QPointer<QWidget> view, screen;
    KobaltSettingsBindings bindings;
    QPointer<QCheckBox> standaloneSwitch, automaticSwitch;
    QPointer<SettingsPages> pages;
    bool pendingStandalone = false;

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
        // Kobo opt-in lives in Debug. Keep a way out even with an empty Library.
        const bool supported = standalone::supported();
        const bool standaloneSaved = supported && bindings.standaloneMode();
        const bool showStandalone =
                standaloneSaved || (supported && readerBrand() == ReaderBrand::Tolino);
        standaloneSwitch = showStandalone ? nativeCheckBox(content) : nullptr;
        if (!automaticSwitch || (showStandalone && !standaloneSwitch)) {
            delete content;
            return nullptr;
        }

        auto *integration = content->addSection(
                heading(content, strings::get("settings.section_system_integration"), look));
        automaticSwitch->setObjectName("kobaltAutomaticOpening");
        automaticSwitch->setChecked(bindings.automaticOpening && bindings.automaticOpening());
        connect(automaticSwitch, SIGNAL(toggled(bool)), this, SLOT(automaticToggled(bool)));
        auto *automaticRow = switchRow(content, strings::get("native_ui.open_books_in_kobalt"),
                                       automaticSwitch, "kobaltAutomaticOpeningRow", look);
        integration->addWidget(automaticRow);
        // In Standalone Mode, Nickel opens every book itself.
        if (standalone::enabled()) {
            automaticRow->setEnabled(false);
            auto *unavailable = label(
                    content, strings::get("settings.automatic_book_opening_standalone"), look);
            unavailable->setObjectName("kobaltAutomaticOpeningUnavailable");
            unavailable->setEnabled(false);
            content->addRow(unavailable);
        }

        if (showStandalone) {
            auto *mode = content->addSection(
                    heading(content, strings::get("settings.standalone_mode"), look));
            standaloneSwitch->setObjectName("kobaltStandaloneMode");
            standaloneSwitch->setChecked(standaloneSaved);
            connect(standaloneSwitch, SIGNAL(toggled(bool)), this, SLOT(standaloneToggled(bool)));
            mode->addWidget(switchRow(content, strings::get("settings.standalone_mode"),
                                      standaloneSwitch, "kobaltStandaloneModeRow", look));
            content->addRow(standaloneTable(content, look, standaloneSwitch->sizeHint().width()));
            content->addRow(label(content, strings::get("native_ui.standalone_mode_note"), look));
        }

        auto *about = content->addSection(heading(content, strings::get("library.about"), look));
        about->addWidget(valueRow(content, strings::get("debug.version"),
                                  QStringLiteral(KOBALT_VERSION), "kobaltVersionRow", look));
        // The build number and commit share a row, so the screen fits on one
        // page in Standalone Mode on firmware 4. * marks uncommitted changes.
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
