// GStreamer audio for the sandboxed WPE web process. autoaudiosink and
// the WebKit device monitor use these elements just as they use pulsesink
// and pulsesrc. Only fixed-format PCM ever crosses a stream socket.
#include "Channel.h"

#include <gst/base/gstbasesink.h>
#include <gst/base/gstpushsrc.h>
#include <glib-unix.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>

namespace {

using namespace summit::audio;

// All elements in this renderer share the request socket. Serialize a
// request with its reply. Never block a streaming thread on another
// stream's audio data.
std::mutex channelLock;
unsigned lateReplies = 0;

int channel()
{
    static int fd = [] {
        const char* value = g_getenv("SUMMIT_AUDIO_FD");
        if (!value)
            return -1;
        char* end;
        auto number = strtol(value, &end, 10);
        if (*end || number < 3 || number > G_MAXINT || fcntl(number, F_SETFD, FD_CLOEXEC))
            return -1;
        return int(number);
    }();
    return fd;
}

// Replies come in the order of the requests. One that came too late for
// its caller must never be consumed by the next one.
bool dropLateReplies(int fd)
{
    for (; lateReplies; --lateReplies) {
        uint8_t byte;
        iovec part { &byte, sizeof(byte) };
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] { };
        msghdr msg { };
        msg.msg_iov = &part;
        msg.msg_iovlen = 1;
        msg.msg_control = control;
        msg.msg_controllen = sizeof(control);
        if (recvmsg(fd, &msg, MSG_CMSG_CLOEXEC | MSG_DONTWAIT) <= 0)
            return false;
        auto* header = CMSG_FIRSTHDR(&msg);
        if (header && header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS && header->cmsg_len == CMSG_LEN(sizeof(int))) {
            int stream;
            memcpy(&stream, CMSG_DATA(header), sizeof(stream));
            close(stream);
        }
    }
    return true;
}

bool request(Operation operation, uint32_t device = 0)
{
    int fd = channel();
    Request req { operation, device };
    if (fd < 0 || !dropLateReplies(fd) || send(fd, &req, sizeof(req), MSG_NOSIGNAL | MSG_DONTWAIT) != sizeof(req))
        return false;
    pollfd p { fd, POLLIN, 0 };
    int ready;
    do {
        ready = poll(&p, 1, 3000);
    } while (ready < 0 && errno == EINTR);
    if (ready > 0)
        return p.revents & POLLIN;
    // A busy computer, such as one that has just started. Closing the
    // channel here would end the sound of every stream for good.
    ++lateReplies;
    return false;
}

int openStream(Operation operation, uint32_t device)
{
    std::lock_guard lock(channelLock);
    if (!request(operation, device))
        return -1;
    uint8_t success = 0;
    iovec part { &success, sizeof(success) };
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] { };
    msghdr msg { };
    msg.msg_iov = &part;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    if (recvmsg(channel(), &msg, MSG_CMSG_CLOEXEC | MSG_DONTWAIT) != 1 || !success)
        return -1;
    auto* header = CMSG_FIRSTHDR(&msg);
    if (!header || header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS || header->cmsg_len != CMSG_LEN(sizeof(int)))
        return -1;
    int fd;
    memcpy(&fd, CMSG_DATA(header), sizeof(fd));
    return fd;
}

void audioClass(GstElementClass* klass, bool input)
{
    gst_element_class_set_static_metadata(klass, input ? "Summit microphone" : "Summit audio output",
        input ? "Source/Audio" : "Sink/Audio", "Audio through Summit's audio process", "Summit");
    g_autoptr(GstCaps) caps = gst_caps_from_string(input ? kInputCaps : kOutputCaps);
    auto* pad = gst_pad_template_new(input ? "src" : "sink", input ? GST_PAD_SRC : GST_PAD_SINK, GST_PAD_ALWAYS, caps);
    gst_element_class_add_pad_template(klass, pad);
}

struct SummitSink {
    GstBaseSink parent;
    GMutex lock;
    uint32_t device;
    int fd;
    bool playing;
    gint64 nextOpening;
};
using SummitSinkClass = GstBaseSinkClass;
G_DEFINE_TYPE(SummitSink, summit_sink, GST_TYPE_BASE_SINK)

// The lock is held. A page's video plays on without sound, as it does
// without a sound card, so a failure is no error of the element.
void openOutput(SummitSink& sink)
{
    sink.fd = openStream(Operation::Play, sink.device);
    sink.nextOpening = g_get_monotonic_time() + G_USEC_PER_SEC;
}

void summit_sink_init(SummitSink* sink)
{
    g_mutex_init(&sink->lock);
    sink->fd = -1;
}

void summit_sink_class_init(SummitSinkClass* klass)
{
    audioClass(GST_ELEMENT_CLASS(klass), false);
    G_OBJECT_CLASS(klass)->finalize = [](GObject* object) {
        auto& sink = *reinterpret_cast<SummitSink*>(object);
        if (sink.fd >= 0)
            close(sink.fd);
        g_mutex_clear(&sink.lock);
        G_OBJECT_CLASS(summit_sink_parent_class)->finalize(object);
    };
    // A paused video, an audio context in the back/forward cache and
    // autoaudiosink probing at READY should not keep the sound card awake.
    GST_ELEMENT_CLASS(klass)->change_state = [](GstElement* element, GstStateChange change) {
        auto& sink = *reinterpret_cast<SummitSink*>(element);
        if (change == GST_STATE_CHANGE_PAUSED_TO_PLAYING) {
            // Flushing seeks (including looping a clip) can preroll and
            // return to PLAYING without a matching transition down.
            g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&sink.lock);
            sink.playing = true;
            if (sink.fd < 0)
                openOutput(sink);
        }
        auto result = GST_ELEMENT_CLASS(summit_sink_parent_class)->change_state(element, change);
        if (change == GST_STATE_CHANGE_PLAYING_TO_PAUSED || change == GST_STATE_CHANGE_PAUSED_TO_READY
            || result == GST_STATE_CHANGE_FAILURE) {
            g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&sink.lock);
            sink.playing = false;
            if (sink.fd >= 0)
                close(std::exchange(sink.fd, -1));
        }
        return result;
    };
    klass->render = [](GstBaseSink* base, GstBuffer* buffer) {
        auto& sink = *reinterpret_cast<SummitSink*>(base);
        g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&sink.lock);
        // The helper closes a stream when its sound server or device goes.
        if (sink.fd < 0 && sink.playing && g_get_monotonic_time() >= sink.nextOpening)
            openOutput(sink);
        // A pause may have closed it while this buffer waited for the lock.
        if (sink.fd < 0)
            return GST_FLOW_OK;
        GstMapInfo map;
        if (!gst_buffer_map(buffer, &map, GST_MAP_READ))
            return GST_FLOW_ERROR;
        for (size_t offset = 0; offset < map.size; ) {
            size_t bytes = std::min<size_t>(map.size - offset, kFrames * kOutputFrame);
            if (send(sink.fd, map.data + offset, bytes, MSG_DONTWAIT | MSG_NOSIGNAL) < 0) {
                if (errno != EAGAIN && errno != EINTR) {
                    close(std::exchange(sink.fd, -1));
                    sink.nextOpening = g_get_monotonic_time() + G_USEC_PER_SEC;
                }
                break;
            }
            offset += bytes;
        }
        gst_buffer_unmap(buffer, &map);
        return GST_FLOW_OK;
    };
}

struct SummitSource {
    GstPushSrc parent;
    uint32_t device;
    int fd;
    gint flushing;
};
using SummitSourceClass = GstPushSrcClass;
G_DEFINE_TYPE(SummitSource, summit_source, GST_TYPE_PUSH_SRC)

void summit_source_init(SummitSource* source)
{
    source->fd = -1;
    gst_base_src_set_live(GST_BASE_SRC(source), TRUE);
    gst_base_src_set_format(GST_BASE_SRC(source), GST_FORMAT_TIME);
    gst_base_src_set_do_timestamp(GST_BASE_SRC(source), TRUE);
}

void summit_source_class_init(SummitSourceClass* klass)
{
    audioClass(GST_ELEMENT_CLASS(klass), true);
    auto* sourceClass = GST_BASE_SRC_CLASS(klass);
    sourceClass->start = [](GstBaseSrc* base) -> gboolean {
        auto& src = *reinterpret_cast<SummitSource*>(base);
        g_atomic_int_set(&src.flushing, FALSE);
        src.fd = openStream(Operation::Record, src.device);
        return src.fd >= 0;
    };
    sourceClass->stop = [](GstBaseSrc* base) -> gboolean {
        auto& src = *reinterpret_cast<SummitSource*>(base);
        if (src.fd >= 0)
            close(src.fd);
        src.fd = -1;
        return TRUE;
    };
    sourceClass->unlock = [](GstBaseSrc* base) -> gboolean {
        g_atomic_int_set(&reinterpret_cast<SummitSource*>(base)->flushing, TRUE);
        return TRUE;
    };
    sourceClass->unlock_stop = [](GstBaseSrc* base) -> gboolean {
        g_atomic_int_set(&reinterpret_cast<SummitSource*>(base)->flushing, FALSE);
        return TRUE;
    };
    klass->create = [](GstPushSrc* base, GstBuffer** out) {
        auto& src = *reinterpret_cast<SummitSource*>(base);
        pollfd p { src.fd, POLLIN, 0 };
        while (!g_atomic_int_get(&src.flushing)) {
            auto ready = poll(&p, 1, 25);
            if (!ready || (ready < 0 && errno == EINTR))
                continue;
            uint8_t samples[kFrames * kInputFrame];
            auto bytes = recv(src.fd, samples, sizeof(samples), MSG_DONTWAIT | MSG_TRUNC);
            if (bytes <= 0 || size_t(bytes) > sizeof(samples) || bytes % kInputFrame)
                return GST_FLOW_ERROR;
            *out = gst_buffer_new_allocate(nullptr, bytes, nullptr);
            gst_buffer_fill(*out, 0, samples, bytes);
            GST_BUFFER_DURATION(*out) = gst_util_uint64_scale(bytes / kInputFrame, GST_SECOND, kRate);
            return GST_FLOW_OK;
        }
        return GST_FLOW_FLUSHING;
    };
}

struct SummitDevice {
    GstDevice parent;
    uint32_t number;
    bool input;
};
using SummitDeviceClass = GstDeviceClass;
G_DEFINE_TYPE(SummitDevice, summit_device, GST_TYPE_DEVICE)

void summit_device_init(SummitDevice*) { }

void summit_device_class_init(SummitDeviceClass* klass)
{
    klass->create_element = [](GstDevice* base, const char* name) {
        auto& device = *reinterpret_cast<SummitDevice*>(base);
        auto* element = gst_element_factory_make(device.input ? "summitaudiosrc" : "summitaudiosink", name);
        if (element) {
            if (device.input)
                reinterpret_cast<SummitSource*>(element)->device = device.number;
            else
                reinterpret_cast<SummitSink*>(element)->device = device.number;
        }
        return element;
    };
    klass->reconfigure_element = [](GstDevice* base, GstElement* element) -> gboolean {
        auto& device = *reinterpret_cast<SummitDevice*>(base);
        if (device.input || !G_TYPE_CHECK_INSTANCE_TYPE(element, summit_sink_get_type()))
            return FALSE;
        auto& sink = *reinterpret_cast<SummitSink*>(element);
        g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&sink.lock);
        bool switched = true;
        if (sink.fd >= 0) {
            int next = openStream(Operation::Play, device.number);
            if (next >= 0) {
                close(sink.fd);
                sink.fd = next;
            } else
                switched = false;
        }
        if (switched) {
            sink.device = device.number;
            sink.nextOpening = 0;
        }
        return switched;
    };
}

struct SummitProvider {
    GstDeviceProvider parent;
    guint watch;
    int fd;
};
using SummitProviderClass = GstDeviceProviderClass;
G_DEFINE_TYPE(SummitProvider, summit_provider, GST_TYPE_DEVICE_PROVIDER)

void summit_provider_init(SummitProvider* provider)
{
    provider->fd = -1;
}

GList* probe(GstDeviceProvider*)
{
    Device list[kMaxDevices];
    ssize_t bytes;
    {
        std::lock_guard lock(channelLock);
        if (!request(Operation::Enumerate))
            return nullptr;
        bytes = recv(channel(), list, sizeof(list), MSG_DONTWAIT);
    }
    GList* devices = nullptr;
    for (size_t i = 0; bytes > 0 && i < size_t(bytes) / sizeof(Device); ++i) {
        const auto& info = list[i];
        if (!info.number)
            continue;
        g_autoptr(GstStructure) props = gst_structure_new("summit.audio", "is-default", G_TYPE_BOOLEAN, info.isDefault,
            "node.name", G_TYPE_STRING, info.node, nullptr);
        g_autoptr(GstCaps) caps = gst_caps_from_string(info.input ? kInputCaps : kOutputCaps);
        auto* device = static_cast<SummitDevice*>(g_object_new(summit_device_get_type(), "display-name", info.label,
            "device-class", info.input ? "Audio/Source" : "Audio/Sink", "caps", caps, "properties", props, nullptr));
        device->number = info.number;
        device->input = info.input;
        devices = g_list_prepend(devices, device);
    }
    return g_list_reverse(devices);
}

void refresh(GstDeviceProvider* base)
{
    GList* current = probe(base);
    // Preserve the objects for unchanged devices. WebKit keeps references
    // to them for the lifetime of each media track.
    GST_OBJECT_LOCK(base);
    auto* old = g_list_copy_deep(base->devices, [](gconstpointer device, gpointer) {
        return gst_object_ref(const_cast<gpointer>(device));
    }, nullptr);
    GST_OBJECT_UNLOCK(base);
    for (auto* item = old; item; item = item->next) {
        auto* device = static_cast<SummitDevice*>(item->data);
        auto* found = g_list_find_custom(current, device, [](gconstpointer a, gconstpointer b) {
            return int(static_cast<const SummitDevice*>(a)->number != static_cast<const SummitDevice*>(b)->number);
        });
        if (found) {
            gst_object_unref(found->data);
            current = g_list_delete_link(current, found);
        } else
            gst_device_provider_device_remove(base, GST_DEVICE(device));
    }
    g_list_free_full(old, gst_object_unref);
    for (auto* item = current; item; item = item->next)
        gst_device_provider_device_add(base, GST_DEVICE(item->data));
    g_list_free(current);
}

gboolean changed(int fd, GIOCondition condition, gpointer data)
{
    auto& provider = *static_cast<SummitProvider*>(data);
    uint8_t notification;
    if ((condition & G_IO_IN) && recv(fd, &notification, 1, MSG_DONTWAIT) == 1) {
        while (recv(fd, &notification, 1, MSG_DONTWAIT) == 1) { }
        refresh(GST_DEVICE_PROVIDER(data));
        return G_SOURCE_CONTINUE;
    }
    provider.watch = 0;
    return G_SOURCE_REMOVE;
}

void summit_provider_class_init(SummitProviderClass* klass)
{
    gst_device_provider_class_set_static_metadata(klass, "Summit audio devices", "Source/Sink/Audio",
        "Devices available through Summit's audio process", "Summit");
    klass->probe = probe;
    klass->start = [](GstDeviceProvider* base) -> gboolean {
        auto& provider = *reinterpret_cast<SummitProvider*>(base);
        provider.fd = openStream(Operation::Watch, 0);
        if (provider.fd < 0)
            return FALSE;
        refresh(base);
        provider.watch = g_unix_fd_add_full(G_PRIORITY_DEFAULT, provider.fd,
            GIOCondition(G_IO_IN | G_IO_HUP | G_IO_ERR), changed, gst_object_ref(base), gst_object_unref);
        return TRUE;
    };
    klass->stop = [](GstDeviceProvider* base) {
        auto& provider = *reinterpret_cast<SummitProvider*>(base);
        if (provider.watch)
            g_source_remove(std::exchange(provider.watch, 0));
        if (provider.fd >= 0)
            close(std::exchange(provider.fd, -1));
    };
}

gboolean init(GstPlugin* plugin)
{
    return gst_element_register(plugin, "summitaudiosink", GST_RANK_PRIMARY + 100, summit_sink_get_type())
        && gst_element_register(plugin, "summitaudiosrc", GST_RANK_NONE, summit_source_get_type())
        && gst_device_provider_register(plugin, "summitaudiodevices", GST_RANK_PRIMARY + 100, summit_provider_get_type());
}

} // namespace

#define PACKAGE "summit"
GST_PLUGIN_DEFINE(GST_VERSION_MAJOR, GST_VERSION_MINOR, summitaudio, "Summit audio", init, "1.0", "MIT/X11", PACKAGE, "https://summitbrowser.works")
