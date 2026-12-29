// The camera and the microphone for getUserMedia() (#832). The app's process owns the devices (RendererCapture.java) and
// hands over a connected socket. Here they are two GStreamer sources and the provider WebKit finds them with.
#include "CaptureDevices.h"

#include "JNI/JNI.h"
#include "Logging.h"

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <gst/base/gstpushsrc.h>
#include <gst/gst.h>
#include <memory>
#include <poll.h>
#include <string>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

class Host final : public JNI::Class {
public:
    Host()
        : JNI::Class("org/wpewebkit/wpe/services/WPEService", true)
        , m_devices(getStaticMethod<jstring()>("captureDevices"))
        , m_open(getStaticMethod<jint(jstring, jstring, jint, jint, jint)>("openCapture"))
    {
    }

    std::string devices()
    {
        JNI::String answer(m_devices.invoke()); // The text needs it until it is copied.
        auto text = answer.getContent();
        return text ? text.get() : "";
    }

    int open(const char* kind, const char* device, int width, int height, int rate)
    {
        JNI::String kindName(kind);
        JNI::String deviceName(device);
        int fd = m_open.invoke(static_cast<jstring>(kindName), static_cast<jstring>(deviceName), width, height, rate);
        return fd < 3 ? -1 : fd;
    }

private:
    const JNI::StaticMethod<jstring()> m_devices;
    const JNI::StaticMethod<jint(jstring, jstring, jint, jint, jint)> m_open;
};

std::unique_ptr<Host> host;

constexpr const char* soundCaps = "audio/x-raw,format=S16LE,layout=interleaved,channels=1,rate=48000";
constexpr size_t soundBytes = 960; // 10 ms
constexpr uint32_t largestSide = 1920;

// What both sources have: the device, its socket and the way to end a wait for it.
struct Stream {
    std::string device;
    int socket {-1};
    int wake {-1};
    std::atomic<bool> flushing {false};

    Stream()
        : wake(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC))
    {
    }

    ~Stream()
    {
        stop();
        if (wake >= 0)
            close(wake);
    }

    void stop()
    {
        if (socket >= 0)
            close(std::exchange(socket, -1));
    }

    void unlock()
    {
        flushing = true;
        uint64_t one = 1;
        (void)TEMP_FAILURE_RETRY(write(wake, &one, sizeof(one)));
    }

    void unlockStop()
    {
        uint64_t count = 0;
        (void)TEMP_FAILURE_RETRY(read(wake, &count, sizeof(count)));
        flushing = false;
    }

    // Waits as long as it takes: Android gives a camera no pictures while the app is in the background.
    GstFlowReturn read(void* bytes, size_t size)
    {
        auto* at = static_cast<uint8_t*>(bytes);
        while (size) {
            if (flushing)
                return GST_FLOW_FLUSHING;
            if (socket < 0)
                return GST_FLOW_ERROR;
            pollfd ready[] {{socket, POLLIN, 0}, {wake, POLLIN, 0}};
            if (TEMP_FAILURE_RETRY(poll(ready, 2, -1)) < 0)
                return GST_FLOW_ERROR;
            if (flushing || (ready[1].revents & POLLIN))
                return GST_FLOW_FLUSHING;
            ssize_t count = TEMP_FAILURE_RETRY(recv(socket, at, size, MSG_DONTWAIT));
            if (count < 0 && errno == EAGAIN)
                continue;
            if (count <= 0)
                return GST_FLOW_ERROR;
            at += count;
            size -= count;
        }
        return GST_FLOW_OK;
    }

private:
    static ssize_t read(int fd, void* bytes, size_t size) { return ::read(fd, bytes, size); }
    static ssize_t write(int fd, const void* bytes, size_t size) { return ::write(fd, bytes, size); }
};

struct SummitCamera {
    GstPushSrc parent;
    Stream* stream;
    int width;
    int height;
    std::atomic<int> rotation;
    std::vector<uint8_t>* row;
};

struct SummitMicrophone {
    GstPushSrc parent;
    Stream* stream;
};

using SummitCameraClass = GstPushSrcClass;
using SummitMicrophoneClass = GstPushSrcClass;
G_DEFINE_TYPE(SummitCamera, camera, GST_TYPE_PUSH_SRC)
G_DEFINE_TYPE(SummitMicrophone, microphone, GST_TYPE_PUSH_SRC)

enum { PROP_DEVICE = 1, PROP_ROTATION };

template <typename T, gpointer* parentClass> void commonClass(GstPushSrcClass* klass)
{
    auto* object = G_OBJECT_CLASS(klass);
    auto* source = GST_BASE_SRC_CLASS(klass);
    object->set_property = [](GObject* self, guint id, const GValue* value, GParamSpec*) {
        if (id == PROP_DEVICE)
            reinterpret_cast<T*>(self)->stream->device = g_value_get_string(value) ? g_value_get_string(value) : "";
    };
    object->finalize = [](GObject* self) {
        delete reinterpret_cast<T*>(self)->stream;
        G_OBJECT_CLASS(*parentClass)->finalize(self);
    };
    source->unlock = [](GstBaseSrc* self) -> gboolean {
        reinterpret_cast<T*>(self)->stream->unlock();
        return TRUE;
    };
    source->unlock_stop = [](GstBaseSrc* self) -> gboolean {
        reinterpret_cast<T*>(self)->stream->unlockStop();
        return TRUE;
    };
    source->stop = [](GstBaseSrc* self) -> gboolean {
        reinterpret_cast<T*>(self)->stream->stop();
        return TRUE;
    };
    source->is_seekable = [](GstBaseSrc*) -> gboolean { return FALSE; };
    g_object_class_install_property(object, PROP_DEVICE,
        g_param_spec_string("device", "Device", "The device's ID", nullptr,
            static_cast<GParamFlags>(G_PARAM_WRITABLE | G_PARAM_STATIC_STRINGS)));
}

template <typename T> void commonInit(T* self)
{
    self->stream = new Stream;
    auto* source = GST_BASE_SRC(self);
    gst_base_src_set_live(source, TRUE);
    gst_base_src_set_format(source, GST_FORMAT_TIME);
    gst_base_src_set_do_timestamp(source, TRUE);
}

void padTemplate(GstElementClass* klass, const char* caps)
{
    g_autoptr(GstCaps) formats = gst_caps_from_string(caps);
    gst_element_class_add_pad_template(klass, gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS, formats));
}

void camera_init(SummitCamera* self)
{
    commonInit(self);
    self->row = new std::vector<uint8_t>;
}

// Android gives the colour as two planes, each with its own distance between pixels: 1 as in I420, or 2 where both
// lie in one block (NV12, NV21).
void packColour(uint8_t* to, size_t stride, const uint8_t* from, size_t fromStride, size_t pixel, size_t width, size_t height)
{
    for (size_t y = 0; y < height; ++y, to += stride, from += fromStride) {
        if (pixel == 1)
            memcpy(to, from, width);
        else
            for (size_t x = 0; x < width; ++x)
                to[x] = from[x * 2];
    }
}

GstFlowReturn cameraPicture(GstPushSrc* source, GstBuffer** result)
{
    auto* self = reinterpret_cast<SummitCamera*>(source);
    uint32_t header[8];
    auto flow = self->stream->read(header, sizeof(header));
    if (flow != GST_FLOW_OK)
        return flow;
    for (auto& value : header)
        value = ntohl(value);
    auto [width, height, rotation, stride, colourStride, pixel, brightness, colour] = header;
    size_t halfWidth = (width + 1) / 2, halfHeight = (height + 1) / 2;
    if (width != static_cast<uint32_t>(self->width) || height != static_cast<uint32_t>(self->height)
        || !width || !height || width > largestSide || height > largestSide || stride < width || stride > 8192
        || (pixel != 1 && pixel != 2) || colourStride < (halfWidth - 1) * pixel + 1 || colourStride > 8192
        || brightness < stride * (height - 1) + width || brightness > stride * size_t(height + 64)
        || colour < colourStride * (halfHeight - 1) + (halfWidth - 1) * pixel + 1 || colour > colourStride * (halfHeight + 64)) {
        Logging::logError("The camera sent a picture of another shape");
        return GST_FLOW_ERROR;
    }
    self->rotation = static_cast<int>(rotation % 360);

    // The layout GStreamer expects of I420 pictures without a video meta.
    size_t toStride = GST_ROUND_UP_4(width), toHalf = GST_ROUND_UP_4(GST_ROUND_UP_2(width) / 2);
    size_t luma = toStride * GST_ROUND_UP_2(height), chroma = toHalf * halfHeight;
    g_autoptr(GstBuffer) buffer = gst_buffer_new_allocate(nullptr, luma + 2 * chroma, nullptr);
    GstMapInfo map;
    if (!buffer || !gst_buffer_map(buffer, &map, GST_MAP_WRITE))
        return GST_FLOW_ERROR;
    self->row->resize(std::max(brightness, colour));
    auto* in = self->row->data();
    flow = self->stream->read(in, brightness);
    for (size_t y = 0; flow == GST_FLOW_OK && y < height; ++y)
        memcpy(map.data + y * toStride, in + y * stride, width);
    for (int plane = 0; flow == GST_FLOW_OK && plane < 2; ++plane) {
        flow = self->stream->read(in, colour);
        if (flow == GST_FLOW_OK)
            packColour(map.data + luma + plane * chroma, toHalf, in, colourStride, pixel, halfWidth, halfHeight);
    }
    gst_buffer_unmap(buffer, &map);
    if (flow == GST_FLOW_OK)
        *result = g_steal_pointer(&buffer);
    return flow;
}

void camera_class_init(SummitCameraClass* klass)
{
    commonClass<SummitCamera, &camera_parent_class>(klass);
    auto* object = G_OBJECT_CLASS(klass);
    object->get_property = [](GObject* self, guint id, GValue* value, GParamSpec*) {
        if (id == PROP_ROTATION)
            g_value_set_int(value, reinterpret_cast<SummitCamera*>(self)->rotation);
    };
    object->finalize = [](GObject* object) {
        auto* self = reinterpret_cast<SummitCamera*>(object);
        delete self->row;
        delete self->stream;
        G_OBJECT_CLASS(camera_parent_class)->finalize(object);
    };
    // WebKit's capturer reads this for every picture (GStreamerCapturer::createSource) and keeps it with the frame.
    g_object_class_install_property(object, PROP_ROTATION,
        g_param_spec_int("summit-rotation", "Rotation", "The clockwise turn that shows the picture upright", 0, 270, 0,
            static_cast<GParamFlags>(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS)));
    gst_element_class_set_static_metadata(GST_ELEMENT_CLASS(klass), "Android camera", "Source/Video",
        "Pictures of the device's camera", "Summit");
    padTemplate(GST_ELEMENT_CLASS(klass), "video/x-raw,format=I420,width=[1,1920],height=[1,1920],framerate=[1/1,60/1]");
    GST_BASE_SRC_CLASS(klass)->get_caps = [](GstBaseSrc* source, GstCaps* filter) -> GstCaps* {
        auto* self = reinterpret_cast<SummitCamera*>(source);
        GstCaps* caps = nullptr;
        // The sizes of this camera, from the device's own caps.
        if (auto* own = static_cast<GstCaps*>(g_object_get_data(G_OBJECT(self), "caps")))
            caps = gst_caps_ref(own);
        else
            caps = gst_pad_get_pad_template_caps(GST_BASE_SRC_PAD(source));
        if (filter) {
            auto* both = gst_caps_intersect_full(filter, caps, GST_CAPS_INTERSECT_FIRST);
            gst_caps_unref(caps);
            caps = both;
        }
        return caps;
    };
    GST_BASE_SRC_CLASS(klass)->fixate = [](GstBaseSrc* source, GstCaps* caps) -> GstCaps* {
        caps = gst_caps_truncate(gst_caps_make_writable(caps));
        gst_structure_fixate_field_nearest_fraction(gst_caps_get_structure(caps, 0), "framerate", 30, 1);
        return GST_BASE_SRC_CLASS(camera_parent_class)->fixate(source, caps);
    };
    GST_BASE_SRC_CLASS(klass)->set_caps = [](GstBaseSrc* source, GstCaps* caps) -> gboolean {
        auto* self = reinterpret_cast<SummitCamera*>(source);
        auto* format = gst_caps_get_structure(caps, 0);
        int width = 0, height = 0, numerator = 30, denominator = 1;
        if (!gst_structure_get_int(format, "width", &width) || !gst_structure_get_int(format, "height", &height))
            return FALSE;
        gst_structure_get_fraction(format, "framerate", &numerator, &denominator);
        self->stream->stop();
        self->width = width;
        self->height = height;
        self->stream->socket = host->open("camera", self->stream->device.c_str(), width, height,
            std::clamp(denominator ? (numerator + denominator / 2) / denominator : 30, 1, 60));
        if (self->stream->socket < 0)
            GST_ELEMENT_ERROR(self, RESOURCE, OPEN_READ, ("The camera cannot be opened"), (nullptr));
        return self->stream->socket >= 0;
    };
    klass->create = cameraPicture;
}

void microphone_init(SummitMicrophone* self)
{
    commonInit(self);
}

void microphone_class_init(SummitMicrophoneClass* klass)
{
    commonClass<SummitMicrophone, &microphone_parent_class>(klass);
    gst_element_class_set_static_metadata(GST_ELEMENT_CLASS(klass), "Android microphone", "Source/Audio",
        "Sound of the device's microphone", "Summit");
    padTemplate(GST_ELEMENT_CLASS(klass), soundCaps);
    GST_BASE_SRC_CLASS(klass)->set_caps = [](GstBaseSrc* source, GstCaps*) -> gboolean {
        auto* self = reinterpret_cast<SummitMicrophone*>(source);
        if (self->stream->socket < 0)
            self->stream->socket = host->open("microphone", self->stream->device.c_str(), 0, 0, 0);
        if (self->stream->socket < 0)
            GST_ELEMENT_ERROR(self, RESOURCE, OPEN_READ, ("The microphone cannot be opened"), (nullptr));
        return self->stream->socket >= 0;
    };
    klass->create = [](GstPushSrc* source, GstBuffer** result) -> GstFlowReturn {
        auto* self = reinterpret_cast<SummitMicrophone*>(source);
        g_autoptr(GstBuffer) buffer = gst_buffer_new_allocate(nullptr, soundBytes, nullptr);
        GstMapInfo map;
        if (!buffer || !gst_buffer_map(buffer, &map, GST_MAP_WRITE))
            return GST_FLOW_ERROR;
        auto flow = self->stream->read(map.data, map.size);
        gst_buffer_unmap(buffer, &map);
        GST_BUFFER_DURATION(buffer) = 10 * GST_MSECOND;
        if (flow == GST_FLOW_OK)
            *result = g_steal_pointer(&buffer);
        return flow;
    };
}

struct SummitDevice {
    GstDevice parent;
    char* id;
};
using SummitDeviceClass = GstDeviceClass;
G_DEFINE_TYPE(SummitDevice, device, GST_TYPE_DEVICE)

void device_init(SummitDevice*) { }

void device_class_init(SummitDeviceClass* klass)
{
    G_OBJECT_CLASS(klass)->finalize = [](GObject* object) {
        g_free(reinterpret_cast<SummitDevice*>(object)->id);
        G_OBJECT_CLASS(device_parent_class)->finalize(object);
    };
    klass->create_element = [](GstDevice* device, const gchar* name) -> GstElement* {
        bool camera = gst_device_has_classes(device, "Video");
        auto* element = gst_element_factory_make(camera ? "summitcamerasrc" : "summitmicrophonesrc", name);
        if (!element)
            return nullptr;
        g_object_set(element, "device", reinterpret_cast<SummitDevice*>(device)->id, nullptr);
        if (camera)
            g_object_set_data_full(G_OBJECT(element), "caps", gst_device_get_caps(device),
                [](gpointer caps) { gst_caps_unref(static_cast<GstCaps*>(caps)); });
        return element;
    };
}

using SummitProvider = GstDeviceProvider;
using SummitProviderClass = GstDeviceProviderClass;
G_DEFINE_TYPE(SummitProvider, provider, GST_TYPE_DEVICE_PROVIDER)

void provider_init(SummitProvider*) { }

GList* probe(GstDeviceProvider*)
{
    GList* devices = nullptr;
    g_auto(GStrv) lines = g_strsplit(host->devices().c_str(), "\n", -1);
    for (char** line = lines; *line; ++line) {
        g_auto(GStrv) fields = g_strsplit(*line, "\t", -1);
        if (g_strv_length(fields) != 5)
            continue;
        bool camera = !g_strcmp0(fields[0], "camera");
        g_autoptr(GstCaps) caps = camera ? gst_caps_new_empty() : gst_caps_from_string(soundCaps);
        g_auto(GStrv) sizes = g_strsplit(fields[4], ",", -1);
        for (char** size = sizes; camera && *size; ++size) {
            int width = 0, height = 0, rate = 0;
            if (sscanf(*size, "%dx%d@%d", &width, &height, &rate) == 3 && width > 0 && height > 0 && rate > 0)
                gst_caps_append_structure(caps, gst_structure_new("video/x-raw", "format", G_TYPE_STRING, "I420",
                    "width", G_TYPE_INT, width, "height", G_TYPE_INT, height,
                    "framerate", GST_TYPE_FRACTION_RANGE, 1, 1, std::max(rate, 2), 1, nullptr));
        }
        if (gst_caps_is_empty(caps))
            continue;
        g_autoptr(GstStructure) properties = gst_structure_new("properties", "is-default", G_TYPE_BOOLEAN, FALSE,
            "summit-facing", G_TYPE_STRING, fields[3], nullptr);
        auto* device = static_cast<GstDevice*>(g_object_new(device_get_type(), "display-name", fields[2], "caps", caps,
            "device-class", camera ? "Video/Source" : "Audio/Source", "properties", properties, nullptr));
        reinterpret_cast<SummitDevice*>(device)->id = g_strdup(fields[1]);
        devices = g_list_append(devices, device); // Floating, as GStreamer's own providers return them.
    }
    return devices;
}

void provider_class_init(SummitProviderClass* klass)
{
    gst_device_provider_class_set_static_metadata(klass, "Android devices", "Source/Audio/Video",
        "The device's cameras and microphone", "Summit");
    klass->probe = probe;
}

} // namespace

void CaptureDevices::registerProvider()
{
    host = std::make_unique<Host>();
    if (!gst_element_register(nullptr, "summitcamerasrc", GST_RANK_NONE, camera_get_type())
        || !gst_element_register(nullptr, "summitmicrophonesrc", GST_RANK_NONE, microphone_get_type())
        || !gst_device_provider_register(nullptr, "summitdevices", GST_RANK_PRIMARY, provider_get_type()))
        Logging::logError("Cannot register the camera and the microphone");
}
