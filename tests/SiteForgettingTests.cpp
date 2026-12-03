#include "core/SiteForgetting.h"
#include <iostream>

using namespace summit::forgetting;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main()
{
    ClosedSites closed;
    auto forget = [](const std::string& site) { return site != "kept.example"; };
    closed.Update({ "a.example", "b.example", "kept.example" }, 100, forget);
    closed.Update({ "b.example" }, 110, forget);
    Expect(closed.Waiting("a.example") && !closed.Waiting("kept.example"), "closed site waits, kept site does not");
    Expect(closed.NextDue() == 140, "due after the grace period");
    Expect(closed.Due(120).empty(), "not due within the grace period");
    // Opened again in the grace period (a reload, a moved tab): not forgotten.
    closed.Update({ "a.example", "b.example" }, 125, forget);
    Expect(!closed.Waiting("a.example") && closed.Due(200).empty(), "reopened site is not forgotten");
    closed.Update({}, 300, forget);
    Expect(closed.Due(329).empty(), "not yet");
    const auto due = closed.Due(330);
    Expect(due.size() == 2 && closed.NextDue() == 0, "both due once their tabs are gone");

    Bounces bounces;
    Expect(bounces.Record("tracker.example", 1000), "bounce recorded");
    Expect(!bounces.Record("tracker.example", 1100), "recorded once");
    bounces.Interacted("signin.example", 900);
    Expect(!bounces.Record("signin.example", 1000), "a site the user acted on is no bounce tracker");
    Expect(bounces.Due(1000 + 3599).empty() && bounces.Due(1000 + 3600) == std::vector<std::string>({ "tracker.example" }), "grace");
    bounces.Record("later.example", 2000);
    bounces.Interacted("later.example", 2500);
    Expect(bounces.Due(10000) == std::vector<std::string>({ "tracker.example" }), "interaction during the grace period exempts");
    const auto copy = Bounces::FromJSON(nlohmann::json::parse(bounces.ToJSON().dump()));
    Expect(copy.WaitingCount() == 1 && copy.InteractedWith("signin.example"), "round trip");
    bounces.Forgotten("tracker.example");
    Expect(bounces.WaitingCount() == 0, "forgotten");
    bounces.Expire(900 + Bounces::kInteractionSeconds + 1);
    Expect(!bounces.InteractedWith("signin.example"), "interactions expire");

    Expect(QuitDataTypes({}) == 0 && QuitDataTypes({ "cache" }) == 2 && QuitDataTypes({ "cookies" }) == (1 | 4 | 8 | 16),
        "quit data types");
    Expect(SitesToClear({ "a.example", "mail.kept.example", "kept.example", "b.co.uk" }, { "kept.example" })
            == std::vector<std::string>({ "a.example", "b.co.uk" }), "kept sites stay");

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "site forgetting: all passed\n";
    return 0;
}
