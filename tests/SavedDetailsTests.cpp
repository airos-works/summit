#include "core/SavedDetails.h"
#include "core/SyncRecords.h"
#include "core/SyncVault.h"
#include "ui/PageScripts.h"

#include <cstdlib>
#include <iostream>

using namespace summit;
using namespace summit::sync;
#define CHECK(c) do { if (!(c)) { std::cerr << "Failed on line " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--scripts") {
        // The fourth: WhenUserStarts (#614) around two probes, the second failing (tests/sync/start.js).
        std::cout << Json::array({SavedDetailsScript(true), SavedDetailsScript(false), kAutoFillScript,
            WhenUserStarts({"window.started.push(['a', summitStart.event.type]);\n"
                            "summitStart.messages.push((event) => window.forwarded.push(event.data));",
                "window.started.push(['b', summitStart.event.type]);\nthrow new Error('one helper failing');", ""})}).dump();
        return 0;
    }
    CHECK(WhenUserStarts({"", ""}).empty());
    // The page's half of the stand-ins (#789) names nothing of Summit's and
    // asks for no message handler; a channel that could end the string in the
    // script gives none.
    const auto standIns = StandInsForPages(true, true, true, "c0123abc");
    CHECK(standIns.page.find("c0123abc") != std::string::npos && standIns.browser.find("c0123abc") != std::string::npos);
    CHECK(standIns.page.find("ummit's") != std::string::npos && standIns.page.find("summit") == std::string::npos);
    CHECK(standIns.page.find("webkit") == std::string::npos && standIns.page.find("window.__") == std::string::npos);
    CHECK((standIns.page + standIns.browser).find('$') == std::string::npos);
    CHECK(StandInsForPages(true, true, true, "a'b").page.empty() && StandInsForPages(true, true, true, "").browser.empty());
    CHECK(StandInsForPages(false, false, false, "c0").page.empty() && !StandInsForPages(false, false, false, "c0").browser.empty());
    const auto path = std::filesystem::temp_directory_path() / ("details-" + Hex(RandomBytes(16)));
    std::filesystem::create_directories(path);
    FormHistory forms(path / "forms", false);
    Profile profile;
    VaultKey local;
    local.Derive("synthetic-test-key", VaultID("local-test"), RandomBytes(16), true);
    LocalSignIns store(path / "store", [&](bool seal, std::string_view input, std::string& out) {
        out = seal ? local.Seal("test", input) : local.Open("test", input);
        return true;
    });
    const std::string origin = "https://example.org", url = origin + "/sign-in";
    Json submit {{"topFrame", true}, {"frameOrigin", origin}, {"type", "submit"},
        {"username", "Sam"}, {"password", "synthetic"}};
    auto login = [&](const Json& message) { return Details(profile, forms, Logins, url, true, true, message); };
    CHECK(Details(profile, forms, Forms, url, true, true, submit).kind == DetailOffer::None);
    CHECK(Details(profile, forms, Logins, url, false, true, submit).kind == DetailOffer::None);
    CHECK(Details(profile, forms, Logins, "https://example.org:4430/", true, true, submit).kind == DetailOffer::None);
    for (auto wrong : {"https://sub.example.org", "https://example.org.bad", "http://example.org", "null", ""}) {
        auto other = submit;
        other["frameOrigin"] = wrong;
        CHECK(login(other).kind == DetailOffer::None);
    }
    auto other = submit;
    other["topFrame"] = false;
    CHECK(login(other).kind == DetailOffer::None);
    other["topFrame"] = true;
    other["frameOrigin"] = "http://example.org";
    CHECK(Details(profile, forms, Logins, "http://example.org/", false, true, other).kind == DetailOffer::None);
    profile.passwordNever.insert(origin);
    CHECK(login(submit).kind == DetailOffer::None);
    profile.passwordNever.clear();
    auto offer = login(submit);
    CHECK(offer.Saving() && offer.SignIn() && PopulateSignIns(offer, store));
    CHECK(!offer.update && offer.summary == "Sam");
    CHECK(store.Save(offer.login));
    CHECK(!PopulateSignIns(offer, store));
    other = submit;
    other["password"] = "changed";
    auto update = login(other);
    CHECK(PopulateSignIns(update, store) && update.update);
    auto query = login(Json{{"type", "field"}, {"topFrame", true}, {"frameOrigin", origin}});
    CHECK(PopulateSignIns(query, store) && !query.Saving() && query.entries.size() == 1);
    CHECK(query.entries[0].values.empty() && query.entries[0].label == "Sam");
    CHECK(!query.Matches(url, false) && !query.Matches("https://example.org.bad/", true));
    CHECK(FillDetail(query, 1, store).empty());
    CHECK(Json::parse(FillDetail(query, 0, store))["password"] == "synthetic");
    std::vector<SignInSummary> saved;
    CHECK(store.Summaries(saved) && saved.size() == 1 && saved[0].site == origin);
    CHECK(saved[0].user == "Sam" && saved[0].id.empty());
    CHECK(!store.Forget({origin, "Sam", "bad id"}));
    CHECK(store.Forget(saved[0]) && FillDetail(query, 0, store).empty());
    CHECK(store.Summaries(saved) && saved.empty());

    auto form = [&](const Json& message) { return Details(profile, forms, Forms, url, true, false, message); };
    Json address {{"topFrame", true}, {"frameOrigin", origin}, {"type", "submit"},
        {"history", Json::array({{"q", "summit"}, {"q", "4111111111111111"}})},
        {"address", {{"givenName", "Sam"}, {"email", "sample@example.org"}, {"tel", "123"}}}};
    auto add = form(address);
    CHECK(add.Saving() && !add.SignIn() && SaveAddress(add, profile));
    CHECK(form(address).kind == DetailOffer::None);
    CHECK(profile.autoFillAddresses.size() == 1 && forms.Count() == 1);
    Json field {{"type", "field"}, {"topFrame", true}, {"frameOrigin", origin}, {"kind", "address"},
        {"field", "name"}, {"keys", {"name", "email"}}};
    auto reply = Json::parse(FillDetail(form(field), 0, store));
    CHECK(reply["givenName"] == "Sam" && reply["email"] == "sample@example.org" && !reply.contains("tel"));
    field["kind"] = "card";
    CHECK(form(field).kind == DetailOffer::None);
    field["kind"] = "history";
    field["history"] = "q";
    CHECK(Json::parse(FillDetail(form(field), 0, store))["historyValue"] == "summit");
    profile.formHistory = false;
    CHECK(form(field).kind == DetailOffer::None);
    for (bool passwords : {true, false}) {
        auto script = SavedDetailsScript(passwords);
        CHECK(script.find("window !== window.top") != script.npos && script.find("!window.isSecureContext") != script.npos);
        CHECK(script.find("frameOrigin: self.origin") != script.npos);
    }
    std::filesystem::remove_all(path);
    std::cout << "Saved detail tests passed\n";
}
