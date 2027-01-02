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
        if (auto* tab = window->findTab(id); tab && !tab->mirror) return tab;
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
    callPage(tab, "return (" + std::string(expression) + "\n);", {}, std::move(done));
}

namespace {
using Evaluate = void (*)(WKPageRef, WKStringRef world, WKStringRef script, void*, WKPageEvaluateJavaScriptFunction);
Evaluate evaluateInWorld()
{
    static const auto evaluate = [] {
        HMODULE engine = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
        return engine ? reinterpret_cast<Evaluate>(GetProcAddress(engine, "WKSummitEvaluateJavaScriptInWorld")) : nullptr;
    }();
    return evaluate;
}
}

bool ownWorlds() { return evaluateInWorld(); }

void askHidden(WKPageRef page, const wchar_t* world, std::string_view expression, std::function<void(std::optional<std::string>)> done)
{
    using Done = std::function<void(std::optional<std::string>)>;
    const auto evaluate = evaluateInWorld();
    if (!evaluate || !page) return done(std::nullopt);
    evaluate(page, wkString(world).get(), wkString(wide(expression)).get(), new Done(std::move(done)), [](WKTypeRef result, WKErrorRef error, void* data) {
        const std::unique_ptr<Done> done(static_cast<Done*>(data));
        (*done)(error || !result || WKGetTypeID(result) != WKStringGetTypeID() ? std::nullopt : std::optional(utf8(string(static_cast<WKStringRef>(result)))));
    });
}

void askWorld(Tab& tab, const wchar_t* world, std::string_view expression, PageAnswer done)
{
    const auto evaluate = evaluateInWorld();
    if (!evaluate || !tab.page) return askPage(tab, expression, std::move(done));
    evaluate(tab.page, wkString(world).get(), wkString(wide(expression)).get(), new Call { tab.id, std::move(done) }, answered);
}
}
