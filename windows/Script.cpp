#include "Script.h"
#include <WebKit/WKMutableDictionary.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKString.h>

namespace summit::win {
namespace {
struct Call {
    int64_t tab;
    PageAnswer done;
};

void answered(WKTypeRef result, WKErrorRef error, void* data)
{
    std::unique_ptr<Call> call(static_cast<Call*>(data));
    auto* tab = tabWithID(call->tab);
    if (!tab || !call->done) return;
    if (error || !result || WKGetTypeID(result) != WKStringGetTypeID()) call->done(*tab, std::nullopt);
    else call->done(*tab, utf8(string(static_cast<WKStringRef>(result))));
}
}

Tab* tabWithID(int64_t id)
{
    for (const auto& window : Application::shared->windows)
        if (auto* tab = window->findTab(id)) return tab;
    return nullptr;
}

void callPage(Tab& tab, std::string_view body, const std::vector<std::pair<const wchar_t*, std::string>>& arguments, PageAnswer done)
{
    if (!tab.page) {
        if (done) done(tab, std::nullopt);
        return;
    }
    auto values = adopt(WKMutableDictionaryCreate());
    for (const auto& [name, value] : arguments) WKDictionarySetItem(values.get(), wkString(name).get(), wkString(wide(value)).get());
    WKPageCallAsyncJavaScriptWithoutUserGesture(tab.page, wkString(wide(body)).get(), values.get(), nullptr, new Call { tab.id, std::move(done) }, answered);
}

void askPage(Tab& tab, std::string_view expression, PageAnswer done)
{
    if (!tab.page) {
        if (done) done(tab, std::nullopt);
        return;
    }
    WKPageEvaluateJavaScriptInMainFrame(tab.page, wkString(wide(expression)).get(), new Call { tab.id, std::move(done) }, answered);
}
}
