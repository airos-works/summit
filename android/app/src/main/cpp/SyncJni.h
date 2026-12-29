#pragma once
#include <cstdint>
#include <filesystem>
#include <jni.h>
#include <string>

namespace summit::android {
// Called on the profile thread under gLock.
void OpenSync(JNIEnv*, const std::filesystem::path& profile, const std::filesystem::path& helper, bool available);
// What was typed into forms (#1321), under gLock: last used from since to until (seconds since 1970; since 0: all of it),
// or on a site. On disk when they return.
size_t ClearForms(int64_t since, int64_t until);
void ForgetFormsOfSite(const std::string& site);
// Beside a choice that clears it, or "".
const char* FormsSyncedText();
}
