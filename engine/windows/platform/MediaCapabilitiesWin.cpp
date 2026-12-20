#include "config.h"
#include "MediaCapabilitiesWin.h"

#include "MIMEType.h"
#include "MediaPlayer.h"
#include "PlatformMediaCapabilitiesDecodingInfo.h"
#include "PlatformMediaDecodingConfiguration.h"
#include <wtf/text/MakeString.h>

namespace WebCore {

static bool engineSupports(PlatformMediaDecodingType type, const String& contentType)
{
    MediaEngineSupportParameters parameters;
    parameters.platformType = type;
    parameters.type = MIMEType::parse(contentType);
    return MediaPlayer::supportsType(parameters) != MediaPlayer::SupportsType::IsNotSupported;
}

void createMediaPlayerDecodingConfigurationWin(PlatformMediaDecodingConfiguration&& configuration, Function<void(PlatformMediaCapabilitiesDecodingInfo&&)>&& callback)
{
    bool supported = true;
    if (auto& video = configuration.video) {
        // The frame rate as a type parameter, as Media Source asks.
        auto contentType = video->contentType;
        if (video->framerate > 0)
            contentType = makeString(contentType, "; framerate="_s, video->framerate);
        supported &= engineSupports(configuration.type, contentType);
        // Frames are presented as 8-bit sRGB without alpha.
        if (video->alphaChannel.value_or(false) || video->hdrMetadataType
            || (video->transferFunction && *video->transferFunction != PlatformMediaCapabilitiesTransferFunction::SRGB))
            supported = false;
    }
    if (auto& audio = configuration.audio) {
        supported &= engineSupports(configuration.type, audio->contentType);
        if (audio->spatialRendering.value_or(false))
            supported = false;
    }

    PlatformMediaCapabilitiesDecodingInfo info;
    info.supported = supported;
    info.smooth = supported;
    // The decoder picks D3D11VA, NVDEC or software per track, after this
    // answer: claim no power efficiency it cannot promise.
    info.powerEfficient = false;
    info.configuration = WTF::move(configuration);
    callback(WTF::move(info));
}

}
