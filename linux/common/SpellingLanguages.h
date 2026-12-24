#pragma once
// Summit for Linux: the spelling dictionaries of this computer, for
// Preferences (#952). They are Enchant's, which the engine checks with.
#include <string>
#include <utility>
#include <vector>

namespace summit::desktop {

// "de_DE", "en_GB": installed ones, sorted, each once. Looks in the folders of
// Enchant's providers: for Preferences, not for the start.
std::vector<std::string> SpellingDictionaries();

// What Preferences offers: Profile::spellingLanguage and its words, the
// system's languages first. A chosen one that is not installed (another
// computer's, by sync) is there too, and says so.
std::vector<std::pair<std::string, std::string>> SpellingChoices(const std::string& chosen);

} // namespace summit::desktop
