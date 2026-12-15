#pragma once

#include "core/LocalSignIns.h"
#include <jni.h>

namespace summit::android {
void InstallSignIns(JNIEnv*, const std::filesystem::path& directory, sync::Stores&);
std::shared_ptr<sync::LocalSignIns> SignIns();
}
