#pragma once
// A sender of Summit's own connections that the user's switches refuse
// (#625, core/OwnConnections.h) says so where the user asked, with a button
// to Preferences › Privacy, where the switches are.
#include "Messages.h"
#include "core/OwnConnections.h"
#include <Alert.h>
#include <Application.h>
#include <Invoker.h>
#include <string>

namespace summit {
inline void ShowOwnConnectionOff(const char* title, const std::string& id)
{
    auto* alert = new BAlert(title, OwnConnectionOffText(id).c_str(), "Open Preferences", "OK");
    alert->SetShortcut(1, B_ESCAPE);
    // The application ignores the OK button's ("which" 1).
    BMessage show(kShowPreferences);
    show.AddString("tab", "privacy");
    alert->Go(new BInvoker(new BMessage(show), be_app));
}
} // namespace summit
