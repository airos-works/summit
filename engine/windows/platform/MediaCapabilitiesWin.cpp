#include "config.h"
#include "MediaCapabilitiesWin.h"

#include "MIMEType.h"
#include "MediaPlayer.h"
#include "PlatformMediaCapabilitiesDecodingInfo.h"
#include "PlatformMediaDecodingConfiguration.h"
#include "SummitDecoder.h"
#include "PlaybackQualityWin.h"
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/WorkQueue.h>
#include <wtf/text/MakeString.h>

namespace WebCore {

static bool engineSupports(PlatformMediaDecodingType type, const String& contentType)
{
    MediaEngineSupportParameters parameters;
    parameters.platformType = type;
    parameters.type = MIMEType::parse(contentType);
    return MediaPlayer::supportsType(parameters) != MediaPlayer::SupportsType::IsNotSupported;
}

struct VideoFormat {
    AVCodecID codec { AV_CODEC_ID_NONE };
    bool tenBit { false };
};

// The codec string's format, if it is one that adapters may decode.
static VideoFormat videoFormat(const String& contentType)
{
    auto type = MIMEType::parse(contentType);
    if (!type)
        return { };
    for (auto& codec : type->codecs()) {
        auto field = [&](unsigned index) {
            auto fields = codec.split('.');
            return index < fields.size() ? fields[index] : String();
        };
        if (codec.startsWith("avc1"_s) || codec.startsWith("avc3"_s))
            return { AV_CODEC_ID_H264, codec.length() > 6 && codec.substring(5, 2).convertToASCIILowercase() == "6e"_s };
        if (codec.startsWith("hvc1"_s) || codec.startsWith("hev1"_s))
            return { AV_CODEC_ID_HEVC, field(1) == "2"_s };
        if (codec.startsWith("vp09"_s) && (field(1) == "00"_s || field(1) == "02"_s))
            return { AV_CODEC_ID_VP9, field(1) == "02"_s };
        if (codec == "vp9"_s)
            return { AV_CODEC_ID_VP9 };
        if (codec.startsWith("av01"_s) && field(1) == "0"_s)
            return { AV_CODEC_ID_AV1, field(3) == "10"_s };
    }
    return { };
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
    info.powerEfficient = false;
    auto format = supported && configuration.video ? videoFormat(configuration.video->contentType) : VideoFormat { };
    int width = configuration.video ? configuration.video->width : 0;
    int height = configuration.video ? configuration.video->height : 0;
    if (format.codec != AV_CODEC_ID_NONE && configuration.type == PlatformMediaDecodingType::MediaSource)
        info.smooth = SummitMedia::PlaybackQuality::smooth(format.codec, width, height, configuration.video->framerate, MonotonicTime::now().secondsSinceEpoch().seconds());
    info.configuration = WTF::move(configuration);
    // Small H.264 pictures stay in software (Decoder::open), which costs less.
    if (format.codec == AV_CODEC_ID_NONE || (format.codec == AV_CODEC_ID_H264 && int64_t(width) * height <= 640 * 360)) {
        callback(WTF::move(info));
        return;
    }
    static NeverDestroyed<Ref<WorkQueue>> queue(WorkQueue::create("Summit video capabilities"_s));
    queue.get()->dispatch([format, width, height, info = WTF::move(info), callback = WTF::move(callback)]() mutable {
        info.powerEfficient = SummitMedia::VideoDevice::adapterDecodes(format.codec, format.tenBit, width, height);
        callOnMainThread([info = WTF::move(info), callback = WTF::move(callback)]() mutable {
            callback(WTF::move(info));
        });
    });
}

}
