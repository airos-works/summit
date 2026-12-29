// PrintDlgExW is only declared when COM is known before commdlg.h.
#include <windows.h>
#include <objbase.h>

#include "Browser.h"
#include "DialogLook.h"
#include "Downloads.h"
#include "FileDialogs.h"
#include "MainThread.h"
#include "SavePage.h"
#include "Script.h"
#include "core/PrintPaper.h"
#include <WebKit/WKFrame.h>
#include <WebKit/WKPage.h>
#include <commdlg.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <documenttarget.h>
#include <dxgi.h>
#include <prntvpt.h>
#include <roapi.h>
#include <shcore.h>
#include <shlwapi.h>
#include <thread>
#include <wincodec.h>
#include <windows.data.pdf.h>
#include <windows.data.pdf.interop.h>
#include <windows.foundation.h>
#include <windows.storage.streams.h>
#include <winspool.h>
#include <wrl.h>

// Print and Save as PDF (#934). The engine lays the page out for the paper and
// gives it as a PDF, in memory; Windows' own PDF renderer sends that to the
// printer. No temporary file, so a private window leaves none.
extern "C" __declspec(dllimport) void WKSummitPrintToPDF(WKPageRef, WKFrameRef, double width, double height, double top, double right, double bottom, double left,
    bool backgrounds, void* context, void (*)(const uint8_t* data, size_t size, uint32_t pageCount, void* context));

namespace summit::win {
namespace {
using Microsoft::WRL::ComPtr;
namespace Pdf = ABI::Windows::Data::Pdf;
namespace Foundation = ABI::Windows::Foundation;

constexpr double kPointsPerInch = 72, kMargin = 36;

constexpr HRESULT kNoRenderer = __HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);

struct Paper {
    double width = 595.28, height = 841.89; // A4
    double top = kMargin, right = kMargin, bottom = kMargin, left = kMargin;
};

// The paper a page asks for (@page { size: … }), in points: what the dialog
// starts with, and the paper of Save as PDF. The dialog's choice decides.
struct PageSize { double width = 0, height = 0; };

// What the person chose in Windows' dialog.
struct Job {
    std::wstring printer, port, title;
    std::vector<BYTE> mode; // DEVMODEW
    std::vector<std::pair<DWORD, DWORD>> pages; // empty: all
    fs::path file; // for a printer that makes files
    std::string pdf;
};

// US Letter where Windows says so.
Paper usualPaper()
{
    Paper paper;
    wchar_t size[8] = {};
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IPAPERSIZE, size, 8) && !wcscmp(size, L"1")) {
        paper.width = 612;
        paper.height = 792;
    }
    return paper;
}

Paper paperFor(const std::optional<PageSize>& size)
{
    auto paper = usualPaper();
    if (size) {
        paper.width = size->width;
        paper.height = size->height;
    }
    return paper;
}

// The chosen paper with half-inch margins, or the printer's own where it needs more.
Paper paperOf(HDC dc)
{
    Paper paper;
    const double x = GetDeviceCaps(dc, LOGPIXELSX) / kPointsPerInch, y = GetDeviceCaps(dc, LOGPIXELSY) / kPointsPerInch;
    const double width = GetDeviceCaps(dc, PHYSICALWIDTH), height = GetDeviceCaps(dc, PHYSICALHEIGHT);
    if (x <= 0 || y <= 0 || width <= 0 || height <= 0) return usualPaper();
    const double left = GetDeviceCaps(dc, PHYSICALOFFSETX), top = GetDeviceCaps(dc, PHYSICALOFFSETY);
    paper.width = width / x;
    paper.height = height / y;
    paper.left = std::max(kMargin, left / x);
    paper.top = std::max(kMargin, top / y);
    paper.right = std::max(kMargin, (width - left - GetDeviceCaps(dc, HORZRES)) / x);
    paper.bottom = std::max(kMargin, (height - top - GetDeviceCaps(dc, VERTRES)) / y);
    return paper;
}

#define CHECK(expression) \
    if (const HRESULT result = (expression); FAILED(result)) return result

// The dialog's choices (paper, copies, colour, both sides) as a print ticket.
HRESULT ticketOf(const Job& job, ComPtr<IStream>& ticket)
{
    if (job.mode.empty()) return S_OK;
    HPTPROVIDER provider = nullptr;
    CHECK(PTOpenProvider(job.printer.c_str(), 1, &provider));
    HRESULT result = CreateStreamOnHGlobal(nullptr, TRUE, &ticket);
    if (SUCCEEDED(result))
        result = PTConvertDevModeToPrintTicket(provider, ULONG(job.mode.size()), reinterpret_cast<DEVMODEW*>(const_cast<BYTE*>(job.mode.data())), kPTJobScope, ticket.Get());
    PTCloseProvider(provider);
    if (SUCCEEDED(result)) result = ticket->Seek({}, STREAM_SEEK_SET, nullptr);
    return result;
}

// In Windows since 8.1. Looked up here, so that a Windows without it still
// starts Summit; there, printing says why it cannot, and Save as PDF works.
const auto createRenderer = [](IDXGIDevice* device, IPdfRendererNative** renderer) -> HRESULT {
    const auto library = LoadLibraryExW(L"windows.data.pdf.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto create = library ? reinterpret_cast<decltype(&PdfCreateRenderer)>(GetProcAddress(library, "PdfCreateRenderer")) : nullptr;
    return create ? create(device, renderer) : kNoRenderer;
};

HRESULT openPDF(const std::string& bytes, ComPtr<Pdf::IPdfDocument>& document)
{
    ComPtr<IStream> memory;
    memory.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), UINT(bytes.size())));
    if (!memory) return E_OUTOFMEMORY;
    ComPtr<ABI::Windows::Storage::Streams::IRandomAccessStream> stream;
    CHECK(CreateRandomAccessStreamOverStream(memory.Get(), BSOS_DEFAULT, IID_PPV_ARGS(&stream)));
    ComPtr<Pdf::IPdfDocumentStatics> documents;
    CHECK(RoGetActivationFactory(Microsoft::WRL::Wrappers::HStringReference(RuntimeClass_Windows_Data_Pdf_PdfDocument).Get(), IID_PPV_ARGS(&documents)));
    ComPtr<Foundation::IAsyncOperation<Pdf::PdfDocument*>> loading;
    CHECK(documents->LoadFromStreamAsync(stream.Get(), &loading));
    ComPtr<IAsyncInfo> state;
    CHECK(loading.As(&state));
    AsyncStatus status = AsyncStatus::Started;
    while (SUCCEEDED(state->get_Status(&status)) && status == AsyncStatus::Started) Sleep(5);
    return loading->GetResults(&document);
}

HRESULT printPages(const Job& job)
{
    ComPtr<Pdf::IPdfDocument> document;
    CHECK(openPDF(job.pdf, document));
    UINT32 count = 0;
    CHECK(document->get_PageCount(&count));

    ComPtr<ID3D11Device> d3d;
    HRESULT made = E_FAIL;
    for (const auto driver : { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP })
        if (FAILED(made))
            made = D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
    CHECK(made);
    ComPtr<IDXGIDevice> dxgi;
    CHECK(d3d.As(&dxgi));
    ComPtr<ID2D1Factory1> factory;
    CHECK(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, IID_PPV_ARGS(&factory)));
    ComPtr<ID2D1Device> device;
    CHECK(factory->CreateDevice(dxgi.Get(), &device));
    ComPtr<ID2D1DeviceContext> context;
    CHECK(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &context));
    ComPtr<IPdfRendererNative> renderer;
    CHECK(createRenderer(dxgi.Get(), &renderer));
    ComPtr<IWICImagingFactory> images;
    CHECK(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&images)));

    ComPtr<IStream> ticket, file;
    CHECK(ticketOf(job, ticket));
    if (!job.file.empty())
        CHECK(SHCreateStreamOnFileEx(job.file.c_str(), STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &file));
    ComPtr<IPrintDocumentPackageTargetFactory> targets;
    CHECK(CoCreateInstance(__uuidof(PrintDocumentPackageTargetFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&targets)));
    ComPtr<IPrintDocumentPackageTarget> target;
    CHECK(targets->CreateDocumentPackageTargetForPrintJob(job.printer.c_str(), job.title.c_str(), file.Get(), ticket.Get(), &target));
    const D2D1_PRINT_CONTROL_PROPERTIES properties { D2D1_PRINT_FONT_SUBSET_MODE_DEFAULT, 300, D2D1_COLOR_SPACE_SRGB };
    ComPtr<ID2D1PrintControl> control;
    CHECK(device->CreatePrintControl(images.Get(), target.Get(), &properties, &control));

    const auto add = [&](UINT32 number) -> HRESULT {
        ComPtr<Pdf::IPdfPage> page;
        CHECK(document->GetPage(number, &page));
        Foundation::Size size;
        CHECK(page->get_Size(&size));
        ComPtr<ID2D1CommandList> list;
        CHECK(context->CreateCommandList(&list));
        context->SetTarget(list.Get());
        context->BeginDraw();
        const HRESULT drawn = renderer->RenderPageToDeviceContext(page.Get(), context.Get(), nullptr);
        CHECK(context->EndDraw());
        CHECK(drawn);
        CHECK(list->Close());
        return control->AddPage(list.Get(), D2D1::SizeF(size.Width, size.Height), nullptr);
    };
    HRESULT result = S_OK;
    auto ranges = job.pages;
    if (ranges.empty()) ranges.emplace_back(1, count);
    for (const auto& [first, last] : ranges)
        for (auto number = std::max<DWORD>(1, first); SUCCEEDED(result) && number <= std::min<DWORD>(last, count); ++number)
            result = add(number - 1);
    if (FAILED(result)) {
        target->Cancel();
        return result;
    }
    return control->Close();
}
#undef CHECK

void tellWindow(HWND owner, const std::wstring& text)
{
    if (!Application::shared) return;
    for (const auto& window : Application::shared->windows)
        if (window->hwnd == owner && !window->closing) window->showToast(text.c_str());
}

void start(HWND owner, Job job)
{
    // One after the other; Summit's end waits for the page on its way to the printer.
    static std::jthread worker;
    worker = std::jthread([owner, job = std::move(job)](std::stop_token) {
        const bool ready = SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED));
        const HRESULT result = printPages(job);
        if (ready) RoUninitialize();
        if (FAILED(result)) {
            // An unfinished file is of no use.
            if (!job.file.empty()) DeleteFileW(job.file.c_str());
            onMain([owner, missing = result == kNoRenderer || result == REGDB_E_CLASSNOTREG] {
                tellWindow(owner, missing ? L"This Windows has no PDF renderer, so Summit cannot print. Save as PDF works." : L"The page could not be printed.");
            });
        }
    });
}

// What the last dialog in this run ended with, for the next one.
HGLOBAL lastMode, lastNames;

std::vector<BYTE> copyOf(HGLOBAL memory, size_t size)
{
    std::vector<BYTE> bytes;
    if (const auto* data = static_cast<const BYTE*>(GlobalLock(memory))) {
        bytes.assign(data, data + std::min<size_t>(size, GlobalSize(memory)));
        GlobalUnlock(memory);
    }
    return bytes;
}

// The dialog starts with the orientation the page asks for, and with its
// paper where the printer has one of that size. The next page without a wish
// gets the person's own choice again.
void preset(HGLOBAL& mode, HGLOBAL& names, const PageSize& size)
{
    if (!mode) {
        PRINTDLGEXW usual { sizeof(usual) };
        usual.Flags = PD_RETURNDEFAULT;
        usual.nStartPage = START_PAGE_GENERAL;
        if (FAILED(PrintDlgExW(&usual))) return;
        mode = usual.hDevMode;
        names = usual.hDevNames;
    }
    auto* data = mode ? static_cast<DEVMODEW*>(GlobalLock(mode)) : nullptr;
    if (!data) return;
    if (data->dmFields & DM_ORIENTATION) data->dmOrientation = size.width > size.height ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
    if (data->dmFields & DM_PAPERSIZE) {
        const double shorter = std::min(size.width, size.height) / kPointsPerInch * 25.4, longer = std::max(size.width, size.height) / kPointsPerInch * 25.4;
        constexpr struct { short id; double shorter, longer; } papers[] {
            { DMPAPER_A4, 210, 297 }, { DMPAPER_LETTER, 215.9, 279.4 }, { DMPAPER_LEGAL, 215.9, 355.6 }, { DMPAPER_A3, 297, 420 }, { DMPAPER_A5, 148, 210 },
            { DMPAPER_B4, 257, 364 }, { DMPAPER_B5, 182, 257 }, { DMPAPER_TABLOID, 279.4, 431.8 } };
        wchar_t printer[CCHDEVICENAME + 1] {};
        std::copy_n(data->dmDeviceName, CCHDEVICENAME, printer);
        for (const auto& [id, a, b] : papers) {
            if (std::abs(a - shorter) > 1 || std::abs(b - longer) > 1) continue;
            const int count = DeviceCapabilitiesW(printer, nullptr, DC_PAPERS, nullptr, nullptr);
            std::vector<WORD> known(count > 0 ? size_t(count) : 0);
            if (known.empty() || DeviceCapabilitiesW(printer, nullptr, DC_PAPERS, reinterpret_cast<LPWSTR>(known.data()), nullptr) <= 0
                || std::ranges::find(known, WORD(id)) == known.end()) break;
            data->dmPaperSize = id;
            data->dmFields &= ~DWORD(DM_PAPERLENGTH | DM_PAPERWIDTH | DM_FORMNAME);
            break;
        }
    }
    GlobalUnlock(mode);
}

HGLOBAL duplicate(HGLOBAL memory)
{
    if (!memory) return nullptr;
    const auto bytes = copyOf(memory, SIZE_MAX);
    auto copy = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
    if (copy) {
        std::memcpy(GlobalLock(copy), bytes.data(), bytes.size());
        GlobalUnlock(copy);
    }
    return copy;
}

// Windows' dialog: printer, pages, copies, paper, orientation.
bool askPrinter(HWND owner, const std::optional<PageSize>& wish, Job& job, Paper& paper)
{
    const auto ownMode = wish ? duplicate(lastMode) : nullptr;
    if (wish) preset(lastMode, lastNames, *wish);
    PRINTPAGERANGE ranges[32] = {};
    PRINTDLGEXW dialog { sizeof(dialog) };
    dialog.hwndOwner = owner;
    dialog.hDevMode = lastMode;
    dialog.hDevNames = lastNames;
    dialog.Flags = PD_ALLPAGES | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOCURRENTPAGE | PD_NOSELECTION | PD_RETURNIC;
    dialog.nMaxPageRanges = ARRAYSIZE(ranges);
    dialog.lpPageRanges = ranges;
    dialog.nMinPage = 1;
    dialog.nMaxPage = 9999;
    dialog.nCopies = 1;
    dialog.nStartPage = START_PAGE_GENERAL;
    const HRESULT shown = PrintDlgExW(&dialog);
    lastMode = dialog.hDevMode;
    lastNames = dialog.hDevNames;
    // What the page wished for is not kept as the person's choice.
    struct Keep {
        HGLOBAL mode;
        bool wished;
        ~Keep()
        {
            if (!wished) return;
            if (lastMode) GlobalFree(lastMode);
            if (!mode && lastNames) lastNames = GlobalFree(lastNames);
            lastMode = mode;
        }
    } keep { ownMode, wish.has_value() };
    if (FAILED(shown)) showMessage(owner, L"Windows' print dialog could not be shown. Is there a printer in Windows' settings?", L"Summit", MB_OK | MB_ICONWARNING);
    bool print = SUCCEEDED(shown) && dialog.dwResultAction == PD_RESULT_PRINT && dialog.hDC && dialog.hDevNames;
    if (print) {
        paper = paperOf(dialog.hDC);
        const auto names = copyOf(dialog.hDevNames, SIZE_MAX);
        if (names.size() > sizeof(DEVNAMES)) {
            const auto& offsets = *reinterpret_cast<const DEVNAMES*>(names.data());
            const auto* text = reinterpret_cast<const wchar_t*>(names.data());
            job.printer = text + offsets.wDeviceOffset;
            job.port = text + offsets.wOutputOffset;
        }
        if (dialog.hDevMode) {
            job.mode = copyOf(dialog.hDevMode, SIZE_MAX);
            if (job.mode.size() >= sizeof(DEVMODEW)) {
                const auto& mode = *reinterpret_cast<const DEVMODEW*>(job.mode.data());
                job.mode.resize(std::min<size_t>(job.mode.size(), size_t(mode.dmSize) + mode.dmDriverExtra));
            } else job.mode.clear();
        }
        if (dialog.Flags & PD_PAGENUMS)
            for (DWORD i = 0; i < dialog.nPageRanges; ++i) job.pages.emplace_back(ranges[i].nFromPage, ranges[i].nToPage);
        print = !job.printer.empty();
    }
    if (dialog.hDC) DeleteDC(dialog.hDC);
    return print;
}

fs::path askFile(HWND owner, const std::wstring& suggested, const wchar_t* title, const wchar_t* filter, const wchar_t* extension, bool ownLists)
{
    auto name = suggested;
    name.resize(32768);
    const auto folder = downloadsPlace();
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = owner;
    panel.lpstrInitialDir = folder.c_str();
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrTitle = title;
    panel.lpstrFilter = filter;
    panel.lpstrDefExt = extension;
    panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
    const auto chosen = chooseFiles(panel, Choose::Save, ownLists);
    return chosen.empty() ? fs::path() : chosen.front();
}

void pageSizeOf(Tab& tab, std::function<void(Tab&, std::optional<PageSize>)> done)
{
    askWorld(tab, L"summit-print-paper", printing::kPaperScript,
        [done = std::move(done), page = tab.page, url = tab.record.url](Tab& current, std::optional<std::string> hint) {
            if (current.window.closing || current.page != page || current.record.url != url) return;
            const auto paper = usualPaper();
            PageSize size { paper.width, paper.height };
            if (hint && printing::ApplySize(*hint, size)) done(current, size);
            else done(current, std::nullopt);
        });
}

void makePDF(WKPageRef page, WKFrameRef frame, const Paper& paper, bool backgrounds, std::function<void(std::string)> done)
{
    WKSummitPrintToPDF(page, frame, paper.width, paper.height, paper.top, paper.right, paper.bottom, paper.left, backgrounds,
        new std::function<void(std::string)>(std::move(done)), [](const uint8_t* data, size_t size, uint32_t, void* context) {
            const std::unique_ptr<std::function<void(std::string)>> done(static_cast<std::function<void(std::string)>*>(context));
            (*done)(data ? std::string(reinterpret_cast<const char*>(data), size) : std::string());
        });
}

void printOn(Window& window, WKFrameRef frame, const std::optional<PageSize>& wish)
{
    static bool asking;
    auto* current = window.tab();
    if (asking || window.closing || !current || !current->page || current->failed) return;
    const auto id = current->id;
    WKRetain(current->page);
    const auto page = adopt(current->page);
    if (frame) WKRetain(frame);
    const auto held = adopt(frame);
    const HWND owner = window.hwnd;
    const bool ownLists = current->unrecorded();
    const auto name = pageFileName(current->record.title, current->record.url, L"");
    Job job;
    // The print queue and Windows' logs keep the names of what was printed.
    job.title = ownLists ? L"Summit" : name;
    Paper paper;
    asking = true;
    bool go = askPrinter(owner, wish, job, paper);
    if (go && job.port == L"PORTPROMPT:") {
        const bool xps = job.printer.find(L"XPS") != std::wstring::npos;
        job.file = askFile(owner, name + (xps ? L".oxps" : L".pdf"), L"Save the printout as",
            xps ? L"OpenXPS document\0*.oxps\0" : L"PDF document\0*.pdf\0", xps ? L"oxps" : L"pdf", ownLists);
        go = !job.file.empty();
    }
    asking = false;
    // The dialogs ran the message loop: this window and the tab may be gone.
    if (!go || !Application::shared || !IsWindow(owner)) return;
    auto* printed = tabWithID(id);
    if (!printed || printed->page != page.get()) return;
    auto finished = std::make_shared<bool>(false);
    makePDF(page.get(), held.get(), paper, false, [owner, job, finished](std::string pdf) mutable {
        *finished = true;
        job.pdf = std::move(pdf);
        if (job.pdf.empty()) onMain([owner] { tellWindow(owner, L"The page could not be printed."); });
        else start(owner, std::move(job));
    });
    // window.print(): the page's script waits, and goes on after its pages are drawn.
    while (frame && !*finished) {
        MSG msg;
        MsgWaitForMultipleObjectsEx(0, nullptr, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        while (!*finished && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                PostQuitMessage(int(msg.wParam));
                return;
            }
            // Not while its page is waiting: no keys and clicks for the window.
            if ((msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST) || (msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST)
                || (msg.message >= WM_NCMOUSEMOVE && msg.message <= WM_NCXBUTTONDBLCLK)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

} // namespace

void Window::print(WKFrameRef frame)
{
    // A script calling window.print() is blocked until its print job
    // returns and may belong to a subframe, not the page we can query.
    if (frame) return printOn(*this, frame, std::nullopt);
    auto* current = tab();
    if (closing || !current || !current->page || current->failed) return;
    pageSizeOf(*current, [](Tab& tab, std::optional<PageSize> size) {
        if (tab.window.tab() == &tab) printOn(tab.window, nullptr, size);
    });
}

void Window::savePDF()
{
    auto* current = tab();
    if (!current || !current->page || current->failed) return;
    const auto id = current->id;
    const HWND owner = hwnd;
    const auto path = askFile(owner, pageFileName(current->record.title, current->record.url, L".pdf"), L"Save as PDF", L"PDF document\0*.pdf\0", L"pdf", current->unrecorded());
    auto* saved = path.empty() || !Application::shared || !IsWindow(owner) ? nullptr : tabWithID(id);
    if (!saved || !saved->page || saved->failed) return;
    pageSizeOf(*saved, [owner, path](Tab& tab, std::optional<PageSize> size) {
        makePDF(tab.page, nullptr, paperFor(size), true, [owner, path](std::string pdf) {
            if (pdf.empty()) onMain([owner] { tellWindow(owner, L"The page could not be made into a PDF."); });
            else writePage(owner, path, {}, std::move(pdf));
        });
    });
}
}
