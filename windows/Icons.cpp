#include "Browser.h"
#include "core/Favicon.h"
#include "core/TabOrganizer.h"
#include <fstream>
#include <set>
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl/client.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <WebKit/WKMutableDictionary.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKString.h>

// The strip's site icons. The page fetches and draws its own icon, so that
// images are decoded in its sandboxed process; the browser gets pixels. They
// are kept per site or program in memory, and for ordinary windows on disk too.
namespace summit::win {
namespace {
constexpr int kSide = 64;
constexpr size_t kBytes = kSide * kSide * 4;

struct SiteIcon {
    uint64_t used = 0;
    std::vector<uint8_t> pixels; // straight RGBA, kSide square
    std::map<int, HBITMAP> bitmaps;
};
struct IconCache {
    std::map<std::string, SiteIcon> icons;
    std::set<std::string> tried, asked;
    uint64_t generation = 0;
    uint64_t clock = 0;
    void clear();
    SiteIcon* remember(const std::string&, std::vector<uint8_t>&&);
};
IconCache ordinary, temporary;
unsigned writes = 0;
fs::path folder;

const char* kScript = R"JS(
const side = 64;
const candidates = [...document.querySelectorAll('link[rel~="icon" i][href]')].map(link => {
    const size = Math.max(0, ...[...(link.sizes || [])].map(s => parseInt(s) || 0));
    const svg = /svg/.test(link.type) || /\.svg(\?|$)/.test(link.href);
    return { url: link.href, svg, score: svg ? 64 : size >= 32 ? 200 - Math.min(size, 180) : size || 16 };
}).sort((a, b) => b.score - a.score).slice(0, 3);
if (/^https?:$/.test(location.protocol)) candidates.push({ url: new URL('/favicon.ico', location.href).href });
for (const candidate of candidates) {
    try {
        const reply = await fetch(candidate.url, { credentials: 'omit', cache: 'force-cache', signal: AbortSignal.timeout(8000) });
        if (!reply.ok) continue;
        const blob = await reply.blob();
        if (!blob.size || blob.size > 1048576) continue;
        let image;
        try { image = await createImageBitmap(blob); }
        catch {
            image = new Image(side, side);
            const url = URL.createObjectURL(blob);
            image.src = url;
            try { await image.decode(); } finally { URL.revokeObjectURL(url); }
        }
        const width = image.naturalWidth || image.width || side, height = image.naturalHeight || image.height || side;
        const scale = side / Math.max(width, height);
        const canvas = new OffscreenCanvas(side, side), context = canvas.getContext('2d');
        context.imageSmoothingQuality = 'high';
        context.drawImage(image, (side - width * scale) / 2, (side - height * scale) / 2, width * scale, height * scale);
        const data = context.getImageData(0, 0, side, side).data;
        let any = false, text = '';
        for (let i = 3; i < data.length; i += 4) if (data[i]) { any = true; break; }
        if (!any) continue;
        for (let i = 0; i < data.length; i += 4096) text += String.fromCharCode(...data.subarray(i, i + 4096));
        return btoa(text);
    } catch { }
}
return '';
)JS";

void drop(SiteIcon& icon)
{
    for (auto& [side, bitmap] : icon.bitmaps) DeleteObject(bitmap);
    icon.bitmaps.clear();
}

HBITMAP bitmapFrom(const Image& image)
{
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), image.width, -image.height, 1, 32, BI_RGB };
    void* bits = nullptr;
    auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) return nullptr;
    auto* out = static_cast<uint8_t*>(bits);
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
        const unsigned alpha = image.rgba[i + 3];
        out[i] = uint8_t(image.rgba[i + 2] * alpha / 255);
        out[i + 1] = uint8_t(image.rgba[i + 1] * alpha / 255);
        out[i + 2] = uint8_t(image.rgba[i] * alpha / 255);
        out[i + 3] = uint8_t(alpha);
    }
    return bitmap;
}

// A coloured square with a letter (or the tab's own icon) for a site
// without an icon, drawn at four times the size for smooth corners.
HBITMAP drawn(const std::wstring& text, COLORREF back, bool plain, int side)
{
    const int large = side * 4;
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), large, -large, 1, 32, BI_RGB };
    void* bits = nullptr;
    auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) return nullptr;
    auto dc = CreateCompatibleDC(nullptr);
    auto old = SelectObject(dc, bitmap);
    // GDI leaves alpha alone: the text's coverage is its brightness on black.
    RECT whole { 0, 0, large, large };
    auto font = CreateFontW(-large * (plain ? 80 : text.size() > 1 ? 52 : 68) / 100, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, plain ? L"Segoe UI Emoji" : L"Segoe UI");
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextW(dc, text.c_str(), -1, &whole, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    GdiFlush();
    Image image { large, large, std::vector<uint8_t>(size_t(large) * large * 4) };
    const auto* in = static_cast<const uint8_t*>(bits);
    const int radius = large / 5;
    for (int y = 0; y < large; ++y)
        for (int x = 0; x < large; ++x) {
            const auto at = size_t(y * large + x) * 4;
            const int cover = in[at + 1];
            auto* out = &image.rgba[at];
            const int dx = std::max({ radius - x, x - (large - 1 - radius), 0 }), dy = std::max({ radius - y, y - (large - 1 - radius), 0 });
            const COLORREF base = plain ? back : mix(back, RGB(255, 255, 255), cover * 100 / 255);
            out[0] = GetRValue(base);
            out[1] = GetGValue(base);
            out[2] = GetBValue(base);
            out[3] = plain ? uint8_t(cover) : dx * dx + dy * dy <= radius * radius ? 255 : 0;
        }
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(font);
    DeleteObject(bitmap);
    return bitmapFrom(ScaleImage(image, side));
}

// An emoji in its own colours, which GDI cannot draw.
HBITMAP colored(const std::wstring& text, int side)
{
    static ID2D1Factory* factory = [] {
        ID2D1Factory* made = nullptr;
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &made);
        return made;
    }();
    static IDWriteFactory* writer = [] {
        IDWriteFactory* made = nullptr;
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&made));
        return made;
    }();
    if (!factory || !writer) return nullptr;
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB };
    void* bits = nullptr;
    auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) return nullptr;
    auto dc = CreateCompatibleDC(nullptr);
    auto old = SelectObject(dc, bitmap);
    ID2D1DCRenderTarget* target = nullptr;
    IDWriteTextFormat* format = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    const auto look = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    const RECT whole { 0, 0, side, side };
    bool drawn = SUCCEEDED(factory->CreateDCRenderTarget(&look, &target)) && SUCCEEDED(target->BindDC(dc, &whole))
        && SUCCEEDED(writer->CreateTextFormat(L"Segoe UI Emoji", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, float(side) * .78f, L"", &format))
        && SUCCEEDED(target->CreateSolidColorBrush(D2D1::ColorF(.5f, .5f, .5f), &brush));
    if (drawn) {
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0, 0, 0, 0));
        target->DrawText(text.c_str(), UINT32(text.size()), format, D2D1::RectF(0, 0, float(side), float(side)), brush,
            D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        drawn = SUCCEEDED(target->EndDraw());
    }
    for (IUnknown* one : { static_cast<IUnknown*>(brush), static_cast<IUnknown*>(format), static_cast<IUnknown*>(target) }) if (one) one->Release();
    SelectObject(dc, old);
    DeleteDC(dc);
    if (drawn) return bitmap;
    DeleteObject(bitmap);
    return nullptr;
}

void IconCache::clear()
{
    ++generation;
    for (auto& [key, icon] : icons) drop(icon);
    icons.clear();
    tried.clear();
    asked.clear();
}

SiteIcon* IconCache::remember(const std::string& key, std::vector<uint8_t>&& pixels)
{
    // A menu can still hold a borrowed bitmap. Defer eviction until it closes.
    GUITHREADINFO info { sizeof(info) };
    const bool inMenu = GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & GUI_INMENUMODE);
    if (icons.size() >= 512 && !icons.contains(key)) {
        if (inMenu) return nullptr;
        auto oldest = std::ranges::min_element(icons, {}, [](const auto& item) { return item.second.used; });
        tried.erase(oldest->first);
        asked.erase(oldest->first);
        drop(oldest->second);
        icons.erase(oldest);
    }
    auto& icon = icons[key];
    if (inMenu && !icon.bitmaps.empty()) return nullptr;
    drop(icon);
    icon.pixels = std::move(pixels);
    icon.used = ++clock;
    return &icon;
}

// Keep the newest 2,048 icons (32 MiB of pixels), with their exported PNGs.
// Scan at startup and in batches so a navigation rarely needs a directory walk.
void trimFiles()
{
    if (folder.empty()) return;
    std::error_code error;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        if (it->path().extension() != L".rgba") continue;
        std::error_code failed;
        auto time = it->last_write_time(failed);
        if (!failed) files.emplace_back(time, it->path());
    }
    if (files.size() <= 2048) return;
    std::sort(files.begin(), files.end());
    for (size_t i = 0; i < files.size() - 2048; ++i) {
        auto& path = files[i].second;
        fs::remove(path, error);
        fs::remove(path.replace_extension(L".png"), error);
    }
}

struct Request { int64_t tab; std::string key; IconCache& cache; uint64_t generation; };

}

void startIcons(const fs::path& directory)
{
    folder = directory;
    trimFiles();
}

void forgetPrivateIcons() { temporary.clear(); }

void forgetIcons()
{
    ordinary.clear();
    forgetPrivateIcons();
    std::error_code error;
    if (!folder.empty()) fs::remove_all(folder, error);
}

void requestIcon(Tab& tab)
{
    const auto key = FaviconKey(tab.record.url);
    // Tor windows ask for nothing the page did not.
    if (key.empty() || !tab.page || tab.window.tor) return;
    auto& cache = tab.unrecorded() ? temporary : ordinary;
    if (cache.asked.size() >= 2048) cache.asked.clear();
    if (!cache.asked.insert(key).second) return;
    auto* request = new Request { tab.id, key, cache, cache.generation };
    auto arguments = adopt(WKMutableDictionaryCreate());
    WKPageCallAsyncJavaScriptWithoutUserGesture(tab.page, wkString(wide(kScript)).get(), arguments.get(), nullptr, request,
        [](WKTypeRef result, WKErrorRef error, void* data) {
            std::unique_ptr<Request> request(static_cast<Request*>(data));
            auto& cache = request->cache;
            if (request->generation != cache.generation) return;
            auto* tab = tabWithID(request->tab);
            if (!tab || tab->unrecorded() != (&cache == &temporary) || FaviconKey(tab->record.url) != request->key) {
                cache.asked.erase(request->key);
                return;
            }
            if (error || !result || WKGetTypeID(result) != WKStringGetTypeID()) return;
            const auto text = string(static_cast<WKStringRef>(result));
            std::vector<uint8_t> pixels(kBytes);
            DWORD size = kBytes;
            if (text.empty() || text.size() > kBytes * 2 || !CryptStringToBinaryW(text.c_str(), DWORD(text.size()), CRYPT_STRING_BASE64,
                    pixels.data(), &size, nullptr, nullptr) || size != kBytes) return;
            auto* icon = cache.remember(request->key, std::move(pixels));
            if (!icon) {
                cache.asked.erase(request->key);
                return;
            }
            // Asked for again, and kept, when the person goes there.
            const bool quiet = tab->quiet.Quiet();
            if (quiet) cache.asked.erase(request->key);
            if (&cache == &ordinary && !folder.empty() && !quiet) {
                std::error_code failed;
                fs::create_directories(folder, failed);
                std::ofstream file(folder / (wide(request->key) + L".rgba"), std::ios::binary | std::ios::trunc);
                file.write(reinterpret_cast<const char*>(icon->pixels.data()), std::streamsize(icon->pixels.size()));
                file.close();
                if (++writes >= 64) {
                    writes = 0;
                    trimFiles();
                }
            }
            InvalidateRect(tab->window.hwnd, nullptr, FALSE);
        });
}

HBITMAP siteIcon(const std::string& url, int side, bool privateMode)
{
    const auto key = FaviconKey(url);
    if (key.empty()) return nullptr;
    // An icon a private window fetched is not looked up on disk or kept there.
    auto& cache = privateMode ? temporary : ordinary;
    auto& icons = cache.icons;
    if (cache.tried.size() >= 2048) cache.tried.clear();
    if (!privateMode && !icons.contains(key) && cache.tried.insert(key).second && !folder.empty()) {
        std::ifstream file(folder / (wide(key) + L".rgba"), std::ios::binary);
        std::vector<uint8_t> pixels(kBytes);
        if (file.read(reinterpret_cast<char*>(pixels.data()), std::streamsize(pixels.size()))) {
            if (!cache.remember(key, std::move(pixels))) cache.tried.erase(key);
        }
    }
    const auto it = icons.find(key);
    if (it == icons.end()) return nullptr;
    it->second.used = ++cache.clock;
    auto& bitmap = it->second.bitmaps[side];
    if (!bitmap) bitmap = bitmapFrom(ScaleImage({ kSide, kSide, it->second.pixels }, side));
    return bitmap;
}

bool savePicture(HICON icon, HBITMAP bitmap, const std::wstring& path)
{
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    Microsoft::WRL::ComPtr<IWICBitmap> source;
    Microsoft::WRL::ComPtr<IWICStream> stream;
    Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
    Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))
        && SUCCEEDED(icon ? factory->CreateBitmapFromHICON(icon, &source) : factory->CreateBitmapFromHBITMAP(bitmap, nullptr, WICBitmapUsePremultipliedAlpha, &source))
        && SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))
        && SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
        && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->WriteSource(source.Get(), nullptr))
        && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

std::wstring siteIconFile(const std::string& url)
{
    const auto icon = folder.empty() ? nullptr : siteIcon(url, kSide, false);
    const auto path = (folder / (wide(FaviconKey(url)) + L".png")).wstring();
    return icon && savePicture(nullptr, icon, path) ? path : std::wstring();
}

HBITMAP chosenIcon(const std::string& icon, int side)
{
    static std::map<std::pair<std::string, int>, HBITMAP> kept;
    if (kept.size() > 300) {
        for (auto& [key, bitmap] : kept) DeleteObject(bitmap);
        kept.clear();
    }
    auto& bitmap = kept[{ icon, side }];
    if (bitmap) return bitmap;
    const auto text = wide(icon);
    // Symbols and surrogates, not the letters of East Asian scripts.
    if (std::ranges::any_of(text, [](wchar_t c) { return (c >= 0x2000 && c < 0x3040) || (c >= 0xD800 && c < 0xF900); })) bitmap = colored(text, side);
    if (!bitmap) bitmap = drawn(text, RGB(70, 105, 115), false, side);
    return bitmap;
}

HBITMAP icon(Tab& tab, int side)
{
    if (!tab.record.tabIcon.empty()) return chosenIcon(tab.record.tabIcon, side);
    return pageIcon(tab.record.url, side, tab.unrecorded());
}

HBITMAP pageIcon(const std::string& url, int side, bool privateMode)
{
    static std::map<std::string, HBITMAP> letters;
    if (letters.size() > 300) {
        for (auto& [text, bitmap] : letters) DeleteObject(bitmap);
        letters.clear();
    }
    auto draw = [&](const std::string& text, COLORREF back, bool plain) {
        auto& bitmap = letters[text + ":" + std::to_string(back) + ":" + std::to_string(side)];
        if (!bitmap) bitmap = drawn(wide(text), back, plain, side);
        return bitmap;
    };
    const auto key = FaviconKey(url);
    if (key.empty()) return nullptr;
    if (auto kept = siteIcon(url, side, privateMode)) return kept;
    static constexpr COLORREF palette[] = { RGB(32, 110, 160), RGB(150, 70, 120), RGB(40, 125, 90), RGB(170, 90, 40),
        RGB(95, 85, 170), RGB(160, 60, 60), RGB(70, 105, 115), RGB(115, 100, 40) };
    const auto name = SiteName(url);
    unsigned hash = 0;
    for (unsigned char c : name) hash = hash * 31 + c;
    std::string letter = name.empty() ? "?" : name.substr(0, 1);
    return draw(letter, palette[hash % std::size(palette)], false);
}
}
