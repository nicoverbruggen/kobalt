#pragma once
#include "engine_document.h"
#include "engine/engine_activity.h"
#include "column_view.h"

namespace kobalt {
// The engine retains a raw callback pointer. Restore the previous callback
// on the same view, even when a chapter change moves its unique owner.
class OpeningCallback : public LVDocViewCallback
{
public:
    OpeningCallback(std::unique_ptr<ColumnView> &engine, OpeningProgress progress,
                    std::function<bool()> interrupt = {}, bool relativeFontSizes = false)
        : target(engine->callbackTarget()),
          progress(std::move(progress)),
          interrupt(std::move(interrupt)),
          relativeFontSizes(relativeFontSizes)
    {
        previous = engine->setCallback(this);
    }

    ~OpeningCallback() override
    {
        if (auto *view = target->view; view && view->getCallback() == this)
            view->setCallback(previous);
    }

    OpeningCallback(const OpeningCallback &) = delete;
    OpeningCallback &operator=(const OpeningCallback &) = delete;

    void OnLoadFileFormatDetected(doc_format_t) override
    {
        // LoadDocument has created the document but has not styled any text yet.
        if (relativeFontSizes && target->view)
            target->view->getDocument()->setKoblazeRelativeFontSizes(true);
    }

    void OnLoadFileProgress(int percent) override { report(OpeningStage::Text, percent); }

    bool CanReuseCachedPages(CRPropRef props) override;

    void OnNodeStylesUpdateStart() override { report(OpeningStage::Styles, 0); }

    void OnNodeStylesUpdateProgress(int percent) override { report(OpeningStage::Styles, percent); }

    // Loading a cached DOM can still require pagination. Blaze calls this
    // only when it actually formats the document, even without progress UI.
    void OnFormatStart() override
    {
        paginated = true;
        report(OpeningStage::Pages, 0);
    }

    bool didPaginate() const { return paginated; }

    void OnFormatProgress(int percent) override
    {
        // Each slice counts from zero. Only a higher percentage advances
        // the progress of the operation that requested those slices.
        if (percent <= lastPagePercent)
            return;
        lastPagePercent = percent;
        if (!progress && previous)
            previous->OnFormatProgress(percent);
        else
            report(OpeningStage::Pages, percent);
    }

#if __has_include(<koblaze.h>)
    // Asked after each block of text during layout.
    bool OnRenderCancelRequested() override
    {
        // A slice can have its own stop check, but cannot resume work that
        // its caller has already cancelled.
        return (interrupt && interrupt()) || (previous && previous->OnRenderCancelRequested());
    }
#endif

private:
    std::shared_ptr<ColumnView::CallbackTarget> target;
    LVDocViewCallback *previous = nullptr;
    OpeningProgress progress;
    int lastPagePercent = -1;
    bool paginated = false;
    std::function<bool()> interrupt;
    bool relativeFontSizes;

    void report(OpeningStage stage, int percent)
    {
        engineActivity().checkpoint();
        if (progress)
            progress(stage, qBound(0, percent, 100));
    }
};
} // namespace kobalt
