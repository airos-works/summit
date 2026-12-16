#pragma once
// Preferences › Privacy › Tor (#330, #332): how Summit's tor connects
// (directly, Tor Browser's built-in obfs4, Snowflake or meek bridges, or
// bridge lines one enters), opening sites' onion addresses automatically
// (#331), and the Tor component. Changes go to the application as
// kPreferencesChanged "tor_settings" (core/Tor.h Settings as JSON); tor
// restarts with them while Tor windows are open. ShowTorState() takes
// kTorStateChanged's "state" (with "settings").
#if SUMMIT_MODERN_WEBKIT
#include <GroupView.h>
#include <Messenger.h>
#include <nlohmann/json.hpp>
#include <string>

class BButton;
class BCheckBox;
class BMenuField;
class BStringView;
class BTextView;

namespace summit {
class TorPreferences : public BGroupView {
public:
    explicit TorPreferences(BMessenger owner);
    void AttachedToWindow() override;
    void MessageReceived(BMessage*) override;
    void ShowTorState(const nlohmann::json& state);

private:
    void Send();
    void CheckCustom();
    BMessenger fOwner;
    BMenuField* fBridges = nullptr;
    BTextView* fCustom = nullptr;
    BButton* fUseCustom = nullptr;
    BStringView* fCustomStatus = nullptr;
    BCheckBox* fOnion = nullptr;
    BCheckBox* fUpdates = nullptr;
    BStringView* fStatus = nullptr;
    BButton* fInstall = nullptr;
    std::string fChoice = "none";
    std::string fCustomText;
};
}
#endif
