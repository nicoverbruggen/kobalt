#include "about_page.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/notice_modal.h"
#include <QJsonObject>
#include "ui/controls/icons.h"
#include "ui/dialogs/choice_sheet.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/brand_icon.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "support/strings.h"
#include "build_info.h"
#include <QFrame>
#include <QGridLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QStringList>
#include <QVBoxLayout>
#include <utility>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

namespace {
class AuthorCredit final : public QWidget
{
public:
    explicit AuthorCredit(QWidget *parent) : QWidget(parent)
    {
        setAccessibleName(before + " " + strings::get("bookmarks.icon_heart") + " " + after);
    }

    QSize sizeHint() const override
    {
        return { ui::interfaceTextWidth(line, font()) + ui::px(2),
                 ui::interfaceLineHeight(font()) };
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto ink = ui::labelInk(this);
        painter.setPen(ink);
        // Draw both halves in a single run. Centering them independently lifts the
        // author's name because its descenders extend below the baseline.
        ui::drawOpticalText(painter, rect(), line, true, { 0, QStringLiteral("off") });
        const auto bounds = ui::interfaceInkBounds(line, font());
        const auto cap = ui::interfaceInkBounds(QStringLiteral("H"), font());
        const int left = (width() - bounds.width()) / 2 - bounds.left();
        const int x = left + ui::interfaceTextWidth(before, font())
                + ui::interfaceTextWidth(space, font()) / 2;
        const int y = height() / 2 - bounds.center().y() + cap.center().y();
        const int side = cap.height() + ui::px(2);
        // The credit uses the solid silhouette of the Phosphor heart.
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(x, y);
        painter.scale(side / 224.0, side / 224.0);
        QPainterPath heart;
        heart.moveTo(0, -72);
        heart.cubicTo(-35, -119, -112, -96, -112, -34);
        heart.cubicTo(-112, 36, -8, 93, -4, 95);
        heart.quadTo(0, 97, 4, 95);
        heart.cubicTo(8, 93, 112, 36, 112, -34);
        heart.cubicTo(112, -96, 35, -119, 0, -72);
        heart.closeSubpath();
        painter.fillPath(heart, ink);
    }

private:
    const QString before = strings::get("about.made_with");
    const QString after = strings::get("about.by_author");
    const QString space = QStringLiteral(" \u2003 ");
    const QString line = before + space + after;
};

QString buildPlatform()
{
#if defined(KOBALT_CONFIG_DIR)
    // Kobo and Tolino both run Kobalt inside Nickel.
    return QStringLiteral("Nickel");
#elif defined(KOBALT_KINDLE)
    return QStringLiteral("Kindle");
#elif defined(KOBALT_POCKETBOOK)
    return QStringLiteral("PocketBook");
#elif defined(Q_OS_ANDROID)
    return QStringLiteral("Android");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macOS");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("Linux");
#else
    return QStringLiteral("desktop");
#endif
}
} // namespace

QString AboutPage::versionText(Qt::TextFormat format)
{
    const QString release = QStringLiteral(KOBALT_VERSION);
    const int separator = release.indexOf('-');
    const auto number = release.left(separator);
    const auto display = format == Qt::RichText ? QStringLiteral("<b>%1</b>").arg(number) : number;
    if (separator < 0)
        return display;
    auto stage = release.mid(separator + 1);
    if (kobaltBuildNumber[0]
        && stage == QStringLiteral("nightly.") + QString::fromLatin1(kobaltBuildNumber))
        stage = QStringLiteral("nightly");
    stage.replace('.', ' ').replace('-', ' ');
    return strings::get("about.version_stage").arg(display, stage);
}

AboutPage::AboutPage(QWidget *parent, std::function<void()> manageUpdates,
                     const QStringList &providerIds, bool otaTrial)
    : QWidget(parent)
{
    setObjectName("about");
    auto *aboutLayout = new QGridLayout(this);
    aboutLayout->setContentsMargins(metrics::about::margins);
    auto *aboutContent = new QWidget(this);
    aboutContent->setObjectName("aboutContent");
    aboutLayout->addWidget(aboutContent, 0, 0, Qt::AlignCenter);
    auto *aboutRows = new QVBoxLayout(aboutContent);
    aboutRows->setContentsMargins(0, 0, 0, 0);
    aboutRows->setSpacing(metrics::about::gap);
    auto *logo = new kobalt::ui::BrandIcon(this);
    logo->setObjectName("aboutLogo");
    logo->setFixedSize(metrics::about::logoSize, metrics::about::logoSize);
    aboutRows->addWidget(logo, 0, Qt::AlignHCenter);
    auto *wordmark = new ui::InterfaceLabel(strings::get("app.wordmark"), this);
    wordmark->setObjectName("aboutWordmark");
    wordmark->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(wordmark, ui::looks::brand(metrics::about::wordmarkText));
    aboutRows->addWidget(wordmark);
    // A short rule above and below sets the build apart from the name and the actions.
    const auto buildRule = [&](const char *name) {
        auto *rule = new QFrame(this);
        rule->setObjectName(name);
        rule->setFixedSize(metrics::about::ruleWidth, metrics::control::border);
        ui::setTreeLook(rule, ui::Look().unedged().filled(ui::Tone::Divider));
        aboutRows->addWidget(rule, 0, Qt::AlignHCenter);
        return rule;
    };
    // The rules keep more room on their outer side than next to the build lines.
    aboutRows->addSpacing(metrics::about::sectionGap);
    buildStart = buildRule("aboutBuildTop");
    auto *build = new QVBoxLayout;
    build->setSpacing(metrics::about::buildGap);
    aboutRows->addLayout(build);
    auto *version = new ui::InterfaceLabel(versionText(Qt::RichText), this);
    version->setTextFormat(Qt::RichText);
    version->setObjectName("aboutVersion");
    version->setAlignment(Qt::AlignCenter);
    build->addWidget(version, 0, Qt::AlignHCenter);
    if (otaTrial) {
        auto *badge = new ui::InterfaceLabel(strings::get("about.ota_trial"), this);
        badge->setObjectName("aboutOtaTrial");
        badge->setAlignment(Qt::AlignCenter);
        ui::setTreeLook(badge,
                        ui::looks::font(metrics::about::buildNumberText, true)
                                .filled(ui::Tone::Ink)
                                .inked(ui::Tone::Paper)
                                .padded(metrics::about::buildGap, metrics::about::sectionGap));
        build->addWidget(badge, 0, Qt::AlignHCenter);
    }
    auto *platform = new ui::InterfaceLabel(
            strings::get("about.platform").arg(QT_VERSION >> 16).arg(buildPlatform()), this);
    platform->setObjectName("aboutPlatform");
    platform->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(platform, ui::looks::font(metrics::chrome::captionText));
    build->addWidget(platform);
    const auto separator = QStringLiteral(" · ");
    const auto monoLabel = [this](const QString &text, const char *name, int size) {
        auto *label = new ui::InterfaceLabel(text, this);
        label->setTextFormat(Qt::PlainText);
        label->setObjectName(name);
        label->setAlignment(Qt::AlignCenter);
        label->setFont(ui::chromeFont(size));
        ui::setTreeLook(label, ui::looks::font(size).typeface(ui::Face::Chrome));
        return label;
    };
    QStringList details;
    if (kobaltCommit[0])
        details.append(QString::fromLatin1(kobaltCommit) + (KOBALT_COMMIT_MODIFIED ? "*" : ""));
    if (kobaltBuildNumber[0])
        details.append(
                strings::get("about.build_number").arg(QString::fromLatin1(kobaltBuildNumber)));
    if (!details.isEmpty())
        build->addWidget(
                monoLabel(details.join(separator), "aboutCommit", metrics::about::buildNumberText));
    buildRule("aboutBuildBottom");
    if (!providerIds.isEmpty()) {
        auto *section = new QVBoxLayout;
        section->setSpacing(metrics::about::providersGap);
        aboutRows->addLayout(section);
        auto *title = new ui::InterfaceLabel(strings::get("about.providers"), this);
        title->setObjectName("aboutProvidersHeading");
        title->setAlignment(Qt::AlignCenter);
        ui::setTreeLook(title, ui::looks::font(metrics::about::providersHeading, true));
        section->addWidget(title);
        providersHeading = title;

        // Wrap between IDs so a separator never starts or ends a line.
        const auto font = ui::chromeFont(metrics::about::providerText);
        const auto addLine = [&](const QString &line) {
            section->addWidget(monoLabel(line, "aboutProviderIds", metrics::about::providerText));
        };
        QString line;
        for (const auto &id : providerIds) {
            const auto joined = line.isEmpty() ? id : line + separator + id;
            if (ui::interfaceTextWidth(joined, font) <= metrics::about::ruleWidth) {
                line = joined;
                continue;
            }
            if (!line.isEmpty())
                addLine(line);
            line = id;
            while (ui::interfaceTextWidth(line, font) > metrics::about::ruleWidth
                   && line.size() > 1) {
                int length = line.size() - 1;
                while (length > 1
                       && ui::interfaceTextWidth(line.left(length), font)
                               > metrics::about::ruleWidth)
                    --length;
                addLine(line.left(length));
                line.remove(0, length);
            }
        }
        addLine(line);
        buildRule("aboutProvidersBottom");
    }
    aboutRows->addSpacing(metrics::about::sectionGap);
    auto *aboutActions = kobalt::ui::horizontalRow();
    aboutRows->addLayout(aboutActions);
    aboutActions->addStretch(1);
    acknowledgmentsButton = new ui::Button(strings::get("acknowledgments.acknowledgments"), this);
    acknowledgmentsButton->setObjectName("openAcknowledgments");
    acknowledgmentsButton->setFocusPolicy(Qt::NoFocus);
    aboutActions->addWidget(acknowledgmentsButton);
    if (manageUpdates) {
        auto *manage = new ui::Button(strings::get("about.manage_updates_button"), this);
        manage->setObjectName("manageUpdates");
        ui::setLook(manage, ui::looks::outlined().size(chrome::labelText));
        aboutRows->addWidget(manage, 0, Qt::AlignHCenter);
        connect(manage, &QPushButton::clicked, this, std::move(manageUpdates));
    }
    aboutActions->addStretch(1);
    // The credit line already has space above its ink. Match the gap above the button.
    aboutRows->addSpacing(ui::px(12));
    auto *credit = new AuthorCredit(this);
    credit->setObjectName("aboutAuthorCredit");
    ui::setTreeLook(credit, ui::looks::font(metrics::about::creditText));
    aboutRows->addWidget(credit, 0, Qt::AlignHCenter);
    ui::setTreeLook(version, ui::looks::font(chrome::labelText));
    ui::setLook(acknowledgmentsButton, ui::looks::outlined().size(chrome::labelText));
}

QMetaObject::Connection AboutPage::onAcknowledgments(QObject *context, std::function<void()> open)
{
    return connect(acknowledgmentsButton, &QPushButton::clicked, context, std::move(open));
}

QVector<int> AboutPage::pageStarts(int availableHeight) const
{
    const int buildTop = buildStart->mapTo(this, QPoint()).y() - int(metrics::about::sectionGap);
    const int actionsStart =
            acknowledgmentsButton->mapTo(this, QPoint()).y() - int(metrics::about::sectionGap);
    QVector<int> ends{ buildTop };
    if (providersHeading)
        ends.append(providersHeading->mapTo(this, QPoint()).y() - int(metrics::about::gap) / 2);
    ends << actionsStart << height();
    QVector<int> starts{ 0 };
    int start = 0, previous = 0;
    // Keep the build lines together. The button and its credit also stay
    // together when they fit, just as they do in reader Settings.
    for (int end : ends) {
        if (end - start > availableHeight && previous > start) {
            start = previous;
            starts.append(start);
        }
        while (end - start > availableHeight) {
            start += availableHeight;
            starts.append(start);
        }
        previous = end;
    }
    return starts;
}
} // namespace kobalt
