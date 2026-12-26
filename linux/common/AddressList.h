// The two desktop lists use the same rows and action targets (#1330).
#pragma once
#include "core/AddressField.h"

namespace summit {
struct Profile;
namespace desktop {
class Window;

struct AddressChoice {
    std::string title, detail, target;
    const char* gnomeIcon;
    const char* kdeIcon;
    std::string command = {}, calculation = {}, site = {}, engine = {};
    int64_t tabID = 0;
    bool enter = false;
};

struct AddressList {
    std::string completion;
    std::vector<AddressChoice> choices;
    size_t lateSearchPlace = 0;
};

AddressList MakeAddressList(Window&, const Profile&, const std::string& text, AddressMatches,
    const std::function<bool(std::string_view)>& supported, const std::function<std::string(std::string_view)>& shortcut);
}
}
