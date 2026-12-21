#include "hosts/kobo/display/page_transition.h"
#include "check.h"
#include <QApplication>
#include <QWindow>
#include <vector>

namespace {
kobalt::PageAnimationResult result = kobalt::PageAnimationResult::None;
bool success = true, available = true;
kobalt::PageAnimationSupport support = kobalt::PageAnimationSupport::Supported;
int arms = 0, repairs = 0;
kobalt::AnimationPanel panel = kobalt::AnimationPanel::Color;

void checkRefreshHints()
{
    using namespace kobalt::platform;
    QWidget host;
    QWidget reader(&host);

    struct Changes final : QObject
    {
        std::vector<RefreshHint> hints;
        bool cleanOnCancel = false;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            for (const auto hint : { RefreshHint::Animation, RefreshHint::Progress,
                                     RefreshHint::PageTurn, RefreshHint::Cleanup }) {
                if (!RefreshHintChange::is(event, hint))
                    continue;
                hints.push_back(hint);
                auto *window = static_cast<QWidget *>(object);
                if (cleanOnCancel && hint == RefreshHint::Animation
                    && refreshAnimationDirection(window) == 0)
                    requestScreenCleanup(window);
            }
            return false;
        }
    } changes;

    reader.installEventFilter(&changes);
    require(!hasPageTurnHint(&reader), "A new reader had a turn hint");
    const auto empty = takeReaderRefresh(&reader);
    require(!empty.pageTurn && !empty.clean && !empty.animationDirection
                    && empty.progressDamage.isEmpty(),
            "A new reader requested an update");
    const std::vector<RefreshHint> order{ RefreshHint::Animation, RefreshHint::Progress,
                                          RefreshHint::PageTurn, RefreshHint::Cleanup };
    require(changes.hints == order && hasPageTurnHint(&reader) && !hasPageTurnHint(&host),
            "First assignment of empty hints lost a notification or reached the host");
    changes.hints.clear();
    takeReaderRefresh(&reader);
    require(changes.hints.empty(), "Unchanged hints notified twice");

    const QRect progress(10, 15, 80, 5);
    setPageTurnHint(&reader, PageTurnRefresh::Standard);
    setRefreshAnimation(&reader, 1);
    setProgressRefresh(&reader, QRect(0, 0, 100, 8));
    setPageTurnHint(&reader, PageTurnRefresh::Strong);
    setRefreshAnimation(&reader, -1);
    setProgressRefresh(&reader, progress);
    changes.hints.clear();
    changes.cleanOnCancel = true;
    const auto frame = takeReaderRefresh(&reader);
    require(frame.pageTurn && frame.strongPageTurn && frame.animationDirection == -1
                    && frame.progressDamage == progress && frame.clean,
            "Coalescing lost the last turn, progress damage or synchronous cleanup");
    const std::vector<RefreshHint> nested{ RefreshHint::Animation, RefreshHint::Cleanup,
                                           RefreshHint::Progress, RefreshHint::PageTurn,
                                           RefreshHint::Cleanup };
    require(changes.hints == nested, "Flush consumed hints out of order");
    changes.hints.clear();
    const auto after = takeReaderRefresh(&reader);
    require(changes.hints.empty() && !after.pageTurn && !after.strongPageTurn && !after.clean
                    && !after.animationDirection && after.progressDamage.isEmpty(),
            "The next flush replayed consumed hints");
}

void checkAnnotationRefresh()
{
    using namespace kobalt::platform;
    QWidget host;
    QWidget reader(&host);

    struct Changes final : QObject
    {
        std::vector<RefreshHint> hints;
        QRegion nextPalette;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            for (const auto hint : { RefreshHint::AnnotationRegions, RefreshHint::AnnotationRepairs,
                                     RefreshHint::PaletteRegions, RefreshHint::PaletteRepairs }) {
                if (!RefreshHintChange::is(event, hint))
                    continue;
                hints.push_back(hint);
                if (hint == RefreshHint::AnnotationRepairs && !nextPalette.isEmpty())
                    setPaletteRegions(static_cast<QWidget *>(object), nextPalette);
            }
            return false;
        }
    } changes;

    reader.installEventFilter(&changes);
    setAnnotationRegions(&reader, {}, {});
    setPaletteRegions(&reader, {});
    const std::vector<RefreshHint> order{ RefreshHint::AnnotationRegions,
                                          RefreshHint::AnnotationRepairs,
                                          RefreshHint::PaletteRepairs,
                                          RefreshHint::PaletteRegions };
    require(changes.hints == order,
            "Empty annotation hints lost their first notification or changed order");
    changes.hints.clear();
    setAnnotationRegions(&reader, {}, {});
    setPaletteRegions(&reader, {});
    require(changes.hints.empty(), "Unchanged annotation hints notified again");

    const QRegion first(0, 0, 10, 10), second(0, 20, 10, 10), third(0, 40, 10, 10);
    setAnnotationRegions(&reader, first, first);
    setAnnotationRegions(&reader, second, second);
    setPaletteRegions(&reader, first);
    setPaletteRegions(&reader, second);
    takeReaderRefresh(&reader);
    const auto pending = annotationRefresh(&reader);
    require(pending.annotationRegions == second && pending.paletteRegions == second
                    && pending.annotationRepairs == (first | second)
                    && pending.paletteRepairs == (first | second),
            "Coalescing lost outgoing damage or kept obsolete colour");
    require(annotationRefresh(&host).paletteRepairs.isEmpty(), "Palette damage leaked to the host");

    changes.nextPalette = third;
    changes.hints.clear();
    consumeAnnotationRepairs(&reader, first);
    const std::vector<RefreshHint> nested{ RefreshHint::AnnotationRepairs,
                                           RefreshHint::PaletteRepairs, RefreshHint::PaletteRegions,
                                           RefreshHint::PaletteRepairs };
    const auto partial = annotationRefresh(&reader);
    require(changes.hints == nested && partial.annotationRepairs == second
                    && partial.paletteRepairs == (second | third),
            "Partial repair lost the palette change published by a synchronous observer");
    changes.nextPalette = {};
    clearAnnotationRepairs(&reader);
    const auto clean = annotationRefresh(&reader);
    require(clean.annotationRepairs.isEmpty() && clean.paletteRepairs.isEmpty()
                    && clean.annotationRegions == second && clean.paletteRegions == third,
            "Full cleanup cleared visible colour or left pending repairs");
}

void checkPageRefreshContent()
{
    using namespace kobalt::platform;
    QWidget host;
    QWidget reader(&host);
    const QRegion colour(10, 20, 50, 60);
    const QRegion mono(70, 80, 30, 40);
    setPageRefreshContent(&reader, { colour, mono, false });
    requestScreenCleanup(&reader);
    setPageRefreshColour(&reader, true);
    require(takeReaderRefresh(&reader).clean, "Colour change lost a pending cleanup");
    const auto first = pageRefreshContent(&reader);
    require(first.containsColour && first.colourRepairs == colour && first.monoRepairs == mono,
            "Flush lost the updated colour flag or the page repair regions");
    require(!pageRefreshContent(&host).containsColour, "Host inherited an embedded reader frame");

    setPageRefreshColour(&reader, false);
    require(!takeReaderRefresh(&reader).clean, "A cleanup repeated on the next flush");
    const auto last = pageRefreshContent(&reader);
    require(!last.containsColour && last.colourRepairs == colour && last.monoRepairs == mono,
            "Removing colour changed the page repair regions");
}
} // namespace

namespace kobalt {
void beginPageRepair()
{
    ++repairs;
}

bool endPageRepair()
{
    ++repairs;
    return false;
}

AnimationPanel pageAnimationPanel()
{
    return panel;
}

PageAnimationSupport pageAnimationSupport()
{
    return available ? support : PageAnimationSupport::Unavailable;
}

void armPageAnimation(int, const QRect &, bool, SweepMode, bool)
{
    ++arms;
    result = PageAnimationResult::None;
}

void cancelPageAnimation()
{
    result = PageAnimationResult::None;
}

PageAnimationResult pageAnimationResult()
{
    return result;
}

bool pageAnimationSucceeded()
{
    return result == PageAnimationResult::Swept;
}
} // namespace kobalt

// Checks native page turns: text turns sweep and keep the final pixels, picture and colour turns get one full refresh, failures clean the page.
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    checkRefreshHints();
    checkPageRefreshContent();
    checkAnnotationRefresh();
    QWidget reader;
    reader.resize(300, 400);
    reader.show();
    app.processEvents();
    QBackingStore store(reader.windowHandle());
    store.resize(reader.size());
    const QRect image(24, 70, 180, 100);
    constexpr quint64 ordinary = 10, repair = 20, canCollide = 1u << 23;
    for (const auto format :
         { QImage::Format_RGB32, QImage::Format_RGBA8888, QImage::Format_RGBA8888_Premultiplied })
        for (bool mono : { false, true })
            for (bool dark : { false, true })
                for (int direction : { -1, 1 })
                    for (int content : { 0, 1, 2, 3 })
                        for (bool succeeds : { false, true }) {
                            // The reader publishes the union of outgoing and incoming regions.
                            // Also cover colour content on its own and colour on a mono panel.
                            panel = mono ? kobalt::AnimationPanel::Mono
                                         : kobalt::AnimationPanel::Color;
                            success = succeeds;
                            arms = repairs = 0;
                            kobalt::platform::setPageRefreshContent(
                                    &reader,
                                    { content == 1 || content == 2 ? QRegion(image) : QRegion(),
                                      content == 1 ? QRegion(image) : QRegion(), content == 3 });
                            store.beginPaint(QRegion(reader.rect()));
                            auto *pixels = static_cast<QImage *>(store.paintDevice());
                            pixels->fill(mono ? qRgb(100, 100, 100) : qRgb(200, 20, 40));
                            *pixels = pixels->convertToFormat(format);
                            store.endPaint();
                            const QImage expected = pixels->copy();
                            std::vector<QRegion> requests;
                            std::vector<quint64> policies;
                            require(kobalt::submitPageTransition(
                                            &store, &reader, direction, dark,
                                            kobalt::SweepMode::Partial, ordinary, repair,
                                            [&](const QRegion &regions, quint64 policy) {
                                                requests.push_back(regions);
                                                policies.push_back(policy);
                                                require(*pixels == expected,
                                                        "Transition altered the final backing-store pixels");
                                                if (policy == (ordinary | canCollide))
                                                    result = success
                                                            ? kobalt::PageAnimationResult::Swept
                                                            : kobalt::PageAnimationResult::Fallback;
                                            },
                                            canCollide),
                                    "Valid backing store did not submit a transition");
                            const bool quality =
                                    content == 1 || (!mono && (content == 2 || content == 3));
                            require(requests.size() == (quality || success ? 1u : 2u),
                                    "Turn submitted an extra refresh");
                            for (const auto &region : requests)
                                require(region == QRegion(reader.rect()),
                                        "A turn refresh was restricted to an image region");
                            require(arms == (quality ? 0 : 1),
                                    "Picture turn armed a sweep or text turn skipped it");
                            // Picture turns refresh like Nickel, with the ordinary policy and no cleanup flash.
                            require(policies[0] == (quality ? ordinary : ordinary | canCollide),
                                    "Only text sweeps should opt out of marker tracking");
                            if (!quality && !success)
                                require(policies[1] == repair,
                                        "Failed sweep did not clean the entire page");
                            require(repairs == 0, "Turn attempted a post-sweep regional repair");
                            require(*pixels == expected,
                                    "Transition changed retained backing-store pixels");
                        }
    // A stale turn direction must not enter the transition path in dark mode
    // on i.MX, including the large-image shortcut before arming a sweep.
    support = kobalt::PageAnimationSupport::Uncertain;
    for (bool pictures : { false, true }) {
        kobalt::platform::setPageRefreshContent(
                &reader, { {}, pictures ? QRegion(image) : QRegion(), false });
        arms = 0;
        bool submitted = false;
        require(!kobalt::submitPageTransition(&store, &reader, 1, true, kobalt::SweepMode::Partial,
                                              10, 20,
                                              [&](const QRegion &, quint64) { submitted = true; })
                        && !submitted && arms == 0,
                "Dark i.MX turn entered the animation transition path");
    }
    support = kobalt::PageAnimationSupport::Supported;
    available = false;
    bool submitted = false;
    require(!kobalt::submitPageTransition(&store, &reader, 1, false, kobalt::SweepMode::Partial, 10,
                                          20, [&](const QRegion &, quint64) { submitted = true; })
                    && !submitted,
            "Unsupported device submitted an animation");
    available = true;
    require(!kobalt::submitPageTransition(&store, &reader, 0, false, kobalt::SweepMode::Partial, 10,
                                          20, [&](const QRegion &, quint64) { submitted = true; })
                    && !submitted,
            "Non-turn submitted an animation");
    std::puts(
            "PASS: picture turns use one ordinary full refresh, text sweeps preserve final pixels and failures clean the whole page");
}
