#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Messenger.h>
#include <Window.h>

namespace summit {
constexpr uint32 kMediaPanelState = 'mdps';
constexpr uint32 kMediaPanelClosed = 'mdpc';

BMessenger OpenMediaPanel(BWindow* owner, BRect anchor);
}
#endif
