#include "LinkPrivacyPreferences.h"

#include "Messages.h"
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <ctime>
#include <string>

namespace summit {

namespace {
constexpr uint32 kChanged = 'lppc';
constexpr uint32 kUpdate = 'lppu';
}

LinkPrivacyPreferences::LinkPrivacyPreferences(BMessenger owner)
    : BGroupView("link-privacy", B_VERTICAL, 6)
    , fOwner(owner)
{
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    auto box = [](const char* name, const char* label) {
        auto* check = new BCheckBox(name, label, new BMessage(kChanged));
        check->SetValue(B_CONTROL_ON);
        return check;
    };
    fParameters = box("remove-tracking-parameters", "Remove tracking parameters from links");
    fRedirects = box("skip-tracking-redirects", "Skip tracking redirects");
    fAMP = box("skip-amp", "Open publishers' pages instead of AMP copies");
    fBounces = box("forget-bounce-trackers", "Forget sites that pages only bounce through");
    fGPC = box("global-privacy-control", "Tell websites not to sell or share my data (Global Privacy Control)");
    fPartition = box("partition-network-state", "Keep other sites' caches and connections separate for each site");
    fStatus = new BStringView("link-privacy-status", "");
    fStatus->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fUpdate = new BButton("link-privacy-update", "Update Lists", new BMessage(kUpdate));
    BLayoutBuilder::Group<>(this)
        .Add(fParameters)
        .Add(hint("tracking-parameters-hint", "Click identifiers (fbclid, gclid, …) go from addresses of other sites "
            "before they load; Edit › Copy Clean Link copies one without them."))
        .Add(fRedirects)
        .AddGroup(B_VERTICAL, 6).SetInsets(20, 0, 0, 0)
            .Add(fAMP)
        .End()
        .Add(hint("tracking-redirects-hint", "A link through a known tracking redirector goes straight to where it leads."))
        .Add(fBounces)
        .Add(hint("bounce-hint", "Cookies and storage of a site you passed through without using it are removed an hour later."))
        .Add(fGPC)
        .Add(hint("gpc-hint", "Sec-GPC: 1 with every request; private windows always send it."))
        .Add(fPartition)
        .Add(hint("partition-hint", "A tracker embedded in two sites cannot recognize you by its cache, connections or "
            "TLS sessions."))
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fStatus)
            .AddGlue()
            .Add(fUpdate)
        .End();
}

void LinkPrivacyPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (auto* control : { static_cast<BControl*>(fParameters), static_cast<BControl*>(fRedirects), static_cast<BControl*>(fAMP),
             static_cast<BControl*>(fBounces), static_cast<BControl*>(fGPC), static_cast<BControl*>(fPartition),
             static_cast<BControl*>(fUpdate) })
        control->SetTarget(this);
}

void LinkPrivacyPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kChanged: {
        fAMP->SetEnabled(fRedirects->Value() == B_CONTROL_ON);
        BMessage changed(kPreferencesChanged);
        changed.AddBool("remove_tracking_parameters", fParameters->Value() == B_CONTROL_ON);
        changed.AddBool("skip_tracking_redirects", fRedirects->Value() == B_CONTROL_ON);
        changed.AddBool("skip_amp", fAMP->Value() == B_CONTROL_ON);
        changed.AddBool("forget_bounce_trackers", fBounces->Value() == B_CONTROL_ON);
        changed.AddBool("global_privacy_control", fGPC->Value() == B_CONTROL_ON);
        changed.AddBool("partition_network_state", fPartition->Value() == B_CONTROL_ON);
        fOwner.SendMessage(&changed);
        break;
    }
    case kUpdate: {
        BMessage update(kUpdateLinkPrivacyLists);
        fOwner.SendMessage(&update);
        fStatus->SetText("Updating…");
        break;
    }
    default:
        BGroupView::MessageReceived(message);
    }
}

void LinkPrivacyPreferences::ShowState(const BMessage& state)
{
    auto show = [&](BCheckBox* check, const char* name) {
        bool value = true;
        if (state.FindBool(name, &value) == B_OK) check->SetValue(value ? B_CONTROL_ON : B_CONTROL_OFF);
    };
    show(fParameters, "remove_tracking_parameters");
    show(fRedirects, "skip_tracking_redirects");
    show(fAMP, "skip_amp");
    show(fBounces, "forget_bounce_trackers");
    show(fGPC, "global_privacy_control");
    show(fPartition, "partition_network_state");
    fAMP->SetEnabled(fRedirects->Value() == B_CONTROL_ON);
    int32 rules = 0;
    if (state.FindInt32("link_privacy_rules", &rules) == B_OK) {
        std::string text = std::to_string(rules) + " rules from Brave's lists";
        const int64 updated = state.GetInt64("link_privacy_updated", 0);
        if (updated > 0) {
            char date[32];
            const time_t when = static_cast<time_t>(updated);
            std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&when));
            text += std::string(", updated ") + date;
        } else
            text += " (built in)";
        fStatus->SetText(text.c_str());
    }
}

} // namespace summit
