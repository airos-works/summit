#include "PrintJob.h"
#include "core/PrintPaper.h"
#include "FeatureMessages.h"
#include <WebKit/WebKitView.h>
#include <Alert.h>
#include <Bitmap.h>
#include <PrintJob.h>
#include <View.h>
#include <Window.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>

namespace summit {
namespace {
constexpr uint32 kBegin = 'pjbg';
std::mutex sSettingsLock;
// The page settings of the last job, so Page Setup is asked only once.
BMessage* sPageSettings = nullptr;
uint64 sNextIdentifier = 1;

void KeepSettings(BPrintJob& job)
{
    std::lock_guard lock(sSettingsLock);
    if (auto* settings = job.Settings()) {
        delete sPageSettings;
        sPageSettings = settings;
    }
}
}

// One page as the printer gets it: the engine's picture of the page, and
// the title, date, address and page number in its margins.
class PrintPageView : public BView {
public:
    explicit PrintPageView(BRect frame) : BView(frame, "print-page", B_FOLLOW_NONE, B_WILL_DRAW) { }
    // paper: the whole sheet, which the picture shows, in the view's coordinates.
    void SetPage(std::unique_ptr<BBitmap> bitmap, BRect paper, std::string header, std::string date, std::string footer, std::string number)
    {
        fBitmap = std::move(bitmap);
        fPaper = paper;
        // A page with small margins of its own may reach where these lines go.
        fHeaderFits = IsWhite(6, 20);
        fFooterFits = IsWhite(Bounds().bottom - 20, Bounds().bottom - 6);
        fHeader = std::move(header); fDate = std::move(date); fFooter = std::move(footer); fNumber = std::move(number);
    }
    void Draw(BRect) override
    {
        if (fBitmap) DrawBitmap(fBitmap.get(), fBitmap->Bounds(), fPaper, B_FILTER_BITMAP_BILINEAR);
        BFont font(be_plain_font);
        font.SetSize(8);
        SetFont(&font);
        SetHighColor(70, 70, 70);
        SetDrawingMode(B_OP_OVER);
        const BRect bounds = Bounds();
        auto fit = [&](std::string text, float width) {
            BString string(text.c_str());
            TruncateString(&string, B_TRUNCATE_MIDDLE, width);
            return string;
        };
        const float half = (bounds.Width() - 36) / 2;
        if (fHeaderFits) {
            BString header = fit(fHeader, half), date = fit(fDate, half);
            DrawString(header, BPoint(18, 16));
            DrawString(date, BPoint(bounds.right - 18 - StringWidth(date), 16));
        }
        if (fFooterFits) {
            BString footer = fit(fFooter, half), number = fit(fNumber, half);
            DrawString(footer, BPoint(18, bounds.bottom - 10));
            DrawString(number, BPoint(bounds.right - 18 - StringWidth(number), bounds.bottom - 10));
        }
    }
private:
    // Whether the page's picture is empty from top to bottom, in the view's coordinates.
    bool IsWhite(float top, float bottom) const
    {
        if (!fBitmap || fBitmap->InitCheck() != B_OK || fPaper.Height() <= 0) return true;
        const int32 width = fBitmap->Bounds().IntegerWidth() + 1, height = fBitmap->Bounds().IntegerHeight() + 1;
        const float scale = height / fPaper.Height();
        const int32 first = std::max<int32>(0, int32((top - fPaper.top) * scale));
        const int32 last = std::min<int32>(height - 1, int32((bottom - fPaper.top) * scale));
        for (int32 y = first; y <= last; ++y) {
            auto* row = reinterpret_cast<const uint32*>(static_cast<const uint8*>(fBitmap->Bits()) + y * fBitmap->BytesPerRow());
            for (int32 x = 0; x < width; ++x)
                if ((row[x] & 0xffffff) != 0xffffff) return false;
        }
        return true;
    }
    bool fHeaderFits = true, fFooterFits = true;
    std::unique_ptr<BBitmap> fBitmap;
    BRect fPaper;
    std::string fHeader, fDate, fFooter, fNumber;
};

void PrintJob::Start(int64 tab, const std::string& title, const std::string& url, BMessenger window, uint64 frameIdentifier, uint64 generation)
{
    auto* job = new PrintJob(tab, title, url, window, frameIdentifier, generation);
    job->Run();
    job->PostMessage(kBegin);
}

BSize PrintJob::DefaultPaper(const char* hint)
{
    std::lock_guard lock(sSettingsLock);
    BRect paper;
    if (sPageSettings && sPageSettings->FindRect("paper_rect", &paper) == B_OK && paper.IsValid())
        return BSize(paper.Width(), paper.Height());
    // An explicit Page Setup wins. Otherwise let the document suggest the sheet.
    struct { double width, height; } sheet { 595, 842 };
    printing::ApplySize(hint, sheet);
    return BSize(sheet.width, sheet.height);
}

void PrintJob::ConfigurePage()
{
    std::thread([] {
        BPrintJob job("Summit");
        {
            std::lock_guard lock(sSettingsLock);
            if (sPageSettings) job.SetSettings(new BMessage(*sPageSettings));
        }
        if (job.ConfigPage() == B_OK) KeepSettings(job);
    }).detach();
}

PrintJob::PrintJob(int64 tab, const std::string& title, const std::string& url, BMessenger window, uint64 frameIdentifier, uint64 generation)
    : BLooper("print job"), fTab(tab), fFrameIdentifier(frameIdentifier), fGeneration(generation), fTitle(title), fURL(url), fWindow(window)
{
    char date[64] = "";
    const std::time_t now = std::time(nullptr);
    std::tm local;
    if (localtime_r(&now, &local)) std::strftime(date, sizeof(date), "%x %H:%M", &local);
    fDate = date;
}

PrintJob::~PrintJob()
{
    if (fPageWindow) {
        fPageWindow->Lock();
        fPageWindow->Quit();
    }
}

void PrintJob::Begin()
{
    // BPrintJob names its spool file after the job: a slash (a page without
    // a title is named after its URL) made that a path into a folder that
    // does not exist, and the job ended without a word.
    std::string jobName = fTitle.empty() ? "Summit page" : fTitle;
    std::replace(jobName.begin(), jobName.end(), '/', '-');
    fJob = std::make_unique<BPrintJob>(jobName.c_str());
    {
        std::lock_guard lock(sSettingsLock);
        if (sPageSettings) fJob->SetSettings(new BMessage(*sPageSettings));
    }
    bool needsPage;
    {
        std::lock_guard lock(sSettingsLock);
        needsPage = !sPageSettings;
    }
    // These wait for the user: this looper's thread is the job's own.
    if ((needsPage && fJob->ConfigPage() != B_OK) || fJob->ConfigJob() != B_OK) { Finish(false); return; }
    KeepSettings(*fJob);
    fPrintable = fJob->PrintableRect();
    if (!fPrintable.IsValid() || fPrintable.Width() < 72 || fPrintable.Height() < 72) { Finish(false); return; }
    fPaper = fJob->PaperRect();
    if (!fPaper.IsValid() || !fPaper.Contains(fPrintable)) fPaper = fPrintable;
    {
        std::lock_guard lock(sSettingsLock);
        const float scale = sPageSettings ? sPageSettings->GetFloat("scale", 100) / 100 : 1;
        if (scale >= 0.1f && scale <= 10) fPaperScale = scale;
    }
    int32 xDPI = 300, yDPI = 300;
    fJob->GetResolution(&xDPI, &yDPI);
    // Pictures at the printer's resolution, at most 200 dots an inch: text
    // stays sharp and a page stays below 16 MB.
    fScale = std::clamp(std::min(xDPI, yDPI) / 72.0f, 1.0f, 200.0f / 72.0f);
    fFirst = std::max(1, fJob->FirstPage()) - 1;
    fLast = fJob->LastPage() <= 0 || fJob->LastPage() >= INT_MAX / 2 ? INT_MAX : fJob->LastPage() - 1;
    fNext = fFirst;
    fJob->BeginJob();
    if (!fJob->CanContinue()) { Finish(false); return; }
    fPageWindow = new BWindow(BRect(-10000, -10000, -10000 + fPrintable.Width(), -10000 + fPrintable.Height()), "print page",
        B_NO_BORDER_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL, B_AVOID_FOCUS);
    fPageView = new PrintPageView(BRect(0, 0, fPrintable.Width(), fPrintable.Height()));
    fPageWindow->AddChild(fPageView);
    fPageWindow->Hide();
    fPageWindow->Show();
    RequestPage();
}

void PrintJob::RequestPage()
{
    BMessage request(kPrintPagesRequest);
    request.AddInt64("tab", fTab);
    request.AddUInt64("frame_identifier", fFrameIdentifier);
    request.AddUInt64("generation", fGeneration);
    request.AddMessenger("reply", BMessenger(this));
    request.AddUInt64("identifier", sNextIdentifier++);
    // The whole sheet, so that a page's own margins (@page) count from its
    // edge and not from the printer's margin (#1155).
    request.AddSize("paper", BSize(fPaper.Width() * fPaperScale, fPaper.Height() * fPaperScale));
    request.AddFloat("page_scale", fPaperScale);
    // The printer's margin, and room for the header and footer lines.
    request.AddRect("margins", BRect((fPrintable.left - fPaper.left + 18) * fPaperScale, (fPrintable.top - fPaper.top + 28) * fPaperScale,
        (fPaper.right - fPrintable.right + 18) * fPaperScale, (fPaper.bottom - fPrintable.bottom + 28) * fPaperScale));
    request.AddInt32("first", fNext);
    request.AddInt32("count", 1);
    request.AddFloat("scale", fScale);
    if (fWindow.SendMessage(&request) != B_OK) Finish(false);
}

void PrintJob::PageReceived(BMessage* message)
{
    if (message->HasString("error")) {
        (new BAlert("Print — Summit", (std::string("Could not print the page: ") + message->GetString("error", "")).c_str(), "OK"))->Go(nullptr);
        Finish(false);
        return;
    }
    fPageCount = message->GetInt32("pageCount", 0);
    const int32 width = message->GetInt32("width", 0), height = message->GetInt32("height", 0);
    const void* pixels = nullptr;
    ssize_t size = 0;
    if (fNext >= fPageCount || message->FindData("page", B_RAW_TYPE, &pixels, &size) != B_OK
        || width <= 0 || height <= 0 || width > 32768 || height > 32768 || size < ssize_t(width) * height * 4) {
        Finish(fNext > fFirst);
        return;
    }
    auto bitmap = std::make_unique<BBitmap>(BRect(0, 0, width - 1, height - 1), B_RGB32);
    if (bitmap->InitCheck() == B_OK) {
        for (int32 y = 0; y < height; ++y)
            std::memcpy(static_cast<uint8*>(bitmap->Bits()) + y * bitmap->BytesPerRow(),
                static_cast<const uint8*>(pixels) + size_t(y) * width * 4, size_t(width) * 4);
    }
    if (fPageWindow->Lock()) {
        fPageView->SetPage(std::move(bitmap), fPaper.OffsetByCopy(-fPrintable.left, -fPrintable.top), fTitle, fDate, fURL,
            std::to_string(fNext + 1) + " of " + std::to_string(fPageCount));
        fJob->DrawView(fPageView, fPageView->Bounds(), BPoint(0, 0));
        fPageWindow->Unlock();
    }
    fJob->SpoolPage();
    ++fNext;
    if (!fJob->CanContinue() || fNext > fLast || fNext >= fPageCount) { Finish(true); return; }
    RequestPage();
}

void PrintJob::Finish(bool commit)
{
    if (fJob) {
        if (commit) fJob->CommitJob();
        else fJob->CancelJob();
    }
    PostMessage(B_QUIT_REQUESTED);
}

void PrintJob::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kBegin: Begin(); return;
    case B_WEBKIT_PRINT_PAGES: PageReceived(message); return;
    }
    BLooper::MessageReceived(message);
}
}
