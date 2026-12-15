#pragma once
#include <memory>

class BView;
namespace summit {
class SharedProfile;
BView* MakeSyncPreferences(std::shared_ptr<SharedProfile> profile);
BView* MakeMobileSyncPreferences(std::shared_ptr<SharedProfile> profile);
}
