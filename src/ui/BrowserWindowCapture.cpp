// Pictures of the page (#711; the plan, the page's side and the names are
// core/PageCapture.h, the engine paints: BWebKitView::TakeSnapshot).
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "CapturedPictureWindow.h"
#include "Messages.h"
#include "core/PageCapture.h"
#include <Alert.h>
#include <Beep.h>
#include <Bitmap.h>
#include <Invoker.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <WebKit/WebKitContext.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <utility>

namespace summit {
namespace {
// The answers of a capture that was stopped are told by the serial in it.
constexpr uint64 kCaptureQuery = 0x4361707400000000ULL;
constexpr bigtime_t kPrepareAgain = 60000, kAreaAgain = 100000;

#ifdef B_WEBKIT_HAS_TAKE_SNAPSHOT
struct SnapshotCookie {
    BMessenger window;
    uint32 serial;
};

// On a thread of the engine's.
void SnapshotDone(BBitmap* bitmap, void* data)
{
    std::unique_ptr<SnapshotCookie> cookie(static_cast<SnapshotCookie*>(data));
    BMessage taken(kCaptureTaken);
    taken.AddUInt32("serial", cookie->serial);
    taken.AddPointer("bitmap", bitmap);
    if (cookie->window.SendMessage(&taken) != B_OK) delete bitmap;
}
#endif

void After(bigtime_t delay, const BMessenger& window, uint32 serial)
{
    BMessage more(kCaptureContinue);
    more.AddUInt32("serial", serial);
    BMessageRunner::StartSending(window, &more, delay, 1);
}

// The rows of one tile into the picture. What the page leaves unpainted is
// the paper: white.
void PutTile(const BBitmap& tile, BBitmap& picture, int row)
{
    const int rows = std::min(int(tile.Bounds().Height()) + 1, int(picture.Bounds().Height()) + 1 - row);
    const int columns = std::min(int(tile.Bounds().Width()), int(picture.Bounds().Width())) + 1;
    for (int y = 0; y < rows; ++y) {
        const auto* from = reinterpret_cast<const uint32*>(static_cast<const uint8*>(tile.Bits()) + int64_t(y) * tile.BytesPerRow());
        auto* to = reinterpret_cast<uint32*>(static_cast<uint8*>(picture.Bits()) + int64_t(row + y) * picture.BytesPerRow());
        for (int x = 0; x < columns; ++x) to[x] = from[x] >> 24 ? from[x] | 0xff000000 : 0xffffffff;
    }
}
}

void BrowserWindow::CaptureCommand(uint32 what)
{
    StopCapture();
#ifdef B_WEBKIT_HAS_TAKE_SNAPSHOT
    auto* tab = ActiveTab();
    if (!tab || !tab->view || tab->processExited || tab->url.empty()) {
        beep();
        return;
    }
    auto& capture = fCapture;
    capture.what = what;
    capture.tab = tab->id;
    capture.generation = tab->loadGeneration;
    if (what == kCaptureArea) {
        fStatus->SetText(pagecapture::kAreaHint);
        Activate();
        tab->view->MakeFocus();
        CaptureStep(Capture::Step::Picking, pagecapture::kAreaStartScript);
    } else if (what == kCapturePage) {
        const BRect view = tab->view->Bounds();
        capture.progress = ShowCaptureProgress(this, tab->view->ConvertToScreen(BPoint(view.Width() / 2, view.Height() - 60)), kCaptureCancel);
        fStatus->SetText("Capturing page…");
        CaptureStep(Capture::Step::Preparing, pagecapture::kPrepareScript);
    } else CaptureStep(Capture::Step::Measuring, pagecapture::kMetricsScript);
#else
    (void)what;
    fStatus->SetText("This version of the engine cannot take pictures of pages.");
#endif
}

// The tab the capture is of, while it still shows the same page.
BrowserWindow::Tab* BrowserWindow::CaptureTab()
{
    auto* tab = FindTabByID(fCapture.tab);
    return tab && tab->view && !tab->processExited && tab->loadGeneration == fCapture.generation ? tab : nullptr;
}

void BrowserWindow::CaptureStep(Capture::Step step, const char* script)
{
    fCapture.step = step;
    if (auto* tab = CaptureTab())
        tab->view->EvaluateJavaScriptIsolated(script, BMessenger(this), kCaptureQuery | fCapture.serial, fCapture.generation, true);
    else StopCapture("The page is no longer there.");
}

// Puts the page back as it was. Also called when nothing is being captured.
void BrowserWindow::StopCapture(const std::string& said)
{
    if (fCapture.step == Capture::Step::None) return;
    if (auto* tab = CaptureTab(); tab && fCapture.what != kCaptureVisible)
        tab->view->EvaluateJavaScriptIsolated(fCapture.what == kCaptureArea ? pagecapture::kAreaStopScript : pagecapture::kRestoreScript,
            BMessenger(), 0, fCapture.generation, true);
    if (fCapture.progress && fCapture.progress->Lock()) fCapture.progress->Quit();
    if (fCapture.question.IsValid()) fCapture.question.SendMessage(B_QUIT_REQUESTED);
    const uint32 serial = fCapture.serial + 1;
    fCapture = {};
    fCapture.serial = serial;
    fStatus->SetText(said.empty() ? "Ready" : said.c_str());
}

bool BrowserWindow::CaptureResult(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if ((identifier & 0xffffffff00000000ULL) != kCaptureQuery) return false;
    auto& capture = fCapture;
    if (uint32(identifier) != capture.serial || capture.step == Capture::Step::None) return true;
    auto* tab = CaptureTab();
    if (!tab) {
        StopCapture("The page is no longer there.");
        return true;
    }
    const std::string result = message.GetString("result", "");
    using Step = Capture::Step;
    switch (capture.step) {
    case Step::Preparing:
        if (result == "true") After(kPrepareAgain, BMessenger(this), capture.serial);
        else CaptureStep(Step::Hiding, pagecapture::kHideFixedScript);
        break;
    case Step::Hiding: CaptureStep(Step::Measuring, pagecapture::kMetricsScript); break;
    case Step::Picking: {
        capture.area = pagecapture::ParseArea(result);
        // The first answer is the start script's own.
        if (!std::exchange(capture.picking, true) || capture.area.state == pagecapture::Area::State::Picking)
            After(kAreaAgain, BMessenger(this), capture.serial);
        else if (capture.area.state == pagecapture::Area::State::Taken) CaptureStep(Step::Measuring, pagecapture::kMetricsScript);
        else StopCapture();
        break;
    }
    case Step::Measuring: {
        const auto metrics = pagecapture::ParseMetrics(result);
        if (!metrics) {
            StopCapture("This page cannot be captured.");
            break;
        }
        const pagecapture::Display display { tab->pageZoom, std::max(1.0f, BWebKitDisplayScale()) };
        if (capture.what == kCapturePage) capture.plan = pagecapture::PlanFullPage(*metrics, display);
        else capture.plan.tiles = { capture.what == kCaptureArea ? pagecapture::AreaTile(capture.area, *metrics, display)
            : pagecapture::VisibleTile(*metrics, display) };
        if (capture.plan.tooTall) {
            capture.step = Step::Asking;
            auto* alert = new BAlert("Capture full page", pagecapture::Message(capture.plan).c_str(), "Cancel", "Capture first part", nullptr,
                B_WIDTH_AS_USUAL, B_WARNING_ALERT);
            alert->SetShortcut(0, B_ESCAPE);
            auto* reply = new BMessage(kCaptureAnswer);
            reply->AddUInt32("serial", capture.serial);
            capture.question = BMessenger(alert);
            alert->Go(new BInvoker(reply, this));
        } else CaptureTiles();
        break;
    }
    default: break;
    }
    return true;
}

// Asks the engine for the next tile.
void BrowserWindow::CaptureTiles()
{
    auto& capture = fCapture;
    capture.step = Capture::Step::Taking;
    auto* tab = CaptureTab();
    if (!tab || capture.next >= capture.plan.tiles.size()) {
        StopCapture(tab ? "This page cannot be captured." : "The page is no longer there.");
        return;
    }
#ifdef B_WEBKIT_HAS_TAKE_SNAPSHOT
    const auto& tile = capture.plan.tiles[capture.next];
    tab->view->TakeSnapshot(tile.x, tile.y, tile.width, tile.height, SnapshotDone, new SnapshotCookie { BMessenger(this), capture.serial });
#endif
}

void BrowserWindow::CaptureTaken(std::unique_ptr<BBitmap> tile)
{
    auto& capture = fCapture;
    auto* tab = CaptureTab();
    if (!tab || !tile || tile->InitCheck() != B_OK) {
        StopCapture(tab ? "The engine could not make the picture." : "The page is no longer there.");
        return;
    }
    if (!capture.picture) {
        const BRect frame = capture.what == kCapturePage ? BRect(0, 0, capture.plan.pixelWidth - 1, capture.plan.pixelHeight - 1) : tile->Bounds();
        // Never drawn by app_server, which would need the memory again.
        capture.picture = std::make_unique<BBitmap>(frame, B_BITMAP_NO_SERVER_LINK, B_RGB32);
        if (capture.picture->InitCheck() != B_OK) {
            StopCapture("There is not enough memory for a picture of this page.");
            return;
        }
        std::memset(capture.picture->Bits(), 0xff, capture.picture->BitsLength());
    }
    PutTile(*tile, *capture.picture, capture.what == kCapturePage ? capture.plan.tiles[capture.next].pixelY : 0);
    if (++capture.next < capture.plan.tiles.size()) {
        CaptureTiles();
        return;
    }
    auto picture = std::move(capture.picture);
    std::tm local {};
    const std::time_t now = std::time(nullptr);
    localtime_r(&now, &local);
    const std::string name = pagecapture::FileName(tab->ShownTitle(), DisplayURL(tab->url), local);
    StopCapture();
    ShowCapturedPicture(std::move(picture), name, this, BMessenger(this), kCaptureSaved);
}

void BrowserWindow::CaptureMessage(BMessage& message)
{
    const bool current = message.GetUInt32("serial", 0) == fCapture.serial && fCapture.step != Capture::Step::None;
    switch (message.what) {
    case kCaptureVisible: case kCapturePage: case kCaptureArea: CaptureCommand(message.what); break;
    case kCaptureCancel: StopCapture("Capture cancelled"); break;
    case kCaptureContinue:
        if (!current) break;
        if (fCapture.step == Capture::Step::Preparing) CaptureStep(fCapture.step, pagecapture::kPrepareScript);
        else if (fCapture.step == Capture::Step::Picking) CaptureStep(fCapture.step, pagecapture::kAreaScript);
        break;
    case kCaptureTaken: {
        // The pointer is this program's own, never another one's.
        if (message.IsSourceRemote()) break;
        BBitmap* bitmap = nullptr;
        message.FindPointer("bitmap", reinterpret_cast<void**>(&bitmap));
        std::unique_ptr<BBitmap> tile(bitmap);
        if (current && fCapture.step == Capture::Step::Taking) CaptureTaken(std::move(tile));
        break;
    }
    case kCaptureAnswer:
        if (!current || fCapture.step != Capture::Step::Asking) break;
        fCapture.question = BMessenger();
        if (message.GetInt32("which", 0) == 1) CaptureTiles();
        else StopCapture();
        break;
    case kCaptureSaved: fStatus->SetText(message.GetString("text", "Ready")); break;
    }
}

} // namespace summit
#endif
