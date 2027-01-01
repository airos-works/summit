#pragma once
#if SUMMIT_MODERN_WEBKIT
#include "FeatureMessages.h"
#include <Messenger.h>
#include <Slider.h>
#include <Window.h>
#include <string>

namespace summit {
constexpr uint32 kMediaPanelState = 'mdps';
constexpr uint32 kMediaPanelClosed = 'mdpc';

// Minutes and seconds.
std::string MediaTime(double seconds);

// The position or the volume of what a tab plays: sends kMediaCardCommand
// with "command" (its name) and "be:value" to its window.
class MediaSlider final : public BSlider {
public:
    MediaSlider(const char* name, int32 maximum);
    // row: "tab" and "generation" of the page.
    void Refresh(int32 value, const BMessage& row);
};

BMessenger OpenMediaPanel(BWindow* owner, BRect anchor);
}
#endif
