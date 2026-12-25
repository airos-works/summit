/**
 * Copyright (C) 2026 Igalia S.L.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include "WPEClipboardAndroid.h"

#include "JNI/JNI.h"
#include "JNIMappings.h"
#include "Logging.h"

#include <string>

DECLARE_JNI_CLASS_SIGNATURE(JNIWPEClipboard, "org/wpewebkit/wpe/WPEClipboard");

struct _WPEClipboardAndroid {
    WPEClipboard parent;
};

G_DEFINE_FINAL_TYPE(WPEClipboardAndroid, wpe_clipboard_android, WPE_TYPE_CLIPBOARD)

namespace {

// The one of the display, of which there is one per process.
GWeakRef s_clipboard;

// Another app copied something in these formats, one per line, or the clipboard is empty.
void changedElsewhere(WPEClipboard* clipboard, jstring lines)
{
    // The JNI::String must outlive its content, whose release uses the Java string.
    auto javaText = JNI::String(lines);
    auto content = javaText.getContent();
    g_auto(GStrv) names = g_strsplit(content ? content.get() : "", "\n", -1);
    // WebKit compares the pointers, and reads the array up to a null that its length does not count.
    g_autoptr(GPtrArray) formats = g_ptr_array_new();
    for (char** name = names; *name; name++) {
        if (**name)
            g_ptr_array_add(formats, const_cast<char*>(g_intern_string(*name)));
    }
    if (formats->len) {
        g_ptr_array_add(formats, nullptr);
        g_ptr_array_set_size(formats, static_cast<gint>(formats->len) - 1);
    }
    WPE_CLIPBOARD_GET_CLASS(clipboard)->changed(clipboard, formats->len ? formats : nullptr, FALSE, nullptr);
}

class JNIWPEClipboardCache final : public JNI::TypedClass<JNIWPEClipboard> {
public:
    JNIWPEClipboardCache()
        : JNI::TypedClass<JNIWPEClipboard>(true)
        , m_attach(getStaticMethod<jstring()>("attach"))
        , m_write(getStaticMethod<void(jstring, jstring, jbyteArray)>("write"))
        , m_read(getStaticMethod<jbyteArray(jstring)>("read"))
    {
        registerNativeMethods(JNI::StaticNativeMethod<void(jstring)>("nativeChanged", nativeChanged));
    }

    JNI::ProtectedType<jstring> attach() const { return m_attach.invoke(); }
    void write(jstring text, jstring html, jbyteArray png) const { m_write.invoke(text, html, png); }
    JNI::ProtectedType<jbyteArray> read(jstring format) const { return m_read.invoke(format); }

private:
    static void nativeChanged(JNIEnv*, jclass, jstring formats)
    {
        if (g_autoptr(WPEClipboard) clipboard = static_cast<WPEClipboard*>(g_weak_ref_get(&s_clipboard)))
            changedElsewhere(clipboard, formats);
    }

    const JNI::StaticMethod<jstring()> m_attach;
    const JNI::StaticMethod<void(jstring, jstring, jbyteArray)> m_write;
    const JNI::StaticMethod<jbyteArray(jstring)> m_read;
};

const JNIWPEClipboardCache& getJNIWPEClipboardCache()
{
    static const JNIWPEClipboardCache s_singleton;
    return s_singleton;
}

// Java's strings from JNI are in a UTF-8 of their own, without the characters above U+FFFF: so from UTF-16.
jstring toJava(JNIEnv* env, const char* text, gssize length)
{
    g_autofree char* valid = g_utf8_make_valid(text, length);
    glong size = 0;
    g_autofree gunichar2* characters = g_utf8_to_utf16(valid, -1, nullptr, &size, nullptr);
    return characters ? env->NewString(characters, static_cast<jsize>(size)) : nullptr;
}

} // namespace

static void wpeClipboardAndroidChanged(
    WPEClipboard* clipboard, GPtrArray* formats, gboolean isLocal, WPEClipboardContent* content)
{
    WPE_CLIPBOARD_CLASS(wpe_clipboard_android_parent_class)->changed(clipboard, formats, isLocal, content);
    if (!isLocal)
        return;

    auto* env = JNI::getCurrentThreadJNIEnv();
    if (env->PushLocalFrame(8) != JNI_OK) {
        env->ExceptionClear();
        return;
    }
    jstring text = nullptr;
    jstring html = nullptr;
    jbyteArray png = nullptr;
    if (content) {
        if (const char* plain = wpe_clipboard_content_get_text(content))
            text = toJava(env, plain, -1);
        gsize size = 0;
        if (auto* bytes = wpe_clipboard_content_get_bytes(content, "text/html")) {
            const auto* data = static_cast<const char*>(g_bytes_get_data(bytes, &size));
            if (size)
                html = toJava(env, data, static_cast<gssize>(size));
        }
        if (auto* bytes = wpe_clipboard_content_get_bytes(content, "image/png")) {
            const auto* data = static_cast<const jbyte*>(g_bytes_get_data(bytes, &size));
            if (size && size <= G_MAXINT32)
                png = env->NewByteArray(static_cast<jsize>(size));
            if (png)
                env->SetByteArrayRegion(png, 0, static_cast<jsize>(size), data);
        }
        // Formats of the page's own alone: no other app reads them, but what was there before is gone for it too.
        if (!text && !html && !png)
            text = env->NewStringUTF("");
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    else
        getJNIWPEClipboardCache().write(text, html, png);
    env->PopLocalFrame(nullptr);
}

// Never null for a format that is there: the web process expects bytes.
static GBytes* wpeClipboardAndroidRead(WPEClipboard*, const char* format)
{
    auto content = JNI::ScalarArray<jbyte>(getJNIWPEClipboardCache().read(static_cast<jstring>(JNI::String(format))));
    auto span = content.getReadOnlyContent();
    return g_bytes_new(span.begin(), span.getSize());
}

static void wpe_clipboard_android_class_init(WPEClipboardAndroidClass* klass)
{
    WPEClipboardClass* clipboardClass = WPE_CLIPBOARD_CLASS(klass);
    clipboardClass->read = wpeClipboardAndroidRead;
    clipboardClass->changed = wpeClipboardAndroidChanged;
}

static void wpe_clipboard_android_init(WPEClipboardAndroid*) { }

WPEClipboard* wpe_clipboard_android_new(WPEDisplay* display)
{
    auto* clipboard = WPE_CLIPBOARD(g_object_new(WPE_TYPE_CLIPBOARD_ANDROID, "display", display, nullptr));
    g_weak_ref_set(&s_clipboard, clipboard);
    changedElsewhere(clipboard, getJNIWPEClipboardCache().attach().get());
    return clipboard;
}

namespace WebKit {

void configureWPEClipboardJNIMappings()
{
    getJNIWPEClipboardCache();
}

} // namespace WebKit
