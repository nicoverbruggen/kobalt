#include "render/page_refresh_regions.h"
#include "render/page_content.h"
#include "check.h"

#include <QImage>
#include <QRect>
#include <QRegion>
#include <cstdio>

int main()
{
    require(!kobalt::coversHalfPage({ 5, 8 }, { 9, 9 })
                    && kobalt::coversHalfPage({ 6, 7 }, { 9, 9 }),
            "Odd page areas must round up at the illustration threshold");
    require(!kobalt::hasVisibleColor(qRgb(100, 110, 100)), "Near-gray pixel counted as colour");
    require(kobalt::hasVisibleColor(qRgb(100, 111, 100)),
            "Colour threshold excluded a visible tint");
    QImage page(100, 100, QImage::Format_RGB32);
    const auto unknown = kobalt::pageContent(page);
    require(!unknown.images.known && !unknown.colours.known && !unknown.textOnly
                    && !unknown.imageOnly,
            "Uninspected image must not claim known-empty content");
    require(kobalt::pageRefreshRegions(page).illustration.isEmpty(),
            "Missing metadata enabled illustration dithering");
    kobalt::PageContent content;
    const QRect half(25, 0, 50, 100);
    content.images = { true, { half } };
    kobalt::setPageContent(page, content);
    require(kobalt::pageRefreshRegions(page).illustration.isEmpty(),
            "A mixed page enabled illustration dithering");
    content.imageOnly = true;
    kobalt::setPageContent(page, content);
    require(kobalt::pageRefreshRegions(page).illustration == half,
            "An image covering half the body lost its bounds");
    content.placeholders = { { half, -1 } };
    kobalt::setPageContent(page, content);
    require(kobalt::pageRefreshRegions(page).illustration.isEmpty(),
            "A placeholder enabled illustration dithering");
    content.placeholders.clear();
    content.images.rectangles.append(QRect(0, 0, 10, 10));
    kobalt::setPageContent(page, content);
    require(kobalt::pageRefreshRegions(page).illustration.isEmpty(),
            "Multiple images enabled illustration dithering");
    content.images = { true, { QRect(25, 0, 49, 100) } };
    kobalt::setPageContent(page, content);
    require(kobalt::pageRefreshRegions(page).illustration.isEmpty(),
            "A small image enabled illustration dithering");
    content = {};
    content.images = { true, { QRect(-20, 0, 30, 100), QRect(100, 0, 10, 10) } };
    content.colours = { true, {} };
    kobalt::setPageContent(page, content);
    const auto clipped = kobalt::pageContent(page);
    require(clipped.images.known
                    && clipped.images.rectangles == QVector<QRect>{ QRect(0, 0, 10, 100) }
                    && clipped.colours.known && clipped.colours.rectangles.isEmpty(),
            "Content regions must retain known-empty state and clip to the page");
    require(!kobalt::pageHasColour(page), "Known-empty colour regions became coloured content");
    content.placeholders = { { content.images.rectangles.first(), -1 } };
    kobalt::setPageContent(page, content);
    require(kobalt::pageRefreshRegions(page).mono.isEmpty()
                    && kobalt::pageRefreshRegions(page).colour.isEmpty(),
            "A loading outline requested an illustration refresh");
    require(!kobalt::pageImageAtPoint(page, { 5, 50 }), "A loading image opened the viewer");
    content.placeholders.clear();
    kobalt::setPageContent(page, content);
    require(kobalt::pageRefreshRegions(page).mono == QRegion(QRect(0, 0, 10, 100)),
            "A loaded illustration kept the outline's refresh policy");
    kobalt::setImageContentId(page, "illustration-identity");
    const QImage previous = page;
    content.images = { true, {} };
    content.textOnly = true;
    kobalt::setPageContent(page, content);
    require(kobalt::pageTextOnly(page) && !kobalt::pageTextOnly(previous)
                    && kobalt::pageContent(previous).images.rectangles == clipped.images.rectangles,
            "Updating content metadata changed a previously completed image");
    require(kobalt::imageContentId(page) == "illustration-identity"
                    && kobalt::imageContentId(page.copy()) == "illustration-identity",
            "Content updates or image copies lost the illustration identity");
    kobalt::setPageContent(page, {});
    require(!kobalt::pageContent(page).images.known && !kobalt::pageTextOnly(page),
            "Replacing content with unknown retained old page classification");
    page.setText("kobalt.image_regions", "[[10,10,60,80]]");
    require(kobalt::pageImageAtPoint(page, { 40, 50 }), "Cover was not an image target");
    require(!kobalt::pageImageAtPoint(page, { 0, 0 }), "Paper outside the image became a target");
    require(kobalt::pageSingleImage(page).isEmpty(), "Unknown text metadata offered image zoom");
    page.setText("kobalt.image_only", "true");
    require(kobalt::pageSingleImage(page) == QRect(10, 10, 60, 80),
            "Image-only cover lost zoom suggestion");
    page.setText("kobalt.image_only", "false");
    require(kobalt::pageSingleImage(page).isEmpty(), "Image with text offered zoom suggestion");
    page.setText("kobalt.image_only", "true");
    page.setText("kobalt.image_regions", "[[10,10,60,80],[0,0,2,2]]");
    require(kobalt::pageSingleImage(page).isEmpty(), "Multiple images offered zoom suggestion");
    page.setText("kobalt.image_regions", "[[10,10,10,10],[0,50,100,5]]");
    require(kobalt::pageSingleImage(page).isEmpty(), "Small images offered zoom suggestion");
    require(!kobalt::pageImageAtPoint(page, { 15, 15 }), "Small ornament became an image target");
    require(!kobalt::pageImageAtPoint(page, { 50, 52 }), "Narrow wordmark became an image target");
    page.setText("kobalt.image_regions", "[[0,0,10,10],null]");
    const auto invalid = kobalt::pageContent(page).images;
    require(!invalid.known && invalid.rectangles.isEmpty(),
            "A partially valid record exposed incomplete image regions");
    page.setText("kobalt.image_regions", "malformed");
    require(!kobalt::pageImageAtPoint(page, { 40, 50 }), "Invalid metadata became an image target");
    page.setText("kobalt.image_regions", QString());
    const QRegion full(QRect(0, 0, 100, 100));

    page.setText("kobalt.animation_text_only", "false");
    require(kobalt::pageRefreshRegions(page, false) == full,
            "Missing metadata did not use the old full-page fallback");
    page.setText("kobalt.animation_text_only", "true");
    require(kobalt::pageRefreshRegions(page, true).isEmpty(),
            "Missing metadata did not use the old text fallback");

    page.setText("kobalt.image_regions", "[]");
    page.setText("kobalt.colour_regions", "[]");
    page.setText("kobalt.animation_text_only", "false");
    require(kobalt::pageRefreshRegions(page, true).isEmpty(),
            "Explicit empty regions used the legacy fallback");

    page.setText("kobalt.image_regions", "[[0,0,20,20],[40,0,40,25],[60,60,40,40]]");
    require(kobalt::pageRefreshRegions(page, false)
                    == QRegion(QRect(40, 0, 40, 25)) + QRect(60, 60, 40, 40),
            "Large image regions were lost or small images were included");

    page.setText("kobalt.image_regions", "[[-20,0,30,100],[90,80,50,20]]");
    require(kobalt::pageRefreshRegions(page, false) == QRegion(QRect(0, 0, 10, 100)),
            "Image area was measured before clipping to the page");

    page.setText("kobalt.image_regions", "[]");
    page.setText("kobalt.colour_regions", "[[0,0,32,32],[64,64,32,32]]");
    require(kobalt::pageRefreshRegions(page, true)
                    == QRegion(QRect(0, 0, 32, 32)) + QRect(64, 64, 32, 32),
            "Colour text regions were not included");
    require(kobalt::pageRefreshRegions(page, false).isEmpty(),
            "Colour regions were used on a monochrome device");
    // One read of the metadata gives both answers.
    page.setText("kobalt.image_regions", "[[40,0,40,25]]");
    const auto both = kobalt::pageRefreshRegions(page);
    require(both.mono == kobalt::pageRefreshRegions(page, false)
                    && both.colour == kobalt::pageRefreshRegions(page, true)
                    && both.mono != both.colour,
            "The combined regions differ from the separate ones");
    require(kobalt::pageRefreshRegions(QImage()).mono.isEmpty()
                    && kobalt::pageRefreshRegions(QImage()).colour.isEmpty(),
            "A null page has refresh regions");
    page.setText("kobalt.image_regions", "[]");

    page.setText("kobalt.image_regions", "[[0,0,10,1.5]]");
    require(kobalt::pageRefreshRegions(page, false) == full,
            "Fractional metadata did not use the old fallback");
    page.setText("kobalt.animation_text_only", "true");
    require(kobalt::pageRefreshRegions(page, false).isEmpty(),
            "Malformed metadata ignored the old text fallback");
    page.setText("kobalt.image_regions", "[]");
    page.setText("kobalt.colour_regions", "not-json");
    page.setText("kobalt.animation_text_only", "false");
    require(kobalt::pageHasColour(page) && !kobalt::pageContent(page).colours.known,
            "Unrecognized colour metadata lost the existing conservative display hint");
    require(kobalt::pageRefreshRegions(page, true) == full,
            "Malformed colour metadata did not use the old fallback");

    std::puts(
            "PASS: page refresh regions use clipped image and colour metadata with safe fallback");
}
