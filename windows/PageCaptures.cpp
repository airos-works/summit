#include "PageCaptures.h"
#include "MainThread.h"
#include "Script.h"
#include <WebKit/WKPage.h>
#include "FileDialogs.h"
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <thread>

// engine/windows: a part of the document, in points; pixels are BGRA,
// premultiplied, at the display's scale, and gone after the call. Null: none.
extern "C" __declspec(dllimport) void WKSummitTakeSnapshot(WKPageRef, int x, int y, int width, int height, void*,
    void (*)(const uint8_t* pixels, int width, int height, int stride, void*));

namespace summit::win {
namespace capture = summit::pagecapture;

namespace {
constexpr wchar_t kWorld[] = L"summit-page-capture";
constexpr wchar_t kFailed[] = L"The page could not be captured.";

template<typename T> struct Com {
    T* object = nullptr;
    ~Com() { if (object) object->Release(); }
    T** operator&() { return &object; }
    T* operator->() const { return object; }
    operator T*() const { return object; }
};

struct Apartment {
    HRESULT entered = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(entered)) CoUninitialize(); }
};

// Empty when it fails. On a thread of its own; a few rows at a time, so that
// a long page is not in memory twice.
std::string png(const std::vector<uint8_t>& pixels, int width, int height)
{
    const Apartment apartment;
    Com<IWICImagingFactory> factory;
    Com<IStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    auto format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory.object)))
        || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))
        || FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) || FAILED(encoder->CreateNewFrame(&frame, nullptr))
        || FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(UINT(width), UINT(height)))
        || FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat24bppBGR) return {};
    constexpr int kRows = 64;
    const size_t line = (size_t(width) * 3 + 3) & ~size_t(3);
    std::vector<uint8_t> rows(line * kRows);
    for (int y = 0; y < height; y += kRows) {
        const int count = std::min(kRows, height - y);
        for (int row = 0; row < count; ++row) {
            const auto* in = pixels.data() + size_t(y + row) * size_t(width) * 4;
            auto* out = rows.data() + size_t(row) * line;
            // On white where the page has no background.
            for (int x = 0; x < width; ++x, in += 4, out += 3)
                for (int c = 0; c < 3; ++c) out[c] = uint8_t(std::min(255, in[c] + 255 - in[3]));
        }
        if (FAILED(frame->WritePixels(UINT(count), UINT(line), UINT(line * size_t(count)), rows.data()))) return {};
    }
    STATSTG size {};
    if (FAILED(frame->Commit()) || FAILED(encoder->Commit()) || FAILED(stream->Stat(&size, STATFLAG_NONAME))) return {};
    std::string data(size_t(size.cbSize.QuadPart), '\0');
    ULONG read = 0;
    if (FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr)) || FAILED(stream->Read(data.data(), ULONG(data.size()), &read)) || read != data.size()) return {};
    return data;
}

// The same as a bitmap, which most programs paste.
HGLOBAL bitmap(const std::string& data)
{
    Com<IWICImagingFactory> factory;
    Com<IWICStream> stream;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICFormatConverter> pixels;
    Com<IWICBitmapFlipRotator> flipped;
    UINT width = 0, height = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory.object)))
        || FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(data.data())), DWORD(data.size())))
        || FAILED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) || FAILED(decoder->GetFrame(0, &frame))
        || FAILED(frame->GetSize(&width, &height)) || FAILED(factory->CreateFormatConverter(&pixels))
        || FAILED(pixels->Initialize(frame, GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))
        // The bottom row comes first.
        || FAILED(factory->CreateBitmapFlipRotator(&flipped)) || FAILED(flipped->Initialize(pixels, WICBitmapTransformFlipVertical))) return nullptr;
    const size_t line = (size_t(width) * 3 + 3) & ~size_t(3), bytes = line * height;
    auto memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes);
    if (!memory) return nullptr;
    auto* header = static_cast<BITMAPINFOHEADER*>(GlobalLock(memory));
    *header = { sizeof(BITMAPINFOHEADER), LONG(width), LONG(height), 1, 24, BI_RGB, DWORD(bytes) };
    const bool copied = SUCCEEDED(flipped->CopyPixels(nullptr, UINT(line), UINT(bytes), reinterpret_cast<BYTE*>(header + 1)));
    GlobalUnlock(memory);
    if (copied) return memory;
    GlobalFree(memory);
    return nullptr;
}
}

struct PageCaptures::Job {
    int64_t tab = 0;
    Kind kind = Kind::Visible;
    bool prepared = false, picking = false; // the page has to be put back
    TranslationNotice notice;
    capture::Metrics metrics;
    capture::Display display;
    capture::Area area;
    capture::Plan plan;
    std::vector<uint8_t> pixels; // BGRA, premultiplied
    std::string png, name;
};

struct PageCaptures::Request {
    JobPointer job;
    size_t index;
};

Tab* PageCaptures::tabOf(const JobPointer& job) const
{
    auto* tab = Application::shared->findTab(job->tab);
    if (const auto done = fDone.find(job->tab); done != fDone.end() && done->second == job) return tab;
    return job == fJob && tab && tab->page ? tab : nullptr;
}

PageCaptures::JobPointer PageCaptures::jobOf(const Tab& tab) const
{
    if (fJob && fJob->tab == tab.id) return fJob;
    const auto done = fDone.find(tab.id);
    return done == fDone.end() ? nullptr : done->second;
}

std::optional<TranslationNotice> PageCaptures::notice(const Tab& tab) const
{
    const auto job = jobOf(tab);
    if (!job || job->notice.text.empty()) return {};
    return job->notice;
}

void PageCaptures::say(const JobPointer& job, std::string text, std::vector<std::pair<std::string, std::string>> buttons)
{
    job->notice.text = std::move(text);
    job->notice.buttons = std::move(buttons);
    if (auto* tab = Application::shared->findTab(job->tab)) tab->window.translationChanged(*tab);
}

void PageCaptures::restore(const JobPointer& job)
{
    auto* tab = Application::shared->findTab(job->tab);
    if (tab && tab->page && job->prepared) askWorld(*tab, kWorld, capture::kRestoreScript, {});
    if (tab && tab->page && job->picking) askWorld(*tab, kWorld, capture::kAreaStopScript, {});
    job->prepared = job->picking = false;
}

void PageCaptures::end(const JobPointer& job, const wchar_t* toast)
{
    if (job == fJob) {
        restore(job);
        fJob = nullptr;
    } else if (const auto done = fDone.find(job->tab); done != fDone.end() && done->second == job) fDone.erase(done);
    else return;
    auto* tab = Application::shared->findTab(job->tab);
    if (!tab || tab->window.closing) return;
    tab->window.translationChanged(*tab);
    if (toast && tab->window.tab() == tab) tab->window.showToast(toast);
}

void PageCaptures::left(const Tab& tab)
{
    if (fJob && fJob->tab == tab.id) end(JobPointer(fJob));
}

void PageCaptures::tidy()
{
    if (fJob && !Application::shared->findTab(fJob->tab)) fJob = nullptr;
    std::erase_if(fDone, [](const auto& done) { return !Application::shared->findTab(done.first); });
}

void PageCaptures::later(const JobPointer& job, unsigned milliseconds, std::function<void()> run)
{
    std::thread([this, job, milliseconds, run = std::move(run)]() mutable {
        Sleep(milliseconds);
        onMain([this, job, run = std::move(run)] { if (tabOf(job)) run(); });
    }).detach();
}

void PageCaptures::evaluate(const JobPointer& job, const char* script, Step next)
{
    auto* tab = tabOf(job);
    if (!tab) return;
    // Some answer true or false: as text.
    askWorld(*tab, kWorld, "String(" + std::string(script) + "\n)", [this, job, next = std::move(next)](Tab&, std::optional<std::string> answer) {
        if (!tabOf(job)) return;
        if (answer) next(*answer);
        else end(job, kFailed);
    });
}

void PageCaptures::start(Tab& tab, Kind kind)
{
    if (fJob) end(JobPointer(fJob));
    if (!tab.page) return;
    fDone.erase(tab.id);
    auto job = fJob = std::make_shared<Job>();
    job->tab = tab.id;
    job->kind = kind;
    const auto now = std::time(nullptr);
    std::tm local {};
    localtime_s(&local, &now);
    job->name = capture::FileName(tab.record.title, tab.record.url, local);
    switch (kind) {
    case Kind::Visible: measure(job); break;
    case Kind::Page:
        job->prepared = true;
        say(job, "Capturing page…", { { "Cancel", "cancel" } });
        prepare(job);
        break;
    case Kind::Area:
        job->picking = true;
        say(job, capture::kAreaHint, { { "Cancel", "cancel" } });
        SetFocus(tab.keys());
        evaluate(job, capture::kAreaStartScript, [this, job](const std::string&) { pollArea(job); });
        break;
    }
}

void PageCaptures::prepare(const JobPointer& job)
{
    evaluate(job, capture::kPrepareScript, [this, job](const std::string& more) {
        if (more == "true") later(job, 60, [this, job] { prepare(job); });
        else evaluate(job, capture::kHideFixedScript, [this, job](const std::string&) { measure(job); });
    });
}

void PageCaptures::pollArea(const JobPointer& job)
{
    evaluate(job, capture::kAreaScript, [this, job](const std::string& answer) {
        job->area = capture::ParseArea(answer);
        switch (job->area.state) {
        case capture::Area::State::Picking: later(job, 100, [this, job] { pollArea(job); }); break;
        case capture::Area::State::Taken:
            job->picking = false;
            measure(job);
            break;
        case capture::Area::State::Cancelled: end(job); break;
        }
    });
}

void PageCaptures::measure(const JobPointer& job)
{
    evaluate(job, capture::kMetricsScript, [this, job](const std::string& answer) {
        const auto metrics = capture::ParseMetrics(answer);
        auto& tab = *tabOf(job);
        if (!metrics) return end(job, kFailed);
        job->metrics = *metrics;
        job->display = { tab.window.app.profile.zoomTextOnly ? 1 : tab.zoom, tab.window.dpi / 96. };
        if (job->kind == Kind::Page && !metrics->scrollsInside) job->plan = capture::PlanFullPage(*metrics, job->display);
        else {
            const auto tile = job->kind == Kind::Area ? capture::AreaTile(job->area, *metrics, job->display) : capture::VisibleTile(*metrics, job->display);
            job->plan.tiles = { tile };
            job->plan.pixelWidth = int(std::lround(tile.width * job->display.scale));
            job->plan.pixelHeight = int(std::lround(tile.height * job->display.scale));
        }
        if (job->plan.tiles.empty() || job->plan.pixelWidth <= 0 || job->plan.pixelHeight <= 0) return end(job, L"This page cannot be captured.");
        if (job->plan.tooTall) say(job, capture::Message(job->plan), { { "Capture first part", "part" }, { "Cancel", "cancel" } });
        else take(job);
    });
}

void PageCaptures::take(const JobPointer& job)
{
    try {
        job->pixels.assign(size_t(job->plan.pixelWidth) * size_t(job->plan.pixelHeight) * 4, 0xff);
    } catch (const std::bad_alloc&) {
        return end(job, L"There is not enough memory for a picture of this page.");
    }
    takeTile(job, 0);
}

void PageCaptures::takeTile(const JobPointer& job, size_t index)
{
    auto* tab = tabOf(job);
    if (!tab) return;
    const auto& tile = job->plan.tiles[index];
    WKSummitTakeSnapshot(tab->page, tile.x, tile.y, tile.width, tile.height, new Request { job, index }, picture);
}

void PageCaptures::picture(const uint8_t* pixels, int width, int height, int stride, void* context)
{
    const std::unique_ptr<Request> request(static_cast<Request*>(context));
    if (auto* app = Application::shared; app && app->captures) app->captures->taken(request->job, request->index, pixels, width, height, stride);
}

void PageCaptures::taken(const JobPointer& job, size_t index, const uint8_t* pixels, int width, int height, int stride)
{
    if (!tabOf(job)) return;
    if (!pixels || stride < width * 4) return end(job, kFailed);
    const auto& tile = job->plan.tiles[index];
    const int rows = std::min({ height, job->plan.pixelHeight - tile.pixelY, int(std::lround(tile.height * job->display.scale)) });
    const int columns = std::min(width, job->plan.pixelWidth);
    for (int row = 0; row < rows && columns > 0; ++row)
        std::copy_n(pixels + size_t(row) * size_t(stride), size_t(columns) * 4, job->pixels.data() + size_t(tile.pixelY + row) * size_t(job->plan.pixelWidth) * 4);
    if (index + 1 == job->plan.tiles.size()) encode(job);
    else takeTile(job, index + 1);
}

void PageCaptures::encode(const JobPointer& job)
{
    // The page is itself again while the picture is made.
    restore(job);
    std::thread([this, job] {
        job->png = png(job->pixels, job->plan.pixelWidth, job->plan.pixelHeight);
        std::vector<uint8_t>().swap(job->pixels);
        onMain([this, job] {
            if (!tabOf(job)) return;
            if (job->png.empty()) return end(job, kFailed);
            fDone[job->tab] = job;
            fJob = nullptr;
            say(job, "Captured " + std::to_string(job->plan.pixelWidth) + " × " + std::to_string(job->plan.pixelHeight) + " pixels.",
                { { "Save…", "save" }, { "Copy", "copy" }, { "Close", "cancel" } });
        });
    }).detach();
}

void PageCaptures::command(const Tab& tab, const std::string& id)
{
    const auto job = jobOf(tab);
    if (!job) return;
    if (id == "cancel") end(job);
    else if (id == "save") save(job);
    else if (id == "copy") copy(job);
    else if (id == "part") {
        say(job, "Capturing page…", { { "Cancel", "cancel" } });
        take(job);
    }
}

bool PageCaptures::escape(const Tab& tab)
{
    const JobPointer job(fJob);
    if (!job || job->tab != tab.id) return false;
    end(job);
    return true;
}

void PageCaptures::copy(const JobPointer& job)
{
    auto* tab = tabOf(job);
    if (!tab) return;
    bool copied = false;
    auto dib = bitmap(job->png);
    if (OpenClipboard(tab->window.hwnd)) {
        EmptyClipboard();
        if (auto memory = GlobalAlloc(GMEM_MOVEABLE, job->png.size())) {
            std::copy(job->png.begin(), job->png.end(), static_cast<char*>(GlobalLock(memory)));
            GlobalUnlock(memory);
            copied = SetClipboardData(RegisterClipboardFormatW(L"PNG"), memory);
            if (!copied) GlobalFree(memory);
        }
        if (dib && SetClipboardData(CF_DIB, dib)) {
            dib = nullptr;
            copied = true;
        }
        CloseClipboard();
    }
    if (dib) GlobalFree(dib);
    if (copied) end(job, L"Copied the picture.");
    else tab->window.showToast(L"The picture could not be copied.");
}

void PageCaptures::save(const JobPointer& job)
{
    auto* tab = tabOf(job);
    if (!tab) return;
    auto name = wide(job->name);
    name.resize(32768);
    PWSTR folder = nullptr;
    SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &folder);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = tab->window.hwnd;
    panel.lpstrInitialDir = folder;
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrFilter = L"PNG picture\0*.png\0";
    panel.lpstrDefExt = L"png";
    panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
    const auto chosen = chooseFiles(panel, Choose::Save, tab->window.privateMode);
    CoTaskMemFree(folder);
    tab = tabOf(job); // the dialog ran the message loop
    if (chosen.empty() || !tab) return;
    const auto path = chosen.front().wstring();
    FILE* file = _wfopen(path.c_str(), L"wb");
    bool written = file && std::fwrite(job->png.data(), 1, job->png.size(), file) == job->png.size();
    if (file && std::fclose(file)) written = false;
    if (!written) {
        tab->window.showToast(L"The picture could not be saved there.");
        return;
    }
    auto& window = tab->window;
    end(job);
    window.showToast(L"Saved " + fs::path(path).filename().wstring(), L"Show in folder", [path] {
        if (auto* item = ILCreateFromPathW(path.c_str())) {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
        }
    });
}

void Window::capturePage(unsigned id)
{
    if (!tab() || !tab()->page || tab()->popped || tab()->failed) return;
    if (!app.captures) app.captures = std::make_unique<PageCaptures>();
    showBars();
    app.captures->start(*tab(), id == CaptureVisible ? PageCaptures::Kind::Visible : id == CapturePage ? PageCaptures::Kind::Page : PageCaptures::Kind::Area);
}
}
