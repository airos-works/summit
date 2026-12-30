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
    if (argc == 2 && std::string_view(argv[1]) == "--picture") {
        std::cout << StandInsForPages(false, false, true, "testchannel").page;
        return 0;
    }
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
    const auto request = submit.dump();
    CHECK(WebDetailRequest(profile, forms, Logins, url, true, false, true, request).kind == DetailOffer::SavePassword);
    CHECK(WebDetailRequest(profile, forms, Logins, url, true, true, true, request).kind == DetailOffer::None);
    CHECK(WebDetailRequest(profile, forms, Logins, url, false, false, true, request).kind == DetailOffer::None);
    CHECK(WebDetailRequest(profile, forms, Logins, "https://example.org:8080/", true, false, true, request).kind == DetailOffer::None);
    CHECK(WebDetailRequest(profile, forms, Logins, url, true, false, true, std::string(262145, 'x')).kind == DetailOffer::None);
    CHECK(WebDetailRequest(profile, forms, Logins, url, true, false, true, "[]").kind == DetailOffer::None);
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

    // A sign-up form's new password (#953).
    const Json mail {{"type", "email"}, {"autocomplete", "username"}}, fresh {{"type", "password"}, {"autocomplete", "new-password"}, {"rules", "minlength: 8; maxlength: 12; allowed: digit, lower"}, {"max", 12}};
    const Json signUp {{"type", "field"}, {"topFrame", true}, {"frameOrigin", origin}, {"focused", 1}, {"fields", {mail, fresh, fresh}}};
    auto made = login(signUp);
    CHECK(made.kind == DetailOffer::NewPassword && made.OfPassword() && !made.SignIn() && !made.Saving() && made.entries.size() == 1);
    CHECK(made.login.password.size() == 12 && made.entries[0].detail == made.login.password);
    CHECK(Json::parse(FillDetail(made, 0, store)) == Json({{"newPassword", made.login.password}, {"fields", {1, 2}}}));
    CHECK(FillDetail(made, 1, store).empty());
    other = signUp;
    other["fields"] = Json::array({mail, Json{{"type", "password"}, {"autocomplete", "current-password"}}});
    CHECK(login(other).kind == DetailOffer::Password);
    for (const Json& wrong : {Json(7), Json("x"), Json::array({1, 2}), Json()}) {
        other["fields"] = wrong;
        CHECK(login(other).kind == DetailOffer::Password);
    }
    profile.suggestPasswords = false;
    CHECK(login(signUp).kind == DetailOffer::Password);
    profile.suggestPasswords = true;
    profile.passwordNever.insert(origin);
    CHECK(login(signUp).kind == DetailOffer::Password);
    profile.passwordNever.clear();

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
    // Payment cards: only with a store, never the number in the list.
    bool canOpen = true;
    LocalCards cards(path / "cards.bin", [&](bool seal, std::string_view input, std::string& out) {
        if (!seal && !canOpen) return false;
        out = seal ? local.Seal("cards", input) : local.Open("cards", input);
        return true;
    });
    auto pay = [&](const Json& message) { return Details(profile, forms, Forms, url, true, false, message, false, &cards); };
    Json bought {{"topFrame", true}, {"frameOrigin", origin}, {"type", "submit"}, {"history", Json::array({{"city", "Oslo"}})},
        {"card", {{"number", "4111 1111 1111 1111"}, {"name", "Sam Sample"}, {"month", 4}, {"year", 2031}}}};
    CHECK(form(bought).kind == DetailOffer::None);
    const auto remembered = forms.Count();
    auto card = pay(bought);
    CHECK(card.kind == DetailOffer::SaveCard && card.Saving() && card.OfCard() && !card.SignIn() && !card.update);
    CHECK(card.summary == "Visa •••• 1111, Sam Sample, 04/2031" && forms.Count() == remembered);
    CHECK(cards.Save(card.card) && pay(bought).kind == DetailOffer::None);
    bought["card"]["year"] = 2033;
    card = pay(bought);
    CHECK(card.update && cards.Save(card.card));
    std::vector<AutoFillCard> kept;
    CHECK(cards.List(kept) && kept.size() == 1 && kept[0].year == 2033 && kept[0].name == "Sam Sample");
    field["keys"] = {"ccNumber", "ccExp"};
    card = pay(field);
    CHECK(card.kind == DetailOffer::Card && card.entries.size() == 1 && card.entries[0].label == "Visa •••• 1111");
    CHECK(card.entries[0].detail == "Sam Sample, 04/2033" && card.entries[0].values.find("4111") == std::string::npos);
    CHECK(FillDetail(card, 0, store).empty());
    reply = Json::parse(FillDetail(card, 0, store, &cards));
    CHECK(reply["ccNumber"] == "4111111111111111" && !reply.contains("ccName") && !reply.contains("cardId"));
    CHECK(Details(profile, forms, Forms, "http://example.org/", false, false, field, false, &cards).kind == DetailOffer::None);
    auto wrong = kept[0];
    wrong.number = "4111111111111112";
    CHECK(!cards.Save(wrong));
    // A file this system account cannot open is kept, and never written over.
    canOpen = false;
    CHECK(cards.Unopenable() && !cards.List(kept) && !cards.Save(card.card) && !cards.Remove(wrong.id) && pay(field).kind == DetailOffer::None);
    CHECK(cards.SetAside().filename() == "cards-old-1.bin" && !cards.Unopenable() && cards.List(kept) && kept.empty());
    canOpen = true;
    CHECK(pay(field).kind == DetailOffer::None && cards.SetAside().empty());
    CHECK(SavedDetailsScript(false, true).find("summitKeepsCards = true") != std::string::npos);
    CHECK(SavedDetailsScript(false).find("summitKeepsCards = false") != std::string::npos);
    CHECK(SavedDetailsScript(false).find("summitDialogAsks = true") != std::string::npos);
    CHECK(SavedDetailsScript(true, true, true).find("summitDialogAsks = false") != std::string::npos);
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
