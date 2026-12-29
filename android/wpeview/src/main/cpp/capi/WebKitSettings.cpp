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

#include "JNI/JNI.h"
#include "JNIMappings.h"
#include "Logging.h"

#include <wpe/webkit.h>

extern "C" void webkit_summit_settings_set_webrtc_ip_policy(WebKitSettings*, guint) __attribute__((weak));

DECLARE_JNI_CLASS_SIGNATURE(JNIWebKitSettings, "org/wpewebkit/wpe/WebKitSettings");

namespace WebKit {

class JNIWebKitSettingsCache final : public JNI::TypedClass<JNIWebKitSettings> {
public:
    JNIWebKitSettingsCache()
        : JNI::TypedClass<JNIWebKitSettings>(true)
    {
        registerNativeMethods(JNI::NativeMethod<jlong()>("nativeInit", nativeInit),
            JNI::NativeMethod<void(jlong)>("nativeDestroy", nativeDestroy),
            JNI::NativeMethod<jboolean(jlong, jint)>("nativeSetWebRTCIPPolicy", nativeSetWebRTCIPPolicy),
            JNI::NativeMethod<jstring(jlong)>("nativeGetUserAgentString", nativeGetUserAgentString),
            JNI::NativeMethod<void(jlong, jstring)>("nativeSetUserAgentString", nativeSetUserAgentString),
            JNI::NativeMethod<jboolean(jlong)>(
                "nativeGetMediaPlaybackRequiresUserGesture", nativeGetMediaPlaybackRequiresUserGesture),
            JNI::NativeMethod<void(jlong, jboolean)>(
                "nativeSetMediaPlaybackRequiresUserGesture", nativeSetMediaPlaybackRequiresUserGesture),
            JNI::NativeMethod<jboolean(jlong)>(
                "nativeGetAllowUniversalAccessFromFileURLs", nativeGetAllowUniversalAccessFromFileURLs),
            JNI::NativeMethod<void(jlong, jboolean)>(
                "nativeSetAllowUniversalAccessFromFileURLs", nativeSetAllowUniversalAccessFromFileURLs),
            JNI::NativeMethod<jboolean(jlong)>(
                "nativeGetAllowFileAccessFromFileURLs", nativeGetAllowFileAccessFromFileURLs),
            JNI::NativeMethod<void(jlong, jboolean)>(
                "nativeSetAllowFileAccessFromFileURLs", nativeSetAllowFileAccessFromFileURLs),
            JNI::NativeMethod<jboolean(jlong)>("nativeGetDeveloperExtrasEnabled", nativeGetDeveloperExtrasEnabled),
            JNI::NativeMethod<void(jlong, jboolean)>(
                "nativeSetDeveloperExtrasEnabled", nativeSetDeveloperExtrasEnabled),
            JNI::NativeMethod<jboolean(jlong)>(
                "nativeGetJavaScriptCanOpenWindowsAutomatically", nativeGetJavaScriptCanOpenWindowsAutomatically),
            JNI::NativeMethod<void(jlong, jboolean)>(
                "nativeSetJavaScriptCanOpenWindowsAutomatically", nativeSetJavaScriptCanOpenWindowsAutomatically),
            JNI::NativeMethod<jboolean(jlong)>("nativeGetDisableWebSecurity", nativeGetDisableWebSecurity),
            JNI::NativeMethod<void(jlong, jboolean)>("nativeSetDisableWebSecurity", nativeSetDisableWebSecurity),
            JNI::NativeMethod<jboolean(jlong)>(
                "nativeGetAudiblePlaybackRequiresPageVisibility", nativeGetAudiblePlaybackRequiresPageVisibility),
            JNI::NativeMethod<void(jlong, jboolean)>(
                "nativeSetAudiblePlaybackRequiresPageVisibility", nativeSetAudiblePlaybackRequiresPageVisibility),
            JNI::NativeMethod<jboolean(jlong)>("nativeGetJavaScriptEnabled", nativeGetJavaScriptEnabled),
            JNI::NativeMethod<void(jlong, jboolean)>("nativeSetJavaScriptEnabled", nativeSetJavaScriptEnabled),
            JNI::NativeMethod<jboolean(jlong)>("nativeGetZoomTextOnly", nativeGetZoomTextOnly),
            JNI::NativeMethod<void(jlong, jboolean)>("nativeSetZoomTextOnly", nativeSetZoomTextOnly),
            JNI::NativeMethod<jint(jlong)>("nativeGetMinimumFontSize", nativeGetMinimumFontSize),
            JNI::NativeMethod<void(jlong, jint)>("nativeSetMinimumFontSize", nativeSetMinimumFontSize),
            JNI::NativeMethod<void(jlong, jboolean)>("nativeSetEncryptedMediaEnabled", nativeSetEncryptedMediaEnabled),
            JNI::NativeMethod<jboolean(jlong, jstring, jboolean)>("nativeSetFeatureEnabled", nativeSetFeatureEnabled));
    }

private:
    // WPEView does not show the notifications of service workers yet: WebKit would send them to a notification service
    // of desktop systems, which Android does not have, and resolve the page's promise as if they showed. Without the
    // feature, pages find registration.showNotification() missing, as it is, and those that check for it can show
    // their notifications with new Notification() instead.
    static jlong nativeInit(JNIEnv*, jobject)
    {
        auto* settings = webkit_settings_new();
        if (WebKitFeature* feature = notificationEvent())
            webkit_settings_set_feature_enabled(settings, feature, FALSE);
        // Rendering updates (requestAnimationFrame, animations, scrolling a page draws itself) at the display's
        // refresh rate, as Chrome for Android runs them, not near 60 fps, WebKit's default (Safari's on ProMotion):
        // on the Find N2's 120 Hz screens pages animated at 60 fps, and a frame asked for after a pause came up to a
        // 60 Hz frame later. Android lowers the rate itself when nothing draws.
        if (WebKitFeature* feature = preferRenderingUpdatesNear60FPS())
            webkit_settings_set_feature_enabled(settings, feature, FALSE);
        return reinterpret_cast<jlong>(settings);
    }

    static WebKitFeature* preferRenderingUpdatesNear60FPS()
    {
        static WebKitFeature* const feature = [] {
            g_autoptr(WebKitFeatureList) features = webkit_settings_get_all_features();
            WebKitFeature* found = webkit_feature_list_find(features, "PreferPageRenderingUpdatesNear60FPS");
            if (!found) {
                Logging::logError("WebKitSettings: WebKit has no PreferPageRenderingUpdatesNear60FPS feature");
                return static_cast<WebKitFeature*>(nullptr);
            }
            return webkit_feature_ref(found);
        }();
        return feature;
    }

    // The WebKit preference for ServiceWorkerRegistration.showNotification() and the notification events of service
    // workers.
    static WebKitFeature* notificationEvent()
    {
        static WebKitFeature* const feature = [] {
            g_autoptr(WebKitFeatureList) features = webkit_settings_get_all_features();
            WebKitFeature* found = webkit_feature_list_find(features, "NotificationEvent");
            if (!found) {
                Logging::logError("WebKitSettings: WebKit has no NotificationEvent feature");
                return static_cast<WebKitFeature*>(nullptr);
            }
            return webkit_feature_ref(found);
        }();
        return feature;
    }

    static void nativeDestroy(JNIEnv*, jobject, jlong settingsPtr)
    {
        g_object_unref(JNI::from_jlong<WebKitSettings>(settingsPtr));
    }

    static jboolean nativeSetWebRTCIPPolicy(JNIEnv*, jobject, jlong settingsPtr, jint policy)
    {
        if (!webkit_summit_settings_set_webrtc_ip_policy)
            return JNI_FALSE;
        webkit_summit_settings_set_webrtc_ip_policy(JNI::from_jlong<WebKitSettings>(settingsPtr), policy);
        return JNI_TRUE;
    }

    static jstring nativeGetUserAgentString(JNIEnv* env, jobject, jlong settingsPtr)
    {
        // Not a JNI::String: it deletes its reference when it goes away, before Java gets the result.
        const char* userAgent = webkit_settings_get_user_agent(JNI::from_jlong<WebKitSettings>(settingsPtr));
        return userAgent ? env->NewStringUTF(userAgent) : nullptr;
    }

    static void nativeSetUserAgentString(JNIEnv*, jobject, jlong settingsPtr, jstring userAgent)
    {
        webkit_settings_set_user_agent(
            JNI::from_jlong<WebKitSettings>(settingsPtr), JNI::String(userAgent).getContent().get());
    }

// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define DEFINE_BOOL_SETTER_GETTER(NativeName, WebKitName)                                                              \
    static jboolean nativeGet##NativeName(JNIEnv*, jobject, jlong settingsPtr)                                         \
    {                                                                                                                  \
        return static_cast<jboolean>(webkit_settings_get_##WebKitName(JNI::from_jlong<WebKitSettings>(settingsPtr)));  \
    }                                                                                                                  \
    static void nativeSet##NativeName(JNIEnv*, jobject, jlong settingsPtr, jboolean flag)                              \
    {                                                                                                                  \
        webkit_settings_set_##WebKitName(JNI::from_jlong<WebKitSettings>(settingsPtr), static_cast<gboolean>(flag));   \
    }

    DEFINE_BOOL_SETTER_GETTER(MediaPlaybackRequiresUserGesture, media_playback_requires_user_gesture)
    DEFINE_BOOL_SETTER_GETTER(AllowUniversalAccessFromFileURLs, allow_universal_access_from_file_urls)
    DEFINE_BOOL_SETTER_GETTER(AllowFileAccessFromFileURLs, allow_file_access_from_file_urls)
    DEFINE_BOOL_SETTER_GETTER(DeveloperExtrasEnabled, enable_developer_extras)
    DEFINE_BOOL_SETTER_GETTER(JavaScriptCanOpenWindowsAutomatically, javascript_can_open_windows_automatically)
    DEFINE_BOOL_SETTER_GETTER(DisableWebSecurity, disable_web_security)
    DEFINE_BOOL_SETTER_GETTER(ZoomTextOnly, zoom_text_only)
    // Summit: a site's "Block scripts" (#529).
    DEFINE_BOOL_SETTER_GETTER(JavaScriptEnabled, enable_javascript)

    // Summit: the smallest text size of pages (#950).
    static jint nativeGetMinimumFontSize(JNIEnv*, jobject, jlong settingsPtr)
    {
        return static_cast<jint>(webkit_settings_get_minimum_font_size(JNI::from_jlong<WebKitSettings>(settingsPtr)));
    }
    static void nativeSetMinimumFontSize(JNIEnv*, jobject, jlong settingsPtr, jint pixels)
    {
        webkit_settings_set_minimum_font_size(
            JNI::from_jlong<WebKitSettings>(settingsPtr), static_cast<guint32>(pixels > 0 ? pixels : 0));
    }

    // Summit: protected media, off in Tor tabs.
    static void nativeSetEncryptedMediaEnabled(JNIEnv*, jobject, jlong settingsPtr, jboolean enabled)
    {
        webkit_settings_set_enable_encrypted_media(JNI::from_jlong<WebKitSettings>(settingsPtr), enabled);
    }

    // Summit: turns one of WebKit's features (its glib identifier, as webkit_feature_get_identifier gives it) on or
    // off for the page, for example WebRTC in Tor tabs (#357). False when WebKit has no such feature.
    static jboolean nativeSetFeatureEnabled(JNIEnv*, jobject, jlong settingsPtr, jstring identifier, jboolean enabled)
    {
        // The JNI::String must outlive its content, whose release uses the Java string.
        auto javaIdentifier = JNI::String(identifier);
        auto name = javaIdentifier.getContent();
        if (!name)
            return JNI_FALSE;
        // WebKit's list is the same for the whole process; making it takes a millisecond or two (#416: the preload
        // switch sets four features for each new page).
        static WebKitFeatureList* const features = webkit_settings_get_all_features();
        WebKitFeature* feature = webkit_feature_list_find(features, name.get());
        if (!feature) {
            Logging::logError("WebKitSettings: WebKit has no %s feature", name.get());
            return JNI_FALSE;
        }
        webkit_settings_set_feature_enabled(JNI::from_jlong<WebKitSettings>(settingsPtr), feature, enabled);
        return JNI_TRUE;
    }

#undef DEFINE_BOOL_SETTER_GETTER
    // NOLINTEND(cppcoreguidelines-macro-usage)

    // A WebKit preference for embedders, without a webkit_settings function of its own: WebKit pauses the
    // audible media of a hidden page, resumes it when the page is shown, and does not let a hidden page start it.
    static WebKitFeature* requiresPageVisibilityToPlayAudio()
    {
        static WebKitFeature* const feature = [] {
            g_autoptr(WebKitFeatureList) features = webkit_settings_get_all_features();
            WebKitFeature* found = webkit_feature_list_find(features, "RequiresPageVisibilityToPlayAudio");
            if (!found) {
                Logging::logError("WebKitSettings: WebKit has no RequiresPageVisibilityToPlayAudio feature");
                return static_cast<WebKitFeature*>(nullptr);
            }
            return webkit_feature_ref(found);
        }();
        return feature;
    }

    static jboolean nativeGetAudiblePlaybackRequiresPageVisibility(JNIEnv*, jobject, jlong settingsPtr)
    {
        WebKitFeature* feature = requiresPageVisibilityToPlayAudio();
        return static_cast<jboolean>(
            feature && webkit_settings_get_feature_enabled(JNI::from_jlong<WebKitSettings>(settingsPtr), feature));
    }

    static void nativeSetAudiblePlaybackRequiresPageVisibility(JNIEnv*, jobject, jlong settingsPtr, jboolean flag)
    {
        if (WebKitFeature* feature = requiresPageVisibilityToPlayAudio()) {
            webkit_settings_set_feature_enabled(
                JNI::from_jlong<WebKitSettings>(settingsPtr), feature, static_cast<gboolean>(flag));
        }
    }
};

static const JNIWebKitSettingsCache& getJNIWebKitSettingsCache()
{
    static const JNIWebKitSettingsCache s_singleton;
    return s_singleton;
}

void configureWebKitSettingsJNIMappings()
{
    getJNIWebKitSettingsCache();
}
} // namespace WebKit
