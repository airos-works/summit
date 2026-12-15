#pragma once
#include <filesystem>
#include <jni.h>

namespace summit::android {
// Called on the profile thread under gLock.
void OpenSync(JNIEnv*, const std::filesystem::path& profile, const std::filesystem::path& helper, bool available);
}
