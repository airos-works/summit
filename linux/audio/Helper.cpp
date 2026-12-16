// One helper per sandboxed web process, started on its first sound request.
// Only this end talks to desktop audio servers. The browser owns kUI. The
// renderer owns kWeb and cannot grant itself microphone access.
#include "Channel.h"

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <glib-unix.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <memory>

namespace {

using namespace summit::audio;

constexpr auto kRead = GIOCondition(G_IO_IN | G_IO_HUP | G_IO_ERR);
Microphone microphone = Microphone::Closed;
GMainLoop* loop;

// Only return devices the renderer could have used through WebKit's audio
// device manager. In particular a monitor of the desktop mix is not a mic.
struct Devices {
    GstDeviceMonitor* monitor = nullptr;
    std::map<uint32_t, GstDevice*> entries;
    uint32_t lastNumber = 0;
    int watcher = -1;
    guint busWatch = 0;

    ~Devices()
    {
        if (busWatch)
            g_source_remove(busWatch);
        if (watcher >= 0)
            close(watcher);
        for (auto& [id, device] : entries)
            gst_object_unref(device);
        if (monitor) {
            gst_device_monitor_stop(monitor);
            gst_object_unref(monitor);
        }
    }

    static gboolean changed(GstBus*, GstMessage* message, gpointer data)
    {
        auto& devices = *static_cast<Devices*>(data);
        auto type = GST_MESSAGE_TYPE(message);
        if (devices.watcher >= 0 && (type == GST_MESSAGE_DEVICE_ADDED
            || type == GST_MESSAGE_DEVICE_REMOVED || type == GST_MESSAGE_DEVICE_CHANGED)) {
            // Any pending notification will make the provider fetch the
            // complete, current device list. No queue of names or handles.
            uint8_t refresh = 1;
            if (send(devices.watcher, &refresh, 1, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 && errno != EAGAIN) {
                close(devices.watcher);
                devices.watcher = -1;
            }
        }
        return G_SOURCE_CONTINUE;
    }

    unsigned enumerate(Device* out)
    {
        if (!monitor) {
            monitor = gst_device_monitor_new();
            g_autoptr(GstCaps) raw = gst_caps_new_empty_simple("audio/x-raw");
            gst_device_monitor_add_filter(monitor, "Audio/Source", raw);
            gst_device_monitor_add_filter(monitor, "Audio/Sink", raw);
            if (!gst_device_monitor_start(monitor)) {
                gst_clear_object(&monitor);
                return 0;
            }
            g_autoptr(GstBus) bus = gst_device_monitor_get_bus(monitor);
            busWatch = gst_bus_add_watch(bus, changed, this);
        }
        GList* devices = gst_device_monitor_get_devices(monitor);
        std::erase_if(entries, [&](auto& entry) {
            if (g_list_find(devices, entry.second))
                return false;
            gst_object_unref(entry.second);
            return true;
        });
        unsigned count = 0;
        for (auto* item = devices; item && count < kMaxDevices; item = item->next) {
            auto* device = GST_DEVICE(item->data);
            g_autoptr(GstStructure) props = gst_device_get_properties(device);
            g_autofree char* name = gst_device_get_display_name(device);
            if (!name || !props || !g_strcmp0(gst_structure_get_string(props, "device.class"), "monitor"))
                continue;
            auto* node = gst_structure_get_string(props, "node.name");
            auto* pulse = gst_structure_get_string(props, "device.name");
            if ((node && g_str_has_suffix(node, ".monitor")) || (pulse && g_str_has_suffix(pulse, ".monitor")))
                continue;
            auto found = std::find_if(entries.begin(), entries.end(), [device](const auto& entry) { return entry.second == device; });
            if (found == entries.end()) {
                if (entries.size() == kMaxDevices)
                    continue;
                found = entries.emplace(++lastNumber, GST_DEVICE(gst_object_ref(device))).first;
            }
            auto& info = out[count++];
            info.number = found->first;
            info.input = gst_device_has_classes(device, "Audio/Source");
            gboolean preferred = FALSE;
            gst_structure_get_boolean(props, "is-default", &preferred);
            info.isDefault = preferred;
            g_strlcpy(info.label, name, sizeof(info.label));
            if (node)
                g_strlcpy(info.node, node, sizeof(info.node));
        }
        g_list_free_full(devices, gst_object_unref);
        return count;
    }
};

Devices devices;

struct Stream {
    int fd;
    bool input;
    GstElement* pipeline;
    GstElement* app = nullptr;
    guint readWatch = 0;
    guint busWatch = 0;
    std::atomic<bool> sending { false };

    Stream(int socket, bool capture)
        : fd(socket), input(capture), pipeline(gst_pipeline_new(nullptr)) { }

    ~Stream()
    {
        sending = false;
        if (readWatch)
            g_source_remove(readWatch);
        if (busWatch)
            g_source_remove(busWatch);
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
        close(fd);
    }

    bool start(GstDevice*);
    static gboolean ready(int, GIOCondition, gpointer);
    static gboolean message(GstBus*, GstMessage*, gpointer);

    static GstFlowReturn captured(GstAppSink* sink, gpointer data)
    {
        auto& stream = *static_cast<Stream*>(data);
        g_autoptr(GstSample) sample = gst_app_sink_pull_sample(sink);
        if (!sample)
            return GST_FLOW_EOS;
        GstBuffer* buffer = gst_sample_get_buffer(sample);
        GstMapInfo map;
        if (!gst_buffer_map(buffer, &map, GST_MAP_READ))
            return GST_FLOW_ERROR;
        for (size_t offset = 0; offset < map.size && stream.sending; ) {
            size_t bytes = std::min<size_t>(map.size - offset, kFrames * kInputFrame);
            if (send(stream.fd, map.data + offset, bytes, MSG_DONTWAIT | MSG_NOSIGNAL) < 0)
                break;
            offset += bytes;
        }
        gst_buffer_unmap(buffer, &map);
        return GST_FLOW_OK;
    }

    bool run(bool enabled)
    {
        sending = enabled && input;
        return gst_element_set_state(pipeline, enabled ? GST_STATE_PLAYING : GST_STATE_NULL) != GST_STATE_CHANGE_FAILURE;
    }
};

std::map<int, std::unique_ptr<Stream>> streams;

static void setBufferTime(GObject* element)
{
    auto* param = g_object_class_find_property(G_OBJECT_GET_CLASS(element), "buffer-time");
    if (param && G_IS_PARAM_SPEC_INT64(param))
        g_object_set(element, "buffer-time", gint64(40000), nullptr);
}

bool Stream::start(GstDevice* device)
{
    auto add = [this](GstElement* element) {
        if (element)
            gst_bin_add(GST_BIN(pipeline), element);
        return element;
    };
    auto* endpoint = add(device ? gst_device_create_element(device, nullptr) : gst_element_factory_make("autoaudiosink", nullptr));
    auto* convert = add(gst_element_factory_make("audioconvert", nullptr));
    auto* resample = add(gst_element_factory_make("audioresample", nullptr));
    app = add(gst_element_factory_make(input ? "appsink" : "appsrc", nullptr));
    if (!app || !endpoint || !convert || !resample)
        return false;
    setBufferTime(G_OBJECT(endpoint));
    if (!device) {
        g_signal_connect(endpoint, "child-added", G_CALLBACK(+[](GstChildProxy*, GObject* element, gchar*, gpointer) {
            setBufferTime(element);
        }), nullptr);
    }
    g_autoptr(GstCaps) caps = gst_caps_from_string(input ? kInputCaps : kOutputCaps);
    if (input) {
        gst_app_sink_set_caps(GST_APP_SINK(app), caps);
        g_object_set(app, "sync", FALSE, nullptr);
        GstAppSinkCallbacks callbacks { };
        callbacks.new_sample = captured;
        gst_app_sink_set_callbacks(GST_APP_SINK(app), &callbacks, this, nullptr);
        if (!gst_element_link_many(endpoint, convert, resample, app, nullptr))
            return false;
    } else {
        gst_app_src_set_caps(GST_APP_SRC(app), caps);
        // The renderer already scheduled playback. Bound queued PCM even
        // if a client sends faster than the sound card can play it.
        g_object_set(app, "is-live", TRUE, "format", GST_FORMAT_TIME, "do-timestamp", TRUE, nullptr);
        gst_app_src_set_max_bytes(GST_APP_SRC(app), 15 * kFrames * kOutputFrame);
        gst_app_src_set_leaky_type(GST_APP_SRC(app), GST_APP_LEAKY_TYPE_DOWNSTREAM);
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(endpoint), "sync"))
            g_object_set(endpoint, "sync", FALSE, nullptr);
        if (!gst_element_link_many(app, convert, resample, endpoint, nullptr))
            return false;
    }
    g_autoptr(GstBus) bus = gst_element_get_bus(pipeline);
    busWatch = gst_bus_add_watch(bus, message, this);
    readWatch = g_unix_fd_add(fd, kRead, ready, this);
    return run(!input || microphone == Microphone::Open);
}

gboolean Stream::message(GstBus*, GstMessage* message, gpointer data)
{
    auto& stream = *static_cast<Stream*>(data);
    if (GST_MESSAGE_TYPE(message) != GST_MESSAGE_ERROR && GST_MESSAGE_TYPE(message) != GST_MESSAGE_EOS)
        return G_SOURCE_CONTINUE;
    stream.busWatch = 0;
    streams.erase(stream.fd);
    return G_SOURCE_REMOVE;
}

gboolean Stream::ready(int fd, GIOCondition condition, gpointer data)
{
    auto& stream = *static_cast<Stream*>(data);
    if (!stream.input && (condition & G_IO_IN)) {
        uint8_t samples[kFrames * kOutputFrame];
        auto length = recv(fd, samples, sizeof(samples), MSG_TRUNC | MSG_DONTWAIT);
        if (length > 0 && size_t(length) <= sizeof(samples) && !(length % kOutputFrame)) {
            auto* buffer = gst_buffer_new_allocate(nullptr, length, nullptr);
            gst_buffer_fill(buffer, 0, samples, length);
            GST_BUFFER_DURATION(buffer) = gst_util_uint64_scale(length / kOutputFrame, GST_SECOND, kRate);
            if (gst_app_src_push_buffer(GST_APP_SRC(stream.app), buffer) == GST_FLOW_OK)
                return G_SOURCE_CONTINUE;
        }
    }
    stream.readWatch = 0;
    streams.erase(fd);
    return G_SOURCE_REMOVE;
}

bool reply(int socket)
{
    uint8_t success = socket >= 0;
    iovec part { &success, sizeof(success) };
    msghdr msg { };
    msg.msg_iov = &part;
    msg.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(socket))] { };
    if (success) {
        msg.msg_control = control;
        msg.msg_controllen = sizeof(control);
        auto* header = CMSG_FIRSTHDR(&msg);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(socket));
        memcpy(CMSG_DATA(header), &socket, sizeof(socket));
    }
    return sendmsg(kWeb, &msg, MSG_DONTWAIT | MSG_NOSIGNAL) == 1;
}

bool handle(const Request& request)
{
    if (request.operation == Operation::Enumerate) {
        Device list[kMaxDevices] { };
        auto count = devices.enumerate(list);
        // An empty list gets a single zero sentinel, never an EOF.
        size_t bytes = std::max(1u, count) * sizeof(Device);
        return send(kWeb, list, bytes, MSG_DONTWAIT | MSG_NOSIGNAL) == ssize_t(bytes);
    }
    bool input = request.operation == Operation::Record;
    bool watch = request.operation == Operation::Watch;
    if ((!input && !watch && request.operation != Operation::Play) || (!watch && streams.size() >= kMaxStreams)
        || (input && (microphone == Microphone::Closed || !request.device)))
        return reply(-1);
    GstDevice* device = nullptr;
    if (request.device) {
        auto found = devices.entries.find(request.device);
        if (found == devices.entries.end() || !gst_device_has_classes(found->second, input ? "Audio/Source" : "Audio/Sink"))
            return reply(-1);
        device = found->second;
    }
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair))
        return reply(-1);
    if (watch) {
        // One GStreamer device provider per renderer.
        if (devices.watcher >= 0)
            close(devices.watcher);
        devices.watcher = pair[0];
        bool answered = reply(pair[1]);
        close(pair[1]);
        return answered;
    }
    auto stream = std::make_unique<Stream>(pair[0], input);
    bool started = stream->start(device);
    bool answered = reply(started ? pair[1] : -1);
    close(pair[1]);
    if (answered && started)
        streams.emplace(pair[0], std::move(stream));
    return answered;
}

gboolean webRequest(int fd, GIOCondition condition, gpointer)
{
    Request request;
    if ((condition & G_IO_IN) && recv(fd, &request, sizeof(request), MSG_TRUNC | MSG_DONTWAIT) == sizeof(request)
        && handle(request))
        return G_SOURCE_CONTINUE;
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

gboolean policyChanged(int fd, GIOCondition condition, gpointer)
{
    Microphone state;
    if (!(condition & G_IO_IN) || recv(fd, &state, sizeof(state), MSG_TRUNC | MSG_DONTWAIT) != sizeof(state)
        || (state != Microphone::Closed && state != Microphone::Open && state != Microphone::Muted)) {
        g_main_loop_quit(loop);
        return G_SOURCE_REMOVE;
    }
    microphone = state;
    std::erase_if(streams, [](auto& entry) {
        auto& stream = *entry.second;
        return stream.input && (microphone == Microphone::Closed || !stream.run(microphone == Microphone::Open));
    });
    return G_SOURCE_CONTINUE;
}

} // namespace

int main()
{
    if (fcntl(kUI, F_SETFD, FD_CLOEXEC) || fcntl(kWeb, F_SETFD, FD_CLOEXEC)
        || !gst_init_check(nullptr, nullptr, nullptr))
        return 1;
    loop = g_main_loop_new(nullptr, FALSE);
    g_unix_fd_add_full(G_PRIORITY_HIGH, kUI, kRead, policyChanged, nullptr, nullptr);
    g_unix_fd_add(kWeb, kRead, webRequest, nullptr);
    g_main_loop_run(loop);
    streams.clear();
    g_main_loop_unref(loop);
    return 0;
}
