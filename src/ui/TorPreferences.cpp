#include "TorPreferences.h"
#include "FontSize.h"
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "TorService.h"
#include "core/Tor.h"
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextView.h>

namespace summit {
namespace {
constexpr uint32 kBridgeChosen = 'tpbc', kUseCustom = 'tpuc', kOnionChanged = 'tpon', kInstall = 'tpis', kCustomEdited = 'tpce';

// Tells its parent when its text changes, to check the lines as they are typed.
class BridgeLinesView final : public BTextView {
public:
    BridgeLinesView() : BTextView("tor-custom-bridges") { }
    void InsertText(const char* text, int32 length, int32 offset, const text_run_array* runs) override
    {
        BTextView::InsertText(text, length, offset, runs);
        Notify();
    }
    void DeleteText(int32 start, int32 finish) override
    {
        BTextView::DeleteText(start, finish);
        Notify();
    }
private:
    void Notify()
    {
        if (Parent() && Parent()->Parent()) BMessenger(Parent()->Parent()).SendMessage(kCustomEdited);
    }
};
}

TorPreferences::TorPreferences(BMessenger owner)
    : BGroupView("tor-preferences", B_VERTICAL, 6)
    , fOwner(owner)
{
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    auto* menu = new BPopUpMenu("bridges");
    for (const auto& choice : tor::BridgeChoices()) {
        auto* message = new BMessage(kBridgeChosen);
        message->AddString("id", choice.id);
        menu->AddItem(new BMenuItem(choice.label, message));
    }
    menu->ItemAt(0)->SetMarked(true);
    fBridges = new BMenuField("tor-bridges", "Connect:", menu);
    fCustom = new BridgeLinesView();
    fCustom->SetWordWrap(false);
    BFont mono(be_fixed_font);
    fCustom->SetFontAndColor(&mono);
    auto* customScroll = new BScrollView("tor-custom-bridges-scroll", fCustom, 0, true, true);
    customScroll->SetExplicitMinSize(ScaledListSize(420, 90));
    customScroll->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, 140));
    fUseCustom = new BButton("tor-use-bridges", "Use these bridges", new BMessage(kUseCustom));
    fCustomStatus = new BStringView("tor-custom-status", "");
    fCustomStatus->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fOnion = new BCheckBox("tor-open-onion", "Open sites' .onion addresses automatically in Tor windows", new BMessage(kOnionChanged));
    fUpdates = new BCheckBox("tor-updates", "Use Tor for lists, updates and extension downloads", new BMessage(kOnionChanged));
    fUpdates->SetEnabled(false);
    fStatus = new BStringView("tor-status", "Tor is not running: it starts with the first Tor window.");
    fInstall = new BButton("tor-install", "Install the Tor component", new BMessage(kInstall));
    fInstall->Hide();
    BLayoutBuilder::Group<>(this)
        .Add(hint("tor-hint", "File › New private window with Tor opens a private window whose pages go through the Tor network."))
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fBridges)
            .AddGlue()
        .End()
        .Add(hint("tor-bridges-hint", "Bridges help where Tor is blocked: Snowflake and obfs4 work on most such networks, meek "
            "on the most restricted ones."))
        .Add(hint("tor-custom-hint", "Bridges you enter, one per line (from bridges.torproject.org or a friend):"))
        .Add(customScroll)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fCustomStatus)
            .AddGlue()
            .Add(fUseCustom)
        .End()
        .Add(fOnion)
        .Add(hint("tor-onion-hint", "Otherwise the address field offers a site's onion address (Onion-Location) when it has one."))
        .Add(fUpdates)
        .Add(hint("tor-updates-hint", "Keeps Tor running while Summit is open. These requests use Tor even with a profile proxy. "
            "If Tor cannot connect, lists and updates wait."))
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fStatus)
            .AddGlue()
            .Add(fInstall)
        .End();
}

void TorPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fBridges->Menu()->SetTargetForItems(this);
    fUseCustom->SetTarget(this);
    fOnion->SetTarget(this);
    fUpdates->SetTarget(this);
    fInstall->SetTarget(this);
    // The settings and tor's state, from the application.
    BMessage request(kTorPageAction);
    request.AddString("action", "state");
    fOwner.SendMessage(&request);
}

void TorPreferences::CheckCustom()
{
    std::vector<std::string> errors;
    const auto lines = tor::ParseBridgeLines(fCustom->Text(), &errors);
    std::string text;
    if (!errors.empty()) text = errors.front();
    else if (!lines.empty()) text = std::to_string(lines.size()) + (lines.size() == 1 ? " bridge" : " bridges");
    fCustomStatus->SetText(text.c_str());
    fUseCustom->SetEnabled(!lines.empty() && errors.empty());
}

void TorPreferences::Send()
{
    tor::Settings settings;
    settings.bridges = fChoice;
    settings.customBridges = fCustomText;
    settings.openOnionAutomatically = fOnion->Value() == B_CONTROL_ON;
    settings.updatesThroughTor = fUpdates->Value() == B_CONTROL_ON;
    BMessage changed(kPreferencesChanged);
    changed.AddString("tor_settings", tor::ToJSON(settings).dump().c_str());
    fOwner.SendMessage(&changed);
}

void TorPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kBridgeChosen: {
        fChoice = message->GetString("id", "none");
        // "Bridges I enter" takes effect with Use These Bridges.
        if (fChoice == "custom") {
            CheckCustom();
            if (fCustomText.empty()) break;
        }
        Send();
        break;
    }
    case kCustomEdited: CheckCustom(); break;
    case kUseCustom:
        fCustomText = fCustom->Text();
        fChoice = "custom";
        for (int32 i = 0; auto* item = fBridges->Menu()->ItemAt(i); ++i)
            item->SetMarked(item->Message() && std::string(item->Message()->GetString("id", "")) == "custom");
        Send();
        break;
    case kOnionChanged: Send(); break;
    case kInstall: {
        BMessage install(kTorPageAction);
        install.AddString("action", "install");
        fOwner.SendMessage(&install);
        fInstall->SetEnabled(false);
        break;
    }
    default: BGroupView::MessageReceived(message);
    }
}

void TorPreferences::ShowTorState(const nlohmann::json& state)
{
    if (!state.is_object()) return;
    if (auto settings = state.find("settings"); settings != state.end()) {
        const auto chosen = tor::FromJSON(*settings);
        // The connection's news come while somebody types lines, or has
        // chosen "Bridges I enter" and not typed any yet: both stay (#1100).
        const bool typed = fCustom->Text() != fCustomText;
        if (fChoice != "custom" || !fCustomText.empty()) fChoice = chosen.bridges;
        fCustomText = chosen.customBridges;
        for (int32 i = 0; auto* item = fBridges->Menu()->ItemAt(i); ++i)
            item->SetMarked(item->Message() && fChoice == item->Message()->GetString("id", ""));
        if (!typed && fCustom->Text() != fCustomText) fCustom->SetText(fCustomText.c_str());
        fOnion->SetValue(chosen.openOnionAutomatically ? B_CONTROL_ON : B_CONTROL_OFF);
        fUpdates->SetValue(chosen.updatesThroughTor ? B_CONTROL_ON : B_CONTROL_OFF);
        CheckCustom();
    }
    const auto phase = state.value("phase", std::string("stopped"));
    const auto installing = state.value("installing", std::string());
    const bool installed = state.value("installed", true);
    fUpdates->SetEnabled(installed || fUpdates->Value() == B_CONTROL_ON);
    std::string text;
    if (!installing.empty()) text = installing;
    else if (!installed || state.value("missing", false))
        text = state.value("installError", std::string()).empty() ? "The Tor component is not installed."
            : "Installing the Tor component failed: " + state.value("installError", std::string());
    else if (phase == "ready") text = "Connected through " + state.value("connection", std::string("the Tor network")) + ".";
    else if (phase == "connecting" || phase == "starting")
        text = "Connecting… " + std::to_string(state.value("progress", 0)) + "%";
    else if (phase == "failed") text = "Tor could not connect: " + state.value("error", std::string());
    else text = "Tor is not running: it starts with the first Tor window.";
    fStatus->SetText(text.c_str());
    const bool showInstall = installing.empty() && (!installed || state.value("missing", false));
    if (showInstall && fInstall->IsHidden()) fInstall->Show();
    else if (!showInstall && !fInstall->IsHidden()) fInstall->Hide();
    fInstall->SetEnabled(true);
}
}
#endif
