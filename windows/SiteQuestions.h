#pragma once
#include "Browser.h"
#include <commctrl.h>
#include <functional>
#include <optional>
#include <string>

namespace summit::win {
// Something a site may do only with the person's yes. The answer is kept in
// Profile::sitePermissions, by permission and origin.
struct SiteQuestion {
    std::string permission, origin;
    std::wstring instruction, content;
    // Remembered unless the box is cleared; `always`: there is no box, an
    // answer is kept.
    bool remember = true, always = false;
    std::function<void(bool)> reply; // once, later or at once
};
// A hidden tab's question waits until the tab is looked at, and goes with its
// page. Main thread; not from inside the engine's call when it would ask.
void askSite(int64_t tab, SiteQuestion);
// A page's question in a dialog of its own: `accept` takes no click for a
// moment, and the dialog goes when the tab does or shows another site. `button` is
// then IDCANCEL. The strings of `config` and `origin` stay until it returns.
HRESULT askOnPage(TASKDIALOGCONFIG&, int64_t tab, const std::string& origin, int accept, int* button, int* radio, BOOL* checked);
// What is known without a question.
std::optional<bool> siteAnswer(Tab&, const std::string& permission, const std::string& origin);
// A no that is not kept holds until the tab loads a page: the page is refused
// without a question.
void refuseForPage(Tab&, const std::string& permission, const std::string& origin);
bool refusedForPage(const Tab&, const std::string& permission, const std::string& origin);
// The site as a question names it.
std::wstring siteInQuestion(const std::string& origin);
void showSiteQuestions();
// Windows' own switch (Privacy & security) for "location", "webcam" or
// "microphone": for the device, this account or desktop apps (Capture.cpp).
bool windowsAllows(const wchar_t* capability);
// The page of another origin is there (Tab::committed).
void dropSiteQuestions(Tab&, const std::string& origin);
}
