#include "core/PasswordSuggestion.h"

#include <algorithm>
#include <iostream>
#include <set>

using namespace summit::passwords;

static int failures = 0;
static void Expect(bool right, const std::string& what)
{
    if (right) return;
    ++failures;
    std::cerr << "FAIL " << what << "\n";
}

static FormField Password(int index, std::string autocomplete = "", std::string name = "", std::string rules = "", int least = 0, int most = 0)
{
    return { index, "password", std::move(autocomplete), std::move(name), "", std::move(rules), least, most };
}

static bool Has(const std::string& text, std::string_view any) { return text.find_first_of(any) != std::string::npos; }
static bool Only(const std::string& text, std::string_view these) { return text.find_first_not_of(these) == std::string::npos; }

int main()
{
    using Fields = std::vector<int>;
    const FormField user { 0, "email", "username", "email", "", "", 0, 0 };
    // Which fields take a new password.
    Expect(NewPasswordFields({ user, Password(1, "current-password") }, 1).empty(), "a marked sign-in form");
    Expect(NewPasswordFields({ user, Password(1, "", "password") }, 1).empty(), "a sign-in form without marks");
    Expect(NewPasswordFields({ user, Password(1, "", "password"), Password(2, "", "pin") }, 1).empty(), "a password and a PIN");
    Expect(NewPasswordFields({ user, Password(1, "", "password"), Password(2, "one-time-code") }, 1).empty(), "a password and a code");
    Expect(NewPasswordFields({ user, Password(1, "new-password") }, 1) == Fields { 1 }, "one marked field");
    Expect(NewPasswordFields({ user, Password(1, "section-a New-Password") }, 1) == Fields { 1 }, "marks in any case, beside others");
    Expect(NewPasswordFields({ user, Password(1, "new-password") }, 0).empty(), "not in the field for the name");
    Expect(NewPasswordFields({ user, Password(1), Password(2) }, 2) == Fields { 1, 2 }, "a password and its repetition");
    Expect(NewPasswordFields({ Password(0, "current-password"), Password(1, "new-password"), Password(2, "new-password") }, 1) == Fields { 1, 2 }, "a marked change form");
    Expect(NewPasswordFields({ Password(0, "current-password"), Password(1, "new-password") }, 0).empty(), "not in the field for the old one");
    Expect(NewPasswordFields({ Password(0, "", "old_password"), Password(1, "", "password1"), Password(2, "", "password2") }, 2) == Fields { 1, 2 }, "a change form without marks");
    Expect(NewPasswordFields({ user, Password(1, "", "signup_password") }, 1) == Fields { 1 }, "one field whose name says it");
    Expect(NewPasswordFields({}, 0).empty(), "no fields");

    // The password without rules.
    std::set<std::string> seen;
    for (int i = 0; i < 300; ++i) {
        const auto password = SuggestPassword({ user, Password(1) }, { 1 });
        Expect(password.size() == 20 && Has(password, "ABCDEFGHJKLMNPQRSTUVWXYZ") && Has(password, "abcdefghijkmnopqrstuvwxyz") && Has(password, "23456789")
            && Has(password, "-_!@#") && !Has(password, "IlO01"), "20 characters of four kinds, none mistaken for another: " + password);
        seen.insert(password);
    }
    Expect(seen.size() == 300, "a new one each time");
    // The rules of the site.
    for (int i = 0; i < 300; ++i) {
        const auto lengths = SuggestPassword({ Password(1, "", "", "", 0, 12), Password(2, "", "", "", 10, 16) }, { 1, 2 });
        Expect(lengths.size() == 12, "the shortest maximum of both fields");
        Expect(SuggestPassword({ Password(1, "", "", "", 32) }, { 1 }).size() == 32, "a long minimum");
        const auto ruled = SuggestPassword({ Password(1, "", "", "minlength: 10; maxlength: 14; required: lower; required: digit; allowed: [-]; max-consecutive: 1;") }, { 1 });
        bool twice = false;
        for (size_t at = 1; at < ruled.size(); ++at) twice |= ruled[at] == ruled[at - 1];
        Expect(ruled.size() == 14 && Has(ruled, "abcdefghijkmnopqrstuvwxyz") && Has(ruled, "23456789") && Only(ruled, "abcdefghijkmnopqrstuvwxyz23456789-") && !twice, "rules: " + ruled);
        const auto either = SuggestPassword({ Password(1, "", "", "required: upper, [;$]") }, { 1 });
        Expect(either.size() == 20 && Only(either, "ABCDEFGHJKLMNPQRSTUVWXYZ;$"), "one of either, with a semicolon among the characters: " + either);
        const auto bracket = SuggestPassword({ Password(1, "", "", "required: digit; required: [-]]") }, { 1 });
        Expect(bracket.size() == 20 && Has(bracket, "-]") && Only(bracket, "23456789-]"), "a bracket among the characters: " + bracket);
    }
    // No offer rather than a wrong or a weak one.
    Expect(SuggestPassword({ Password(1, "", "", "", 0, 6) }, { 1 }).empty(), "six characters at most");
    Expect(SuggestPassword({ Password(1, "", "", "minlength: 20", 0, 12) }, { 1 }).empty(), "rules that contradict each other");
    Expect(SuggestPassword({ Password(1, "", "", "required: [a]; max-consecutive: 1") }, { 1 }).empty(), "a rule nothing can keep");
    Expect(SuggestPassword({ Password(1) }, { 1 }, [](uint32_t bound) { return bound; }).empty(), "no random numbers");
    for (const char* odd : { ";;;", "required", "required:", "required: [", "required: []", "minlength: -", "minlength: 99999999999999999999", "allowed: ]", ": : ;", "max-consecutive: 0" })
        SuggestPassword({ Password(1, "", "", odd) }, { 1 });
    // Every character is as likely as the others.
    std::vector<int> counts(256);
    for (int i = 0; i < 20000; ++i) {
        for (unsigned char c : SuggestPassword({ Password(1, "", "", "allowed: [abcde]") }, { 1 })) ++counts[c];
    }
    for (char c : std::string("abcde")) Expect(std::abs(counts[static_cast<unsigned char>(c)] - 80000) < 2500, "even choice of characters");
    if (!failures) std::cout << "password suggestion: all right\n";
    return failures ? 1 : 0;
}
