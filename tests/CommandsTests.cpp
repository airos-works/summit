// The address field's command palette (#631): calculator, fuzzy scorer,
// learning, quick create and the rows the front ends show.
#include <cctype>
#include <algorithm>
#include "core/Calculator.h"
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include "TestPosix.h"
#include <iostream>
#include <limits>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

void Calc(std::string_view text, std::optional<std::string> expected)
{
    const auto result = Calculate(text);
    Expect(result == expected, "Calculate(\"" + std::string(text) + "\") = " + result.value_or("(none)") + ", expected "
        + expected.value_or("(none)"));
}

std::string FirstCommand(std::string_view typed, const commands::Where& where = {}, const commands::Picks& picks = {})
{
    for (const auto& row : commands::Suggest(typed, where, picks, 1000000, 5, {}))
        if (row.kind == Suggestion::Kind::Command) return row.command;
    return {};
}
}

int main(int argc, char** argv)
{
    // summit_commands_tests TEXT [nopage]: the rows for TEXT, to tune the table.
    if (argc > 1) {
        const commands::Where where{argc < 3, false, false};
        for (const auto& row : commands::Suggest(argv[1], where, {}, 0, 8, {}))
            std::cout << static_cast<int>(row.kind) << " " << row.command << " " << row.title << " " << row.score << "\n";
        return 0;
    }
    // The evaluator.
    Calc("2*(3+4)", "14");
    Calc("1+2*3", "7");
    Calc("(1+2)*3", "9");
    Calc("2^3^2", "512");
    Calc("-2^2", "-4");
    Calc("(-2)^2", "4");
    Calc("−2**2", "-4");
    Calc("2^-2^2", "0.0625");
    Calc("-2^-2", "-0.25");
    Calc("4 * -2^2", "-16");
    Calc("2^+3", "8");
    Calc("sqrt(-1)^0", std::nullopt);
    Calc("(1e300 * 1e300)^0", std::nullopt);
    Calc("1 / exp(1000)", std::nullopt);
    Calc("1^(10^1000)", std::nullopt);
    Calc("1 / (1e308 + 1e308)", std::nullopt);
    Calc(std::string(65, '+') + "1+1", std::nullopt);
    Calc(std::string(64, '+') + "1+1", "2");
    Calc("2**10", "1024");
    Calc("-3+5", "2");
    Calc("10/4", "2.5");
    Calc("1/3", "0.333333333333");
    Calc("7 % 3", "1");
    Calc("50%", "0.5");
    Calc("20% of 50", "10");
    Calc("(5+5) % OF (200+30)", "23");
    Calc("2 / 50%", "4");
    Calc("5% * 500", "25");
    Calc("7%3", "1");
    Calc("7 % -3", "1");
    Calc("5!", "120");
    Calc("-3!", "-6");
    Calc("(2+3)!/4!", "5");
    Calc("0!", "1");
    Expect(Evaluate("170!").has_value(), "largest finite factorial");
    Calc("sin(90°)", "1");
    Calc("sin(π / 2)", "1");
    Calc("τ/pi + tau/π", "4");
    Calc("atan(1) / 45°", "1");
    Calc("asin(0)+acos(1)+sinh(0)+cosh(0)+tanh(0)", "1");
    Calc("LOG2(8) + log10(1000) + cbrt(-27)", "3");
    Calc("log(8, 2)", "3");
    Calc("log(1,000)", "3");
    Calc("pow(2,3^2)", "512");
    Calc("max(1, 2 * 4, -7) + min(4, 2)", "10");
    Calc("min(max(1,234), pow(2, 10), 250)", "234");
    Calc("max(sqrt(1,600), 7) + 1,000", "1040");
    Calc("max(10%, 25% of 8)", "2");
    for (const auto* invalid : { "50% off", "20% of", "20 of 50", "50%%", "70% cotton", "4%0", "(-1)!", "1.5!",
             "171!", "5!bang", "90°C", "τ", "π", "log(1, 1)", "log(2, 0)", "pow(2)", "pow(-2,0.5)", "pow(1,2,3)",
             "min()", "max(2,)", "min(,1)", "max(2,,1)", "max(sqrt(-1), 2)", "sqrt(2, 3)", "log2(3, 2)" })
        Calc(invalid, std::nullopt);
    Calc("1,000 * 3", "3000");
    Calc("1.5e3 + 1", "1501");
    Calc("sqrt(16) + abs(-2)", "6");
    Calc("2 × 3 ÷ 4", "1.5");
    Calc("= 2+2", "4");
    Calc("round(pi*100)/100", "3.14");
    Calc("0.1+0.2", "0.3");
    Calc("-0*1", "0");
    // Not calculations.
    Calc("42", std::nullopt);
    Calc("-42", std::nullopt);
    Calc("pi", std::nullopt);
    Calc("1.2.3", std::nullopt);
    Calc(" 2026-12-25 ", std::nullopt);
    Calc("2026-1-5", std::nullopt);
    Calc("=2026-12-25", "1989");
    Calc("2026-12-25=", "1989");
    Calc("2026 - 12 - 25", "1989");
    Calc("2026-12-25+1", "1990");
    Calc("2026-13-5", "2008");
    Calc("2026-1-32", "1993");
    Calc("2026-0-1", "2025");
    Calc("10-1-5", "4");
    Expect(Evaluate("2026-12-25") == 1989, "only the command provider filters dates");
    Calc("1/0", std::nullopt);
    Calc("2*", std::nullopt);
    Calc("(2+3", std::nullopt);
    Calc("192.168.1.1", std::nullopt);
    Calc("example.com", std::nullopt);
    Calc("5 km in miles", std::nullopt);
    Calc("alert(1)", std::nullopt);
    Calc("2+2; 3", std::nullopt);
    Calc(std::string(300, '1') + "+1", std::nullopt);
    Calc(std::string(200, '(') + "1" + std::string(200, ')'), std::nullopt);
    Expect(Evaluate("2*(3+4)") == 14.0, "Evaluate");

    // The conversion provider accepts only complete requests with units on
    // both sides. Keep bare numbers and ordinary searches out of this row.
    auto convert = [](std::string_view text, std::optional<std::string> expected) {
        const auto result = ConvertUnits(text);
        Expect(result == expected, "ConvertUnits(" + std::string(text) + ") = " + result.value_or("(none)")
            + ", expected " + expected.value_or("(none)"));
    };
    convert("5 km in miles", "3.10685596119 mi");
    convert("  5 in in cm  ", "12.7 cm");
    convert("12in to feet", "1 ft");
    convert("1,000 mm → m", "1 m");
    convert("1 nautical   mile\tTO\tkm", "1.852 km");
    convert("= (2+3) mi -> km", "8.04672 km");
    convert("1.e2 metres in kilometers", "0.1 km");
    convert("2 LB in g", "907.18474 g");
    convert("1 stone to ounces", "224 oz");
    convert("90 min as h", "1.5 h");
    convert("1 week in days", "7 d");
    convert("60mph into km/h", "96.56064 km/h");
    convert("1 kn in kph", "1.852 km/h");
    convert("36 km/h in m/s", "10 m/s");
    convert("100°C to f", "212 °F");
    convert("0 Celsius in Kelvin", "273.15 K");
    convert("273.15 K to °C", "0 °C");
    convert("−40 °F→°C", "-40 °C");
    convert("1 gallon in litres", "3.785411784 L");
    convert("1 UK gal to L", "4.54609 L");
    convert("2 fl oz to ml", "59.147059125 mL");
    convert("1 cup in tbsp", "16 US tbsp");
    convert("1 imperial pint in UK fl oz", "20 imp fl oz");
    convert("1 GiB to MB", "1073.741824 MB");
    convert("1 KB to bytes", "1000 B");
    convert("8 Mb to MB", "1 MB");
    convert("1MB=Mb", "8 Mb");
    convert("1 Kib to B", "128 B");
    convert("2 MiB to bits", "16777216 b");
    for (const auto* invalid : { "5 kg in miles", "5 in miles", "in to cm", "0.5", "5 km", "5 km in", "kg in lb",
             "5 km to miles today", "10 km in 2 hours", "60 min to h?", "1 mile to cm/s", "1 oz to fl oz",
             "2* km to cm", "1/0 m to km", "1e308 km to mm", "12 kmtoin", "1.2.3 m to ft", "2 days to Christmas" })
        convert(invalid, std::nullopt);
    convert(std::string(250, '1') + "0 km in m", std::nullopt);

    // The scorer.
    Expect(commands::Score("reader view", "Reader View") == 1e6, "whole name");
    Expect(commands::Score("read", "Reader View") > 9e4, "start of the name");
    Expect(commands::Score("view", "Reader View") > 4e4 && commands::Score("view", "Reader View") < 1e5, "start of a word");
    Expect(commands::Score("rdv", "Reader View") > 0, "characters in order");
    Expect(commands::Score("rdv", "Reader View") < commands::Score("rea", "Reader View"), "runs weigh more");
    Expect(commands::Score("xyz", "Reader View") == 0, "missing characters");
    Expect(commands::Score("pv", "Picture View") > commands::Score("pv", "apple view"), "word starts weigh more");

    // The five commands the issue names, with their shortcuts.
    Expect(FirstCommand("pip") == "picture-in-picture", "pip");
    Expect(FirstCommand("tor") == "new-tor-window", "tor");
    Expect(FirstCommand("reader") == "reader", "reader");
    Expect(FirstCommand("clear history") == "clear-history", "clear history");
    Expect(FirstCommand("translate") == "translate-page", "translate");
    Expect(FirstCommand("adblock") == "settings:privacy", "settings search: adblock");
    Expect(FirstCommand("proxy") == "settings:network", "settings search: proxy");
    Expect(FirstCommand("pop-ups as") == "setting:pop-ups-tabs", "one setting: pop-ups as tabs");
    Expect(FirstCommand("wheel") == "setting:command-wheel-zoom" || FirstCommand("wheel") == "setting:wheel-zoom", "one setting: wheel zoom");
    Expect(FirstCommand("camera") == "settings:sites", "sections stay");
    Expect(FirstCommand("devtools") == "developer-tools", "synonyms");
    Expect(FirstCommand("pin tab") == "pin-tab" && FirstCommand("close other") == "close-other-tabs" && FirstCommand("mute all") == "mute-all-tabs", "tab commands");
    Expect(FirstCommand("go to space 3") == "space-3", "a space by its number");
    for (const auto& row : commands::Suggest("space", {}, {}, 1000000, 50, {})) Expect(!row.command.starts_with("space-"), "not nine rows for \"space\"");
    for (const auto& command : commands::All())
        if (commands::AddedIn2027(command.id)) {
            Expect(command.shortcut.empty(), std::string(command.id) + ": no default keys");
            Expect(commands::Suggest(command.label, {}, {}, 1000000, 50, [](std::string_view) { return false; }).empty(), std::string(command.id) + ": not offered where it isn't supported");
        }
    for (const auto* id : { "pin-tab", "favorite-tab", "back-to-pin", "return-pins", "new-pin-folder", "new-space", "move-to-space", "space-1", "clear-space",
             "copy-space-links", "export-spaces", "show-archive", "lock-space", "watch-page" })
        Expect(!commands::Available(*commands::Find(id), { true, true, false }) && !commands::Available(*commands::Find(id), { true, false, true }), std::string(id) + ": in ordinary windows only");
    Expect(FirstCommand("next space") == "next-space" && FirstCommand("previous space") == "previous-space", "the spaces' commands");
    for (const auto& row : commands::Suggest("next space", {true, true, false}, {}, 0, 5, {}))
        Expect(row.command != "next-space", "no spaces in a private window");
    // In a Tor window, Tor's own command is there too.
    commands::Where tor{true, true, true};
    bool circuit = false;
    for (const auto& row : commands::Suggest("tor", tor, {}, 0, 5, {})) circuit |= row.command == "new-tor-circuit";
    Expect(circuit, "new Tor connection in a Tor window");
    for (const auto& row : commands::Suggest("reader", {false, false, false}, {}, 0, 5, {}))
        Expect(row.command != "reader", "page commands need a page");
    // Shortcuts as the front end gives them; unsupported commands left out.
    auto rows = commands::Suggest("pip", {}, {}, 0, 5, [](std::string_view id) { return id != "reader"; },
        [](std::string_view id) { return id == "picture-in-picture" ? std::string("Cmd+Shift+P") : std::string(); });
    Expect(!rows.empty() && rows[0].label == "Cmd+Shift+P", "the live shortcut");
    rows = commands::Suggest("reader", {}, {}, 0, 5, [](std::string_view id) { return id != "reader"; });
    for (const auto& row : rows) Expect(row.command != "reader", "unsupported commands are not offered");
    // Addresses and short text are not commands.
    Expect(commands::Suggest("github.com/reader", {}, {}, 0, 5, {}).empty(), "an address");
    Expect(commands::Suggest("r", {}, {}, 0, 5, {}).empty(), "one letter");
    // The calculator comes first.
    rows = commands::Suggest("2*(3+4)", {}, {}, 0, 5, {});
    Expect(!rows.empty() && rows[0].kind == Suggestion::Kind::Calculator && rows[0].url == "14" && rows[0].title == "= 14", "calculator row");
    Expect(commands::Suggest("2026-12-25", {}, {}, 0, 5, {}).empty(), "leave a date for search");
    rows = commands::Suggest("20% of 50", {}, {}, 0, 5, {});
    Expect(!rows.empty() && rows[0].kind == Suggestion::Kind::Calculator && rows[0].url == "10" && rows[0].title == "= 10", "percentage row");
    rows = commands::Suggest("5 mi to km", {}, {}, 0, 5, {});
    Expect(!rows.empty() && rows[0].kind == Suggestion::Kind::Calculator && rows[0].url == "8.04672 km"
        && rows[0].title == "= 8.04672 km", "conversion row copies the unit");

    // Quick create.
    rows = commands::Suggest("new doc", {}, {}, 0, 5, {});
    Expect(!rows.empty() && rows[0].kind == Suggestion::Kind::QuickCreate && rows[0].url == "https://doc.new", "new doc");
    rows = commands::Suggest("new meeting", {}, {}, 0, 5, {});
    Expect(!rows.empty() && rows[0].url == "https://meet.new", "new meeting");
    rows = commands::Suggest("new sheet", {}, {}, 0, 5, {});
    Expect(!rows.empty() && rows[0].url == "https://sheet.new", "new sheet");
    for (const auto& row : commands::Suggest("new doc", {}, {}, 0, 5, {}))
        Expect(row.url != "https://meet.new", "quick create matches words' starts, not scattered letters");
    for (const auto& create : commands::QuickCreates()) Expect(create.url.starts_with("https://") && create.url.ends_with(".new"), "a .new site");

    // Learning: a pick moves the command ahead for that text, and fades.
    commands::Picks picks;
    const int64_t now = 1700000000;
    Expect(FirstCommand("trans", {}, picks) == "translate-page", "before learning");
    commands::RecordPick(picks, "Trans", "settings:languages", now);
    commands::RecordPick(picks, "trans", "settings:languages", now);
    Expect(commands::PickWeight(picks, "trans", "settings:languages", now) == 2, "two picks");
    std::string first;
    for (const auto& row : commands::Suggest("trans", {}, picks, now, 5, {}))
        if (row.kind == Suggestion::Kind::Command) { first = row.command; break; }
    Expect(first == "settings:languages", "learnt pick first");
    for (const auto& row : commands::Suggest("trans", {}, picks, now, 5, {}))
        Expect(row.preferred == (row.command == "settings:languages"), "a learnt pick is Enter's");
    for (const auto& row : commands::Suggest("trans", {}, picks, now + 70 * 86400, 5, {}))
        Expect(!row.preferred, "no longer Enter's after two half-lives");
    for (const auto* query : { "tra", " TRANSL " }) {
        const auto related = commands::Suggest(query, {}, picks, now, 5, {});
        Expect(!related.empty() && related.front().command == "settings:languages",
            "keep a learned row visible while typing or deleting");
        for (const auto& row : related)
            Expect(!row.preferred, "a partial match never takes Enter");
        Expect(commands::PickWeight(picks, query, "settings:languages", now) == 0, "exact weight stays separate");
        const auto stale = commands::Suggest(query, {}, picks, now + 180 * 86400, 5, {});
        Expect(!stale.empty() && stale.front().command == "translate-page", "forget weak related choices");
    }
    {
        auto often = picks;
        for (int i = 0; i < 60; ++i) commands::RecordPick(often, "trans", "settings:languages", now);
        Expect(FirstCommand("translate", {}, often) == "translate-page", "prefixes cannot swamp a complete word");
        commands::RecordPick(often, "tra", "translate-page", now);
        auto exact = commands::Suggest("tra", {}, often, now, 1, {});
        Expect(exact.size() == 1 && exact.front().command == "translate-page" && exact.front().preferred,
            "a recent exact choice wins a close match");
        auto filtered = commands::Suggest("transl", {}, often, now, 1, [](auto id) { return id != "settings:languages"; });
        Expect(filtered.size() == 1 && filtered.front().command == "translate-page", "learning respects available commands");
        const auto languages = [now](const auto& choices, std::string_view query) {
            for (const auto& row : commands::Suggest(query, {}, choices, now, 10, {}))
                if (row.command == "settings:languages") return row.score;
            return 0.0;
        };
        Expect(languages(often, "lang") == languages(commands::Picks{}, "lang"), "ignore unrelated choices");
        commands::RecordPick(often, "new private window with t", "new-tor-window", now);
        const auto longInput = commands::Suggest("new private window with tor", {}, often, now, 1, {});
        Expect(longInput.size() == 1 && longInput.front().command == "new-tor-window" && !longInput.front().preferred,
            "a shared truncated prefix never takes Enter");
    }
    const double month = commands::PickWeight(picks, "trans", "settings:languages", now + 30 * 86400);
    Expect(month > 0.99 && month < 1.01, "30-day half-life");
    for (int i = 0; i < 40; ++i) commands::RecordPick(picks, "prefix" + std::to_string(i), "reader", now + i);
    Expect(picks["reader"].size() == 16, "at most 16 prefixes a command");
    commands::RecordPick(picks, std::string(40, 'x'), "reader", now);
    Expect(commands::PickWeight(picks, std::string(30, 'x'), "reader", now) > 0, "prefixes cut to 24 bytes");
    {
        Profile saved;
        const auto stem = std::string(23, 'a');
        const auto typed = stem + "é";
        const auto fits = std::string(20, 'x') + "🌐";
        commands::RecordPick(saved.commandPicks, typed, "reader", now);
        commands::RecordPick(saved.commandPicks, fits + "y", "reader", now);
        Expect(saved.commandPicks["reader"].contains(stem), "no partial UTF-8 in a saved key");
        Expect(saved.commandPicks["reader"].contains(fits), "keep a character ending at the limit");
        std::filesystem::path folder = MakeTestFolder("summit-command-picks");
        Expect(!folder.empty(), "create a temporary profile folder");
        if (!folder.empty()) {
            std::string error;
            auto file = folder / "profile.json";
            Expect(saved.Save(file, error, now), "save command choices");
            auto loaded = Profile::Load(file, error);
            Expect(error.empty() && commands::PickWeight(loaded.commandPicks, typed, "reader", now) == 1,
                "a command learned across the size boundary survives a restart");
            std::filesystem::remove_all(folder);
        }
        constexpr auto earliest = std::numeric_limits<int64_t>::min();
        constexpr auto latest = std::numeric_limits<int64_t>::max();
        commands::Picks aged;
        commands::RecordPick(aged, "reader", "reader", earliest);
        Expect(commands::PickWeight(aged, "reader", "reader", latest) == 0, "a distant past timestamp expires");
        commands::RecordPick(aged, "read", "reader", now - 150 * 86400);
        commands::RecordPick(aged, "re", "reader", now - 120 * 86400);
        commands::RecordPick(aged, "rea", "reader", now);
        Expect(aged["reader"].size() == 2 && aged["reader"].contains("re"), "forget negligible inputs on reuse");
        Expect(commands::PickWeight(aged, "rea", "reader", earliest) == 1, "a clock going backwards preserves the count");
    }

    // The address field finds every setting its platform has by name (#952).
    for (const auto platform : {settings::kAirOS, settings::kGNOME, settings::kKDE, settings::kWindows}) {
        const auto has = [&](std::string_view id) {
            if (!id.starts_with("setting:")) return true;
            const auto* setting = settings::Find(id.substr(8));
            return setting && (setting->platforms & platform);
        };
        for (const auto& setting : settings::All()) {
            if (setting.label.find_first_of("/:.?#@") != std::string_view::npos) continue; // Taken for an address.
            const auto* command = commands::Find("setting:" + std::string(setting.id));
            Expect(command, std::string(setting.id) + " can be run");
            if (!command || command->label != setting.label) continue; // Among the commands, by another name.
            bool found = false;
            const auto same = [](std::string_view a, std::string_view b) {
                return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
            };
            size_t named = 0;
            // By itself, or as the command of the same name (#1330).
            const auto rows = commands::Suggest(setting.label, {}, {}, 0, 5, has);
            for (const auto& row : rows) {
                found |= row.command == "setting:" + std::string(setting.id) || (same(row.title, setting.label) && (setting.platforms & platform));
                named += same(row.title, setting.label);
            }
            Expect(named <= 1, "once in the list: " + std::string(setting.label));
            Expect(found == bool(setting.platforms & platform), "the address field and \"" + std::string(setting.label) + "\" on platform "
                + std::to_string(platform));
        }
        size_t single = 0;
        rows = commands::Suggest("sites", {}, {}, 0, 5, has);
        for (const auto& row : rows) single += row.command.starts_with("setting:");
        Expect(rows.size() <= 5 && single <= 3, "three settings at most");
    }
    rows = commands::Suggest("filter lists", {}, {}, 0, 5, [](std::string_view) { return true; });
    Expect(!rows.empty() && rows.front().command == "setting:content-blocking-lists", "filter lists");
    {
        const auto supported = [](auto id) { return id == "setting:content-blocking-lists"; };
        const auto before = commands::Suggest("filter lis", {}, {}, now, 1, supported);
        commands::RecordPick(picks, "filter lists", "setting:content-blocking-lists", now);
        const auto after = commands::Suggest("filter lis", {}, picks, now, 1, supported);
        Expect(before.size() == 1 && after.size() == 1 && after.front().score > before.front().score
            && !after.front().preferred, "learn related inputs for individual settings too");
    }
    Expect(commands::Find("setting:content-blocking-lists") && !commands::Find("setting:nothing"), "a setting's row by its id");
    for (const auto& row : commands::Suggest("filter lists", {}, {}, 0, 5, {}))
        Expect(!row.command.starts_with("setting:content"), "no setting without knowing whether it is there");

    // Clearing history from a time on forgets the picks made since (#631).
    Profile profile;
    commands::RecordPick(profile.commandPicks, "pip", "picture-in-picture", 100);
    commands::RecordPick(profile.commandPicks, "tor", "new-tor-window", 300);
    profile.ForgetVisitsSince(200);
    Expect(profile.commandPicks.size() == 1 && profile.commandPicks.contains("picture-in-picture"), "picks forgotten with history");
    profile.ForgetVisitsSince(0);
    Expect(profile.commandPicks.empty(), "all picks forgotten");

    // Every command has a unique id and a label.
    for (const auto& command : commands::All()) {
        Expect(!command.label.empty(), "label");
        Expect(commands::Find(command.id) == &command, "unique id " + std::string(command.id));
        if (commands::IsSetting(command)) Expect(settings::Find(commands::SettingID(command)), "a setting " + std::string(command.id));
    }

    if (failures) return 1;
    std::cout << "commands: ok\n";
    return 0;
}
