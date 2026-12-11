# The engine's native code calls into these classes through JNI.
-keep class org.wpewebkit.** { *; }
-keep class org.freedesktop.gstreamer.** { *; }
-keep class works.airos.summit.core.SummitCore { *; }
# Summit's extensions bridge: libsummit calls ExtensionsNative.onEvent by name,
# and its native methods are found by their names.
-keep class works.airos.summit.extensions.ExtensionsNative { *; }
# Fingerprinting protection's bridge (libsummit FingerprintingJni.cpp): native methods found by their names.
-keep class works.airos.summit.browser.FingerprintingNative { *; }
# The content blocker's bridge (libsummit ContentBlockerJni.cpp): libsummit calls
# ContentBlockerNative.onEvent by name, and its native methods are found by their names.
-keep class works.airos.summit.browser.ContentBlockerNative { *; }
# Tor's bridge (libsummit TorJni.cpp): native methods found by their names.
-keep class works.airos.summit.browser.TorNative { *; }
# Screen sharing for extensions (libsummit ScreenProjectionJni.cpp): libsummit calls
# ScreenProjection.command and .read by name.
-keep class works.airos.summit.extensions.ScreenProjection { *; }
# Any other class of ours with native methods is a JNI bridge: libsummit may call back into
# any of its members by name, so keep them all. R8's default rules keep only the natives, and
# a stripped callback crashes only release builds (de0ce360, and ScreenProjection above).
-if class works.airos.summit.** { native <methods>; }
-keep class works.airos.summit.<1> { *; }
