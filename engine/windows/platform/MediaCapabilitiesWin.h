#pragma once

#include <wtf/Function.h>

namespace WebCore {

struct PlatformMediaCapabilitiesDecodingInfo;
struct PlatformMediaDecodingConfiguration;

// navigator.mediaCapabilities.decodingInfo() on Windows (#608): the answer of
// the engines that play the content (Summit's MSE and file players), as on
// air/OS. Without a factory WebCore reported every configuration unsupported.
void createMediaPlayerDecodingConfigurationWin(PlatformMediaDecodingConfiguration&&, Function<void(PlatformMediaCapabilitiesDecodingInfo&&)>&&);

}
