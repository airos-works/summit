#include "CaptureIndicator.h"
#include "DefaultBrowser.h"
#include "FeatureMessages.h"
#include <Application.h>
#include <Deskbar.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <OS.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <View.h>
#include <Window.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

// The replicant. It runs inside the Deskbar (loaded from Summit's executable),
// so it uses nothing of Summit but its messages: no globals, no settings.
// Global scope, so that its archive's class name is the plain one.
class SummitCaptureReplicant : public BView {
public:
    SummitCaptureReplicant(BRect frame, const char* name, const BMessage& state, BMessenger application)
        : BView(frame, name, B_FOLLOW_NONE, B_WILL_DRAW), fApplication(application), fState(state)
    {
        UpdateToolTip();
    }
    explicit SummitCaptureReplicant(BMessage* archive) : BView(archive)
    {
        archive->FindMessenger("summit:application", &fApplication);
        archive->FindMessage("summit:state", &fState);
        UpdateToolTip();
    }

    // Out of line, so that the executable exports it for Deskbar's
    // instantiate_object() (an inline one nobody calls is not emitted).
    static BArchivable* Instantiate(BMessage* archive);
    status_t Archive(BMessage* archive, bool deep = true) const override
    {
        status_t status = BView::Archive(archive, deep);
        if (status == B_OK) status = archive->AddString("add_on", summit::kSummitSignature);
        if (status == B_OK) status = archive->AddString("class", "SummitCaptureReplicant");
        if (status == B_OK) status = archive->AddMessenger("summit:application", fApplication);
        if (status == B_OK) status = archive->AddMessage("summit:state", &fState);
        return status;
    }

    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        SetViewColor(B_TRANSPARENT_COLOR);
        if (Parent()) SetLowColor(Parent()->ViewColor());
        BMessage registration(summit::kCaptureIndicatorRegister);
        registration.AddMessenger("view", BMessenger(this));
        registration.AddString("name", Name());
        fApplication.SendMessage(&registration);
        // Summit removes the item when it quits; after a crash nobody would,
        // so the replicant checks that Summit is still there.
        BMessage check(kCheck);
        fCheck = std::make_unique<BMessageRunner>(BMessenger(this), &check, 2000000);
    }
    void DetachedFromWindow() override
    {
        fCheck.reset();
        BView::DetachedFromWindow();
    }

    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kCheck:
            if (!fApplication.IsValid() && !fRemoving) {
                fRemoving = true;
                BDeskbar().RemoveItem(Name());
            }
            return;
        case summit::kCaptureIndicatorState:
            fState = *message;
            UpdateToolTip();
            Invalidate();
            return;
        default:
            BView::MessageReceived(message);
        }
    }

    void Draw(BRect) override
    {
        const BRect bounds = Bounds();
        const float size = bounds.Height() + 1;
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        const bool paused = AllPaused();
        SetHighColor(paused ? rgb_color { 128, 128, 128, 255 } : rgb_color { 222, 32, 32, 255 });
        float x = 0;
        for (const char* kind : { "camera", "microphone", "screen" }) {
            if (!Count(kind)) continue;
            DrawGlyph(kind, BRect(x, 0, x + size - 1, size - 1));
            x += size + kGap;
        }
    }

    void MouseDown(BPoint where) override
    {
        auto* menu = new BPopUpMenu("summit-capture", false, false);
        menu->SetFont(be_plain_font);
        auto* title = new BMenuItem(Summary().c_str(), nullptr);
        title->SetEnabled(false);
        menu->AddItem(title);
        BMessage tab;
        for (int32 i = 0; fState.FindMessage("tab", i, &tab) == B_OK; ++i) {
            BMessenger window;
            tab.FindMessenger("window", &window);
            const int64 id = tab.GetInt64("id", 0);
            std::string kinds;
            for (const char* kind : { "camera", "microphone", "screen" })
                if (tab.GetBool(kind, false)) kinds += (kinds.empty() ? "" : ", ") + std::string(kind);
            std::string label = tab.GetString("title", "");
            if (label.empty()) label = tab.GetString("site", "");
            label += std::string(" (") + tab.GetString("site", "") + "): " + kinds;
            if (tab.GetBool("paused", false)) label += " (paused)";
            menu->AddSeparatorItem();
            auto action = [&](const char* name) {
                auto* message = new BMessage(summit::kCaptureControl);
                message->AddInt64("tab", id);
                message->AddString("action", name);
                message->AddBool("activate", true);
                return message;
            };
            auto* show = new BMenuItem(label.c_str(), action("show"));
            show->SetTarget(window);
            menu->AddItem(show);
            const bool screenOnly = tab.GetBool("screen", false) && !tab.GetBool("camera", false) && !tab.GetBool("microphone", false);
            auto* stop = new BMenuItem(screenOnly ? "    Stop Sharing" : "    Stop", action("stop"));
            stop->SetTarget(window);
            menu->AddItem(stop);
        }
        menu->SetAsyncAutoDestruct(true);
        ConvertToScreen(&where);
        const BRect frame = ConvertToScreen(Bounds());
        menu->Go(where, true, true, frame, true);
    }

private:
    static constexpr uint32 kCheck = 'cpCk';
    static constexpr float kGap = 2;

    int32 Count(const char* kind) const
    {
        int32 count = 0;
        BMessage tab;
        for (int32 i = 0; fState.FindMessage("tab", i, &tab) == B_OK; ++i)
            if (tab.GetBool(kind, false)) ++count;
        return count;
    }
    bool AllPaused() const
    {
        BMessage tab;
        for (int32 i = 0; fState.FindMessage("tab", i, &tab) == B_OK; ++i)
            if (!tab.GetBool("paused", false)) return false;
        return true;
    }
    // "Summit is using your camera in 2 tabs and your screen in 1 tab."
    std::string Summary() const
    {
        std::vector<std::string> parts;
        for (const char* kind : { "camera", "microphone", "screen" })
            if (const int32 count = Count(kind))
                parts.push_back(std::string("your ") + kind + " in " + std::to_string(count) + (count == 1 ? " tab" : " tabs"));
        std::string text = "Summit is using ";
        for (size_t i = 0; i < parts.size(); ++i)
            text += (i ? (i + 1 == parts.size() ? " and " : ", ") : "") + parts[i];
        if (parts.empty()) text = "Summit";
        if (AllPaused() && !parts.empty()) text += " (paused)";
        return text;
    }
    void UpdateToolTip() { SetToolTip(Summary().c_str()); }

    // Simple shapes that read at 16 pixels and scale with the Deskbar.
    void DrawGlyph(const char* kind, BRect box)
    {
        const float w = box.Width(), h = box.Height();
        auto at = [&](float x, float y) { return BPoint(box.left + x * w, box.top + y * h); };
        if (!std::strcmp(kind, "camera")) {
            FillRoundRect(BRect(at(0.02f, 0.28f), at(0.66f, 0.76f)), w * 0.08f, h * 0.08f);
            BPoint lens[] = { at(0.68f, 0.46f), at(0.98f, 0.28f), at(0.98f, 0.76f), at(0.68f, 0.58f) };
            FillPolygon(lens, 4);
        } else if (!std::strcmp(kind, "microphone")) {
            FillRoundRect(BRect(at(0.34f, 0.04f), at(0.66f, 0.62f)), w * 0.16f, w * 0.16f);
            SetPenSize(std::max(1.0f, w / 12));
            StrokeArc(BRect(at(0.2f, 0.22f), at(0.8f, 0.76f)), 180, 180);
            StrokeLine(at(0.5f, 0.78f), at(0.5f, 0.94f));
            StrokeLine(at(0.3f, 0.96f), at(0.7f, 0.96f));
            SetPenSize(1);
        } else {
            SetPenSize(std::max(1.0f, w / 12));
            StrokeRect(BRect(at(0.04f, 0.1f), at(0.96f, 0.72f)));
            SetPenSize(1);
            FillRect(BRect(at(0.4f, 0.74f), at(0.6f, 0.86f)));
            FillRect(BRect(at(0.24f, 0.86f), at(0.76f, 0.94f)));
        }
    }

    BMessenger fApplication;
    BMessage fState;
    std::unique_ptr<BMessageRunner> fCheck;
    bool fRemoving = false;
};

__attribute__((visibility("default"), used)) BArchivable* SummitCaptureReplicant::Instantiate(BMessage* archive)
{
    if (!validate_instantiation(archive, "SummitCaptureReplicant")) return nullptr;
    return new SummitCaptureReplicant(archive);
}

namespace summit {

void CaptureIndicator::WindowChanged(const BMessage& message)
{
    BMessenger window;
    if (message.FindMessenger("window", &window) != B_OK) return;
    auto found = std::find_if(fWindows.begin(), fWindows.end(), [&](const auto& entry) { return entry.first == window; });
    if (!message.HasMessage("tab")) {
        if (found == fWindows.end()) return;
        fWindows.erase(found);
    } else if (found == fWindows.end()) fWindows.emplace_back(window, message);
    else found->second = message;
    Update();
}

void CaptureIndicator::WindowClosed(const BMessenger& window)
{
    auto found = std::find_if(fWindows.begin(), fWindows.end(), [&](const auto& entry) { return entry.first == window; });
    if (found == fWindows.end()) return;
    fWindows.erase(found);
    Update();
}

void CaptureIndicator::Registered(const BMessage& message)
{
    // Only the current item's: one being replaced may register late.
    const std::string name = message.GetString("name", "");
    if (name != "Summit capture " + std::to_string(BMessenger(be_app).Team()) + "/" + std::to_string(fGeneration)) return;
    message.FindMessenger("view", &fView);
    // What changed while Deskbar was adding it.
    BMessage state = State();
    fView.SendMessage(&state);
}

void CaptureIndicator::Remove()
{
    if (fItem >= 0) BDeskbar().RemoveItem(fItem);
    fItem = -1;
    fItemKinds = 0;
    fFailedKinds = 0;
    fView = {};
}

BMessage CaptureIndicator::State() const
{
    BMessage state(kCaptureIndicatorState);
    for (const auto& [window, tabs] : fWindows) {
        BMessage tab;
        for (int32 i = 0; tabs.FindMessage("tab", i, &tab) == B_OK; ++i) {
            tab.AddMessenger("window", window);
            state.AddMessage("tab", &tab);
        }
    }
    return state;
}

uint32 CaptureIndicator::Kinds() const
{
    uint32 kinds = 0;
    for (const auto& entry : fWindows) {
        BMessage tab;
        for (int32 i = 0; entry.second.FindMessage("tab", i, &tab) == B_OK; ++i) {
            if (tab.GetBool("camera", false)) kinds |= 1;
            if (tab.GetBool("microphone", false)) kinds |= 2;
            if (tab.GetBool("screen", false)) kinds |= 4;
        }
    }
    return kinds;
}

void CaptureIndicator::Update()
{
    const uint32 kinds = Kinds();
    if (!kinds) {
        Remove();
        return;
    }
    BMessage state = State();
    BDeskbar deskbar;
    // The item is as wide as the kinds it shows: another set of kinds is a
    // new item (added before the old one goes, so that Deskbar keeps
    // Summit's image loaded). A Deskbar that restarted lost it: added again.
    const bool lost = fItem >= 0 && fView.IsValid() == false && !deskbar.HasItem(fItem);
    if (fItem >= 0 && kinds == fItemKinds && !lost) {
        if (fView.IsValid()) fView.SendMessage(&state);
        return;
    }
    // Deskbar could not show it (no Deskbar, or the Summit it loads has no
    // indicator): not tried again until the kinds change.
    if (fItem < 0 && kinds == fFailedKinds) return;
    const float size = std::max(16.0f, deskbar.MaxItemHeight());
    const int count = (kinds & 1) + !!(kinds & 2) + !!(kinds & 4);
    const BRect frame(0, 0, count * size + (count - 1) * 2 - 1, size - 1);
    const int32 old = lost ? -1 : fItem;
    ++fGeneration;
    const std::string name = "Summit capture " + std::to_string(BMessenger(be_app).Team()) + "/" + std::to_string(fGeneration);
    SummitCaptureReplicant view(frame, name.c_str(), state, BMessenger(be_app));
    int32 id = -1;
    fView = {};
    const status_t status = deskbar.AddItem(&view, &id);
    if (status != B_OK) {
        std::fprintf(stderr, "Summit: the capture indicator was not added to the Deskbar: %s\n", strerror(status));
        fItem = -1;
        fItemKinds = 0;
        fFailedKinds = kinds;
    } else {
        fItem = id;
        fItemKinds = kinds;
        fFailedKinds = 0;
    }
    if (old >= 0) deskbar.RemoveItem(old);
}

} // namespace summit
