#include "reading/reading_progress.h"
#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/rows.h"
#include "ui/controls/text.h"
#include "ui/controls/options.h"
#include "ui/controls/panels.h"
#include "ui/controls/sliders.h"
#include "ui/dialogs/modals.h"
#include "ui/style/theme.h"
#include "ui/panel_timing.h"
#include "settings_panel.h"
#include "settings_rows.h"
#include "ui/dialogs/choice_sheet.h"
#include "support/qt_compat.h"
#include "settings/text_presets.h"
#include "settings/features.h"
#include "app/about/about_page.h"
#include "support/reading_density.h"
#include "app/reader/panels/dictionary_panel.h"
#include "settings/web_search.h"
#include "settings/preferences.h"
#include "settings/typography.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "assets/font_catalog.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include <QApplication>
#include <algorithm>
#include <memory>
#include <QtMath>
#include <QButtonGroup>
#include <QGridLayout>
#include <QPointer>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <QHideEvent>
#include <QRegularExpression>
#include <QPainter>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;
using settingsRows::section;
using settingsRows::segmentButton;
using settingsRows::settingsOption;
using ui::listAction;

QString fontSectionLabel(FontSection section)
{
    switch (section) {
    case FontSection::Recommended:
        return strings::get("reader.recommended_fonts");
    case FontSection::BuiltIn:
        return strings::get("reader.built_in_fonts");
    case FontSection::Supplemental:
        return strings::get("reader.supplemental_fonts");
    case FontSection::Ui:
        return strings::get("reader.ui_fonts");
    case FontSection::Sideloaded:
        return strings::get("reader.sideloaded_fonts");
    case FontSection::International:
        return strings::get("reader.international_supplemental_fonts");
    }
    Q_UNREACHABLE();
}

namespace {

struct FeatureOption
{
    features::Feature feature;
    const char *label;
    ui::ControlIcon icon;
};

constexpr FeatureOption featureOptions[] = {
    { features::Navigate, "features.navigate", ui::ControlIcon::Compass },
    { features::Stats, "features.stats", ui::ControlIcon::Graph },
    { features::Activity, "features.activity", ui::ControlIcon::Calendar },
    { features::MenuBookProgress, "features.menu_book_progress", ui::ControlIcon::Percent },
    { features::Kosync, "features.kosync", ui::ControlIcon::Sync },
    { features::Annotations, "features.annotations", ui::ControlIcon::Annotate },
    { features::Bookmarks, "features.bookmarks", ui::ControlIcon::Bookmark },
    { features::HighlightLinks, "features.highlight_links", ui::ControlIcon::Link },
    { features::Words, "features.words", ui::ControlIcon::Note },
};
static_assert(sizeof(featureOptions) / sizeof(*featureOptions)
                      == sizeof(features::keys) / sizeof(*features::keys),
              "A feature without a checklist row");

// A retained confirmation might have a new font. If Qt has a resize to
// deliver on show, that resize already fits it with the current font.
void showConfirmation(ui::ChoiceModal *dialog)
{
    if (!dialog->testAttribute(Qt::WA_PendingResizeEvent))
        dialog->fitCard();
    dialog->show();
    dialog->raise();
}

} // namespace

ui::DescribedOption *checklistOption(QWidget *parent, const QString &name, const QString &label,
                                     const QString &description, bool first)
{
    return settingsOption(parent, name, label, description, first, true);
}

namespace {
// The chevron of a section row in the narrow Settings list, as other rows
// that open a page show it. It follows its row's size and pressed state.
class SectionChevron final : public QWidget
{
public:
    explicit SectionChevron(QPushButton *row) : QWidget(row), row(row)
    {
        setObjectName("settingsSectionChevron");
        ui::setTreeLook(this, ui::Look().transparent());
        setAttribute(Qt::WA_TransparentForMouseEvents);
        row->installEventFilter(this);
        place();
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            place();
        return false;
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        ui::controlIcon(ui::ControlIcon::Next, row->palette().color(QPalette::WindowText))
                .paint(&painter, rect());
    }

private:
    QPushButton *row;

    void place()
    {
        const int size = ui::px(28);
        setGeometry(row->width() - chrome::chevronRight - size / 2, (row->height() - size) / 2,
                    size, size);
    }
};

// Rendered sample pages for the styling sheet. Page-break settings show a
// scaled spread. Spacing settings show the top of the first page at full
// resolution, because scaling would hide the difference. Page spacing adds a
// magnified bottom edge, where the spare space it moves is hatched.
class StylingPreview final : public QWidget
{
public:
    explicit StylingPreview(QWidget *parent) : QWidget(parent)
    {
        setObjectName("settingsStylingPreview");
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void show(const StyleSample &sample, int choice)
    {
        pages = sample.spreads.value(choice);
        lines = sample.crops.value(choice);
        linesRatio = sample.cropRatio;
        gaps = sample.cropGaps.value(choice);
        cropReadingArea = sample.cropReadingArea;
        setProperty("paragraph_gap_count", gaps.size());
        readingArea = sample.readingArea;
        edge = sample.details.value(choice);
        edgeArea = sample.detailArea;
        spare = sample.spare.value(choice);
        update();
    }

    // Logical height of the magnified edge, below the spread.
    void setEdgeHeight(int pixels) { edgeHeight = pixels; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), ui::sectionColor(this));
        const auto ink = palette().color(QPalette::WindowText);
        const auto frame = [&painter, ink](const QRect &bounds) {
            painter.setPen(QPen(ink, int(metrics::control::border)));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(bounds).adjusted(.5, .5, -.5, -.5));
        };
        const auto dashed = [&painter, ink](const QRectF &bounds) {
            QPen pen(ink, 1, Qt::DashLine);
            pen.setCosmetic(true);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(bounds.adjusted(.5, .5, -.5, -.5));
        };
        const auto hatch = [&painter, ink](const QRectF &area) {
            painter.save();
            painter.setClipRect(area, Qt::IntersectClip);
            QPen pen(ink, 1);
            pen.setCosmetic(true);
            painter.setPen(pen);
            for (qreal x = area.left() - area.height(); x < area.right(); x += ui::px(10))
                painter.drawLine(QPointF(x, area.bottom()), QPointF(x + area.height(), area.top()));
            painter.restore();
        };
        const qreal ratio = qMax<qreal>(1, devicePixelRatio());
        const int padding = ui::px(20);
        if (!lines.isNull()) {
            // Show the sample at its own scale, unless the reading line is wider than
            // the sheet. Book samples then match the reading page. Paper in the
            // page's colour keeps the lines clear of the frame.
            const int paperHeight = ui::px(24);
            QSize size(qRound(lines.width() / linesRatio), qRound(lines.height() / linesRatio));
            const QSize space(qMax(1, width() - 2 * int(ui::px(24))),
                              qMax(1, height() - 2 * padding - 2 * paperHeight));
            if (size.width() > space.width() || size.height() > space.height()) {
                size.scale(space, Qt::KeepAspectRatio);
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
            }
            const QRect target((width() - size.width()) / 2, (height() - size.height()) / 2,
                               size.width(), size.height());
            const auto sheet = target.adjusted(0, -paperHeight, 0, paperHeight);
            painter.fillRect(sheet, QColor::fromRgb(lines.pixel(0, 0)));
            painter.drawImage(target, lines);
            const qreal scale = qreal(target.width()) / lines.width();
            painter.save();
            painter.setClipRect(target);
            for (const auto &gap : gaps)
                hatch(QRectF(QPointF(target.topLeft()) + QPointF(gap.topLeft()) * scale,
                             QSizeF(gap.size()) * scale));
            if (!cropReadingArea.isEmpty()) {
                QPen guide(ink, 1, Qt::DashLine);
                guide.setCosmetic(true);
                painter.setPen(guide);
                for (int x : { cropReadingArea.left(), cropReadingArea.right() + 1 }) {
                    const qreal edge = target.left() + x * scale;
                    painter.drawLine(QPointF(edge, target.top()), QPointF(edge, target.bottom()));
                }
            }
            painter.restore();
            frame(sheet);
            return;
        }
        if (pages.isEmpty())
            return;
        const int gap = ui::px(16);
        // A card on a short screen gives the preview less than its preferred
        // height. The spread and the magnified edge then shrink together.
        const int preferred = property("preferred_height").toInt();
        const int edgeShown = preferred > height() ? edgeHeight * height() / preferred : edgeHeight;
        const int spreadHeight = height() - (edgeShown ? edgeShown + gap : 0);
        QSize size = pages.first().size() / ratio;
        const int pageSpace = qMax(1, spreadHeight - 2 * padding);
        if (size.height() > pageSpace)
            size = size.scaled(size.width(), pageSpace, Qt::KeepAspectRatio);
        int total = pages.size() * size.width() + (pages.size() - 1) * gap;
        int left = (width() - total) / 2;
        for (int index = 0; index < pages.size(); ++index) {
            const QRect target(left, (spreadHeight - size.height()) / 2, size.width(),
                               size.height());
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(target, pages[index]);
            if (!readingArea.isEmpty()) {
                const qreal scale = qreal(size.width()) / pages[index].width();
                dashed(QRectF(target.topLeft() + readingArea.topLeft() * scale,
                              readingArea.size() * scale));
            }
            frame(target);
            left += size.width() + gap;
        }
        if (!edgeShown || edge.isNull())
            return;
        // The bottom of the changed page, larger than in the spread. Hatching
        // marks height the text does not use with this option.
        QSizeF shown = QSizeF(edge.size()) / ratio;
        const QSizeF space(qMax(1, width() - 2 * int(ui::px(24))), qMax(1, edgeShown - padding));
        if (shown.width() > space.width() || shown.height() > space.height())
            shown.scale(space, Qt::KeepAspectRatio);
        const QRectF target((width() - shown.width()) / 2,
                            spreadHeight + (space.height() - shown.height()) / 2, shown.width(),
                            shown.height());
        painter.drawImage(target, edge);
        const qreal scale = shown.width() / edge.width();
        const auto mapped = [&target, scale](const QRect &rect) {
            return QRectF(target.topLeft() + QPointF(rect.topLeft()) * scale,
                          QSizeF(rect.size()) * scale);
        };
        painter.save();
        painter.setClipRect(target);
        for (const auto &rect : spare)
            hatch(mapped(rect));
        dashed(mapped(edgeArea));
        painter.restore();
        frame(target.toAlignedRect());
    }

private:
    QVector<QImage> pages;
    QImage lines, edge;
    qreal linesRatio = 1;
    QRect cropReadingArea;
    QRectF readingArea;
    QRect edgeArea;
    QVector<QRect> spare;
    QVector<QRect> gaps;
    int edgeHeight = 0;
};

QPushButton *actionButton(QWidget *parent, QBoxLayout *layout, const char *name,
                          const QString &text)
{
    auto *button = new ui::Button(text, parent);
    button->setObjectName(name);
    button->setFocusPolicy(Qt::NoFocus);
    if (layout)
        layout->addWidget(button);
    return button;
}
} // namespace

SettingsPanel::SettingsPanel(QWidget *parent, const SettingsPanelInputs &inputs)
    : ui::Panel(parent, Qt::BottomEdge), inputs(inputs)
{
    setObjectName("settingsPanel");
    setSoftEdges(true);
    auto *generalRows = new QVBoxLayout(this);
    generalRows->setSizeConstraint(QLayout::SetNoConstraint);
    generalRows->setContentsMargins(0, 0, 0, 0);
    generalRows->setSpacing(0);
    auto *heading = new ui::Panel(this, Qt::BottomEdge);
    heading->setObjectName("settingsHeader");
    heading->setEdgeWidth(chrome::heavyRule);
    heading->setFixedHeight(chrome::actionHeight);
    auto *headingRows = new QHBoxLayout(heading);
    headingLayout = headingRows;
    headingRows->setContentsMargins(0, 0, 0, chrome::heavyRule);
    headingRows->setSpacing(0);
    backButton = new ui::CellButton(ui::ControlIcon::Back, heading);
    backButton->setObjectName("settingsBack");
    backButton->setAccessibleName(strings::get("common.back"));
    backButton->setRule(Qt::RightEdge);
    backButton->setFixedWidth(chrome::cellWidth);
    backButton->hide();
    headingRows->addWidget(backButton);
    connect(backButton, &QPushButton::clicked, this, [this] {
        if (settingsPages->currentIndex() == int(SettingsPage::Theming)
            || settingsPages->currentIndex() == int(SettingsPage::Nitpicks) || zen) {
            settingsPages->setCurrentIndex(int(zen ? SettingsPage::Zen : SettingsPage::System));
            showOptionsPage(returnOptionPage);
            return;
        }
        if (settingsPages->currentIndex() == int(SettingsPage::Normalization)) {
            settingsPages->setCurrentIndex(int(SettingsPage::Styling));
            showOptionsPage(returnOptionPage);
            return;
        }
        sectionOpen = false;
        if (refitRequested)
            refitRequested();
    });
    settingsTitle = new ui::PageHeading(strings::get("settings.title"), heading);
    settingsTitle->setObjectName("settingsTitle");
    settingsTitle->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(settingsTitle, ui::looks::brand(chrome::titleText).transparent());
    headingRows->addWidget(settingsTitle, 1);
    connectionsButton = new ConnectionsCell(heading);
    headingRows->addWidget(connectionsButton);
    // The close cell sits on the right, as in Text Presets. An open section
    // replaces it with the back cell on the left.
    closeButton = new ui::CellButton(ui::ControlIcon::Close, heading);
    closeButton->setObjectName("settingsClose");
    closeButton->setAccessibleName(strings::get("settings.close"));
    closeButton->setRule(Qt::LeftEdge);
    closeButton->setFixedWidth(chrome::cellWidth);
    headingRows->addWidget(closeButton);
    generalRows->addWidget(heading);
    auto *sections = new QWidget(this);
    generalRows->addWidget(sections, 1);
    auto *sectionRows = new QBoxLayout(QBoxLayout::LeftToRight, sections);
    sectionRows->setSizeConstraint(QLayout::SetNoConstraint);
    sectionRows->setObjectName("settingsSectionLayout");
    sectionRows->setContentsMargins(0, 0, 0, 0);
    sectionRows->setSpacing(0);
    tabRail = new QWidget(sections);
    tabRail->setObjectName("settingsRail");
    auto *settingsTabs = new QBoxLayout(QBoxLayout::TopToBottom, tabRail);
    settingsTabs->setContentsMargins(0, 0, 0, 0);
    settingsTabs->setSpacing(0);
    sectionRows->addWidget(tabRail);
    optionsColumn = new QWidget(sections);
    auto *optionsRows = new QVBoxLayout(optionsColumn);
    optionsRows->setContentsMargins(0, 0, 0, 0);
    optionsRows->setSpacing(0);
    optionsRows->setSizeConstraint(QLayout::SetNoConstraint);
    sectionRows->addWidget(optionsColumn, 1);
    optionsViewport = new ui::Panel(optionsColumn, Qt::LeftEdge);
    optionsViewport->setObjectName("settingsViewport");
    optionsRows->addWidget(optionsViewport, 1);
    optionsClip = new QWidget(optionsViewport);
    optionsClip->setObjectName("settingsPageClip");
    optionsPager = new ui::PagerBar(optionsColumn, "settingsOptions");
    optionsPager->previous->setRule(ui::Edges(Qt::LeftEdge) | Qt::RightEdge);
    optionsPager->next->setRule(ui::Edges(Qt::LeftEdge) | Qt::RightEdge);
    optionsRows->addWidget(optionsPager);
    optionsPager->hide();
    optionsPager->onTurn(
            this, [this](int direction) { showOptionsPage(optionsPager->turnTarget(direction)); });
    settingsPages = new QStackedWidget(optionsClip);
    settingsPages->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    settingsPages->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    settingsPages->setObjectName("settingsPages");
    // The rule beside the rail; see the railless look in fitSettings().
    ui::setLook(settingsPages,
                ui::Look().edged(QMargins(metrics::control::border, 0, 0, 0), ui::Tone::Ink));
    auto *tabGroup = new QButtonGroup(this);
    const char *tabNames[] = { "settingsDisplay", "settingsControls",     "settingsDefaults",
                               "settingsStyling", "settingsDictionaries", "settingsSystem",
                               "settingsAbout",   "settingsKosync",       "settingsDebug" };
    const ui::ControlIcon tabIcons[] = { ui::ControlIcon::Display,      ui::ControlIcon::Swipe,
                                         ui::ControlIcon::Undo,         ui::ControlIcon::Styling,
                                         ui::ControlIcon::Dictionaries, ui::ControlIcon::System,
                                         ui::ControlIcon::About,        ui::ControlIcon::Sync,
                                         ui::ControlIcon::Debug };
    const QStringList tabs = { strings::get("settings.display"),  strings::get("settings.controls"),
                               strings::get("settings.defaults"), strings::get("settings.styling"),
                               strings::get("settings.lookup"),   strings::get("settings.system"),
                               strings::get("settings.about"),    strings::get("kosync.title"),
                               strings::get("settings.debug") };
    for (int index = 0; index < tabs.size(); ++index) {
        auto *button = new ui::TabButton(tabs[index], tabIcons[index], this);
        button->setObjectName(tabNames[index]);
        button->setFocusPolicy(Qt::NoFocus);
        settingsTabs->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, index] {
            const bool same = settingsPages->currentIndex() == index;
            sectionOpen = listMode;
            ensurePage(SettingsPage(index));
            settingsPages->setCurrentIndex(index);
            if (same && listMode && refitRequested)
                refitRequested();
            if (index == int(SettingsPage::Kosync) && kosync && kosync->tabOpened)
                kosync->tabOpened();
        });
        if (index == int(SettingsPage::Dictionaries))
            button->setAccessibleName(strings::get("settings.dictionaries"));
        button->setCheckable(true);
        tabGroup->addButton(button, index);
        settingsTabButtons.append(button);
        ui::setLook(button, ui::looks::tab(index == 0));
        settingsTabs->setStretch(index, 1);
        if (index == int(SettingsPage::Dictionaries) && !inputs.downloadableDictionaries) {
            button->setEnabled(false);
            button->hide();
            settingsTabs->setStretch(index, 0);
        }
        // Debug mode shows it; see showDebug().
        if (index == int(SettingsPage::Debug)) {
            button->setEnabled(false);
            button->hide();
        }
    }
    settingsTabs->removeWidget(settingsTabButtons[int(SettingsPage::Kosync)]);
    settingsTabs->insertWidget(int(SettingsPage::About),
                               settingsTabButtons[int(SettingsPage::Kosync)], 1);
    for (int index = 0; index <= int(SettingsPage::Normalization); ++index)
        settingsPages->addWidget(new QWidget(settingsPages));
    settingsError = new ui::InterfaceLabel(this);
    settingsError->setWordWrap(true);
    settingsError->hide();
    generalRows->addWidget(settingsError);
    connect(settingsPages, &QStackedWidget::currentChanged, this, [this](int index) {
        if (isVisible() && (!listMode || sectionOpen || zen || index >= int(SettingsPage::Theming)))
            ensurePage(SettingsPage(index));
        // Zen and the System subpages have no tab.
        if (index < settingsTabButtons.size())
            settingsTabButtons[index]->setChecked(true);
        optionPage = 0;
    });
    settingsTabButtons.first()->setChecked(true);
    settingsTabs->setAlignment(Qt::AlignTop);
    styleTabs(false);
    fitRail();
    hide();
}

bool SettingsPanel::pageIsBuilt(SettingsPage page) const
{
    return pageStates[int(page)] == PageState::Ready;
}

void SettingsPanel::ensurePage(SettingsPage page)
{
    const int index = int(page);
    if (pageStates[index] != PageState::Empty)
        return;
    pageStates[index] = PageState::Building;
    auto *placeholder = settingsPages->widget(index);
    // Qt queues showing rows added to an already visible layout. Build the
    // selected section while hidden so its first fit measures all visible rows.
    const bool visible = placeholder->isVisible();
    if (visible)
        placeholder->hide();
    QWidget *content = placeholder;
    switch (page) {
    case SettingsPage::Display:
        displayPage.build(content, inputs.animationSupport, inputs.screenRefreshSupported);
        break;
    case SettingsPage::Controls:
        controlsPage.build(content, inputs.lightSupported, inputs.screenBrightness,
                           inputs.warmthSupported);
        break;
    case SettingsPage::Defaults:
        defaultsPage.build(content, [this](DefaultsPage::Restore which) {
            settingsPages->setCurrentIndex(int(SettingsPage::Defaults));
            auto *dialog = restoreConfirmation(which);
            showConfirmation(dialog);
            dialog->setFocus();
        });
        break;
    case SettingsPage::Styling:
        stylingPage.build(content, [this] {
            returnOptionPage = optionPage;
            settingsPages->setCurrentIndex(int(SettingsPage::Normalization));
        });
        break;
    case SettingsPage::Dictionaries:
        content = dictionaries = new DictionariesPage(settingsPages);
        break;
    case SettingsPage::System:
        buildSystem(content);
        break;
    case SettingsPage::About: {
        std::function<void()> manage;
        if (inputs.checkForUpdate)
            manage = [this] { showUpdateSettings(); };
        content = aboutPage = new AboutPage(settingsPages, std::move(manage));
        buildAbout();
        break;
    }
    case SettingsPage::Kosync:
        content = kosync =
                new KosyncPage(settingsPages, inputs.window ? inputs.window : parentWidget(),
                               inputs.keyboard, kosyncSchedule);
        break;
    case SettingsPage::Debug:
        debugPage.build(content, inputs.radioSimulation);
        debugPage.showRadioHosts = [this](SimulatedRadios current, DebugPage::RadioChosen chosen) {
            showRadioHosts(current, std::move(chosen));
        };
        debugPage.connectionsChanged = [this](bool shown) { setConnectionsShown(shown); };
        break;
    case SettingsPage::Zen:
        zenPage.build(content, optionsColumn, headingLayout, closeButton, widgetCreated);
        break;
    case SettingsPage::Theming:
        themingPage.build(content, inputs.colorDisplay, inputs.colorSchemes);
        break;
    case SettingsPage::Nitpicks:
        nitpicksPage.build(content, inputs.lightSupported, inputs.warmthSupported,
                           inputs.strongPageTurnRefreshSupported);
        break;
    case SettingsPage::Normalization:
        normalizationPage.build(content, optionsViewport, widgetCreated);
        break;
    }
    if (content != placeholder) {
        // Preserve the selected section and send only its original currentChanged.
        const qt::SignalBlocker block(settingsPages);
        const bool selected = settingsPages->currentWidget() == placeholder;
        settingsPages->insertWidget(index, content);
        if (selected)
            settingsPages->setCurrentWidget(content);
        settingsPages->removeWidget(placeholder);
        delete placeholder;
    } else if (visible) {
        content->show();
    }
    content->installEventFilter(this);
    if (page == SettingsPage::Controls || page == SettingsPage::System)
        updateFeatureOptions();
    pageStates[index] = PageState::Ready;
    if (page == SettingsPage::System)
        systemPage.showDraft();
    pageReady(page);
    if (widgetCreated)
        widgetCreated(content);
}

void SettingsPanel::bindReader(const SettingsPanelInputs &readerInputs,
                               std::function<void(SettingsPage)> binding)
{
    detachSystemPage();
    detachThemingPage();
    detachControlsPage();
    detachStylingPage();
    detachDebug();
    detachDisplay();
    disconnect(acknowledgmentsConnection);
    disconnect(debugProgressConnection);
    if (kosync)
        kosync->detach();
    inputs = readerInputs;
    bindPage = std::move(binding);
    // A binding can build another page. ensurePage binds that page itself.
    const auto existing = pageStates;
    for (std::size_t index = 0; index < existing.size(); ++index)
        if (existing[index] == PageState::Ready)
            pageReady(SettingsPage(index));
}

void SettingsPanel::pageReady(SettingsPage page)
{
    Q_ASSERT(pageIsBuilt(page));
    if (page == SettingsPage::About) {
        auto *context = inputs.window ? inputs.window : this;
        if (inputs.acknowledgmentsRequested)
            acknowledgmentsConnection =
                    aboutPage->onAcknowledgments(context, inputs.acknowledgmentsRequested);
        if (debugProgress && inputs.debugProgressRequested)
            debugProgressConnection = connect(debugProgress, &QPushButton::clicked, context,
                                              inputs.debugProgressRequested);
    }
    if (page == SettingsPage::Kosync && inputs.bindKosync)
        inputs.bindKosync(*kosync);
    if (page == SettingsPage::Controls && inputs.bindControls)
        inputs.bindControls(controlsPage);
    if (page == SettingsPage::Display && inputs.bindDisplay)
        inputs.bindDisplay(displayPage);
    if (page == SettingsPage::Defaults)
        defaultsPage.bind(inputs.defaults);
    if (page == SettingsPage::System && inputs.bindSystem)
        inputs.bindSystem(systemPage);
    if (page == SettingsPage::Dictionaries && inputs.bindDictionaries)
        inputs.bindDictionaries(*dictionaries);
    if (page == SettingsPage::Debug && inputs.bindDebug)
        inputs.bindDebug(debugPage);
    if (page == SettingsPage::Styling && inputs.bindStyling)
        inputs.bindStyling(stylingPage);
    if (page == SettingsPage::Nitpicks)
        nitpicksPage.bind(inputs.nitpicks, *this);
    if (page == SettingsPage::Normalization)
        normalizationPage.chosen = [this](QJsonObject value) {
            stylingPage.chooseNormalization(std::move(value));
        };
    if (page == SettingsPage::Theming && inputs.bindTheming)
        inputs.bindTheming(themingPage);
    if (page == SettingsPage::Zen)
        zenPage.bind(inputs.warmthSupported,
                     { inputs.zenDarkChanged, inputs.zenLightRequested,
                       [this] {
                           displayPage.leaveZen();
                           if (inputs.zenLeft)
                               inputs.zenLeft();
                           setZenLayout(false);
                           if (refitRequested)
                               refitRequested();
                       },
                       [this] {
                           returnOptionPage = optionPage;
                           settingsPages->setCurrentIndex(int(SettingsPage::About));
                           if (refitRequested)
                               refitRequested();
                       } });
    if (bindPage)
        bindPage(page);
}

void SettingsPanel::buildSystem(QWidget *page)
{
    SystemPage::Router router;
    router.hiddenFeatures = [this] { showDisabledFeatures(); };
    router.theming = [this] {
        returnOptionPage = optionPage;
        settingsPages->setCurrentIndex(int(SettingsPage::Theming));
    };
    router.nitpicks = [this] {
        returnOptionPage = optionPage;
        settingsPages->setCurrentIndex(int(SettingsPage::Nitpicks));
    };
    router.confirmStandby = [this] {
        auto *dialog = standbyConfirmation();
        showConfirmation(dialog);
        dialog->secondaryButton()->setFocus();
    };
    router.automaticOpening = [this](bool on) {
        if (on) {
            if (automaticOpeningChosen)
                automaticOpeningChosen(true);
            return;
        }
        auto *dialog = automaticOpeningConfirmation();
        showConfirmation(dialog);
        dialog->secondaryButton()->setFocus();
    };
    router.confirmStandalone = [this](bool on) {
        auto *dialog = standaloneModeConfirmation(on);
        showConfirmation(dialog);
        dialog->secondaryButton()->setFocus();
    };
    router.showDebug = [this](bool on) { showDebug(on); };
    systemPage.build(page, inputs, router);
}

void SettingsPanel::buildAbout()
{
    auto *aboutLayout = static_cast<QGridLayout *>(aboutPage->layout());
    if (inputs.debugProgressAvailable) {
        auto *debugRow = kobalt::ui::horizontalRow();
        aboutLayout->addLayout(debugRow, 0, 0, Qt::AlignRight | Qt::AlignBottom);
        debugProgress = actionButton(aboutPage, debugRow, "settingsDebugProgress", {});
        const auto label = strings::get("reader.debug_progress");
        debugProgress->setAccessibleName(label);
        debugProgress->setToolTip(label);
        kobalt::ui::iconAction(debugProgress, ui::ControlIcon::Debug, label);
        debugProgress->setFixedWidth(metrics::control::iconButtonWidth);
        ui::setTreeLook(debugProgress,
                        ui::Look()
                                .padded(0)
                                .unedged()
                                .widths(metrics::control::stepSize, metrics::control::stepSize)
                                .fixedHeight(metrics::control::stepSize));
        debugProgress->setFixedSize(metrics::control::stepSize, metrics::control::stepSize);
    }
}

void SettingsPanel::setConnectionsShown(bool shown)
{
    connectionsShown = shown;
    // Visible with the close cell, but not beside the back cell.
    connectionsButton->setVisible(shown && !closeButton->isHidden() && backButton->isHidden());
}

void SettingsPanel::showRadioHosts(SimulatedRadios current,
                                   std::function<void(SimulatedRadios)> chosen)
{
    if (sheet)
        return;
    auto *choices = openChoiceSheet("settingsDebugRadioHosts", strings::get("debug.radio_host"),
                                    strings::get("debug.radio_host_description"));
    DebugPage::populateRadioHosts(choices);
    presentChoices(int(current),
                   [chosen = std::move(chosen)](int index) { chosen(SimulatedRadios(index)); });
}

void SettingsPanel::selectTheme(const QString &theme, const InterfaceStyle &style)
{
    selectedTheme = theme;
    themingPage.setTheme(style, { inputs.colorDisplay, inputs.colorSchemes, inputs.brand });
}

void SettingsPanel::showThemeChoices(ThemeChoice kind, const InterfaceStyle &style,
                                     std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    QString name, current, title;
    QStringList ids;
    switch (kind) {
    case ThemeChoice::Icons:
        name = QStringLiteral("settingsIconTheme");
        title = strings::get("settings.icon_theme");
        ids = ui::iconStyleIds();
        current = ui::iconStyleId(style.icons);
        break;
    case ThemeChoice::IconColor:
        name = QStringLiteral("settingsIconColor");
        title = strings::get("settings.icon_colors");
        ids = QStringList{ "default", "monochrome", "color", "nickel_red", "nickel_blue" };
        current = ui::iconColorId(style.iconColor);
        break;
    case ThemeChoice::Palette:
        name = QStringLiteral("settingsColorTheme");
        title = strings::get("settings.palette");
        ids = QStringList{ "grayscale", "blue", "sage", "sepia" };
        current = style.palette;
        break;
    }
    auto *choices = openChoiceSheet(name, title);
    ThemingPage::populateThemes(choices, name, ids, kind, style,
                                { inputs.colorDisplay, inputs.colorSchemes, inputs.brand });
    presentChoices(ids.indexOf(current), [ids, chosen](int index) { chosen(ids[index]); });
}

void SettingsPanel::styleTabs(bool list)
{
    // Rail tabs stack an icon over an uppercase label. List rows put the icon
    // beside the label, as Settings rows do, and show no selection.
    const int height = list ? int(chrome::listActionHeight) : int(chrome::railRowHeight);
    for (auto *button : settingsTabButtons) {
        button->setText(list ? button->label : button->label.toUpper());
        button->setFixedHeight(height);
        button->setIconConfiguration({ button->glyph });
        button->setIconSize(QSize(chrome::tabIcon, chrome::tabIcon));
        const bool beside = list || shortRail;
        button->setIconLabelGap(beside ? int(chrome::inset) : int(chrome::tabGap));
        button->setIconAboveLabel(!beside);
        button->setContentAlignment(beside ? Qt::AlignLeft : Qt::AlignHCenter);
        // A list shows no selection; the rail marks the open section.
        button->setCheckable(!list);
        auto *chevron = button->findChild<QWidget *>("settingsSectionChevron");
        if (!chevron && list)
            chevron = new SectionChevron(button);
        if (chevron)
            chevron->setVisible(list);
        const int border = metrics::control::border;
        auto look = ui::looks::font(list ? int(chrome::labelText) : int(chrome::tabText))
                            .fixedHeight(height)
                            .edged(QMargins(0, 0, list ? 0 : border, border), ui::Tone::Divider)
                            .leftAligned()
                            .padded(0, list ? int(chrome::inset) : int(chrome::railInset))
                            .filled(ui::Tone::Paper)
                            .inked(ui::Tone::Ink);
        if (list)
            look.pressed = { ui::Tone::Pressed, ui::Tone::Ink, ui::Tone::Inherit };
        else {
            look.sideTone(Qt::RightEdge, ui::Tone::Ink);
            look.checked = look.pressed = { ui::Tone::Ink, ui::Tone::Paper, ui::Tone::Inherit };
        }
        ui::setLook(button, look);
    }
    const int current = settingsPages->currentIndex();
    if (!list && current >= 0 && current < settingsTabButtons.size())
        settingsTabButtons[current]->setChecked(true);
    // Without the rail beside it, as in a list or Zen mode, the page has no
    // left rule.
    const bool railless = list || zen;
    // Without the rail the rule goes, but the pages keep its inset, as they
    // did when a sheet property hid the rule.
    ui::setLook(settingsPages,
                ui::Look().edged(QMargins(metrics::control::border, 0, 0, 0),
                                 railless ? ui::Tone::Transparent : ui::Tone::Ink));
    static_cast<ui::Panel *>(optionsViewport)
            ->setEdges(railless ? ui::Edges() : ui::Edges(Qt::LeftEdge));
}

int SettingsPanel::fitContent(QSize availableSize)
{
    const int headingHeight = chrome::actionHeight;
    const bool narrow = isNarrowWidth(availableSize.width(), ui::density());
    const bool shortScreen =
            !narrow && parentWidget() && isShortHeight(parentWidget()->height(), ui::density());
    if (shortScreen != shortRail) {
        shortRail = shortScreen;
        styleTabs(false);
    }
    if (narrow != listMode) {
        listMode = narrow;
        // Turning narrow while a section shows keeps that section open, so
        // a rotation does not close an open editor. Settings opens on the list.
        sectionOpen = listMode && isVisible();
        styleTabs(listMode);
    }
    // Zen mode has no rail or section list: its page fills the width, and
    // About, opened from it, has a back cell, as an opened section has.
    const bool zenPageShown = zen && settingsPages->currentIndex() == int(SettingsPage::Zen);
    const bool sectionShown = zen ? !zenPageShown : listMode && sectionOpen;
    const bool theming = settingsPages->currentIndex() == int(SettingsPage::Theming);
    const bool nitpicks = settingsPages->currentIndex() == int(SettingsPage::Nitpicks);
    const bool normalization = settingsPages->currentIndex() == int(SettingsPage::Normalization);
    const bool subpage = theming || nitpicks || normalization;
    const bool showList = !subpage && !zen && listMode && !sectionOpen;
    const bool rail = !subpage && !zen && !listMode;
    tabRail->setVisible(rail || showList);
    optionsColumn->setVisible(!showList);
    backButton->setVisible(sectionShown || subpage);
    closeButton->setVisible(!sectionShown || subpage);
    connectionsButton->setVisible(connectionsShown && !sectionShown && !subpage);
    settingsTitle->setText(theming                 ? strings::get("settings.theming")
                                   : nitpicks      ? strings::get("settings.section_nitpicks")
                                   : normalization ? strings::get("reader.book_beautifier")
                                   : sectionShown
                                   ? settingsTabButtons[settingsPages->currentIndex()]->label
                                   : strings::get("settings.title"));
    if (!showList)
        ensurePage(SettingsPage(settingsPages->currentIndex()));
    normalizationPage.setPresetVisible(normalization);
    zenPage.setMarkVisible(zen);
    if (showList) {
        zenPage.fitLeave(false, false, widgetCreated);
        tabRail->setFixedWidth(availableSize.width());
        optionsPager->hide();
        return availableSize.height();
    }
    if (rail)
        fitRail(availableSize.height() - headingHeight);
    const int fullWidth = qMax(1, availableSize.width() - (rail ? tabRail->width() : 0));
    const int leaveHeight = zenPage.fitLeave(
            zenPageShown, availableSize.width() > availableSize.height(), widgetCreated);
    auto *content = settingsPages->currentWidget();
    content->ensurePolished();
    auto *rows = content->layout();
    const auto measure = [&](int width) {
        if (content == kosync)
            kosync->fitWidth(width);
        return qMax(rows->minimumSize().height(),
                    rows->hasHeightForWidth() ? rows->totalHeightForWidth(width)
                                              : rows->sizeHint().height());
    };
    const bool dictionaries = settingsPages->currentIndex() == int(SettingsPage::Dictionaries);
    settingsPages->ensurePolished();
    const auto frame = settingsPages->contentsMargins();
    const int contentWidth = qMax(1, fullWidth - frame.left() - frame.right());
    if (settingsPages->currentIndex() == int(SettingsPage::Display))
        displayPage.fitWidth(contentWidth);
    const int presetHeight =
            normalization ? normalizationPage.fitPreset(frame.left(), contentWidth) : 0;
    optionsClip->move(0, presetHeight);
    const int availableHeight =
            qMax(1, availableSize.height() - headingHeight - leaveHeight - presetHeight);
    const int contentHeight = dictionaries ? availableHeight : measure(contentWidth);
    const bool overflow = contentHeight > availableHeight;
    const int panelHeight = availableHeight;
    pageHeight = qMax(1, panelHeight - (overflow ? optionsPager->height() : 0));
    optionsViewport->setFixedHeight(presetHeight + pageHeight);
    settingsPages->setFixedSize(fullWidth, qMax(contentHeight, pageHeight));
    settingsPages->layout()->activate();
    content->setGeometry(settingsPages->contentsRect());
    rows->setGeometry(content->rect());
    optionPages.clear();
    int start = 0, sectionStart = -1;
    bool occupied = false;
    if (overflow) {
        for (int index = 0; index < rows->count(); ++index) {
            auto *item = rows->itemAt(index);
            if (item->isEmpty())
                continue;
            auto *row = item->widget();
            const auto geometry = item->geometry().translated(content->pos());
            if (row && dynamic_cast<ui::ListHeader *>(row)) {
                if (sectionStart < 0)
                    sectionStart = geometry.top();
                continue;
            }
            const int top = sectionStart >= 0 ? sectionStart : geometry.top();
            const int bottom = geometry.bottom() + 1;
            // Keep section headings with their first option.
            const int groupBottom = theming ? themingPage.groupBottom(row, bottom) : bottom;
            const int requiredBottom = groupBottom - top <= pageHeight ? groupBottom : bottom;
            if (requiredBottom - start > pageHeight && top > start && occupied) {
                optionPages.append({ start, top });
                start = top;
            }
            // Unusually tall content still needs every part to be reachable.
            while (bottom - start > pageHeight) {
                optionPages.append({ start, start + pageHeight });
                start += pageHeight;
            }
            sectionStart = -1;
            occupied = true;
        }
    }
    optionPages.append({ start, overflow ? qMax(start + 1, contentHeight) : pageHeight });
    // Keep the About button and credit together on short screens.
    // Tall screens retain the existing centered layout.
    if (overflow && settingsPages->currentIndex() == int(SettingsPage::About)) {
        const int split =
                aboutPage->actionsTop() + aboutPage->y() - int(metrics::about::sectionGap);
        if (split > 0 && split <= pageHeight && contentHeight - split <= pageHeight)
            optionPages = { { 0, split }, { split, contentHeight } };
    }
    pagedRows = pageRows();
    showOptionsPage(optionPage);
    return panelHeight + headingHeight + leaveHeight + presetHeight;
}

QVector<QRect> SettingsPanel::pageRows() const
{
    QVector<QRect> result;
    auto *rows =
            settingsPages->currentWidget() ? settingsPages->currentWidget()->layout() : nullptr;
    if (!rows)
        return result;
    for (int index = 0; index < rows->count(); ++index)
        if (!rows->itemAt(index)->isEmpty())
            result.append(rows->itemAt(index)->geometry());
    return result;
}

bool SettingsPanel::eventFilter(QObject *watched, QEvent *event)
{
    // This slider commits on drag release or a step button press.
    if (event->type() == QEvent::Wheel && watched->objectName() == "settingsWordSpacingSlider") {
        event->ignore();
        return true;
    }
    // The page's layout handles the request after this filter. Compare the
    // rows once it has, and refit only when one moved or changed height.
    if (event->type() == QEvent::LayoutRequest && watched == settingsPages->currentWidget()
        && isVisible() && optionPages.size() > 1 && !repaginateQueued && refitRequested) {
        repaginateQueued = true;
        qt::later(0, this, [this] {
            repaginateQueued = false;
            if (isVisible() && pageRows() != pagedRows && refitRequested)
                refitRequested();
        });
    }
    return ui::Panel::eventFilter(watched, event);
}

void SettingsPanel::setZenLayout(bool value)
{
    if (zen != value) {
        zen = value;
        // Zen mode opens on its page; leaving it shows Display first.
        settingsPages->setCurrentIndex(int(zen ? SettingsPage::Zen : SettingsPage::Display));
        styleTabs(listMode);
    } else if (zen) {
        settingsPages->setCurrentIndex(int(SettingsPage::Zen));
    }
}

void SettingsPanel::setZenLightAvailable(bool available)
{
    if (zenPage.setLightAvailable(available) && zen && isVisible() && refitRequested)
        refitRequested();
}

void SettingsPanel::setZenSync(bool ready, bool enabled, const QString &last,
                               const QString &automatic)
{
    const bool show = features::enabled(featurePreferences, features::Kosync) && ready;
    if (zenPage.setSync(show, enabled, last, automatic) && zen && isVisible() && refitRequested)
        refitRequested();
}

void SettingsPanel::openTheming()
{
    sectionOpen = listMode;
    returnOptionPage = 0;
    ensurePage(SettingsPage::System);
    settingsPages->setCurrentIndex(int(SettingsPage::System));
    settingsPages->setCurrentIndex(int(SettingsPage::Theming));
}

void SettingsPanel::openDisplay()
{
    sectionOpen = listMode;
    returnOptionPage = 0;
    ensurePage(SettingsPage::Display);
    settingsPages->setCurrentIndex(int(SettingsPage::Display));
}

void SettingsPanel::showOptionsPageWith(QWidget *row)
{
    auto *content = settingsPages->currentWidget();
    if (!row || !content || !content->isAncestorOf(row))
        return;
    const int top = row->mapTo(settingsPages, QPoint()).y();
    for (int page = 0; page < optionPages.size(); ++page)
        if (top < optionPages[page].second) {
            showOptionsPage(page);
            return;
        }
}

void SettingsPanel::showOptionsPage(int page)
{
    if (optionPages.isEmpty())
        return;
    optionPage = qBound(0, page, int(optionPages.size()) - 1);
    const auto range = optionPages[optionPage];
    optionsClip->resize(settingsPages->width(), qMin(pageHeight, range.second - range.first));
    settingsPages->move(0, -range.first);
    optionsPager->setPage(optionPage, optionPages.size());
    const int used = optionsClip->height();
    const int gap = pageHeight - used;
    optionsPager->setBlankArea(
            { optionsClip->mapTo(optionsPager->parentWidget(), QPoint(chrome::inset, used)),
              QSize(qMax(1, settingsPages->width() - 2 * chrome::inset), gap) });
}

SettingsPanel::~SettingsPanel()
{
    detachSystemPage();
    detachThemingPage();
    detachControlsPage();
    detachStylingPage();
    detachDebug();
    delete restoreDialog;
    delete restorePresetsDialog;
    delete restoreBookDialog;
    delete standbyDialog;
    delete automaticOpeningDialog;
    delete standaloneOnDialog;
    delete standaloneOffDialog;
    delete sheet;
    for (const auto &saved : choiceSheets)
        delete saved.overlay;
    delete fontSheet;
}

namespace {
void retireChoiceSheet(ui::ModalOverlay *overlay)
{
    // A selection callback can reopen the chooser before its click returns.
    // Only the replacement should be found by name while the old sheet waits.
    for (auto *widget : overlay->findChildren<QWidget *>())
        widget->setObjectName({});
    overlay->setObjectName({});
    overlay->deleteLater();
}

QVariantList choiceSheetAppearance(QWidget *parent)
{
    return { ui::density(),       ui::textScale(),  ui::iconPx(100),
             ui::interfaceFont(), ui::chromeFont(), parent->palette() };
}

class SettingsFontSheet final : public ui::ModalOverlay
{
public:
    explicit SettingsFontSheet(QWidget *parent)
        : ui::ModalOverlay(parent), appearance(choiceSheetAppearance(parent))
    {
        setDimmed(true);
        auto *rows = card()->rows();
        heading = card()->heading({}, {}, "settingsFontTitle").title;
        section = new ui::ListHeader(card());
        section->setObjectName("settingsFontSection");
        section->setShaded(true);
        section->setFixedHeight(section->sizeHint().height());
        rows->addWidget(section);
        choices = new ui::RadioList(card());
        choices->setObjectName("settingsFontChoices");
        choices->setMinimumRowHeight(metrics::list::oneLine);
        // fit() selects the first page after the entire catalog is available.
        choices->showRows(0, 0);
        rows->addWidget(choices);
        pager = new ui::PagerBar(card(), "settingsFont");
        rows->addWidget(pager);
        pager->onTurn(this, [this](int direction) { showPage(pager->turnTarget(direction)); });
    }

    bool accepts(int count) const
    {
        return choices->options().size() == count
                && appearance == choiceSheetAppearance(parentWidget());
    }

    void configure(const QString &title, const QVector<ReadingFont> &catalog,
                   const QString &current, const QString &emptyLabel, bool interfaceFonts,
                   bool sideloadedFirst, std::function<void(const QString &)> chosen)
    {
        setGeometry(parentWidget()->rect());
        heading->setText(title);
        fonts = catalog;
        sortFontSections(fonts, sideloadedFirst);
        int selected = 0;
        for (int index = 0; index < fonts.size(); ++index) {
            const auto &family = fonts[index].family;
            const auto label = family.isEmpty() ? emptyLabel : fontDisplayName(family);
            auto *option = index < choices->options().size()
                    ? choices->options()[index]
                    : choices->add(QString("settingsFontChoice%1").arg(index), label);
            option->setText(label);
            const bool tooLarge =
                    interfaceFonts && !family.isEmpty() && !fitsInterfaceFont(fonts[index]);
            option->setEnabled(!tooLarge);
            option->setDescription(tooLarge ? strings::get("settings.font_too_large") : QString());
            if (family == current)
                selected = index;
        }
        choices->setCurrent(selected);
        choices->chosen = [this, chosen = std::move(chosen)](int index) {
            if (!choices->options()[index]->isEnabled())
                return;
            const auto family = fonts[index].family;
            dismissed();
            chosen(family);
        };
        fit(selected);
    }

    QString familyFor(const QWidget *option) const
    {
        const auto &rows = choices->options();
        for (int i = 0; i < fonts.size() && i < rows.size(); ++i)
            if (rows[i] == option)
                return fonts[i].family;
        return {};
    }

    void release()
    {
        choices->chosen = {};
        fonts.clear();
        pages.clear();
    }

private:
    void resizeEvent(QResizeEvent *event) override
    {
        if (!fonts.isEmpty() && size() != fittedSize)
            fit(firstVisible);
        ui::ModalOverlay::resizeEvent(event);
    }

    void fit(int row)
    {
        fittedSize = size();
        columns = isPhoneScreen(size(), ui::density()) ? 1 : 2;
        choices->setTwoColumns(columns == 2);
        cardWidth = qMin(width() - 2 * metrics::notice::sideClearance,
                         columns * int(metrics::notice::cardWidth));
        rowHeight = choices->rowHeight((cardWidth - 2 * metrics::control::border) / columns);
        auto *header = heading->parentWidget();
        header->ensurePolished();
        const auto margins = card()->rows()->contentsMargins();
        const int overhead = margins.top() + margins.bottom() + header->sizeHint().height()
                + section->height() + pager->height();
        const int perPage = columns
                * qMax(1, (height() - 2 * metrics::notice::sideClearance - overhead) / rowHeight);
        pages.clear();
        int initialPage = 0;
        for (int first = 0; first < fonts.size();) {
            int end = first + 1;
            while (end < fonts.size() && end - first < perPage
                   && fontSection(fonts[end]) == fontSection(fonts[first]))
                ++end;
            if (first <= row && row < end)
                initialPage = pages.size();
            pages.append({ first, end - first });
            first = end;
        }
        showPage(initialPage);
    }

    void showPage(int page)
    {
        if (pages.isEmpty())
            return;
        page = qBound(0, page, int(pages.size()) - 1);
        const auto range = pages[page];
        firstVisible = range.first;
        for (int index = range.first; index < range.first + range.second; ++index) {
            auto *option = choices->options()[index];
            option->setFontPreviewSource(
                    ui::fontPreviewSource(fonts[index].family, fonts[index].files));
            auto presentation = option->presentation();
            presentation.opticalLabel = !fonts[index].family.isEmpty();
            option->setPresentation(presentation);
        }
        section->setCaptions(fontSectionLabel(fontSection(fonts[range.first])).toUpper());
        choices->showRows(range.first, range.second);
        choices->setFixedHeight(((range.second + columns - 1) / columns) * rowHeight);
        pager->setPage(page, pages.size());
        card()->fitToWidth(cardWidth);
        centerCard();
    }

    QLabel *heading;
    ui::ListHeader *section;
    ui::RadioList *choices;
    ui::PagerBar *pager;
    QVector<ReadingFont> fonts;
    QVector<QPair<int, int>> pages;
    int firstVisible = 0, cardWidth = 0, rowHeight = 0, columns = 1;
    QSize fittedSize;
    const QVariantList appearance;
};
} // namespace

QString fontChoiceFamily(const QWidget *option)
{
    for (auto *parent = option->parentWidget(); parent; parent = parent->parentWidget())
        if (auto *sheet = dynamic_cast<const SettingsFontSheet *>(parent))
            return sheet->familyFor(option);
    return {};
}

void SettingsPanel::showFontChoices(const QString &title, const QVector<ReadingFont> &fonts,
                                    const QString &current, const QString &emptyLabel,
                                    bool interfaceFonts,
                                    std::function<void(const QString &)> chosen,
                                    bool sideloadedFirst)
{
    if (sheet || fonts.isEmpty())
        return;
    auto *popup = static_cast<SettingsFontSheet *>(fontSheet.data());
    if (popup && !popup->accepts(fonts.size())) {
        retireChoiceSheet(popup);
        popup = nullptr;
    }
    if (!popup) {
        popup = new SettingsFontSheet(parentWidget());
        fontSheet = popup;
        popup->dismissed = [panel = QPointer<SettingsPanel>(this), popup] {
            if (panel && panel->sheet == popup)
                panel->dismissSheet();
        };
    }
    sheet = popup;
    popup->setObjectName("settingsFontPopup");
    popup->configure(title, fonts, current, emptyLabel, interfaceFonts, sideloadedFirst,
                     std::move(chosen));
    presentSheet();
}

void SettingsPanel::releaseFontChoice()
{
    static_cast<SettingsFontSheet *>(fontSheet.data())->release();
}

void SettingsPanel::showDictionaryAlignments(const QString &current,
                                             std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    const QString name = QStringLiteral("settingsDictionaryAlignment");
    const QStringList alignments{ "default", "left", "center", "right" };
    auto *choices = openChoiceSheet(name, strings::get("settings.dictionary_alignment"));
    if (choices->options().isEmpty())
        for (const auto &alignment : alignments)
            choices->add(name + "_" + alignment, ThemingPage::dictionaryAlignmentLabel(alignment));
    presentChoices(alignments.indexOf(current),
                   [alignments, chosen](int index) { chosen(alignments[index]); });
}

void SettingsPanel::showWebSearchProviders(const QString &current,
                                           std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    const QString name = QStringLiteral("settingsWebSearchProvider");
    auto *choices = openChoiceSheet(name, strings::get("settings.web_search_provider"));
    if (choices->options().isEmpty())
        for (const auto &provider : websearch::providers)
            choices->add(name + "_" + QLatin1String(provider.id), strings::get(provider.label),
                         strings::get(provider.description));
    presentChoices(qMax(0, websearch::providerIndex(current)),
                   [chosen](int index) { chosen(QLatin1String(websearch::providers[index].id)); });
}

ui::RadioList *SettingsPanel::openChoiceSheet(const QString &name, const QString &title,
                                              const QString &hint, const QString &titleName,
                                              QVariantList inputs)
{
    inputs << title;
    inputs.append(choiceSheetAppearance(parentWidget()));
    auto &saved = choiceSheets[name];
    if (!saved.overlay || saved.inputs != inputs) {
        if (saved.overlay)
            retireChoiceSheet(saved.overlay);
        const auto made = ui::makeChoiceSheet(parentWidget(), name, title, hint, titleName);
        saved.overlay = made.overlay;
        saved.list = made.list;
        saved.inputs = std::move(inputs);
        made.overlay->dismissed = [panel = QPointer<SettingsPanel>(this), overlay = made.overlay] {
            if (panel && panel->sheet == overlay)
                panel->dismissSheet();
        };
    }
    sheet = saved.overlay;
    sheet->setGeometry(parentWidget()->rect());
    activeChoices = saved.list;
    return activeChoices;
}

void SettingsPanel::presentChoices(int current, std::function<void(int)> chosen)
{
    activeChoices->setCurrent(current);
    activeChoices->chosen = [this, chosen = std::move(chosen)](int index) {
        dismissSheet();
        chosen(index);
    };
    ui::fitChoiceSheet(sheet, activeChoices);
    presentSheet();
}

void SettingsPanel::showDictionaryFontSizes(int current, const QString &family, bool customFont,
                                            std::function<void(int)> chosen)
{
    if (sheet)
        return;
    const bool compact = isPhoneScreen(parentWidget()->size(), ui::density());
    auto *choices = openChoiceSheet("settingsDictionaryFontSize",
                                    strings::get("settings.dictionary_font_size"), {}, {},
                                    { family, customFont, compact,
                                      ui::privateLayoutKey(ReadingCard::bodyFont(family, 100)) });
    if (choices->options().isEmpty()) {
        choices->setMinimumRowHeight(metrics::list::oneLine);
        for (int percent : appearance::dictionaryFontSizes) {
            auto *option = choices->add(QString("settingsDictionaryFontSize%1").arg(percent),
                                        ThemingPage::dictionaryFontSizeLabel(percent, compact));
            option->setAccessibleName(ThemingPage::dictionaryFontSizeLabel(percent));
            const auto font = ReadingCard::bodyFont(family, percent);
            const int lineHeight = ReadingCard::bodyLineHeight(percent, customFont);
            const auto sample = strings::get("settings.dictionary_font_sample");
            auto *preview = new QWidget(option);
            preview->setObjectName(QString("settingsDictionaryFontPreview%1").arg(percent));
            const int padding = ui::px(12);
            auto *layout = new QHBoxLayout(preview);
            layout->setContentsMargins(padding, padding, padding, padding);
            auto *label = new ui::SampleLabel(preview);
            label->optical = true;
            label->setTextFormat(Qt::PlainText);
            label->setFont(font);
            label->setText(sample);
            ui::setTreeLook(label,
                            ui::Look()
                                    .typeface(ui::Face::Named, font.family())
                                    .size(font.pixelSize())
                                    .strong(false)
                                    .transparent()
                                    .unedged());
            label->ensurePolished();
            layout->addWidget(label);
            const auto sampleFont = label->font();
            const int height =
                    qCeil(ui::interfaceLineHeight(sampleFont) * qMax(100, lineHeight) / 100.0)
                    + 2 * padding;
            const int textWidth = ui::interfaceTextWidth(sample, sampleFont);
            option->setPreview(preview, { textWidth + 2 * padding, height });
        }
    }
    const auto &sizes = appearance::dictionaryFontSizes;
    presentChoices(int(std::find(sizes.begin(), sizes.end(), current) - sizes.begin()),
                   [chosen](int index) { chosen(appearance::dictionaryFontSizes[index]); });
}

void SettingsPanel::showTextWeights(bool headerFooter, int current, const QFont &sampleFont,
                                    std::function<void(int)> chosen)
{
    if (sheet)
        return;
    const auto name =
            QString::fromLatin1(headerFooter ? "settingsHeaderFooterWeight" : "settingsUiWeight");
    const auto title = strings::get("settings.ui_font_weight");
    const int base = ui::interfaceBaseWeight();
    auto *choices =
            openChoiceSheet(name, title, {}, name + QStringLiteral("Title"), { sampleFont, base });
    const QVector<int> weights{ 0, 2, 4, 6, 8 };
    ThemingPage::populateWeights(choices, name, weights, headerFooter, sampleFont, base);
    presentChoices(weights.indexOf(current),
                   [weights, chosen](int index) { chosen(weights[index]); });
}

QString SettingsPanel::columnSpacingLabel(int percent)
{
    return percent == defaultColumnSpacingPercent
            ? strings::get("settings.column_spacing_default")
            : QString::number(percent / 100.0, 'f', 1) + QChar(0x00d7);
}

QString SettingsPanel::timeRemainingFormatLabel(const QString &format)
{
    return strings::get(format == "approximate" ? "settings.time_remaining_approximate"
                                                : "settings.time_remaining_detailed");
}

QString SettingsPanel::menuReadingTimeLabel(const QString &mode)
{
    if (mode == "today")
        return strings::get("activity.today");
    return strings::get(mode == "off" ? "common.off" : "stats.session");
}

void SettingsPanel::showMenuReadingTime(const QString &current,
                                        std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices =
            openChoiceSheet("settingsMenuReadingTime", strings::get("settings.menu_reading_time"),
                            strings::get("settings.menu_reading_time_description"));
    const auto &modes = appearance::menuReadingTimes();
    if (choices->options().isEmpty()) {
        const auto preview = strings::get("settings.menu_reading_time_preview");
        choices->add("settingsMenuReadingTime_session", menuReadingTimeLabel("session"),
                     preview.arg(strings::get("reader.session_minutes").arg(12)));
        choices->add("settingsMenuReadingTime_today", menuReadingTimeLabel("today"),
                     preview.arg(strings::get("reader.today_minutes").arg(45)));
        choices->add("settingsMenuReadingTime_off", menuReadingTimeLabel("off"),
                     strings::get("settings.menu_reading_time_off"));
    }
    presentChoices(qMax(0, modes.indexOf(current)),
                   [chosen](int index) { chosen(appearance::menuReadingTimes()[index]); });
}

void SettingsPanel::showTimeRemainingFormats(const QString &current,
                                             std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices = openChoiceSheet("settingsTimeRemainingFormat",
                                    strings::get("settings.time_remaining_format"),
                                    strings::get("settings.time_remaining_format_description"));
    const QStringList formats{ "detailed", "approximate" };
    if (choices->options().isEmpty())
        for (const auto &format : formats)
            choices->add(QString("settingsTimeRemainingFormat_%1").arg(format),
                         timeRemainingFormatLabel(format),
                         strings::get(QString("settings.time_remaining_%1_description")
                                              .arg(format)
                                              .toLatin1()
                                              .constData()));
    presentChoices(formats.indexOf(current),
                   [chosen, formats](int index) { chosen(formats[index]); });
}

QString SettingsPanel::secondaryNumberLabel(const QString &style)
{
    return strings::get(("settings.secondary_" + style).toLatin1().constData());
}

void SettingsPanel::showSecondaryNumbers(const QString &current,
                                         std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices =
            openChoiceSheet("settingsSecondaryNumbers", strings::get("settings.secondary_numbers"),
                            strings::get("settings.secondary_numbers_hint"));
    const auto &styles = secondaryNumberStyles();
    if (choices->options().isEmpty())
        for (const auto &style : styles) {
            QStringList front, back;
            // One main-text page between two 27-page sections.
            for (int n : { 1, 2, 27 }) {
                front.append(bookPageLabel(n - 1, 27, 27, style));
                back.append(bookPageLabel(27 + n, 27, 27, style));
            }
            choices->add("settingsSecondaryNumbers_" + style, secondaryNumberLabel(style),
                         strings::get("settings.secondary_preview")
                                 .arg(front.join(", "), back.join(", ")));
        }
    presentChoices(styles.indexOf(current),
                   [chosen](int index) { chosen(secondaryNumberStyles()[index]); });
}

QString SettingsPanel::percentageFormatLabel(const QString &format)
{
    return strings::get(format == "decimal" ? "settings.percentage_decimal"
                                            : "settings.percentage_whole");
}

void SettingsPanel::showPercentageFormats(const QString &current,
                                          std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices =
            openChoiceSheet("settingsPercentageFormat", strings::get("settings.percentage_format"),
                            strings::get("settings.percentage_format_description"));
    const QStringList formats{ "whole", "decimal" };
    if (choices->options().isEmpty()) {
        choices->add(QStringLiteral("settingsPercentageFormat_whole"),
                     percentageFormatLabel("whole"),
                     strings::get("settings.percentage_whole_description")
                             .arg(strings::percentArgument(8)));
        choices->add(QStringLiteral("settingsPercentageFormat_decimal"),
                     percentageFormatLabel("decimal"),
                     strings::get("settings.percentage_decimal_description")
                             .arg(strings::percentArgument(8.1, 1)));
    }
    presentChoices(formats.indexOf(current),
                   [chosen, formats](int index) { chosen(formats[index]); });
}

void SettingsPanel::showRenderingModes(const QString &current,
                                       std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    // Hybrid replaces Fast. Debug mode still offers it.
    QStringList modes{ "hybrid", "accurate" };
    if (pageIsBuilt(SettingsPage::System) && systemPage.debugMode())
        modes.insert(1, "fast");
    auto *choices = openChoiceSheet("settingsRendering", strings::get("settings.rendering"),
                                    strings::get("settings.rendering_description"), {}, { modes });
    if (choices->options().isEmpty())
        for (const auto &mode : modes)
            choices->add(QString("settingsRendering_%1").arg(mode),
                         SystemPage::renderingModeLabel(mode),
                         strings::get(mode == "accurate" ? "settings.rendering_accurate_description"
                                              : mode == "fast"
                                              ? "settings.rendering_fast_description"
                                              : "settings.rendering_hybrid_description"));
    presentChoices(modes.indexOf(current), [chosen, modes](int index) { chosen(modes[index]); });
}

void SettingsPanel::showUpdateSettings()
{
    if (sheet)
        return;
    sheet = new UpdateSettingsModal(parentWidget(), inputs.checkForUpdate, inputs.updateChannel);
    sheet->dismissed = [this] { dismissSheet(); };
    if (widgetCreated)
        widgetCreated(sheet);
    presentSheet();
}

void SettingsPanel::showColumns(bool landscape, bool alignChapters, int spacing,
                                std::function<void(bool, bool, int)> chosen)
{
    if (sheet)
        return;
    sheet = new ui::ModalOverlay(parentWidget());
    sheet->setObjectName("settingsColumnsPopup");
    sheet->setDimmed(true);
    sheet->setGeometry(parentWidget()->rect());
    sheet->dismissed = [this] { dismissSheet(); };
    auto *card = sheet->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::notice::cardMargins.top(),
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);
    card->heading(strings::get("reader.columns"), strings::get("settings.columns_description"));

    auto *columns = checklistOption(card, "settingsLandscapeColumns",
                                    strings::get("settings.landscape_columns"),
                                    strings::get("settings.landscape_columns_description"), true);
    auto *chapters = checklistOption(card, "settingsChapterStartsSpread",
                                     strings::get("settings.chapter_spread"),
                                     strings::get("settings.chapter_spread_description"), false);
    rows->addWidget(columns);
    rows->addWidget(chapters);
    columns->setChecked(landscape);
    chapters->setChecked(alignChapters);
    chapters->setEnabled(landscape);
    connect(columns, &QCheckBox::toggled, chapters, &QWidget::setEnabled);

    auto *area = new QWidget(card);
    auto *controls = new QVBoxLayout(area);
    controls->setContentsMargins(chrome::inset, ui::px(32), chrome::inset, ui::px(32));
    rows->addWidget(area);
    auto *gap = ui::sliderRow(area, controls, "settingsColumnSpacingSetting",
                              "settingsColumnSpacingValue", strings::get("reader.column_spacing"),
                              "settingsColumnSpacingLess", "settingsColumnSpacingMore", 100, 300,
                              50, {});
    gap->setMarkers({ 100, 150, 200, 250, 300 }, ui::SettingSlider::MarkerMode::Stops);
    const auto showValue = [gap](int value) {
        const auto label = columnSpacingLabel(value);
        gap->valueLabel()->setText(label);
        gap->setAccessibleDescription(label);
    };
    connect(gap, &QSlider::valueChanged, gap, showValue);
    gap->setValue(spacing);
    showValue(gap->value());
    area->setEnabled(landscape);
    connect(columns, &QCheckBox::toggled, area, &QWidget::setEnabled);

    auto *cancel = ui::makeModalButton(
            card, { strings::get("common.cancel"), "settingsColumnsCancel" }, false);
    auto *done =
            ui::makeModalButton(card, { strings::get("common.done"), "settingsColumnsDone" }, true);
    card->adaptiveActions({ cancel, done });
    connect(cancel, &QPushButton::clicked, this, [this] { dismissSheet(); });
    connect(done, &QPushButton::clicked, this, [this, columns, chapters, gap, chosen] {
        const bool enabled = columns->isChecked();
        const bool aligned = chapters->isChecked();
        const int percent = gap->value();
        dismissSheet();
        chosen(enabled, aligned, percent);
    });

    const int width =
            qMin<int>(ui::px(1064), parentWidget()->width() - 2 * metrics::notice::sideClearance);
    for (auto *option : { columns, chapters })
        option->setFixedHeight(option->heightForWidth(width - 2 * metrics::control::border));
    card->fitToWidth(width);
    sheet->centerCard();
    presentSheet();
}

namespace {
// The styling sheet is wider than other choices so its sample pages are large
// enough to read. It leaves the usual clearance at the screen edges.
int stylingSheetWidth(const QWidget *parent)
{
    return qMax(1,
                qMin(int(ui::px(1264)), parent->width() - 2 * int(metrics::notice::sideClearance)));
}

// Width available to the sample inside the sheet's border and side padding.
int stylingSampleWidth(const QWidget *parent)
{
    return qMax(
            1, stylingSheetWidth(parent) - 2 * int(metrics::control::border) - 2 * int(ui::px(24)));
}

constexpr int stylingPreviewPadding = 20;
} // namespace

int SettingsPanel::stylingEdgeHeight() const
{
    return ui::px(200);
}

QSize SettingsPanel::stylingEdgeSize(QSize readingPage) const
{
    // The page's full width, scaled to the sheet, shows this much height.
    const qreal scale = qMin<qreal>(1,
                                    qreal(stylingSampleWidth(parentWidget()))
                                            * qMax<qreal>(1, devicePixelRatio())
                                            / qMax(1, readingPage.width()));
    return { readingPage.width(),
             qRound(stylingEdgeHeight() * qMax<qreal>(1, devicePixelRatio()) / scale) };
}

QSize SettingsPanel::stylingPageSize(QSize readingPage, bool edge) const
{
    if (readingPage.isEmpty())
        return {};
    // Two pages side by side, no taller than about two fifths of the screen,
    // or three tenths when the magnified edge shares the sheet.
    const qreal ratio = qMax<qreal>(1, devicePixelRatio());
    const int width = (stylingSampleWidth(parentWidget()) - ui::px(16)) / 2;
    QSize page(width, qRound(qreal(width) * readingPage.height() / readingPage.width()));
    const int tallest = edge ? parentWidget()->height() * 3 / 10 : parentWidget()->height() * 2 / 5;
    if (page.height() > tallest)
        page = QSize(qRound(qreal(tallest) * readingPage.width() / readingPage.height()), tallest);
    return page * ratio;
}

QSize SettingsPanel::stylingCropSize(QSize readingPage, int horizontalMargin) const
{
    // Whole lines, so the spaces at both ends of a line stay visible. The
    // preview scales them down only when the line is wider than the sheet. The reading
    // page's pixels are interface pixels at every screen scale.
    const int text = qMax(1, readingPage.width() - 2 * horizontalMargin);
    const qreal scale = qMin<qreal>(1, qreal(stylingSampleWidth(parentWidget())) / text);
    return { text, qMin(readingPage.height(), qRound(ui::px(300) / scale)) };
}

QSize SettingsPanel::stylingTextPageSize(QSize readingPage, int horizontalMargin) const
{
    // Reflow wide reading lines for the capped modal instead of shrinking their
    // glyphs. Keep the book's margins and the paper beside the cropped text.
    if (readingPage.width() <= ui::px(1264))
        return readingPage;
    const int side = qMin(horizontalMargin, int(ui::px(16)));
    readingPage.setWidth(
            qMin(readingPage.width(),
                 stylingSampleWidth(parentWidget()) + 2 * horizontalMargin - 2 * side));
    return readingPage;
}

void SettingsPanel::showAdvancedTextChoices(AdvancedText feature, int current,
                                            std::function<void(int)> chosen,
                                            const QString &alignment)
{
    showStylingChoices(feature, current, std::move(chosen), alignment, -1, {});
}

void SettingsPanel::showPageSpacingChoices(int mode, int scope,
                                           std::function<void(int, int)> chosen)
{
    showStylingChoices(AdvancedText::VerticalSpacing, mode, {}, {}, scope, std::move(chosen));
}

void SettingsPanel::showParagraphAdjustments(int spacing, int indent, bool skipOpening,
                                             std::function<void(int, int, bool)> chosen)
{
    showStylingChoices(AdvancedText::ParagraphSpacing, spacing, {}, {}, indent, {}, skipOpening,
                       std::move(chosen));
}

void SettingsPanel::showStylingChoices(AdvancedText feature, int current,
                                       std::function<void(int)> chosen, const QString &alignment,
                                       int secondary, std::function<void(int, int)> pairChosen,
                                       bool skipOpening,
                                       std::function<void(int, int, bool)> paragraphChosen)
{
    if (sheet)
        return;
    ui::PanelTiming timing("styling");
    timing.field("feature", int(feature));
    sheet = new ui::ModalOverlay(parentWidget());
    const bool tracking = feature == AdvancedText::Tracking;
    const bool paragraph = feature == AdvancedText::ParagraphSpacing;
    const bool wordSpacing = feature == AdvancedText::WordSpacing;
    const bool spacing = wordSpacing || tracking || feature == AdvancedText::HangingPunctuation;
    const bool vertical = feature == AdvancedText::VerticalSpacing;
    QString key, prefix;
    QStringList values;
    switch (feature) {
    case AdvancedText::ParagraphSpacing:
        key = "settings.paragraph_spacing";
        prefix = "settingsParagraphSpacing";
        break;
    case AdvancedText::WordSpacing:
        key = "settings.word_spacing";
        prefix = "settingsWordSpacing";
        break;
    case AdvancedText::Tracking:
        key = "settings.justification_tracking";
        prefix = "settingsTracking";
        values = { "off", "subtle", "more" };
        break;
    case AdvancedText::HangingPunctuation:
        key = "settings.hanging_punctuation";
        prefix = "settingsHangingPunctuation";
        values = { "off", "on" };
        break;
    case AdvancedText::Pagination:
        key = "settings.widows_orphans";
        prefix = "settingsWidowsOrphans";
        values = { "publisher", "avoid", "allow" };
        break;
    case AdvancedText::VerticalSpacing:
        // Centering is the recommended adjustment, so it comes before Expand.
        key = "settings.vertical_spacing";
        prefix = "settingsVerticalSpacing";
        values = { "off", "center", "expand" };
        break;
    }
    const auto text = [key](const QString &suffix) {
        return strings::get((key + suffix).toUtf8().constData());
    };
    sheet->setObjectName(prefix + "Popup");
    sheet->setDimmed(true);
    sheet->setGeometry(parentWidget()->rect());
    sheet->dismissed = [this] { dismissSheet(); };
    auto *card = sheet->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::control::border,
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);

    // The sheet stays open while choosing. Close is the only way out besides
    // tapping outside, so it sits where Settings keeps its own close button.
    auto *header = new ui::Panel(card, Qt::BottomEdge);
    header->setFixedHeight(chrome::actionHeight);
    auto *headerRow = new QHBoxLayout(header);
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->setSpacing(0);
    auto *title = new ui::InterfaceLabel(text(""), header);
    title->setObjectName("settingsAdvancedTextTitle");
    title->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::font(chrome::labelText, true));
    headerRow->addWidget(title, 1);
    auto *close = new ui::CellButton(ui::ControlIcon::Close, header);
    close->setObjectName(prefix + "Close");
    close->setAccessibleName(strings::get("settings.close"));
    close->setRule(Qt::LeftEdge);
    close->setFixedWidth(chrome::cellWidth);
    headerRow->addWidget(close);
    connect(close, &QPushButton::clicked, this, [this] { dismissSheet(); });
    rows->addWidget(header);

    QBoxLayout *previewRows = rows;
    if (paragraph) {
        // Keep the preview and controls together if the sheet pages its notes.
        auto *paragraphPage = new QWidget(card);
        previewRows = new QBoxLayout(QBoxLayout::TopToBottom, paragraphPage);
        previewRows->setContentsMargins(0, 0, 0, 0);
        previewRows->setSpacing(0);
        rows->addWidget(paragraphPage);
    }
    auto *preview = new StylingPreview(card);
    const qreal ratio = qMax<qreal>(1, devicePixelRatio());
    const int edgeHeight = vertical ? stylingEdgeHeight() : 0;
    preview->setEdgeHeight(edgeHeight);
    const int sampleHeight = paragraph
            ? qMin(int(ui::px(580) + 2 * ui::px(24)), parentWidget()->height() * 2 / 5)
            : spacing ? ui::px(300) + 2 * ui::px(24)
                      : qRound(stylingPageSize(styleSamplePageSize(), vertical).height() / ratio)
                    + (edgeHeight ? edgeHeight + ui::px(16) : 0);
    preview->setFixedHeight(sampleHeight + 2 * ui::px(stylingPreviewPadding));
    preview->setProperty("preferred_height", preview->height());
    previewRows->addWidget(preview);
    stylingPreview = preview;
    stylingFeature = feature;
    stylingChoice = paragraph || wordSpacing ? 0 : current;
    stylingSampleReady = [timing, preview = QPointer<QWidget>(preview)]() mutable {
        timing.stage("sample");
        timing.finish(preview);
    };
    // Wrapped labels measure their height without contents margins, so their
    // inset comes from a container's layout.
    const auto padded = [card, rows](const QMargins &margins) {
        auto *area = new QWidget(card);
        auto *areaRows = new QVBoxLayout(area);
        areaRows->setContentsMargins(margins);
        areaRows->setSpacing(ui::px(12));
        rows->addWidget(area);
        return std::make_pair(area, areaRows);
    };
    if (!wordSpacing) {
        const auto [same, sameRows] = padded({ chrome::inset, ui::px(12), chrome::inset, 0 });
        same->setObjectName("settingsStylingSameNote");
        auto *sameText =
                new ui::InterfaceLabel(strings::get("settings.styling_preview_same"), same);
        sameText->setAlignment(Qt::AlignCenter);
        sameText->setWordWrap(true);
        ui::setTreeLook(sameText, ui::looks::font(chrome::descriptionText).inked(ui::Tone::Note));
        sameRows->addWidget(sameText);
        same->hide();
    }

    auto *choices = new QWidget(card);
    QVector<QPushButton *> buttons;
    if (wordSpacing) {
        auto *choiceRows = new QVBoxLayout(choices);
        choiceRows->setContentsMargins(chrome::inset, ui::px(24), chrome::inset, 0);
        QVector<int> markers;
        QStringList labels;
        for (int percent = appearance::minimumWordSpacing;
             percent <= appearance::maximumWordSpacing; percent += 10) {
            markers.append(percent);
            labels.append(strings::percentage(percent));
        }
        auto *slider = ui::sliderRow(
                choices, choiceRows, "settingsWordSpacingSlider", "settingsWordSpacingValue",
                strings::get("settings.space_width"), "settingsWordSpacingLess",
                "settingsWordSpacingMore", appearance::minimumWordSpacing,
                appearance::maximumWordSpacing, 1, chosen, {}, "%", labels);
        slider->setMarkers(markers);
        slider->setValue(current);
        slider->valueLabel()->setText(strings::localizedPercent(current));
        slider->installEventFilter(this);
    } else {
        auto *choiceRow = new QHBoxLayout(choices);
        choiceRow->setContentsMargins(chrome::inset, ui::px(24), chrome::inset, 0);
        choiceRow->setSpacing(0);
        auto *group = new QButtonGroup(choices);
        for (const auto &value : values)
            buttons.append(segmentButton(choices, choiceRow, group, prefix + "_" + value,
                                         text("_" + value)));
    }
    rows->addWidget(choices);
    const auto [texts, textRows] =
            padded({ chrome::inset, ui::px(paragraph ? 8 : 16), chrome::inset, ui::px(24) });
    auto *description = new ui::InterfaceLabel(texts);
    description->setObjectName("settingsAdvancedTextDescription");
    description->setWordWrap(true);
    ui::setTreeLook(description, ui::looks::font(chrome::descriptionText));
    textRows->addWidget(description);
    // Tracking depends on the alignment chosen in Text, so its note explains
    // whether the current text uses it.
    QString note;
    if (tracking) {
        const auto suffix = alignment == "left" ? "left"
                : alignment == "justify"        ? "justified"
                : alignment == "publisher"      ? "publisher"
                                                : "other";
        note = strings::get((QString("settings.justification_tracking_current_") + suffix)
                                    .toUtf8()
                                    .constData());
    } else {
        note = text("_description");
        if (paragraph)
            note = note.arg(strings::percentArgument(100));
    }
    auto *hint = new ui::InterfaceLabel(note, texts);
    hint->setObjectName(tracking ? "settingsTrackingAlignmentNotice" : "settingsAdvancedTextHint");
    hint->setWordWrap(true);
    ui::setTreeLook(hint, ui::looks::font(chrome::descriptionText).inked(ui::Tone::Note));
    textRows->addWidget(hint);

    const auto choiceDescription = [text, values, feature](int index) {
        const auto choice = '_' + values[index];
        auto detail = text(choice + "_description");
        if (feature == AdvancedText::VerticalSpacing && values[index] == "center")
            detail = detail.arg(strings::percentArgument(90));
        return text(choice) + ". " + detail;
    };
    const auto describe = [description, buttons, choiceDescription](int index) {
        for (int other = 0; other < buttons.size(); ++other)
            buttons[other]->setChecked(other == index);
        description->setText(choiceDescription(index));
    };
    if (wordSpacing) {
        description->hide();
    } else if (paragraph) {
        const auto section = padded({ chrome::inset, ui::px(12), chrome::inset, 0 });
        auto *area = section.first;
        auto *controls = section.second;
        area->setObjectName("settingsParagraphControls");
        rows->removeWidget(area);
        previewRows->addWidget(area);
        choices->hide();
        auto *slider = ui::sliderRow(
                area, controls, "settingsParagraphSpacingSlider", "settingsParagraphSpacingValue",
                strings::get("settings.paragraph_gap"), "settingsParagraphSpacingLess",
                "settingsParagraphSpacingMore", -1, 200, 1, {}, {}, {},
                { strings::get("reader.publisher_spacing"), "0", strings::percentage(50),
                  strings::percentage(100), strings::percentage(150), strings::percentage(200) });
        slider->setMarkers({ -1, 0, 50, 100, 150, 200 }, ui::SettingSlider::MarkerMode::Stops);
        slider->setAdditionalStops({ 25, 75, 125, 175 });
        description->setText(note);
        hint->hide();
        area->findChild<QLabel *>("settingsParagraphSpacingSliderCurrentPrefix")->hide();
        const auto showValue = [slider, area](int value) {
            area->findChild<QLabel *>("settingsParagraphSpacingValue")
                    ->setText(strings::get("controls.currently") + ' '
                              + StylingPage::paragraphSpacingLabel(value));
            slider->setAccessibleDescription(StylingPage::paragraphSpacingLabel(value));
        };
        connect(slider, &QSlider::valueChanged, slider, showValue);
        slider->setValue(current);
        showValue(current);
        auto *indentSlider = ui::sliderRow(
                area, controls, "settingsParagraphIndentSlider", "settingsParagraphIndentValue",
                strings::get("settings.paragraph_indent"), "settingsParagraphIndentLess",
                "settingsParagraphIndentMore", -1, 300, 1, {}, {}, {},
                { strings::get("reader.publisher_spacing"), "0", strings::percentage(100),
                  strings::percentage(200), strings::percentage(300) });
        indentSlider->setMarkers({ -1, 0, 100, 200, 300 }, ui::SettingSlider::MarkerMode::Stops);
        indentSlider->setAdditionalStops({ 25, 50, 75, 125, 150, 175 });
        area->findChild<QLabel *>("settingsParagraphIndentSliderCurrentPrefix")->hide();
        const auto showIndent = [indentSlider, area](int value) {
            area->findChild<QLabel *>("settingsParagraphIndentValue")
                    ->setText(strings::get("controls.currently") + ' '
                              + StylingPage::paragraphSpacingLabel(value));
            indentSlider->setAccessibleDescription(StylingPage::paragraphSpacingLabel(value));
        };
        connect(indentSlider, &QSlider::valueChanged, indentSlider, showIndent);
        indentSlider->setValue(secondary);
        showIndent(secondary);

        auto *skip =
                settingsOption(area, "settingsParagraphIndentSkipOpening",
                               strings::get("settings.paragraph_indent_skip_opening"),
                               strings::get("settings.paragraph_indent_skip_opening_description"));
        auto presentation = skip->presentation();
        presentation.horizontalInset = 0;
        presentation.dividers = {};
        presentation.minimumRowHeight = metrics::list::oneLine;
        presentation.descriptionPadding = ui::px(4);
        presentation.wrapLabel = true;
        skip->setPresentation(presentation);
        skip->setChecked(skipOpening);
        controls->addWidget(skip);

        slider->committed = [indentSlider, skip, paragraphChosen](int value) {
            paragraphChosen(value, indentSlider->value(), skip->isChecked());
        };
        indentSlider->committed = [slider, skip, paragraphChosen](int value) {
            paragraphChosen(slider->value(), value, skip->isChecked());
        };
        connect(skip, &QCheckBox::clicked, area, [slider, indentSlider, paragraphChosen](bool on) {
            paragraphChosen(slider->value(), indentSlider->value(), on);
        });
    } else {
        describe(current);
    }
    if (vertical && pairChosen) {
        auto selection = std::make_shared<std::pair<int, int>>(current, secondary);
        auto *area = new QWidget(card);
        area->setObjectName("settingsVerticalSpacingScopeControls");
        auto *rows = new QVBoxLayout(area);
        rows->setContentsMargins(chrome::inset, 0, chrome::inset, ui::px(24));
        rows->setSpacing(ui::px(16));
        auto *label = new ui::InterfaceLabel(strings::get("settings.vertical_spacing_scope"), area);
        ui::setTreeLook(label, ui::looks::font(chrome::labelText));
        rows->addWidget(label);
        auto *segments = new QHBoxLayout;
        segments->setSpacing(0);
        rows->addLayout(segments);
        auto *group = new QButtonGroup(area);
        const QStringList values{ "all", "protection" };
        const int segmentWidth = (stylingSheetWidth(parentWidget())
                                  - 2 * int(metrics::control::border) - 2 * int(chrome::inset))
                / 2;
        for (int index = 0; index < values.size(); ++index) {
            const QString key = "settings.vertical_spacing_scope_" + values[index];
            auto *button = segmentButton(area, segments, group,
                                         "settingsVerticalSpacingScope_" + values[index],
                                         strings::get(key.toUtf8().constData()));
            button->setAccessibleName(button->text());
            button->setAccessibleDescription(
                    strings::get((key + "_description").toUtf8().constData()));
            button->ensurePolished();
            if (ui::interfaceTextWidth(button->text(), button->font()) + ui::px(36) > segmentWidth)
                button->setText(strings::get((key + "_short").toUtf8().constData()));
            button->setChecked(index == secondary);
            connect(button, &QPushButton::clicked, this, [selection, pairChosen, index] {
                selection->second = index;
                pairChosen(selection->first, index);
            });
        }
        area->setEnabled(current != 0);
        card->rows()->addWidget(area);
        hint->hide();
        chosen = [area, selection, pairChosen](int value) {
            selection->first = value;
            area->setEnabled(value != 0);
            pairChosen(value, selection->second);
        };
    }
    for (int index = 0; index < buttons.size(); ++index)
        connect(buttons[index], &QPushButton::clicked, this, [this, index, describe, chosen] {
            stylingChoice = index;
            describe(index);
            showStylingPreview();
            chosen(index);
        });
    const int cardWidth = stylingSheetWidth(parentWidget());
    // Reserve the height of the longest description, so choosing an option
    // does not move the controls below it.
    const auto reserve = [cardWidth](QLabel *label, const QStringList &texts) {
        label->ensurePolished();
        const int width =
                qMax(1, cardWidth - 2 * int(metrics::control::border) - 2 * int(chrome::inset));
        int tallest = 0;
        for (const auto &text : texts)
            tallest = qMax(tallest, ui::wrappedInterfaceTextHeight(text, label->font(), width));
        label->setMinimumHeight(tallest);
    };
    QStringList descriptions;
    for (int i = 0; i < values.size(); ++i)
        descriptions.append(choiceDescription(i));
    if (paragraph)
        descriptions = { note };
    reserve(description, descriptions);
    // Long labels do not fit their segments on a narrow card. Choices with a
    // short label use it there; the description below names the full choice.
    const int segmentWidth =
            (cardWidth - 2 * int(metrics::control::border) - 2 * int(chrome::inset))
            / qMax(1, int(buttons.size()));
    bool labelsFit = true;
    for (auto *button : buttons)
        labelsFit &=
                ui::interfaceTextWidth(button->text(), button->font()) + ui::px(36) <= segmentWidth;
    for (int index = 0; !labelsFit && index < buttons.size(); ++index) {
        const auto shortKey = key + "_" + values[index] + "_short";
        const auto label = strings::get(shortKey.toUtf8().constData());
        if (label != shortKey) {
            buttons[index]->setAccessibleName(buttons[index]->text());
            buttons[index]->setText(label);
        }
    }
    card->fitToWidth(cardWidth);
    fitStylingCard();
    presentSheet();
    showStylingPreview();
    if (!stylingSamples.value(int(feature)).valid() && stylingRequested)
        stylingRequested(feature);
}

void SettingsPanel::fitStylingCard()
{
    if (!sheet || !stylingPreview)
        return;
    auto *card = sheet->card();
    auto *preview = stylingPreview.data();
    auto *paragraphLayout = stylingFeature == AdvancedText::ParagraphSpacing
            ? static_cast<QBoxLayout *>(preview->parentWidget()->layout())
            : nullptr;
    if (paragraphLayout) {
        paragraphLayout->setDirection(QBoxLayout::TopToBottom);
        paragraphLayout->setStretch(0, 0);
        paragraphLayout->setStretch(1, 0);
    }
    preview->setFixedHeight(preview->property("preferred_height").toInt());
    card->fitToWidth(card->width());
    const int available = parentWidget()->height() - 2 * metrics::notice::sideClearance;
    const int reducedHeight = preview->height() - qMax(0, card->height() - available);
    if (paragraphLayout && reducedHeight < ui::px(250) && card->width() >= ui::px(1180)
        && parentWidget()->width() > parentWidget()->height()) {
        // Use the width of a short landscape screen for a readable preview.
        paragraphLayout->setDirection(QBoxLayout::LeftToRight);
        paragraphLayout->setStretch(0, 1);
        paragraphLayout->setStretch(1, 3);
        preview->setMaximumHeight(QWIDGETSIZE_MAX);
        preview->setMinimumHeight(ui::px(120));
        card->fitToWidth(card->width());
    } else if (card->height() > available) {
        // Keep the text and controls at their normal size. The visual sample
        // uses the space left above them on a phone or a landscape screen.
        preview->setFixedHeight(qMax(ui::px(120), reducedHeight));
        card->fitToWidth(card->width());
    }
    sheet->centerCard();
}

void SettingsPanel::showStylingPreview()
{
    auto *preview = static_cast<StylingPreview *>(stylingPreview.data());
    if (!preview)
        return;
    const auto sample = stylingSamples.value(int(stylingFeature));
    preview->show(sample, stylingChoice);
    preview->setProperty("sample_ready", sample.valid());
    if (sample.valid() && stylingSampleReady) {
        auto ready = stylingSampleReady;
        stylingSampleReady = {};
        ready();
    }
    if (auto *same = sheet ? sheet->findChild<QWidget *>("settingsStylingSameNote") : nullptr) {
        const bool shown = sample.valid() && !sample.differs;
        if (same->isVisible() != shown) {
            same->setVisible(shown);
            fitStylingCard();
        }
    }
}

void SettingsPanel::setStylingSample(AdvancedText feature, const StyleSample &sample)
{
    stylingSamples[int(feature)] = sample;
    if (stylingPreview && stylingFeature == feature)
        showStylingPreview();
}

void SettingsPanel::invalidateStylingSamples(int unchanged)
{
    const auto kept = stylingSamples.value(unchanged);
    stylingSamples.clear();
    if (kept.valid())
        stylingSamples.insert(unchanged, kept);
    if (stylingPreview && int(stylingFeature) != unchanged) {
        showStylingPreview();
        if (stylingRequested)
            stylingRequested(stylingFeature);
    }
}

void SettingsPanel::dismissSheet()
{
    if (!sheet)
        return;
    // The closed Styling sheet is deleted later. Until then, only the next sheet's
    // preview may answer to the shared name.
    if (stylingPreview)
        stylingPreview->setObjectName({});
    stylingPreview.clear();
    stylingSampleReady = {};
    const auto closing = sheet;
    sheet.clear();
    const bool retained = activeChoices || closing == fontSheet;
    if (activeChoices) {
        activeChoices->chosen = {};
        activeChoices = nullptr;
    } else if (closing == fontSheet) {
        releaseFontChoice();
    }
    closing->hide();
    if (!retained && closing)
        closing->deleteLater();
}

void SettingsPanel::presentSheet()
{
    sheet->show();
    sheet->raise();
    sheet->setFocus();
    if (sheetShown)
        sheetShown(sheet);
}

void SettingsPanel::dialogCreated(ui::ChoiceModal *dialog)
{
    dialog->setDimmed(true);
    dialog->hide();
    if (widgetCreated)
        widgetCreated(dialog);
}

ui::ChoiceModal *
SettingsPanel::confirmation(QPointer<ui::ChoiceModal> &dialog, const char *name,
                            const ui::ModalContent &content, const ui::ModalAction &cancel,
                            const ui::ModalAction &confirm, std::function<void()> dismiss,
                            std::function<void()> confirmed, const char *descriptionName)
{
    if (dialog)
        return dialog;
    dialog = new ui::ChoiceModal(parentWidget(), content, cancel, confirm);
    dialog->setObjectName(name);
    if (descriptionName)
        dialog->descriptionLabel()->setObjectName(descriptionName);
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, dismiss);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, std::move(confirmed));
    dialog->dismissed = std::move(dismiss);
    dialogCreated(dialog);
    return dialog;
}

ui::ChoiceModal *SettingsPanel::restoreConfirmation(DefaultsPage::Restore which)
{
    const auto cancel = [this] { dismissRestore(); };
    const auto confirm = [this, which] {
        dismissRestore();
        if (defaultsPage.confirmRestore(which))
            settingsPages->setCurrentIndex(int(SettingsPage::Defaults));
    };
    switch (which) {
    case DefaultsPage::Restore::Appearance:
        return confirmation(
                restoreDialog, "settingsRestoreConfirmation",
                { strings::get(
                          "reader.your_reading_position_stays_the_same_the_defaults_apply_when_you_c"),
                  strings::get("reader.restore_appearance_defaults_prompt"),
                  {},
                  "settingsRestoreTitle" },
                { strings::get("common.cancel"), "settingsKeepDefaults" },
                { strings::get("reader.restore_defaults"), "settingsConfirmDefaults" }, cancel,
                confirm, "settingsRestoreDescription");
    case DefaultsPage::Restore::Book:
        return confirmation(
                restoreBookDialog, "settingsRestoreBookConfirmation",
                { strings::get("reader.restore_book_defaults_detail"),
                  strings::get("reader.restore_book_defaults_prompt"),
                  {} },
                { strings::get("common.cancel"), "settingsKeepBookDefaults" },
                { strings::get("reader.restore_defaults"), "settingsConfirmBookDefaults" }, cancel,
                confirm);
    case DefaultsPage::Restore::Presets:
        return confirmation(
                restorePresetsDialog, "settingsRestorePresetsConfirmation",
                { strings::get("text_presets.restore_detail"),
                  strings::get("text_presets.restore_prompt"),
                  {} },
                { strings::get("common.cancel"), "settingsKeepPresets" },
                { strings::get("text_presets.restore_confirm"), "settingsConfirmPresets" }, cancel,
                confirm);
    }
    Q_UNREACHABLE();
}

ui::ChoiceModal *SettingsPanel::automaticOpeningConfirmation()
{
    // Turning automatic opening off sends every later book to Kobo's
    // reader, so ask first.
    return confirmation(
            automaticOpeningDialog, "settingsAutomaticBookOpeningConfirmation",
            { strings::get(inputs.brand == ReaderBrand::PocketBook
                                   ? "pocketbook.default_reader_off_description"
                                   : "settings.automatic_book_opening_off_description"),
              strings::get(inputs.brand == ReaderBrand::PocketBook
                                   ? "pocketbook.default_reader_off_title"
                                   : "settings.automatic_book_opening_off_title"),
              {} },
            { strings::get("common.cancel"), "settingsKeepAutomaticBookOpening" },
            { strings::get(inputs.brand == ReaderBrand::PocketBook
                                   ? "pocketbook.default_reader_off"
                                   : "settings.automatic_book_opening_off"),
              "settingsConfirmAutomaticBookOpeningOff" },
            [this] { dismissAutomaticOpeningConfirmation(); },
            [this] {
                dismissAutomaticOpeningConfirmation();
                if (automaticOpeningChosen)
                    automaticOpeningChosen(false);
            });
}

ui::ChoiceModal *SettingsPanel::standaloneModeConfirmation(bool on)
{
    return confirmation(
            on ? standaloneOnDialog : standaloneOffDialog,
            on ? "settingsStandaloneModeOnConfirmation" : "settingsStandaloneModeOffConfirmation",
            { strings::get(on ? "settings.standalone_mode_on_description"
                              : "settings.standalone_mode_off_description"),
              strings::get(on ? "settings.standalone_mode_on_title"
                              : "settings.standalone_mode_off_title"),
              {} },
            { strings::get("common.cancel"), "settingsKeepStandaloneMode" },
            { strings::get("settings.restart_now"), "settingsConfirmStandaloneMode" },
            [this] { dismissStandaloneModeConfirmation(); },
            [this, on] {
                dismissStandaloneModeConfirmation();
                if (standaloneModeChosen)
                    standaloneModeChosen(on);
            });
}

ui::ChoiceModal *SettingsPanel::standbyConfirmation()
{
    return confirmation(
            standbyDialog, "settingsStandbyConfirmation",
            { strings::get("settings.disable_reader_standby_warning"),
              strings::get("settings.disable_reader_standby_title"),
              {} },
            { strings::get("common.cancel"), "settingsKeepReaderStandby" },
            { strings::get("settings.disable_reader_standby"), "settingsConfirmDisableStandby" },
            [this] { dismissStandbyConfirmation(); },
            [this] {
                systemPage.confirmDisableStandby();
                dismissStandbyConfirmation();
            });
}

void SettingsPanel::dismissRestore()
{
    if (restoreDialog && !restoreDialog->isHidden()) {
        restoreDialog->hide();
        defaultsPage.focusRestore(DefaultsPage::Restore::Appearance);
    }
    if (restorePresetsDialog && !restorePresetsDialog->isHidden()) {
        restorePresetsDialog->hide();
        defaultsPage.focusRestore(DefaultsPage::Restore::Presets);
    }
    if (restoreBookDialog && !restoreBookDialog->isHidden()) {
        restoreBookDialog->hide();
        defaultsPage.focusRestore(DefaultsPage::Restore::Book);
    }
}

void SettingsPanel::dismissAutomaticOpeningConfirmation()
{
    if (!automaticOpeningDialog || automaticOpeningDialog->isHidden())
        return;
    automaticOpeningDialog->hide();
    systemPage.focusAutomaticOpening();
}

void SettingsPanel::dismissStandaloneModeConfirmation()
{
    bool dismissed = false;
    for (auto *dialog : { standaloneOnDialog.data(), standaloneOffDialog.data() })
        if (dialog && !dialog->isHidden()) {
            dialog->hide();
            dismissed = true;
        }
    if (dismissed)
        systemPage.focusStandaloneMode();
}

void SettingsPanel::dismissStandbyConfirmation()
{
    if (!standbyDialog || standbyDialog->isHidden())
        return;
    standbyDialog->hide();
    systemPage.focusStandby();
}

void SettingsPanel::hideEvent(QHideEvent *event)
{
    kosyncSchedule.dismiss();
    // The next opening starts on the section list.
    sectionOpen = false;
    dismissRestore();
    dismissStandbyConfirmation();
    dismissAutomaticOpeningConfirmation();
    dismissSheet();
    if (stylingHidden)
        stylingHidden();
    if (hidden)
        hidden();
    stylingSamples.clear();
    ui::Panel::hideEvent(event);
}

void SettingsPanel::resizeEvent(QResizeEvent *event)
{
    // The font picker fits itself to the reader. A pending resize of this panel
    // can arrive during painting even when the header and footer editor opened it.
    if (sheet != fontSheet)
        dismissSheet();
    ui::Panel::resizeEvent(event);
}

void SettingsPanel::showDictionaries(bool visible)
{
    auto *button = settingsTabButtons[int(SettingsPage::Dictionaries)];
    button->setVisible(visible);
    button->setEnabled(visible);
    if (!visible && settingsPages->currentIndex() == int(SettingsPage::Dictionaries))
        settingsPages->setCurrentIndex(int(SettingsPage::Display));
    fitRail();
}

void SettingsPanel::showDebug(bool visible)
{
    auto *button = settingsTabButtons[int(SettingsPage::Debug)];
    if (button->isVisibleTo(this) == visible && button->isEnabled() == visible)
        return;
    button->setVisible(visible);
    button->setEnabled(visible);
    if (!visible && settingsPages->currentIndex() == int(SettingsPage::Debug))
        settingsPages->setCurrentIndex(int(SettingsPage::System));
    fitRail();
    // The checkbox changes the tabs while Settings is open: fit the rail to
    // the panel again, as Hidden features does.
    if (isVisible() && refitRequested)
        refitRequested();
}

void SettingsPanel::updateFeatureOptions()
{
    QStringList hidden;
    for (const auto &entry : featureOptions)
        if (!features::enabled(featurePreferences, entry.feature))
            hidden.append(strings::get(entry.label));
    const bool navigate = features::enabled(featurePreferences, features::Navigate);
    systemPage.showFeatures(hidden, features::enabled(featurePreferences, features::Words));
    controlsPage.showFeatures(navigate,
                              features::enabled(featurePreferences, features::Annotations));
    auto *syncTab = settingsTabButtons[int(SettingsPage::Kosync)];
    syncTab->setVisible(features::enabled(featurePreferences, features::Kosync));
    if (syncTab->isHidden() && settingsPages->currentIndex() == int(SettingsPage::Kosync))
        settingsPages->setCurrentIndex(int(SettingsPage::System));
}

void SettingsPanel::showDisabledFeatures()
{
    if (sheet)
        return;
    sheet = new ui::ModalOverlay(parentWidget());
    sheet->setObjectName("settingsDisabledFeaturesPopup");
    sheet->setDimmed(true);
    sheet->setGeometry(parentWidget()->rect());
    sheet->dismissed = [this] { dismissSheet(); };
    auto *card = sheet->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::notice::cardMargins.top(),
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);
    card->heading(strings::get("settings.disable_features"),
                  strings::get("settings.disable_features_description"));
    auto draft = std::make_shared<QJsonObject>(featurePreferences);
    QVector<ui::DescribedOption *> options;
    ui::DescribedOption *stats = nullptr, *activity = nullptr;
    for (const auto &entry : featureOptions) {
        const auto *key = features::keys[entry.feature];
        auto description = strings::get((QByteArray(entry.label) + "_description").constData());
        if (entry.feature == features::Kosync) {
            const auto brand = readerBrandName(inputs.brand);
            if (!brand.isEmpty())
                description += " " + strings::get("features.kosync_native_sync").arg(brand);
        }
        auto *option = checklistOption(card, QString("settingsDisableFeature_%1").arg(key),
                                       strings::get(entry.label), description, options.isEmpty());
        auto presentation = option->presentation();
        presentation.leadingIndicator = false;
        option->setPresentation(presentation);
        using Branch = ui::DescribedOption::IconBranch;
        auto branch = Branch::None;
        if (entry.feature == features::Stats) {
            stats = option;
            stats->setProperty("keepWithNext", true);
            branch = Branch::Parent;
        } else if (entry.feature == features::Activity) {
            activity = option;
            branch = Branch::Child;
        }
        option->setLeadingIcon(entry.icon, branch);
        option->setChecked(draft->value(key).toBool(false));
        rows->addWidget(option);
        options.append(option);
        connect(option, &QCheckBox::clicked, card,
                [draft, key](bool hidden) { (*draft)[key] = hidden; });
    }
    const auto updateActivity = [activity, draft] {
        activity->setEnabled(features::enabled(*draft, features::Stats));
        activity->setChecked(!features::enabled(*draft, features::Activity));
    };
    connect(stats, &QCheckBox::clicked, card, updateActivity);
    updateActivity();
    auto *cancel = ui::makeModalButton(
            card, { strings::get("common.cancel"), "settingsDisabledFeaturesCancel" }, false);
    auto *done = ui::makeModalButton(
            card, { strings::get("common.done"), "settingsDisabledFeaturesDone" }, true);
    card->adaptiveActions({ cancel, done });
    connect(cancel, &QPushButton::clicked, this, [this] { dismissSheet(); });
    connect(done, &QPushButton::clicked, this, [this, draft] {
        featurePreferences = *draft;
        dismissSheet();
        updateFeatureOptions();
        if (refitRequested)
            refitRequested();
    });
    const int width =
            qMin<int>(ui::px(1064), parentWidget()->width() - 2 * metrics::notice::sideClearance);
    for (auto *option : options)
        option->setFixedHeight(option->heightForWidth(width - 2 * metrics::control::border));
    card->fitToWidth(width);
    sheet->centerCard();
    presentSheet();
}

void SettingsPanel::fitRail(int availableHeight)
{
    // As wide as the widest visible label, or the icon above it, with the
    // rail's margin on each side. Without Dictionaries the rail narrows.
    int visible = 0;
    for (auto *button : settingsTabButtons)
        if (!button->isHidden())
            ++visible;
    // The rail uses the full panel height, independently of the list pager.
    const int rowHeight = availableHeight > 0
            ? qMin<int>(chrome::railRowHeight, qMax(1, availableHeight) / qMax(1, visible))
            : int(chrome::railRowHeight);
    int widest = chrome::tabIcon;
    for (auto *button : settingsTabButtons)
        if (!button->isHidden()) {
            if (button->height() != rowHeight) {
                // The look's heights must agree with the fitted height.
                auto look = ui::ownLook(button);
                look.fixedHeight(rowHeight);
                ui::setLook(button, look);
                button->setFixedHeight(rowHeight);
                button->setIconSize(QSize(
                        chrome::tabIcon,
                        qMax(1,
                             qMin<int>(chrome::tabIcon,
                                       rowHeight - chrome::tabText - chrome::tabGap - ui::px(8)))));
            }
            button->ensurePolished();
            widest = qMax(widest,
                          ui::interfaceTextWidth(button->text(), button->font())
                                  + (shortRail ? int(chrome::tabIcon) + int(chrome::inset) : 0));
        }
    tabRail->setFixedWidth(widest + 2 * chrome::railInset);
}

} // namespace kobalt::reader
