#pragma once

#include <string>
#include <vector>

namespace summit::win {

struct SpellingLanguage {
    std::string id;
    std::wstring name;
};

std::vector<SpellingLanguage> spellingLanguages();
void setSpelling(bool enabled, const std::string& language);

}
