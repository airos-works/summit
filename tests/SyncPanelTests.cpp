#include "core/SyncPanel.h"
#include "core/SyncVault.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <thread>

using namespace summit::sync;
using namespace std::chrono_literals;
#define CHECK(c) do { if (!(c)) { std::cerr << "Failed at " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)

int main()
{
    const auto dir = std::filesystem::temp_directory_path() / ("summit-panel-" + Hex(RandomBytes(16)));
    Stores stores;
    stores.available = Logins;
    stores.read = [](uint32_t, Secrets&) { return false; };
    stores.save = [](uint32_t, const Secrets&, const Secrets&) { return false; };
    Service service(dir, dir / "never-started", std::move(stores));
    Panel panel(&service);
    std::map<std::string, std::string> inputs;
    auto read = [&](const std::string& id) { return inputs[id]; };
    auto row = [&](std::string_view id) -> const Row* {
        for (auto& r : panel.Rows()) if (r.id == id) return &r;
        return nullptr;
    };
    auto press = [&](const std::string& action) {
        panel.Press(action, read);
        panel.Refresh();
    };
    CHECK(panel.Refresh() && !panel.Refresh());
    CHECK(row("provider") && row("provider")->value == "drive");
    CHECK(!row("interval") && panel.MenuValue("provider", 0) == "drive");
    press("forget"); // Old or hidden controls must be ignored.
    CHECK(!service.GetStatus().busy && !service.GetStatus().connected);
    for (const auto& provider : kProviders) {
        std::string id = provider.id;
        inputs["provider"] = id;
        press("provider");
        press("join");
        CHECK(row("username") && row("phrase") && !row("confirmation"));
        CHECK(row("interval") && row("interval")->kind == RowKind::Interval && row("interval")->value == "15");
        CHECK(row("interval")->options.size() == std::size(kIntervals));
        for (size_t i = 0; i < std::size(kIntervals); ++i) {
            CHECK(panel.MenuValue("interval", i) == std::to_string(kIntervals[i].interval.count()));
            CHECK(row("interval")->options[i].label == kIntervals[i].label);
        }
        CHECK(panel.MenuValue("interval", std::size(kIntervals)).empty());
        CHECK(row("data-1")->value == "1" && row("data-2")->value == "1" && row("data-64")->value == "1");
        CHECK(row("data-4")->value == "0" && row("data-16")->value == "0");
        CHECK(!row("data-8") && !row("data-32") && !row("data-256") && !row("device")); // Unavailable stores.
        CHECK(!!row("client") == (id == "drive"));
        CHECK(!!row("client-secret") == (id == "drive"));
        CHECK(!!row("code") == (id == "protondrive"));
        CHECK(!!row("mailbox") == (id == "protondrive"));
        CHECK(!!row("password") == (id != "drive"));
        CHECK(!!row("url") == (id == "webdav" || id == "nextcloud"));
        CHECK(!panel.NeedsVerification("connect", read));
        inputs["data-16"] = "1";
        CHECK(panel.NeedsVerification("connect", read));
        inputs["data-16"] = "0";
        press("back");
        CHECK(row("provider")->value == id);
    }

    inputs["provider"] = "webdav";
    press("provider");
    press("create");
    CHECK(row("confirmation") && row("confirmation")->kind == RowKind::Password);
    CHECK(row("interval")->value == "15");
    inputs = {{"username", "sam"}, {"phrase", "synthetic phrase"}, {"confirmation", "different phrase"},
        {"url", "https://test.invalid/dav/"}, {"account", "fixture"}, {"password", "storage password"},
        {"data-4", "1"}, {"data-16", "1"}, {"interval", "2"}};
    auto fail = [&] {
        press("connect");
        auto deadline = std::chrono::steady_clock::now() + 5s;
        while (service.GetStatus().busy && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(2ms);
        CHECK(service.GetStatus().failed && !service.GetStatus().connected);
        panel.Refresh();
        CHECK(!panel.Refresh() && !std::filesystem::exists(dir));
        for (auto& r : panel.Rows()) {
            if (r.kind == RowKind::Password) CHECK(r.value.empty());
            CHECK(r.label.find("synthetic phrase") == r.label.npos && r.label.find("storage password") == r.label.npos);
        }
        CHECK(row("username")->value == "sam" && row("account")->value == "fixture");
        CHECK(row("data-4")->value == "1" && row("data-16")->value == "1");
        CHECK(row("interval")->value == "2");
        CHECK(panel.NeedsVerification("connect", read));
    };
    fail();
    CHECK(row("url")->value == inputs["url"]);
    inputs["url"] = "https://user:pass@test.invalid/?test";
    fail();
    CHECK(row("url")->value.empty());
    press("back");
    press("join");
    CHECK(row("username")->value.empty() && row("data-16")->value == "0");
    CHECK(row("interval")->value == "15");
    {
        // Open tabs (#725) are off until chosen, and the device has a name.
        Stores stores;
        stores.openTabs = [] { return std::vector<SyncedTab>(); };
        stores.deviceName = "Test computer";
        Service tabs(dir, dir / "missing", std::move(stores));
        Panel other(&tabs);
        other.Refresh();
        other.Press("join", [](const std::string&) { return std::string(); });
        other.Refresh();
        std::map<std::string, std::string> values;
        for (const auto& r : other.Rows()) values[r.id] = r.value;
        CHECK(values.at("data-256") == "0" && values.at("device") == "Test computer");
    }
    Panel disabled(nullptr);
    CHECK(disabled.Refresh() && disabled.Rows().front().kind == RowKind::Heading);
    for (auto& r : disabled.Rows()) CHECK(r.id.empty());
    std::cout << "Sync panel tests passed\n";
}
