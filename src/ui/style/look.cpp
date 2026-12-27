#include "look.h"
#include "fonts.h"
#include "metrics.h"
#include "theme.h"
#include "widget_theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QCommonStyle>
#include <QCoreApplication>
#include <QDialog>
#include <QChildEvent>
#include <QEvent>
#include <QFrame>
#include <QAbstractScrollArea>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <utility>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QVarLengthArray>
#include <QTextEdit>
#include <QStyleOptionButton>
#include <QVariant>

namespace kobalt::ui {
namespace {

constexpr auto lookProperty = "kobalt_look";
constexpr auto childLooksProperty = "kobalt_child_looks";
constexpr auto insetProperty = "kobalt_box_inset";

void mergeTones(StateTones &into, const StateTones &over)
{
    if (over.fill != Tone::Inherit)
        into.fill = over.fill;
    if (over.ink != Tone::Inherit)
        into.ink = over.ink;
    if (over.border != Tone::Inherit)
        into.border = over.border;
}

bool unset(const QMargins &margins)
{
    return margins.left() < 0;
}

// The reader's defaults: the root style sheet that every Kobalt window had.
ChildLooks rootLooks()
{
    ChildLooks looks;
    looks.all.typeface(Face::Interface).strong(false).filled(Tone::Paper).inked(Tone::Ink);
    looks.labels.size(metrics::text::body);
    looks.buttons.size(metrics::text::body)
            .unedged()
            .padded(metrics::control::padding)
            .heights(metrics::control::minimumHeight);
    looks.buttons.pressed.fill = Tone::Pressed;
    return looks;
}

const QWidget *styleRootOf(const QWidget *widget)
{
    for (; widget; widget = widget->parentWidget())
        if (widget->property(styleRootProperty).toBool())
            return widget;
    return nullptr;
}

// Widgets that painted the root's paper behind them: the classes whose
// styled background Qt's style sheets draw.
bool paintsBackground(const QWidget *widget)
{
    return widget->metaObject() == &QWidget::staticMetaObject
            || qobject_cast<const QFrame *>(widget) || qobject_cast<const QDialog *>(widget);
}

QString faceFamily(const Look &look)
{
    switch (look.face) {
    case Face::Interface:
        return interfaceFont().family();
    case Face::Chrome:
        return chromeFont().family();
    case Face::Brand:
        return brandFont(qMax(1, look.pixels)).family();
    case Face::HeaderFooter:
        return headerFooterFont().family();
    case Face::Named:
        return look.family;
    case Face::Inherit:
        break;
    }
    return {};
}

void setTextColor(QPalette &palette, QPalette::ColorGroup group, const QColor &color)
{
    for (const auto role : { QPalette::WindowText, QPalette::Text, QPalette::ButtonText })
        palette.setColor(group, role, color);
}

// Paints the fill and border of a widget's box under its own painting, as
// a style sheet's background did. Only widgets with a border, and text
// fields, carry it.
class BoxPainter final : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() != QEvent::Paint)
            return false;
        auto *widget = static_cast<QWidget *>(object);
        const auto look = resolvedLook(widget);
        QPainter painter(widget);
        paintBox(painter, widget, widget->rect(),
                 qobject_cast<QLineEdit *>(widget) ? look.fill : Tone::Transparent,
                 look.borders.left() < 0 ? QMargins() : look.borders,
                 look.border == Tone::Inherit ? Tone::Ink : look.border, look.radius,
                 look.dashed > 0, look.sides);
        return false;
    }
};

QObject *boxPainter()
{
    static QPointer<BoxPainter> painter;
    if (!painter)
        painter = new BoxPainter(QCoreApplication::instance());
    return painter;
}

} // namespace

// Nickel runs every widget through its application style sheet, on firmware
// 4 and 6. Its rules give widgets a white background and fonts of its own,
// and only a sheet beats a sheet. So under such a host each Kobalt root
// carries one reset sheet: paper behind every widget, and the other fills,
// faces and inks by properties that the looks set. Other hosts have no
// application sheet, and Kobalt sets no sheet there.
bool hostSheet()
{
    return !qApp->styleSheet().isEmpty() || QApplication::style()->inherits("QStyleSheetStyle");
}

namespace {
constexpr auto fillProperty = "kobalt_fill";

QString fillName(Tone fill)
{
    switch (fill) {
    case Tone::Transparent:
        return QStringLiteral("transparent");
    case Tone::Ink:
        return QStringLiteral("ink");
    case Tone::Pressed:
        return QStringLiteral("pressed");
    case Tone::Divider:
        return QStringLiteral("divider");
    case Tone::Disabled:
        return QStringLiteral("disabled");
    default:
        return {};
    }
}

// Nickel's application sheet also names a font family for check boxes and
// radio buttons, and a sheet's font family wins over setFont(). So
// the reset sheet names the look's family for those classes, by a property
// that the looks set. Named faces have no rule; no check box uses one.
constexpr auto faceProperty = "kobalt_face";

bool hostFontClass(const QWidget *widget)
{
    return qobject_cast<const QCheckBox *>(widget) || qobject_cast<const QRadioButton *>(widget);
}

QString faceName(Face face)
{
    switch (face) {
    case Face::Interface:
        return QStringLiteral("interface");
    case Face::Chrome:
        return QStringLiteral("chrome");
    case Face::Brand:
        return QStringLiteral("brand");
    case Face::HeaderFooter:
        return QStringLiteral("header");
    default:
        return {};
    }
}

// Qt paints the text of text fields and text editors in the color of a
// matching sheet rule, whatever the widget's palette holds, so a host rule's
// color would win over the look's ink. The reset sheet names the look's ink
// for them, by a property that the looks set, with one rule for each ink that
// such a widget uses. Labels paint their own text; see paintLabelText().
constexpr auto inkProperty = "kobalt_ink";
constexpr auto disabledInkProperty = "kobalt_disabled_ink";
constexpr Tone sheetInks[] = { Tone::Ink,     Tone::Caption,       Tone::Note,        Tone::Paper,
                               Tone::Pressed, Tone::DisabledLabel, Tone::SwipeCaption };

bool hostInkClass(const QWidget *widget)
{
    return qobject_cast<const QLineEdit *>(widget) || qobject_cast<const QTextEdit *>(widget);
}

QString inkName(Tone ink)
{
    switch (ink) {
    case Tone::Ink:
        return QStringLiteral("ink");
    case Tone::Caption:
        return QStringLiteral("caption");
    case Tone::Note:
        return QStringLiteral("note");
    case Tone::Paper:
        return QStringLiteral("paper");
    case Tone::Pressed:
        return QStringLiteral("pressed");
    case Tone::DisabledLabel:
        return QStringLiteral("disabled");
    case Tone::SwipeCaption:
        return QStringLiteral("swipe");
    default:
        return {};
    }
}

// The name of an ink for the reset sheet, or none. The sheet holds its root's
// colors, so a widget whose theme differs from its root's, such as a preview
// of the other theme, keeps its palette instead.
QString markedInk(const QWidget *widget, Tone ink)
{
    const auto *root = styleRootOf(widget);
    if (ink == Tone::Inherit || !root || toneColor(widget, ink) != toneColor(root, ink))
        return {};
    return inkName(ink);
}

void setResetSheet(QWidget *root)
{
    auto sheet = QStringLiteral("*{background-color:%1;}").arg(toneColor(root, Tone::Paper).name());
    sheet += QStringLiteral("*[kobalt_fill=\"transparent\"]{background-color:transparent;}");
    for (const auto tone : { Tone::Ink, Tone::Pressed, Tone::Divider, Tone::Disabled })
        sheet += QStringLiteral("*[kobalt_fill=\"%1\"]{background-color:%2;}")
                         .arg(fillName(tone), toneColor(root, tone).name());
    for (const auto face : { Face::Interface, Face::Chrome, Face::Brand, Face::HeaderFooter }) {
        Look look;
        look.face = face;
        // A family name is user data, such as a sideloaded font's.
        auto family = faceFamily(look);
        family.replace('\\', QLatin1String("\\\\"));
        family.replace('"', QLatin1String("\\\""));
        sheet += QStringLiteral("QCheckBox[kobalt_face=\"%1\"],QRadioButton[kobalt_face=\"%1\"]"
                                "{font-family:\"%2\";}")
                         .arg(faceName(face), family);
    }
    for (const auto ink : sheetInks)
        sheet += QStringLiteral("*[kobalt_ink=\"%1\"]{color:%2;}")
                         .arg(inkName(ink), toneColor(root, ink).name());
    sheet +=
            QStringLiteral("*[kobalt_disabled_ink=\"%1\"]:disabled{color:%2;}")
                    .arg(inkName(Tone::DisabledLabel), toneColor(root, Tone::DisabledLabel).name());
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Older Qt has no placeholder color in sheets, and paints the palette's.
    sheet += QStringLiteral("QLineEdit{placeholder-text-color:%1;}")
                     .arg(toneColor(root, Tone::Note).name());
#endif
    if (root->styleSheet() != sheet)
        root->setStyleSheet(sheet);
}

// Names a fill or face for the reset sheet's rules. A sheet reads the
// property when it polishes the widget, so a widget already polished needs a
// polish again; returns whether it does.
bool mark(QWidget *widget, const char *property, const QString &name)
{
    if (widget->property(property).toString() == name)
        return false;
    widget->setProperty(property, name.isEmpty() ? QVariant() : QVariant(name));
    return widget->testAttribute(Qt::WA_WState_Polished);
}

// A fill that the reset sheet should not paint as paper, or none.
QString markedFill(Tone fill)
{
    return fillName(fill == Tone::Inherit ? Tone::Transparent : fill);
}

// A host sheet's polish gives a widget the palette roles that no rule names
// from the application palette, not from the theme: the grays that Kobalt
// paints dividers, outlines and disabled text with, and the selection. Put
// back the theme's; see readerPalette().
void keepThemeRoles(QWidget *widget)
{
    const auto &colors = themeColors(widget);
    auto palette = widget->palette();
    palette.setColor(QPalette::Highlight, colors.ink);
    palette.setColor(QPalette::HighlightedText, colors.paper);
    palette.setColor(QPalette::Mid, colors.disabledInk);
    palette.setColor(QPalette::Midlight, colors.pressedPaper);
    palette.setColor(QPalette::Light, dividerColor(widget));
    palette.setColor(QPalette::Dark, colors.outline);
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
    palette.setColor(QPalette::PlaceholderText, colors.secondaryInk);
#endif
    if (palette != widget->palette())
        widget->setPalette(palette);
}

// Names the fill, face and inks of a widget below a root for the reset
// sheet; returns whether the widget needs a polish to read them.
bool markForSheet(QWidget *widget, const Look &look)
{
    bool marked = false;
    if (qobject_cast<QLineEdit *>(widget))
        // The box painter draws its fill.
        marked = mark(widget, fillProperty, markedFill(Tone::Transparent));
    else if (paintsBackground(widget))
        marked = mark(widget, fillProperty, markedFill(look.fill));
    if (hostFontClass(widget))
        marked = mark(widget, faceProperty, faceName(look.face)) || marked;
    if (hostInkClass(widget)) {
        marked = mark(widget, inkProperty, markedInk(widget, look.ink)) || marked;
        const auto disabled = look.disabled.ink == Tone::DisabledLabel
                ? markedInk(widget, Tone::DisabledLabel)
                : QString();
        marked = mark(widget, disabledInkProperty, disabled) || marked;
    }
    return marked;
}

void applyLook(QWidget *widget)
{
    const auto look = resolvedLook(widget);
    // Under a host's sheet, name the fill, face and inks first. A new name needs a
    // polish, and that polish sets the sheet's palette and font again, so the
    // look's own values come after it. A new reset sheet repolishes the root
    // and its widgets itself, and each takes its look again at the style
    // change that follows; see LookFilter.
    if (hostSheet()) {
        if (widget->property(styleRootProperty).toBool())
            setResetSheet(widget);
        else if (markForSheet(widget, look)) {
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
        }
        keepThemeRoles(widget);
    }
    auto *button = qobject_cast<QPushButton *>(widget);
    // Fonts: the look replaces only what it names, as a sheet's rule font did.
    auto font = widget->font();
    const auto family = faceFamily(look);
    if (!family.isEmpty())
        font.setFamily(family);
    if (look.bold >= 0)
        font.setWeight(look.bold ? QFont::Bold : QFont::Normal);
    if (look.italic >= 0)
        font.setItalic(look.italic);
    if (look.pixels > 0)
        font.setPixelSize(look.pixels);
    if (font != widget->font())
        widget->setFont(font);
    // Text colors. A disabled widget's palette holds its look's disabled ink,
    // so controls that paint from the palette show the same solid color as
    // labelInk() gives.
    const bool disabledInk = look.disabled.ink != Tone::Inherit;
    if (look.ink != Tone::Inherit || disabledInk) {
        auto palette = widget->palette();
        if (look.ink != Tone::Inherit) {
            const auto ink = toneColor(widget, look.ink);
            for (const auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
                setTextColor(palette, group, ink);
        }
        if (disabledInk)
            setTextColor(palette, QPalette::Disabled, toneColor(widget, look.disabled.ink));
        if (palette != widget->palette())
            widget->setPalette(palette);
    }
    // A push button with a transparent fill has transparent paper roles, so
    // controls that fill from the palette leave what is behind them, as the
    // sheets' palettes did.
    if (button && look.fill == Tone::Transparent
        && widget->palette().color(QPalette::Window) != QColor(Qt::transparent)) {
        auto palette = widget->palette();
        for (const auto role : { QPalette::Window, QPalette::Button, QPalette::Base })
            palette.setColor(role, Qt::transparent);
        widget->setPalette(palette);
    }
    // Background. Only the classes that the sheets painted behind keep a fill.
    // Qt painted no sheet background for a widget without a system
    // background, so the widgets below it show.
    const bool fills = paintsBackground(widget) && look.fill != Tone::Inherit
            && look.fill != Tone::Transparent && !widget->testAttribute(Qt::WA_NoSystemBackground);
    if (fills) {
        // The sheets painted the named color, whatever the palette held.
        const auto color = toneColor(widget, look.fill);
        if (widget->palette().color(widget->backgroundRole()) != color) {
            auto palette = widget->palette();
            palette.setColor(widget->backgroundRole(), color);
            widget->setPalette(palette);
        }
    }
    if (widget->autoFillBackground() != fills)
        widget->setAutoFillBackground(fills);

    // Qt's style sheets let the parent show through a widget with a box, a
    // border rule or no solid fill, even one that claimed to paint opaquely.
    if ((!fills && look.fill != Tone::Paper) || !unset(look.padding) || !unset(look.borders))
        widget->setAttribute(Qt::WA_OpaquePaintEvent, false);
    // Box sizes count padding and borders, as in the style sheets.
    const auto padding = unset(look.padding) ? QMargins() : look.padding;
    const auto borders = unset(look.borders) ? QMargins() : look.borders;
    const int horizontal = padding.left() + padding.right() + borders.left() + borders.right();
    const int vertical = padding.top() + padding.bottom() + borders.top() + borders.bottom();
    if (look.minHeight >= 0)
        widget->setMinimumHeight(look.minHeight + vertical);
    if (look.maxHeight >= 0)
        widget->setMaximumHeight(look.maxHeight + vertical);
    if (look.minWidth >= 0)
        widget->setMinimumWidth(look.minWidth + horizontal);
    if (look.maxWidth >= 0)
        widget->setMaximumWidth(look.maxWidth + horizontal);
    // The box insets a frame's contents and a field's text on top of the
    // margins that the widget's own code sets, as the sheets' frame widths
    // and contents rectangles did. Remember the inset to change it later.
    // A scroll area places its viewport by its own viewport margins, which
    // only its class can set; see TextBox.
    auto *field = qobject_cast<QLineEdit *>(widget);
    if (field || (qobject_cast<QFrame *>(widget) && !qobject_cast<QAbstractScrollArea *>(widget))) {
        const auto inset = padding + borders;
        const auto previous = widget->property(insetProperty).toList();
        const QMargins before = previous.size() == 4
                ? QMargins(previous[0].toInt(), previous[1].toInt(), previous[2].toInt(),
                           previous[3].toInt())
                : QMargins();
        if (inset != before) {
            if (field)
                field->setTextMargins(field->textMargins() - before + inset);
            else
                widget->setContentsMargins(widget->contentsMargins() - before + inset);
            widget->setProperty(
                    insetProperty,
                    QVariantList{ inset.left(), inset.top(), inset.right(), inset.bottom() });
        }
    }
    if (field) {
        // The box painter draws the field's fill and border; Qt's panel
        // would draw its own frame and a rounded fill.
        field->setFrame(false);
        auto palette = field->palette();
        if (palette.color(QPalette::Base) != Qt::transparent) {
            palette.setColor(QPalette::Base, Qt::transparent);
            field->setPalette(palette);
        }
    }
    // A frame with a border rule drew that border instead of its own frame.
    if (auto *frame = qobject_cast<QFrame *>(widget))
        if (!unset(look.borders) && frame->frameShape() != QFrame::NoFrame)
            frame->setFrameShape(QFrame::NoFrame);
    if (!button && (field || !borders.isNull()))
        widget->installEventFilter(boxPainter());
}

constexpr auto unhintedProperty = "kobalt_unhinted_window";
// A parentless window polished since its last look; see LookFilter.
constexpr auto windowPolishProperty = "kobalt_window_polish";

// Changing the root sheet sends synchronous style changes to its descendants.
// The reader restores their looks after it sets their individual palettes.
const QWidget *pendingThemeRoot = nullptr;

bool willRestyleChild(const QWidget *widget)
{
    if (!pendingThemeRoot || widget == pendingThemeRoot)
        return false;
    for (; widget; widget = widget->parentWidget()) {
        if (widget == pendingThemeRoot)
            return true;
        if (WidgetTheme::usesNativeColors(widget) || widget->property(styleRootProperty).toBool())
            return false;
    }
    return false;
}

// One filter for the whole application. It returns at once for every event
// but a polish, a child's polish, a style change or a font change. A polish applies the look of a widget under
// a Kobalt root, at the moment Qt's style sheets applied theirs. Both keep
// the fonts of a window that keepUnhinted() names unhinted: Qt 5.2 polishes
// a style sheet font with the default hinting, which drops the interface
// fonts' preference.
class LookFilter final : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        const auto type = event->type();
        if (type != QEvent::Polish && type != QEvent::ChildPolished && type != QEvent::StyleChange
            && type != QEvent::FontChange)
            return false;
        // A widget's own polish event comes before its style polishes it, so
        // a host's application sheet would win. Its parent hears after.
        if (type == QEvent::ChildPolished) {
            auto *child = static_cast<QChildEvent *>(event)->child();
            if (child && child->isWidgetType() && looked(static_cast<QWidget *>(child)))
                applyLook(static_cast<QWidget *>(child));
            if (object->isWidgetType() && object->property(windowPolishProperty).toBool()) {
                object->setProperty(windowPolishProperty, QVariant());
                applyLook(static_cast<QWidget *>(object));
            }
            return false;
        }
        if (!object->isWidgetType())
            return false;
        auto *widget = static_cast<QWidget *>(object);
        // Name the fill, face and inks before the style's first polish, so
        // the reset sheet reads them once.
        if (type == QEvent::Polish && hostSheet() && looked(widget)
            && !widget->property(styleRootProperty).toBool())
            markForSheet(widget, resolvedLook(widget));
        // A host's sheet polishes a widget again when a sheet changes, and
        // sends a style change after it; the look goes back on top.
        if (type == QEvent::StyleChange && !willRestyleChild(widget) && looked(widget))
            applyLook(widget);
        // A window without a parent widget has no parent to hear its polish.
        // Its own polish comes before its style's, so its look applies now,
        // for the children that Qt polishes next, and again when the first
        // child reports, which comes after the style's polish.
        if (type == QEvent::Polish && widget->isWindow() && !widget->parentWidget()
            && looked(widget)) {
            widget->setProperty(windowPolishProperty, true);
            applyLook(widget);
        }
        if (widget->font().hintingPreference() != QFont::PreferNoHinting
            && unhintedWindow(widget)) {
            // Setting the font again sends another font change, which now matches.
            auto font = widget->font();
            font.setHintingPreference(QFont::PreferNoHinting);
            widget->setFont(font);
        }
        return false;
    }

private:
    static bool unhintedWindow(const QWidget *widget)
    {
        // Only within the same window, as QWidget::isAncestorOf() counts.
        for (; widget; widget = widget->parentWidget()) {
            if (widget->property(unhintedProperty).toBool())
                return true;
            if (widget->isWindow())
                break;
        }
        return false;
    }
};

void installFilter()
{
    static QPointer<LookFilter> filter;
    if (!filter) {
        filter = new LookFilter(QCoreApplication::instance());
        QCoreApplication::instance()->installEventFilter(filter);
    }
}

// Draws push button labels as the style sheets did: the common style's
// label in the content box, with no pressed shift, and the host style's
// text hints.
class LabelStyle final : public QCommonStyle
{
public:
    int pixelMetric(PixelMetric metric, const QStyleOption *option,
                    const QWidget *widget) const override
    {
        if (metric == PM_ButtonShiftHorizontal || metric == PM_ButtonShiftVertical)
            return 0;
        return QCommonStyle::pixelMetric(metric, option, widget);
    }

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *data) const override
    {
        if (widget)
            return widget->style()->styleHint(hint, option, widget, data);
        return QCommonStyle::styleHint(hint, option, widget, data);
    }
};
} // namespace

void Look::merge(const Look &over)
{
    if (over.face != Face::Inherit) {
        face = over.face;
        family = over.family;
    }
    if (over.pixels > 0)
        pixels = over.pixels;
    if (over.bold >= 0)
        bold = over.bold;
    if (over.italic >= 0)
        italic = over.italic;
    if (over.ink != Tone::Inherit)
        ink = over.ink;
    if (over.fill != Tone::Inherit)
        fill = over.fill;
    if (over.border != Tone::Inherit)
        border = over.border;
    if (!unset(over.padding))
        padding = over.padding;
    if (!unset(over.borders))
        borders = over.borders;
    if (over.minWidth >= 0)
        minWidth = over.minWidth;
    if (over.maxWidth >= 0)
        maxWidth = over.maxWidth;
    if (over.minHeight >= 0)
        minHeight = over.minHeight;
    if (over.maxHeight >= 0)
        maxHeight = over.maxHeight;
    if (over.radius >= 0)
        radius = over.radius;
    if (over.dashed >= 0)
        dashed = over.dashed;
    for (auto pair :
         { std::make_pair(&sides.left, over.sides.left), std::make_pair(&sides.top, over.sides.top),
           std::make_pair(&sides.right, over.sides.right),
           std::make_pair(&sides.bottom, over.sides.bottom) })
        if (pair.second != Tone::Inherit)
            *pair.first = pair.second;
    if (over.align)
        align = over.align;
    mergeTones(checked, over.checked);
    mergeTones(pressed, over.pressed);
    mergeTones(disabled, over.disabled);
    mergeTones(checkedDisabled, over.checkedDisabled);
}

bool Look::operator==(const Look &other) const
{
    return face == other.face && family == other.family && pixels == other.pixels
            && bold == other.bold && italic == other.italic && ink == other.ink
            && fill == other.fill && border == other.border && padding == other.padding
            && borders == other.borders && minWidth == other.minWidth && maxWidth == other.maxWidth
            && minHeight == other.minHeight && maxHeight == other.maxHeight
            && radius == other.radius && dashed == other.dashed && sides == other.sides
            && align == other.align && checked == other.checked && pressed == other.pressed
            && disabled == other.disabled && checkedDisabled == other.checkedDisabled;
}

void (*styleRootHook)(QWidget *) = nullptr;

void setStyleRootHook(void (*hook)(QWidget *root))
{
    styleRootHook = hook;
}

void styleRoot(QWidget *root, const ChildLooks &extra)
{
    installFilter();
    if (styleRootHook)
        styleRootHook(root);
    root->setProperty(styleRootProperty, true);
    auto looks = rootLooks();
    looks.all.merge(extra.all);
    looks.labels.merge(extra.labels);
    looks.buttons.merge(extra.buttons);
    root->setProperty(childLooksProperty, QVariant::fromValue(looks));
    setLook(root, looks.all);
    // A root with a parent takes its look only after its parent hears that
    // its whole tree has polished. A reset sheet set then would polish the
    // tree a second time, so the root has it before its first polish.
    if (hostSheet())
        setResetSheet(root);
}

bool looked(const QWidget *widget)
{
    if (widget->property(lookProperty).isValid())
        return true;
    for (; widget; widget = widget->parentWidget()) {
        // A host's own widgets inside a Kobalt window, such as Nickel's
        // keyboard, keep the host's style.
        if (WidgetTheme::usesNativeColors(widget))
            return false;
        if (widget->property(styleRootProperty).toBool()
            || widget->property(childLooksProperty).isValid())
            return true;
    }
    return false;
}

void keepUnhinted(QWidget *window)
{
    installFilter();
    window->setProperty(unhintedProperty, true);
}

void setLook(QWidget *widget, const Look &look)
{
    installFilter();
    // As with a style sheet, setting the same look again changes nothing, so
    // sizes that the widget's code set since keep their values.
    const auto current = widget->property(lookProperty);
    if (current.isValid() && current.value<Look>() == look)
        return;
    widget->setProperty(lookProperty, QVariant::fromValue(look));
    if (widget->testAttribute(Qt::WA_WState_Polished))
        restyle(widget);
}

void setChildLooks(QWidget *widget, const ChildLooks &looks)
{
    installFilter();
    const auto current = widget->property(childLooksProperty);
    if (current.isValid() && current.value<ChildLooks>() == looks)
        return;
    widget->setProperty(childLooksProperty, QVariant::fromValue(looks));
    if (widget->testAttribute(Qt::WA_WState_Polished))
        for (auto *child : widget->findChildren<QWidget *>())
            if (child->testAttribute(Qt::WA_WState_Polished))
                restyle(child);
}

void setTreeLook(QWidget *widget, const Look &look)
{
    ChildLooks looks;
    looks.all = look;
    const auto current = widget->property(childLooksProperty);
    if (current.isValid() && current.value<ChildLooks>() == looks && ownLook(widget) == look)
        return;
    widget->setProperty(childLooksProperty, QVariant::fromValue(looks));
    setLook(widget, look);
    if (widget->testAttribute(Qt::WA_WState_Polished))
        for (auto *child : widget->findChildren<QWidget *>())
            if (child->testAttribute(Qt::WA_WState_Polished))
                restyle(child);
}

Look ownLook(const QWidget *widget)
{
    const auto value = widget->property(lookProperty);
    return value.value<Look>();
}

Look resolvedLook(const QWidget *widget)
{
    Look look;
    // Without a root, a look still applies with its ancestors' child looks,
    // as a widget's own style sheet did outside a styled window.
    const bool label = qobject_cast<const QLabel *>(widget);
    const bool button = qobject_cast<const QPushButton *>(widget);
    QVarLengthArray<const QWidget *, 16> ancestors;
    for (auto *ancestor = widget; !ancestor->property(styleRootProperty).toBool();) {
        ancestor = ancestor->parentWidget();
        if (!ancestor)
            break;
        ancestors.append(ancestor);
    }
    for (int i = ancestors.size() - 1; i >= 0; --i) {
        const auto value = ancestors[i]->property(childLooksProperty);
        if (!value.isValid())
            continue;
        const auto looks = value.value<ChildLooks>();
        look.merge(looks.all);
        if (label)
            look.merge(looks.labels);
        if (button)
            look.merge(looks.buttons);
    }
    look.merge(ownLook(widget));
    if (button) {
        // Every reader sheet ended with this rule, so it won over the others.
        mergeTones(look.disabled, { Tone::Paper, Tone::DisabledLabel, Tone::Pressed });
    }
    return look;
}

void applyReaderRootPalette(QWidget *root, const QPalette &colors)
{
    QScopedValueRollback<const QWidget *> guard(pendingThemeRoot);
    pendingThemeRoot = root;
    applyReaderPalette(root, colors);
}

void restyle(QWidget *widget)
{
    if (looked(widget))
        applyLook(widget);
}

void repolish(QWidget *widget)
{
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    restyle(widget);
}

void restyleTree(QWidget *root)
{
    restyle(root);
    for (auto *widget : root->findChildren<QWidget *>())
        if (widget->testAttribute(Qt::WA_WState_Polished))
            restyle(widget);
}

QColor toneColor(const QWidget *widget, Tone tone)
{
    switch (tone) {
    case Tone::Paper:
        return themeColors(widget).paper;
    case Tone::Ink:
        return themeColors(widget).ink;
    case Tone::Caption: {
        const bool dark = darkTheme(widget);
        const auto palette = interfacePalette(widget);
        const auto &colors = themeColors(dark, palette);
        return dark ? colors.secondaryInk : colors.ink;
    }
    case Tone::Note:
        return themeColors(widget).secondaryInk;
    case Tone::Disabled:
        return themeColors(widget).disabledInk;
    case Tone::DisabledLabel:
        return themeColors(widget).disabledLabel;
    case Tone::Pressed:
        return themeColors(widget).pressedPaper;
    case Tone::Divider:
        return dividerColor(widget);
    case Tone::Outline:
        return themeColors(widget).outline;
    case Tone::SwipeCaption:
        return themeColors(widget).swipeCaptionInk;
    case Tone::Inherit:
    case Tone::Transparent:
        break;
    }
    return Qt::transparent;
}

namespace {
// Qt's style sheets fill a rounded box inside the middle of its border.
QPainterPath roundedFill(const QRectF &rect, const QMargins &b, qreal r)
{
    QPainterPath path;
    const qreal L = b.left(), T = b.top(), R = b.right(), B = b.bottom();
    qreal y = rect.y() + T / 2.0;
    path.moveTo(rect.x() + r, y);
    path.lineTo(rect.right() - r, y);
    qreal x = rect.right() - R / 2.0;
    path.arcTo(x - 2 * r + R, y, 2 * r - R, 2 * r - T, 90, -90);
    path.lineTo(x, rect.bottom() - r);
    y = rect.bottom() - B / 2.0;
    path.arcTo(x - 2 * r + R, y - 2 * r + B, 2 * r - R, 2 * r - B, 0, -90);
    path.lineTo(rect.x() + r, y);
    x = rect.left() + L / 2.0;
    path.arcTo(x, rect.bottom() - 2 * r + B / 2.0, 2 * r - L, 2 * r - B, 270, -90);
    path.lineTo(x, rect.top() + r);
    path.arcTo(x, rect.top() + T / 2.0, 2 * r - L, 2 * r - T, 180, -90);
    path.closeSubpath();
    return path;
}
} // namespace

void paintBox(QPainter &painter, const QWidget *widget, const QRect &rect, Tone fill,
              const QMargins &borders, Tone border, int radius, bool dashed, const SideTones &sides)
{
    // The sheets' corners only fit when both radii fit the side.
    const int r = 2 * radius <= qMin(rect.width(), rect.height()) ? qMax(0, radius) : 0;
    const auto &b = borders;
    const bool edged = !b.isNull() && border != Tone::Transparent && border != Tone::Inherit;
    if (fill != Tone::Transparent && fill != Tone::Inherit) {
        if (r > 0 && edged) {
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.fillPath(roundedFill(QRectF(rect), b, r), toneColor(widget, fill));
            painter.restore();
        } else
            painter.fillRect(rect, toneColor(widget, fill));
    }
    if (!edged)
        return;
    const auto color = toneColor(widget, border);
    if (dashed) {
        // Qt's dashed sides: a dashed pen of the side's width along the middle
        // of the side, its ends inset by half the width.
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal X = rect.x(), Y = rect.y(), W = rect.width(), H = rect.height();
        const auto line = [&](int w, const QPointF &from, const QPointF &to) {
            painter.setPen(QPen(color, w, w == 1 ? Qt::DotLine : Qt::DashLine, Qt::FlatCap));
            painter.drawLine(from, to);
        };
        if (int w = b.bottom())
            line(w, { X + w / 2.0, Y + H - w / 2.0 }, { X + W - w / 2.0, Y + H - w / 2.0 });
        if (int w = b.right())
            line(w, { X + W - w / 2.0, Y + w / 2.0 }, { X + W - w / 2.0, Y + H - w / 2.0 });
        if (int w = b.left())
            line(w, { X + w / 2.0, Y + w / 2.0 }, { X + w / 2.0, Y + H - w / 2.0 });
        if (int w = b.top())
            line(w, { X + w / 2.0, Y + w / 2.0 }, { X + W - w / 2.0, Y + w / 2.0 });
        painter.restore();
        return;
    }
    if (r <= 0) {
        // Qt's square sides, in its order. Where two sides of different
        // colors meet, each takes a diagonal half of the corner.
        const auto sideColor = [&](Tone side) {
            return side == Tone::Inherit || side == border ? color : toneColor(widget, side);
        };
        const QColor left = sideColor(sides.left), top = sideColor(sides.top),
                     right = sideColor(sides.right), bottom = sideColor(sides.bottom);
        const auto covers = [](int width, const QColor &over, const QColor &under) {
            return width == 0 || under.alpha() == 0 || (over == under && over.alpha() == 255);
        };
        const qreal X = rect.x(), Y = rect.y(), W = rect.width(), H = rect.height();
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        const auto side = [&](const QColor &color, QPolygonF shape, bool trapezoid,
                              const QRectF &strip) {
            painter.setBrush(color);
            if (trapezoid)
                painter.drawConvexPolygon(shape);
            else
                painter.drawRect(strip);
        };
        if (b.bottom()) {
            const qreal y1 = Y + H - b.bottom(), y2 = Y + H;
            const int dw1 = covers(b.left(), bottom, left) ? 0 : b.left();
            const int dw2 = covers(b.right(), bottom, right) ? 0 : b.right();
            side(bottom,
                 QPolygonF({ QPointF(X + dw1, y1), QPointF(X, y2), QPointF(X + W, y2),
                             QPointF(X + W - dw2, y1) }),
                 b.bottom() > 1 && (dw1 || dw2), QRectF(X, y1, W, b.bottom()));
        }
        if (b.right()) {
            const qreal x1 = X + W - b.right(), x2 = X + W;
            const int dw1 = covers(b.top(), right, top) ? 0 : b.top();
            const int dw2 = covers(b.bottom(), right, bottom) ? 0 : b.bottom();
            side(right,
                 QPolygonF({ QPointF(x1, Y + dw1), QPointF(x1, Y + H - dw2), QPointF(x2, Y + H),
                             QPointF(x2, Y) }),
                 b.right() > 1 && (dw1 || dw2), QRectF(x1, Y, b.right(), H));
        }
        if (b.left()) {
            const qreal x2 = X + b.left();
            const int dw1 = covers(b.top(), left, top) ? 0 : b.top();
            const int dw2 = covers(b.bottom(), left, bottom) ? 0 : b.bottom();
            side(left,
                 QPolygonF({ QPointF(X, Y), QPointF(X, Y + H), QPointF(x2, Y + H - dw2),
                             QPointF(x2, Y + dw1) }),
                 b.left() > 1 && (dw1 || dw2), QRectF(X, Y, b.left(), H));
        }
        if (b.top()) {
            const qreal y2 = Y + b.top();
            const int dw1 = covers(b.left(), top, left) ? 0 : b.left();
            const int dw2 = covers(b.right(), top, right) ? 0 : b.right();
            side(top,
                 QPolygonF({ QPointF(X, Y), QPointF(X + dw1, y2), QPointF(X + W - dw2, y2),
                             QPointF(X + W, Y) }),
                 b.top() > 1 && (dw1 || dw2), QRectF(X, Y, W, b.top()));
        }
        painter.restore();
        return;
    }
    // Rounded: Qt's order and geometry, each side a rectangle between its
    // corners and each corner two stroked arcs of the border's width.
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal X = rect.x(), Y = rect.y(), W = rect.width(), H = rect.height();
    const auto arc = [&](qreal cx, qreal cy, int w, int start, int span) {
        QPen pen(color, w, Qt::SolidLine, Qt::SquareCap);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        const qreal side = 2 * r - w;
        painter.drawArc(QRectF(cx - (r - w / 2.0), cy - (r - w / 2.0), side, side), start * 16,
                        span * 16);
    };
    const auto side = [&](const QRectF &strip) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRect(strip);
    };
    if (b.bottom()) {
        side(QRectF(X + r, Y + H - b.bottom(), W - 2 * r, b.bottom()));
        arc(X + r, Y + H - r, b.bottom(), -90, -45);
        arc(X + W - r, Y + H - r, b.bottom(), -90, 45);
    }
    if (b.right()) {
        side(QRectF(X + W - b.right(), Y + r, b.right(), H - 2 * r));
        arc(X + W - r, Y + r, b.right(), 45, -45);
        arc(X + W - r, Y + H - r, b.right(), 315, 45);
    }
    if (b.left()) {
        side(QRectF(X, Y + r, b.left(), H - 2 * r));
        arc(X + r, Y + r, b.left(), 135, 45);
        arc(X + r, Y + H - r, b.left(), 180, 45);
    }
    if (b.top()) {
        side(QRectF(X + r, Y, W - 2 * r, b.top()));
        arc(X + r, Y + r, b.top(), 135, -45);
        arc(X + W - r, Y + r, b.top(), 45, 45);
    }
    painter.restore();
}

ButtonBox buttonBox(const QPushButton *button)
{
    const auto look = resolvedLook(button);
    ButtonBox box;
    StateTones tones{ look.fill, look.ink, look.border };
    if (button->isChecked())
        mergeTones(tones, look.checked);
    if (button->isDown())
        mergeTones(tones, look.pressed);
    if (!button->isEnabled())
        mergeTones(tones, look.disabled);
    if (!button->isEnabled() && button->isChecked())
        mergeTones(tones, look.checkedDisabled);
    box.fill = tones.fill == Tone::Inherit ? Tone::Transparent : tones.fill;
    box.ink = tones.ink == Tone::Inherit ? Tone::Ink : tones.ink;
    box.border = tones.border == Tone::Inherit ? Tone::Ink : tones.border;
    box.borders = unset(look.borders) ? QMargins() : look.borders;
    box.sides = look.sides;
    const auto padding = unset(look.padding) ? QMargins() : look.padding;
    box.contents = button->rect().marginsRemoved(box.borders + padding);
    box.radius = qMax(0, look.radius);
    if (look.align)
        box.align = look.align;
    return box;
}

void paintButtonBox(QPainter &painter, const QPushButton *button, const ButtonBox &box)
{
    paintBox(painter, button, button->rect(), box.fill, box.borders, box.border, box.radius, false,
             box.sides);
}

void paintButtonLabel(QPainter &painter, const QPushButton *button, const ButtonBox &box,
                      QStyleOptionButton option)
{
    static LabelStyle style;
    option.rect = box.contents;
    option.state &= ~QStyle::State_HasFocus;
    const auto ink = toneColor(button, box.ink);
    for (const auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
        option.palette.setColor(group, QPalette::ButtonText, ink);
    if (box.align.testFlag(Qt::AlignLeft) && option.icon.isNull()) {
        int flags = Qt::AlignVCenter | Qt::AlignLeft | Qt::TextShowMnemonic;
        if (!style.styleHint(QStyle::SH_UnderlineShortcut, &option, button, nullptr))
            flags |= Qt::TextHideMnemonic;
        style.drawItemText(&painter, option.rect, flags, option.palette,
                           option.state & QStyle::State_Enabled, option.text, QPalette::ButtonText);
        return;
    }
    style.drawControl(QStyle::CE_PushButtonLabel, &option, &painter, button);
}

QSize buttonSize(const QPushButton *button, const QSize &contents)
{
    const auto look = resolvedLook(button);
    auto size = contents;
    if (look.maxWidth >= 0)
        size.setWidth(qMin(size.width(), look.maxWidth));
    if (look.maxHeight >= 0)
        size.setHeight(qMin(size.height(), look.maxHeight));
    if (look.minWidth >= 0)
        size.setWidth(qMax(size.width(), look.minWidth));
    if (look.minHeight >= 0)
        size.setHeight(qMax(size.height(), look.minHeight));
    const auto box = (unset(look.padding) ? QMargins() : look.padding)
            + (unset(look.borders) ? QMargins() : look.borders);
    return { size.width() + box.left() + box.right(), size.height() + box.top() + box.bottom() };
}
} // namespace kobalt::ui
