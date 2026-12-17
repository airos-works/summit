// Edit › Copy Address, Copy as Markdown and Copy Link with Highlight (#644).
// The address is the clean one (Copy Clean Link's) when tracking parameters
// are removed from links (Preferences › Privacy, always in private windows);
// a highlight link always has it. The selection's text fragment comes from
// resources/text-fragment/selection-link.js, run in an isolated world.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "LinkPrivacyService.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "SourceView.h"
#include "core/PageLinks.h"
#include <Application.h>
#include <File.h>
#include <Resources.h>
#include <Roster.h>
#include <StringView.h>
#include <WebKit/WebKitView.h>
#include <nlohmann/json.hpp>

namespace summit {
namespace {
constexpr uint64 kHighlightLinkQuery = 0x686c6e6b'00000001ULL;

const std::string& SelectionLinkScript()
{
    static const std::string source = [] {
        app_info info;
        if (!be_app || be_app->GetAppInfo(&info) != B_OK) return std::string();
        BFile file(&info.ref, B_READ_ONLY);
        BResources resources(&file);
        size_t size = 0;
        const auto* bytes = static_cast<const char*>(resources.LoadResource('RAWT', "text-fragment", &size));
        return bytes && size ? std::string(bytes, size) : std::string();
    }();
    return source;
}

bool WebAddress(const std::string& url)
{
    return url.starts_with("https://") || url.starts_with("http://");
}
}

std::string BrowserWindow::SharingAddress(const Tab& tab, bool clean) const
{
    if (!WebAddress(tab.url)) return DisplayURL(tab.url).empty() ? std::string() : tab.url;
    clean = clean || fPrivate || fShared->Read([](const Profile& profile) { return profile.removeTrackingParameters; });
    return clean ? LinkPrivacyService::Shared().CleanForSharing(tab.url) : tab.url;
}

void BrowserWindow::CopyPageLink(uint32 what)
{
    const Tab* tab = ActiveTab();
    const std::string address = tab ? SharingAddress(*tab, false) : std::string();
    if (address.empty()) {
        fStatus->SetText("This page has no address to copy.");
        return;
    }
    if (what == kCopyMarkdown) {
        CopyToClipboard(MarkdownLink(tab->ShownTitle(), address));
        fStatus->SetText("Copied the page as a Markdown link.");
    } else {
        CopyToClipboard(address);
        fStatus->SetText("Copied the page’s address.");
    }
}

void BrowserWindow::CopyLinkWithHighlight()
{
    Tab* tab = ActiveTab();
    if (!tab || !tab->view || !WebAddress(tab->url) || tab->readerActive || tab->errorView || tab->safetyView) {
        fStatus->SetText("Copy Link with Highlight works on a web page’s own text.");
        return;
    }
    const auto& script = SelectionLinkScript();
    if (script.empty()) return;
    fStatus->SetText("Making a link to the selection…");
    tab->view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(this), kHighlightLinkQuery, tab->loadGeneration);
}

bool BrowserWindow::HighlightLinkResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kHighlightLinkQuery) return false;
    BMessenger view;
    Tab* tab = nullptr;
    if (message.FindMessenger("view", &view) == B_OK)
        for (auto& candidate : fTabs)
            if (candidate.view && BMessenger(candidate.view) == view) tab = &candidate;
    // The page changed since: its selection is not the one asked about.
    if (!tab || message.GetUInt64("generation", 0) != tab->loadGeneration) return true;
    const auto result = nlohmann::json::parse(message.GetString("result", ""), nullptr, false);
    const std::string directive = result.is_object() ? result.value("directive", std::string()) : std::string();
    const auto link = directive.empty() ? std::nullopt : WithTextDirective(SharingAddress(*tab, true), directive);
    if (!link) {
        const std::string error = result.is_object() ? result.value("error", std::string()) : std::string();
        fStatus->SetText(error.empty() ? "Summit could not make a link to this selection." : error.c_str());
        return true;
    }
    CopyToClipboard(*link);
    // The passage's start, cut at a word (or at least between characters).
    std::string text = result.value("text", std::string());
    if (text.size() > 60) {
        size_t cut = text.rfind(' ', 57);
        if (cut == std::string::npos || cut < 20)
            for (cut = 57; cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80; --cut) {}
        text = text.substr(0, cut) + "…";
    }
    fStatus->SetText(("Copied a link to “" + text + "”").c_str());
    return true;
}
}
#endif
