#include "MediaPanel.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <ScrollView.h>
#include <Slider.h>
#include <StringItem.h>
#include <StringView.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace summit {
namespace {
constexpr uint32 kSelection = 'mpse';

BMessage* MediaAction(const char* name)
{
    auto* message = new BMessage(kMediaCardCommand);
    message->AddString("command", name);
    return message;
}

std::string Time(double seconds)
{
    int total = int(std::clamp(seconds, 0., 359999999.));
    char buffer[32];
    if (total >= 3600) std::snprintf(buffer, sizeof(buffer), "%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60);
    else std::snprintf(buffer, sizeof(buffer), "%d:%02d", total / 60, total % 60);
    return buffer;
}

class MediaSlider final : public BSlider {
public:
    MediaSlider(const char* name, int32 maximum)
        : BSlider(name, nullptr, MediaAction(name), 0, maximum, B_HORIZONTAL, B_TRIANGLE_THUMB)
    {
        SetKeyIncrementValue(maximum / 100);
    }
    void Refresh(int32 value, const BMessage& row)
    {
        if (IsTracking()) return;
        SetValue(value);
        // A tab can close or navigate before the thumb is released.
        Message()->SetInt64("tab", row.GetInt64("tab", 0));
        Message()->SetUInt64("generation", row.GetUInt64("generation", 0));
    }
};

// Keep one transport under a scrollable list. A long playlist or a large
// number of tabs must not push the controls off the screen.
class MediaPanel final : public BWindow {
public:
    MediaPanel(BWindow* owner, BRect anchor)
        : BWindow(BRect(0, 0, 100, 100), "Media controls", B_FLOATING_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
            B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_WILL_ACCEPT_FIRST_CLICK | B_ASYNCHRONOUS_CONTROLS
                | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
        , fOwner(owner)
    {
        AddToSubset(owner);
        const float em = be_plain_font->Size();
        fList->SetSelectionMessage(new BMessage(kSelection));
        fList->SetInvocationMessage(MediaAction("show"));
        auto* scroll = new BScrollView("media-scroll", fList, 0, false, true, B_FANCY_BORDER);
        scroll->SetExplicitPreferredSize(BSize(29 * em, 6 * em));
        scroll->SetExplicitMinSize(BSize(16 * em, 5.5f * em));
        fSeek->SetToolTip("Seek");
        fVolume->SetToolTip("Volume");
        fBackward->SetToolTip("Go back 10 seconds");
        fForward->SetToolTip("Go forward 10 seconds");
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
            .SetInsets(B_USE_DEFAULT_SPACING)
            .AddGroup(B_HORIZONTAL).Add(fStatus).AddGlue().Add(fShow).End()
            .Add(scroll, 1)
            .AddGroup(B_HORIZONTAL).Add(fTime).Add(fSeek, 1).Add(fDuration).End()
            .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
                .AddGlue().Add(fBackward).Add(fPlay).Add(fForward).AddGlue().End()
            .AddGroup(B_HORIZONTAL).Add(fMute).Add(fVolume, 1).Add(fPercent).End()
            .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING).AddGlue().Add(fPrevious).Add(fNext).AddGlue().End()
            .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING).AddGlue().Add(fMicrophone).Add(fCamera).AddGlue().End()
            .AddGroup(B_HORIZONTAL).AddGlue().Add(fPip).AddGlue().End();
        Refresh();
        ResizeToPreferred();
        MoveTo(anchor.right - Bounds().Width(), anchor.bottom + 24);
        MoveOnScreen(B_MOVE_IF_PARTIALLY_OFFSCREEN);
        fList->MakeFocus();
    }

    ~MediaPanel() override
    {
        while (fList->CountItems()) delete fList->RemoveItem(int32(0));
    }

    bool QuitRequested() override
    {
        BMessage closed(kMediaPanelClosed);
        closed.AddMessenger("panel", BMessenger(this));
        fOwner.SendMessage(&closed, static_cast<BHandler*>(nullptr), 0);
        return true;
    }

    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kMediaPanelState: Update(*message); return;
        case kSelection: Refresh(); return;
        case kMediaCardCommand: {
            const auto* row = Selection();
            if (!row || message->GetInt64("tab", row->GetInt64("tab", 0)) != row->GetInt64("tab", 0)
                || message->GetUInt64("generation", row->GetUInt64("generation", 0)) != row->GetUInt64("generation", 0)) return;
            const std::string command = message->GetString("command", "");
            BMessage action(kMediaCardCommand);
            action.AddInt64("tab", row->GetInt64("tab", 0));
            action.AddUInt64("generation", row->GetUInt64("generation", 0));
            action.AddString("command", command.c_str());
            action.AddInt32("value", message->GetInt32("be:value", 0));
            fOwner.SendMessage(&action);
            if (command == "show" || command == "pip") PostMessage(B_QUIT_REQUESTED);
            return;
        }
        default: BWindow::MessageReceived(message);
        }
    }

private:
    const BMessage* Selection() const
    {
        const int32 index = fList->CurrentSelection();
        return index >= 0 && size_t(index) < fRows.size() ? &fRows[index] : nullptr;
    }

    void Update(const BMessage& state)
    {
        const auto* selected = Selection();
        const int64 id = selected ? selected->GetInt64("tab", 0) : 0;
        int32 index = 0;
        fRows.clear();
        BMessage row;
        for (int32 i = 0; state.FindMessage("row", i, &row) == B_OK; ++i) {
            fRows.push_back(row);
            if (row.GetInt64("tab", 0) == id) index = i;
            std::string label = row.HasBool("microphone") || row.HasBool("camera") ? "Call" :
                row.GetBool("playing", false) ? "Playing" : "Paused";
            label += " · ";
            label += row.GetString("title", "");
            auto* item = static_cast<BStringItem*>(fList->ItemAt(i));
            if (!item) fList->AddItem(new BStringItem(label.c_str()));
            else if (label != item->Text()) {
                item->SetText(label.c_str());
                fList->InvalidateItem(i);
            }
        }
        while (fList->CountItems() > int32(fRows.size())) delete fList->RemoveItem(fList->CountItems() - 1);
        if (!fRows.empty() && fList->CurrentSelection() != index) fList->Select(index);
        Refresh();
    }

    void Refresh()
    {
        BMessage empty;
        const BMessage* row = Selection();
        fShow->SetEnabled(row != nullptr);
        fStatus->SetText(fRows.empty() ? "No media playing" : "Media in this window");
        if (!row) row = &empty;
        fList->SetToolTip(row->GetString("title", nullptr));
        const double time = row->GetDouble("time", -1), duration = row->GetDouble("duration", -1);
        const int32 volume = row->GetInt32("volume", -1);
        const bool seekable = row->GetBool("seekable", false) && duration > 0;
        fSeek->SetEnabled(seekable);
        fSeek->Refresh(seekable ? std::lround(10000 * std::clamp(time / duration, 0., 1.)) : 0, *row);
        fTime->SetText(time >= 0 ? Time(time).c_str() : "–:––");
        fDuration->SetText(duration > 0 ? Time(duration).c_str() : time >= 0 ? "Live" : "–:––");
        fBackward->SetEnabled(seekable);
        fForward->SetEnabled(seekable);
        fPlay->SetLabel(row->GetBool("playing", false) ? "Pause" : "Play");
        fPlay->SetEnabled(volume >= 0 || row->GetBool("playing", false) || row->GetBool("session", false));
        fMute->SetEnabled(row != &empty);
        fMute->SetLabel(row->GetBool("muted", false) ? "Unmute tab" : "Mute tab");
        fVolume->SetEnabled(volume >= 0);
        fVolume->Refresh(std::max(0, volume), *row);
        fPercent->SetText(volume >= 0 ? (std::to_string(volume) + "%").c_str() : "–");
        fMicrophone->SetLabel(row->GetBool("microphone", false) ? "Turn on mic" : "Mute mic");
        fCamera->SetLabel(row->GetBool("camera", false) ? "Turn on camera" : "Turn off camera");
        auto visible = [](BButton* button, bool show) {
            if (show == button->IsHidden(button)) {
                if (show) button->Show();
                else button->Hide();
            }
        };
        visible(fPrevious, row->GetBool("session", false));
        visible(fNext, row->GetBool("session", false));
        visible(fMicrophone, row->HasBool("microphone"));
        visible(fCamera, row->HasBool("camera"));
        visible(fPip, row->GetBool("video", false));
    }

    BMessenger fOwner;
    std::vector<BMessage> fRows;
    BListView* fList = new BListView("media-tabs", B_SINGLE_SELECTION_LIST);
    BStringView* fStatus = new BStringView("status", "");
    BStringView* fTime = new BStringView("elapsed", "");
    BStringView* fDuration = new BStringView("duration", "");
    BStringView* fPercent = new BStringView("percent", "");
    MediaSlider* fSeek = new MediaSlider("seek", 10000);
    MediaSlider* fVolume = new MediaSlider("volume", 100);
    BButton* fShow = new BButton("Show tab", MediaAction("show"));
    BButton* fPlay = new BButton("Pause", MediaAction("toggle"));
    BButton* fPrevious = new BButton("Previous track", MediaAction("previous"));
    BButton* fBackward = new BButton("−10 s", MediaAction("backward"));
    BButton* fForward = new BButton("+10 s", MediaAction("forward"));
    BButton* fNext = new BButton("Next track", MediaAction("next"));
    BButton* fMute = new BButton("Mute tab", MediaAction("mute"));
    BButton* fPip = new BButton("Picture in picture", MediaAction("pip"));
    BButton* fMicrophone = new BButton("Mute mic", MediaAction("microphone"));
    BButton* fCamera = new BButton("Turn off camera", MediaAction("camera"));
};
} // namespace

BMessenger OpenMediaPanel(BWindow* owner, BRect anchor)
{
    auto* panel = new MediaPanel(owner, anchor);
    BMessenger target(panel);
    panel->Show();
    return target;
}
} // namespace summit
#endif
