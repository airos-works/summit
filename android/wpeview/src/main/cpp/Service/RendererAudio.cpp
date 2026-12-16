// GStreamer playback in an isolated web process. The app owns AudioTrack
// and MediaCodec. Only a connected stream, never a device handle, crosses
// Binder. The wire format and limits match RendererAudio.java.
#include "RendererAudio.h"

#include "JNI/JNI.h"
#include "Logging.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <gst/audio/gstaudiodecoder.h>
#include <gst/base/gstbasesink.h>
#include <memory>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace {

class Host final : public JNI::Class {
public:
    Host()
        : JNI::Class("org/wpewebkit/wpe/services/WPEService", true)
        , m_open(getStaticMethod<jint(jboolean)>("openAudioStream"))
    {
    }

    int open(bool decoder)
    {
        int fd = m_open.invoke(decoder);
        if (fd < 3)
            return -1;
        return fd;
    }

private:
    const JNI::StaticMethod<jint(jboolean)> m_open;
};

std::unique_ptr<Host> host;

bool writeAll(int fd, const void* bytes, size_t size)
{
    auto* ptr = static_cast<const uint8_t*>(bytes);
    while (size) {
        pollfd ready {fd, POLLOUT, 0};
        if (TEMP_FAILURE_RETRY(poll(&ready, 1, 1000)) <= 0)
            return false;
        ssize_t count = TEMP_FAILURE_RETRY(send(fd, ptr, size, MSG_NOSIGNAL | MSG_DONTWAIT));
        if (count <= 0)
            return false;
        ptr += count;
        size -= count;
    }
    return true;
}

bool readAll(int fd, void* bytes, size_t size)
{
    auto* ptr = static_cast<uint8_t*>(bytes);
    while (size) {
        pollfd ready {fd, POLLIN, 0};
        if (TEMP_FAILURE_RETRY(poll(&ready, 1, 1000)) <= 0)
            return false;
        ssize_t count = TEMP_FAILURE_RETRY(recv(fd, ptr, size, MSG_DONTWAIT));
        if (count <= 0)
            return false;
        ptr += count;
        size -= count;
    }
    return true;
}

bool writePacket(int fd, const void* bytes, size_t size)
{
    auto length = htonl(static_cast<uint32_t>(size));
    return writeAll(fd, &length, sizeof(length)) && writeAll(fd, bytes, size);
}

void pad(GstElementClass* klass, GstPadDirection direction, const char* caps)
{
    g_autoptr(GstCaps) formats = gst_caps_from_string(caps);
    auto* name = direction == GST_PAD_SRC ? "src" : "sink";
    gst_element_class_add_pad_template(klass, gst_pad_template_new(name, direction, GST_PAD_ALWAYS, formats));
}

struct SummitPlayback {
    GstBaseSink parent;
    GMutex mutex;
    int socket;
};
using SummitPlaybackClass = GstBaseSinkClass;
G_DEFINE_TYPE(SummitPlayback, playback, GST_TYPE_BASE_SINK)

void playback_init(SummitPlayback* self)
{
    self->socket = -1;
    g_mutex_init(&self->mutex);
}

void playback_class_init(SummitPlaybackClass* klass)
{
    gst_element_class_set_static_metadata(GST_ELEMENT_CLASS(klass), "Android playback", "Sink/Audio",
        "Play stereo PCM through Summit", "Summit");
    pad(GST_ELEMENT_CLASS(klass), GST_PAD_SINK, "audio/x-raw,format=S16LE,layout=interleaved,channels=2,rate=48000");
    G_OBJECT_CLASS(klass)->finalize = [](GObject* object) {
        auto* self = reinterpret_cast<SummitPlayback*>(object);
        if (self->socket >= 0)
            close(self->socket);
        g_mutex_clear(&self->mutex);
        G_OBJECT_CLASS(playback_parent_class)->finalize(object);
    };
    GST_ELEMENT_CLASS(klass)->change_state = [](GstElement* element, GstStateChange transition) {
        auto* self = reinterpret_cast<SummitPlayback*>(element);
        if (transition == GST_STATE_CHANGE_PAUSED_TO_PLAYING) {
            g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
            if (self->socket < 0)
                self->socket = host->open(false);
            if (self->socket < 0)
                return GST_STATE_CHANGE_FAILURE;
        }
        auto result = GST_ELEMENT_CLASS(playback_parent_class)->change_state(element, transition);
        if (transition == GST_STATE_CHANGE_PLAYING_TO_PAUSED || transition == GST_STATE_CHANGE_PAUSED_TO_READY
            || result == GST_STATE_CHANGE_FAILURE) {
            g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
            if (self->socket >= 0)
                close(std::exchange(self->socket, -1));
        }
        return result;
    };
    klass->render = [](GstBaseSink* base, GstBuffer* buffer) {
        auto* self = reinterpret_cast<SummitPlayback*>(base);
        g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
        GstMapInfo map;
        if (!gst_buffer_map(buffer, &map, GST_MAP_READ))
            return GST_FLOW_ERROR;
        bool ok = !(map.size % 4);
        for (size_t offset = 0; ok && offset < map.size; offset += 8192)
            ok = writePacket(self->socket, map.data + offset, std::min<size_t>(map.size - offset, 8192));
        gst_buffer_unmap(buffer, &map);
        return ok ? GST_FLOW_OK : GST_FLOW_ERROR;
    };
}

struct SummitAAC {
    GstAudioDecoder parent;
    int socket;
    uint32_t input[2];
    uint8_t config[64];
    size_t configLength;
    uint32_t rate;
    uint32_t channels;
};
using SummitAACClass = GstAudioDecoderClass;
G_DEFINE_TYPE(SummitAAC, aac, GST_TYPE_AUDIO_DECODER)

void reset(SummitAAC* self)
{
    if (self->socket >= 0)
        close(std::exchange(self->socket, -1));
}

void aac_init(SummitAAC* self)
{
    self->socket = -1;
    gst_audio_decoder_set_needs_format(&self->parent, true);
}

gboolean configure(GstAudioDecoder* decoder, GstCaps* caps)
{
    auto* self = reinterpret_cast<SummitAAC*>(decoder);
    reset(self);
    auto* format = gst_caps_get_structure(caps, 0);
    auto* config = gst_structure_get_value(format, "codec_data");
    int rate, channels;
    if (!config || !GST_VALUE_HOLDS_BUFFER(config) || !gst_structure_get_int(format, "rate", &rate)
        || !gst_structure_get_int(format, "channels", &channels))
        return false;
    auto* data = gst_value_get_buffer(config);
    size_t size = gst_buffer_get_size(data);
    if (size < 2 || size > sizeof(self->config) || gst_buffer_extract(data, 0, self->config, size) != size)
        return false;
    self->input[0] = htonl(rate);
    self->input[1] = htonl(channels);
    self->configLength = size;
    self->rate = 0;
    return true;
}

GstFlowReturn decode(GstAudioDecoder* decoder, GstBuffer* buffer)
{
    auto* self = reinterpret_cast<SummitAAC*>(decoder);
    if (self->socket < 0) {
        if (!buffer)
            return GST_FLOW_OK;
        self->socket = host->open(true);
        if (self->socket < 0 || !writeAll(self->socket, self->input, sizeof(self->input))
            || !writePacket(self->socket, self->config, self->configLength))
            return GST_FLOW_ERROR;
    }
    if (buffer) {
        GstMapInfo map;
        if (!gst_buffer_map(buffer, &map, GST_MAP_READ))
            return GST_FLOW_ERROR;
        bool ok = map.size && map.size <= 16384 && writePacket(self->socket, map.data, map.size);
        gst_buffer_unmap(buffer, &map);
        if (!ok)
            return GST_FLOW_ERROR;
    } else if (!writePacket(self->socket, nullptr, 0))
        return GST_FLOW_ERROR;

    uint32_t header[4];
    if (!readAll(self->socket, header, sizeof(header)))
        return GST_FLOW_ERROR;
    uint32_t size = ntohl(header[0]), rate = ntohl(header[1]), channels = ntohl(header[2]), frames = ntohl(header[3]);
    if (!size) {
        if (!buffer)
            reset(self);
        return GST_FLOW_OK;
    }
    if (size > 32768 || !channels || channels > 2 || rate < 8000 || rate > 96000
        || size % (channels * 2) || !frames || frames > 32)
        return GST_FLOW_ERROR;
    if (self->rate != rate || self->channels != channels) {
        GstAudioInfo info;
        gst_audio_info_init(&info);
        gst_audio_info_set_format(&info, GST_AUDIO_FORMAT_S16LE, rate, channels, nullptr);
        if (!gst_audio_decoder_set_output_format(decoder, &info))
            return GST_FLOW_NOT_NEGOTIATED;
        self->rate = rate;
        self->channels = channels;
    }
    g_autoptr(GstBuffer) output = gst_audio_decoder_allocate_output_buffer(decoder, size);
    GstMapInfo map;
    if (!output || !gst_buffer_map(output, &map, GST_MAP_WRITE))
        return GST_FLOW_ERROR;
    bool ok = readAll(self->socket, map.data, size);
    gst_buffer_unmap(output, &map);
    if (!buffer)
        reset(self);
    if (!ok)
        return GST_FLOW_ERROR;
    return gst_audio_decoder_finish_frame(decoder, g_steal_pointer(&output), frames);
}

void aac_class_init(SummitAACClass* klass)
{
    gst_element_class_set_static_metadata(GST_ELEMENT_CLASS(klass), "Android AAC", "Codec/Decoder/Audio",
        "Decode framed AAC through Android MediaCodec", "Summit");
    pad(GST_ELEMENT_CLASS(klass), GST_PAD_SINK,
        "audio/mpeg,mpegversion=4,stream-format=raw,framed=true,channels=(int)[1,2],rate=(int)[8000,96000]");
    pad(GST_ELEMENT_CLASS(klass), GST_PAD_SRC,
        "audio/x-raw,format=S16LE,layout=interleaved,channels=(int)[1,2],rate=(int)[8000,96000]");
    G_OBJECT_CLASS(klass)->finalize = [](GObject* object) {
        reset(reinterpret_cast<SummitAAC*>(object));
        G_OBJECT_CLASS(aac_parent_class)->finalize(object);
    };
    klass->set_format = configure;
    klass->handle_frame = decode;
    klass->flush = [](GstAudioDecoder* decoder, gboolean) { reset(reinterpret_cast<SummitAAC*>(decoder)); };
    klass->stop = [](GstAudioDecoder* decoder) -> gboolean {
        reset(reinterpret_cast<SummitAAC*>(decoder));
        return true;
    };
}

} // namespace

void RendererAudio::registerElements()
{
    host = std::make_unique<Host>();
    if (!gst_element_register(nullptr, "summitplayback", GST_RANK_PRIMARY + 10, playback_get_type())
        || !gst_element_register(nullptr, "summitaac", GST_RANK_PRIMARY + 10, aac_get_type()))
        Logging::logError("Cannot register the isolated renderer's audio elements");
}
