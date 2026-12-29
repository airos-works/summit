#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// Straight (not premultiplied) 8-bit RGBA, top row first.
struct Image {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
    bool Empty() const { return width <= 0 || height <= 0; }
};

// WebKit on Linux supplies premultiplied BGRA rows, sometimes padded.
struct BGRAIcon {
    int width = 0, height = 0, stride = 0;
    std::vector<uint8_t> pixels;
    bool empty() const { return pixels.empty(); }
};
// Copy only the active pixels, fitting a large icon into a square of at
// most maxSize pixels per side without first copying the full source.
BGRAIcon FitIcon(const uint8_t* data, size_t bytes, int width, int height, size_t stride, int maxSize);

enum class IcoEntryKind { None, PNG, DIB };
struct IcoEntry {
    IcoEntryKind kind = IcoEntryKind::None;
    std::string_view bytes;
    int width = 0, height = 0;
};

bool IsIco(std::string_view data);
// The entry closest to wanted pixels (preferring larger over smaller, then
// deeper colour). PNG entries still need an image decoder.
IcoEntry SelectIcoEntry(std::string_view data, int wanted = 32);
// Decodes an uncompressed 1/4/8/16/24/32-bit DIB from an .ico, including colour and transparency masks.
bool DecodeDIB(std::string_view dib, Image& out);
// Whether the data is an SVG image (an <svg> element near the start).
bool IsSvg(std::string_view data);
// Draws an SVG image into a size x size square (keeping its aspect ratio,
// centred); false for one that cannot be read or draws nothing.
bool RasterizeSvg(std::string_view data, int size, Image& out);
// Fits the image into a size x size square (keeping its aspect ratio,
// centred) by area averaging.
Image ScaleImage(const Image& image, int size);
// An uncompressed (stored-deflate) RGBA PNG; small icons need nothing better.
std::string EncodePNG(const Image& image);
std::string Base64(std::string_view data);
// The lowercase host of an http(s) URL, or empty. The result only contains
// [a-z0-9.-_] so it is also a file name.
std::string FaviconHost(std::string_view url);
// What a page's icon is cached under: its host, and for the programs of
// docs.google.com, which have different icons, a name of their own below it
// (document.docs.google.com). The site of the name is always the page's.
std::string FaviconKey(std::string_view url);
}
