#include "CapturedPictureWindow.h"

#include <Alert.h>
#include <BitmapStream.h>
#include <Button.h>
#include <Clipboard.h>
#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FilePanel.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <NodeInfo.h>
#include <Path.h>
#include <StringView.h>
#include <TranslationDefs.h>
#include <TranslatorFormats.h>
#include <TranslatorRoster.h>
#include <WebKit/WebKitContext.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace summit {
namespace {
constexpr uint32 kCopy = 'cpcp', kSave = 'cpsv', kSaveTo = 'cpst', kWorked = 'cpwk';
constexpr float kPreviewWidth = 380, kPreviewHeight = 260;
// A copy of the pixels as other programs read them, besides the PNG file;
// for larger pictures it would only be a second few hundred megabytes.
constexpr int64_t kMostRawPixels = 25'000'000;

// Takes the bitmap's pixels as they are, without a copy.
status_t WritePNG(BBitmap* picture, BPositionIO& output)
{
    BBitmapStream stream(picture);
    const status_t status = BTranslatorRoster::Default()->Translate(&stream, nullptr, nullptr, &output, B_PNG_FORMAT);
    BBitmap* detached = nullptr;
    stream.DetachBitmap(&detached);
    return status;
}

// The top of the picture, as wide as fits, in the display's pixels.
std::unique_ptr<BBitmap> Preview(const BBitmap& picture, float scale, float most, BSize& size)
{
    const int width = int(picture.Bounds().Width()) + 1, height = int(picture.Bounds().Height()) + 1;
    const double shrink = std::max({ 1.0, width / double(most * scale), std::min(width, height) / double(kPreviewHeight * scale) });
    const int across = std::max(1, int(width / shrink)), down = std::max(1, std::min(int(height / shrink), int(kPreviewHeight * scale)));
    auto small = std::make_unique<BBitmap>(BRect(0, 0, across - 1, down - 1), B_RGB32);
    if (small->InitCheck() != B_OK) return nullptr;
    const auto* from = static_cast<const uint8*>(picture.Bits());
    auto* to = static_cast<uint8*>(small->Bits());
    for (int y = 0; y < down; ++y) {
        const int top = int(y * shrink), bottom = std::min(height, std::max(top + 1, int((y + 1) * shrink)));
        for (int x = 0; x < across; ++x) {
            const int left = int(x * shrink), right = std::min(width, std::max(left + 1, int((x + 1) * shrink)));
            uint32 sum[3] = {}, count = 0;
            for (int row = top; row < bottom; ++row)
                for (int column = left; column < right; ++column, ++count)
                    for (int part = 0; part < 3; ++part) sum[part] += from[row * int64_t(picture.BytesPerRow()) + column * 4 + part];
            uint8* pixel = to + y * int64_t(small->BytesPerRow()) + x * 4;
            for (int part = 0; part < 3; ++part) pixel[part] = uint8(sum[part] / std::max<uint32>(1, count));
            pixel[3] = 255;
        }
    }
    size = BSize(std::ceil(across / scale), std::ceil(down / scale));
    return small;
}

class PreviewView final : public BView {
public:
    PreviewView(std::unique_ptr<BBitmap> bitmap, BSize size, float width)
        : BView("preview", B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE), fBitmap(std::move(bitmap)), fSize(size)
    {
        SetExplicitMinSize(BSize(width + 1, size.height + 1));
        SetExplicitPreferredSize(ExplicitMinSize());
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        SetToolTip("The page as it was captured");
    }
    void Draw(BRect) override
    {
        const float left = std::floor((Bounds().Width() - fSize.width) / 2);
        const BRect frame(left, 0, left + fSize.width, fSize.height);
        if (fBitmap) DrawBitmap(fBitmap.get(), fBitmap->Bounds(), frame.InsetByCopy(1, 1), B_FILTER_BITMAP_BILINEAR);
        SetHighColor(tint_color(ui_color(B_PANEL_BACKGROUND_COLOR), ui_color(B_PANEL_BACKGROUND_COLOR).IsDark() ? B_LIGHTEN_1_TINT : B_DARKEN_2_TINT));
        StrokeRect(frame);
    }

private:
    std::unique_ptr<BBitmap> fBitmap;
    BSize fSize;
};

class CapturedPictureWindow final : public BWindow {
public:
    CapturedPictureWindow(std::unique_ptr<BBitmap> picture, const std::string& name, const BMessenger& target, uint32 done, float room)
        : BWindow(BRect(0, 0, 100, 60), "Captured page — Summit", B_TITLED_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE | B_ASYNCHRONOUS_CONTROLS)
        , fPicture(std::move(picture)), fName(name), fTarget(target), fDone(done)
    {
        BSize size;
        // Over a phone-sized window (the mobile view): no wider than it, and
        // the size in a line of its own.
        const bool narrow = room < kPreviewWidth + 50;
        const float across = narrow ? std::max(200.0f, room - 50) : kPreviewWidth;
        auto preview = Preview(*fPicture, std::max(1.0f, BWebKitDisplayScale()), across, size);
        const std::string pixels = std::to_string(int(fPicture->Bounds().Width()) + 1) + " × "
            + std::to_string(int(fPicture->Bounds().Height()) + 1) + " pixels";
        fState = new BStringView("state", pixels.c_str());
        fState->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        fCopy = new BButton("copy", "Copy", new BMessage(kCopy));
        fSave = new BButton("save", "Save…", new BMessage(kSave));
        auto* cancel = new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(new PreviewView(std::move(preview), size, across))
            .AddGroup(narrow ? B_VERTICAL : B_HORIZONTAL)
                .Add(fState, 1)
                .AddGroup(B_HORIZONTAL)
                    .AddGlue(narrow ? 1 : 0)
                .Add(cancel)
                .Add(fCopy)
                .Add(fSave)
                .End()
            .End();
        AddShortcut('C', B_COMMAND_KEY, new BMessage(kCopy));
        AddShortcut('S', B_COMMAND_KEY, new BMessage(kSave));
        SetDefaultButton(fSave);
        fSave->MakeFocus();
    }
    // Closed while it saves: the file is finished first.
    ~CapturedPictureWindow() override
    {
        if (fWork.joinable()) fWork.join();
    }
    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kCopy: Work("Copying…", [this] { return CopyPicture(); }, "Copied the picture of the page."); break;
        case kSave: ChoosePlace(); break;
        case kSaveTo: {
            entry_ref folder;
            const char* name = nullptr;
            if (message->FindRef("directory", &folder) != B_OK || message->FindString("name", &name) != B_OK) break;
            const BPath path(BPath(&folder).Path(), name);
            const std::string place = path.Path() ? path.Path() : "";
            Work("Saving…", [this, place] { return SavePicture(place); }, "Saved “" + std::string(name) + "”.");
            break;
        }
        case kWorked: {
            if (fWork.joinable()) fWork.join();
            fWorking = false;
            const std::string error = message->GetString("error", "");
            if (error.empty()) {
                BMessage done(fDone);
                done.AddString("text", fSaid.c_str());
                fTarget.SendMessage(&done);
                Quit();
                return;
            }
            fState->SetText(fPixels.c_str());
            fCopy->SetEnabled(true);
            fSave->SetEnabled(true);
            auto* alert = new BAlert("Captured page", error.c_str(), "OK", nullptr, nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
            alert->SetShortcut(0, B_ESCAPE);
            alert->Go(nullptr);
            break;
        }
        default: BWindow::MessageReceived(message);
        }
    }

private:
    template<typename Function> void Work(const char* label, Function work, const std::string& said)
    {
        if (fWorking) return;
        fWorking = true;
        fSaid = said;
        fPixels = fState->Text();
        fState->SetText(label);
        fCopy->SetEnabled(false);
        fSave->SetEnabled(false);
        // A long page takes seconds to pack.
        fWork = std::thread([window = BMessenger(this), work] {
            BMessage worked(kWorked);
            worked.AddString("error", work().c_str());
            window.SendMessage(&worked);
        });
    }
    std::string CopyPicture()
    {
        BMallocIO png;
        const status_t status = WritePNG(fPicture.get(), png);
        if (status != B_OK) return "The picture could not be made: " + std::string(std::strerror(status)) + ".";
        BMessage raw;
        const int64_t pixels = int64_t(fPicture->Bounds().Width() + 1) * int64_t(fPicture->Bounds().Height() + 1);
        const bool archived = pixels <= kMostRawPixels && fPicture->Archive(&raw) == B_OK;
        if (!be_clipboard->Lock()) return "The clipboard is not available.";
        be_clipboard->Clear();
        BMessage* clip = be_clipboard->Data();
        status_t copied = clip ? B_OK : B_ERROR;
        if (clip) {
            if (archived) copied = clip->AddMessage("image/bitmap", &raw);
            const status_t added = clip->AddData("image/png", B_MIME_TYPE, png.Buffer(), png.BufferLength());
            if (added == B_OK || !archived) copied = added;
        }
        if (copied == B_OK) copied = be_clipboard->Commit();
        be_clipboard->Unlock();
        return copied == B_OK ? "" : "The picture could not be copied: " + std::string(std::strerror(copied)) + ".";
    }
    std::string SavePicture(const std::string& place)
    {
        BFile file;
        status_t status = file.SetTo(place.c_str(), B_READ_WRITE | B_CREATE_FILE | B_ERASE_FILE);
        if (status == B_OK) {
            status = WritePNG(fPicture.get(), file);
            BNodeInfo(&file).SetType("image/png");
            file.Unset();
            if (status != B_OK) BEntry(place.c_str()).Remove();
        }
        return status == B_OK ? "" : "The picture could not be saved: " + std::string(std::strerror(status)) + ".";
    }
    void ChoosePlace()
    {
        if (fWorking) return;
        if (!fPanel) {
            BMessenger target(this);
            BMessage chosen(kSaveTo);
            fPanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, &chosen);
            BPath folder;
            // The name before the folder: the panel looks at it then to enable Save.
            fPanel->SetSaveText(fName.c_str());
            if (find_directory(B_USER_DIRECTORY, &folder) == B_OK && folder.Append("Downloads") == B_OK) {
                create_directory(folder.Path(), 0755);
                fPanel->SetPanelDirectory(folder.Path());
            }
            fPanel->Window()->SetTitle("Save captured page — Summit");
        }
        fPanel->Show();
    }

    std::unique_ptr<BBitmap> fPicture;
    std::string fName, fSaid, fPixels;
    BMessenger fTarget;
    uint32 fDone;
    BStringView* fState;
    BButton *fCopy, *fSave;
    std::unique_ptr<BFilePanel> fPanel;
    std::thread fWork;
    bool fWorking = false;
};

class CaptureProgressWindow final : public BWindow {
public:
    CaptureProgressWindow(BWindow* owner, uint32 cancel)
        : BWindow(BRect(0, 0, 60, 24), "Capturing page", B_BORDERED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
            B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE | B_AVOID_FRONT | B_AVOID_FOCUS
                | B_WILL_ACCEPT_FIRST_CLICK | B_AUTO_UPDATE_SIZE_LIMITS)
    {
        AddToSubset(owner);
        auto* stop = new BButton("cancel", "Cancel", new BMessage(cancel));
        stop->SetTarget(owner);
        BLayoutBuilder::Group<>(this, B_HORIZONTAL).SetInsets(B_USE_DEFAULT_SPACING)
            .Add(new BStringView("state", "Capturing page…")).Add(stop);
    }
    // Its owner quits it.
    bool QuitRequested() override { return false; }
};
}

void ShowCapturedPicture(std::unique_ptr<BBitmap> picture, const std::string& fileName, BWindow* over, const BMessenger& target, uint32 done)
{
    auto* window = new CapturedPictureWindow(std::move(picture), fileName, target, done, over ? over->Frame().Width() : 10000);
    if (over) window->CenterIn(over->Frame());
    else window->CenterOnScreen();
    window->Show();
}

BWindow* ShowCaptureProgress(BWindow* owner, BPoint middle, uint32 cancel)
{
    auto* window = new CaptureProgressWindow(owner, cancel);
    const BSize size = window->GetLayout()->PreferredSize();
    window->ResizeTo(size.width, size.height);
    window->MoveTo(std::floor(middle.x - size.width / 2), std::floor(middle.y - size.height / 2));
    window->Show();
    return window;
}

} // namespace summit
