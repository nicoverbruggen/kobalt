#include "check.h"
#include "engine/blaze/extensions/svg_size.h"

#include <lunasvg.h>

#include <string>

static bool headerSize(const std::string &svg, double &width, double &height)
{
    const size_t head = svg.size() < blaze::svgHeaderBytes ? svg.size() : blaze::svgHeaderBytes;
    const size_t tail = svg.size() < blaze::svgTrailerBytes ? svg.size() : blaze::svgTrailerBytes;
    return blaze::svgHeaderSize(svg.data(), head, svg.data() + svg.size() - tail, tail, width,
                                height);
}

// A size read from the root element must equal the size of the whole LunaSVG document.
static void sameAsDocument(const std::string &svg, double expectedWidth, double expectedHeight)
{
    double width = -1, height = -1;
    require(headerSize(svg, width, height), ("Plain size not read: " + svg).c_str());
    require(width == expectedWidth && height == expectedHeight,
            ("Wrong plain size: " + svg).c_str());
    auto document = lunasvg::Document::loadFromData(svg);
    require(document != nullptr, ("LunaSVG rejected: " + svg).c_str());
    require(document->width() == width && document->height() == height,
            ("Plain size differs from LunaSVG: " + svg).c_str());
}

static void refused(const std::string &svg)
{
    double width = 0, height = 0;
    require(!headerSize(svg, width, height),
            ("Size read where LunaSVG must decide: " + svg).c_str());
}

int main()
{
    const std::string paths = "<path d='M0 0L10 10'/>";
    // MathJax writes px sizes, a viewBox and attributes after them.
    sameAsDocument("<svg xmlns='http://www.w3.org/2000/svg' style='vertical-align: -0.025ex;' "
                   "width='520px' height='705px' viewBox='0 -694 520 705'>"
                           + paths + "</svg>",
                   520, 705);
    sameAsDocument("<?xml version='1.0' encoding='UTF-8'?>\n<!-- generator -->\n"
                   "<!DOCTYPE svg PUBLIC '-//W3C//DTD SVG 1.1//EN' "
                   "'http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd'>\n"
                   "<svg height = \" 12.5 \" xmlns='http://www.w3.org/2000/svg' width=\"40\">"
                           + paths + "</svg>\n\n",
                   40, 12.5);
    // Width inside another attribute's value is not the width attribute.
    sameAsDocument("<svg xmlns='http://www.w3.org/2000/svg' data-note=' width=\"9\"' width='30' "
                   "height='20' style='width: 50px'>"
                           + paths + "</svg>",
                   30, 20);

    const std::string end = paths + "</svg>";
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='3em' height='2em'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='100%' height='50'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='1e3' height='50'>" + end);
    // LunaSVG refuses a root that is not displayed.
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='30' height='20' display='none'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='30' height='20' style='display:none'>"
            + end);
    // LunaSVG refuses a zero size and reads a trailing dot as another number.
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='0px' height='20'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='10.' height='20'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 30 20'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='30'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='30' height='20' height='40'>" + end);
    refused("<svg xmlns='http://www.w3.org/2000/svg' width='30' height='20'>" + paths);
    refused("<svg:svg xmlns:svg='http://www.w3.org/2000/svg' width='30' height='20'>" + paths
            + "</svg:svg>");
    refused("<!DOCTYPE svg [<!ENTITY w '30'>]><svg width='30' height='20'>" + end);
    refused("<!-- <svg width='30' height='20'> --><svg width='30%' height='20'>" + end);
    refused("<html><svg width='30' height='20'>" + end);
    // A root element that does not fit in the bytes read is left to LunaSVG.
    refused("<svg xmlns='http://www.w3.org/2000/svg' data-long='"
            + std::string(blaze::svgHeaderBytes, 'x') + "' width='30' height='20'>" + end);
}
