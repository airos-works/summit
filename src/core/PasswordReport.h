#pragma once
#include "CloudSync.h"

#include <functional>
#include <optional>

namespace summit {
// Preferences' tools for saved passwords, for front ends that keep them in a
// LocalSignIns store. Shared: no system APIs.

// What a check found, for the person: weak passwords, those used on more
// than one site and, with ask, those known from data breaches. ask gets the
// first 5 characters of a password's SHA-1 and gives Have I Been Pwned's
// answer for them (BreachCount), or says in error why there is none; nothing
// more is asked after that. With a cancelled that says true it ends early.
using AskRange = std::function<std::optional<std::string>(const std::string& prefix, std::string& error)>;
std::string PasswordReport(const std::vector<sync::Login>&, const AskRange& ask = {}, const std::function<bool()>& cancelled = {});

// All of them as Firefox and Chrome write such a file (ReadPasswordsCSV reads
// it), by site and name. Clear text: erase it after use.
std::string PasswordsCSV(std::vector<sync::Login>);
}
