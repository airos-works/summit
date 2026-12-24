#include "Browser.h"
#include "MainThread.h"
#include "PageSource.h"
#include "PageTools.h"
#include "core/InternalPages.h"
#include <WebKit/WKFrame.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <deque>
#include <random>

namespace summit::win {
namespace {
constexpr std::string_view kAddress = "summit:source";
constexpr size_t kMost = 20, kMostBytes = 64 * 1024 * 1024;

struct Source {
    std::string page, url, text;
    PageKind kind {};
};
std::deque<Source> sources; // the oldest first

std::string newAddress()
{
    static std::random_device random;
    std::string id;
    while (id.size() < 24) id += "0123456789abcdef"[random() & 15];
    return std::string(kAddress) + "?id=" + id;
}

struct Asked {
    int64_t tab = 0;
    std::string url;
};

void got(WKStringRef text, WKErrorRef, void* context)
{
    std::unique_ptr<Asked> asked(static_cast<Asked*>(context));
    auto* tab = Application::shared ? tabWithID(asked->tab) : nullptr;
    if (!tab || tab->window.closing) return;
    auto source = text ? utf8(string(text)) : std::string();
    if (source.empty()) return tab->window.showToast(L"This page has no source to show.");
    if (source.size() > kMostBytes) return tab->window.showToast(L"This page’s source is too long to show.");
    sources.push_back({ newAddress(), asked->url, std::move(source), pageKind(*tab) });
    size_t bytes = 0;
    for (const auto& kept : sources) bytes += kept.text.size();
    while (sources.size() > kMost || (sources.size() > 1 && bytes > kMostBytes)) {
        bytes -= sources.front().text.size();
        sources.pop_front();
    }
    tab->window.open({ sources.back().page }, true, nullptr, tab);
}
}

namespace pagesource {
bool is(const std::string& url) { return url == kAddress || url.starts_with(std::string(kAddress) + "?"); }

void show(Tab& tab, const std::string& url)
{
    const auto found = std::ranges::find(sources, url, &Source::page);
    const auto html = found == sources.end() ? RenderSourcePage({}, nullptr) : RenderSourcePage(found->url, &found->text);
    // No base address: the page has nothing of the site's.
    auto address = adopt(WKURLCreateWithUTF8CString(url.c_str())), base = adopt(WKURLCreateWithUTF8CString("about:blank"));
    WKPageLoadAlternateHTMLString(tab.page, wkString(wide(html)).get(), base.get(), address.get());
}

bool navigation(Tab& tab, WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    const auto kind = WKNavigationActionGetNavigationType(action);
    if (!is(url) || (kind != kWKFrameNavigationTypeReload && kind != kWKFrameNavigationTypeBackForward)) return false;
    tab.refuse(action, listener);
    onMain([id = tab.id, url] { if (auto* tab = tabWithID(id)) tab->navigate(url); });
    return true;
}

void forget(PageKind kind) { std::erase_if(sources, [kind](const Source& source) { return source.kind == kind; }); }
}

void Window::viewSource()
{
    auto* current = tab();
    if (!current || !current->page || current->failed || pagesource::is(current->record.url)) return;
    if (current->readerActive) return showToast(L"Leave Reader view to see the page’s source.");
    WKPageGetSourceForFrame(current->page, WKPageGetMainFrame(current->page), new Asked { current->id, current->record.url }, got);
}
}
