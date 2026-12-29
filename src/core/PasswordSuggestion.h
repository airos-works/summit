#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// A strong password for a sign-up form (#953): which fields of a form take a
// new password, and one that keeps to the site's own rules. The front ends
// describe the fields, show the offer and fill it.
namespace summit::passwords {

struct FormField {
    int index = 0; // as the page's script counts them
    std::string type; // of the <input>
    std::string autocomplete, name, id; // attributes
    std::string rules; // passwordrules="minlength: 12; required: digit; ..."
    int minLength = 0, maxLength = 0; // 0: none
};

// The fields that take the new password (it, and its repetition), when the
// person is in one of them. Empty for a sign-in form, and whenever the form
// does not make it clear: an offer in the wrong place is worse than none.
std::vector<int> NewPasswordFields(const std::vector<FormField>&, int focused);

// A number below the bound, each equally likely.
using Random = std::function<uint32_t(uint32_t bound)>;

// A password that fits the rules of all given fields, of 20 characters where
// they allow it; empty when they contradict each other, or allow fewer than
// 8. Characters that are easily mistaken for others (I l 1 O 0) are left out
// where the site doesn't ask for them.
std::string SuggestPassword(const std::vector<FormField>&, const std::vector<int>& fields, const Random& = { });

} // namespace summit::passwords
