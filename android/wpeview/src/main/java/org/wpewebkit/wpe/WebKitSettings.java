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

package org.wpewebkit.wpe;

import androidx.annotation.NonNull;

/**
 * WebKitSettings is an owning JNI proxy for a native WebKitSettings instance.
 */
public final class WebKitSettings {
    private long mNativePtr = 0;
    public long getNativePtr() { return mNativePtr; }

    public WebKitSettings() { mNativePtr = nativeInit(); }

    public void destroy() {
        if (mNativePtr != 0) {
            nativeDestroy(mNativePtr);
            mNativePtr = 0;
        }
    }

    public @NonNull String getUserAgentString() {
        String userAgent = nativeGetUserAgentString(mNativePtr);
        return userAgent != null ? userAgent : "";
    }
    public void setUserAgentString(@NonNull String userAgent) { nativeSetUserAgentString(mNativePtr, userAgent); }

    public boolean getMediaPlaybackRequiresUserGesture() {
        return nativeGetMediaPlaybackRequiresUserGesture(mNativePtr);
    }
    public void setMediaPlaybackRequiresUserGesture(boolean requires) {
        nativeSetMediaPlaybackRequiresUserGesture(mNativePtr, requires);
    }

    public boolean getAllowUniversalAccessFromFileURLs() {
        return nativeGetAllowUniversalAccessFromFileURLs(mNativePtr);
    }
    public void setAllowUniversalAccessFromFileURLs(boolean flag) {
        nativeSetAllowUniversalAccessFromFileURLs(mNativePtr, flag);
    }

    public boolean getAllowFileAccessFromFileURLs() { return nativeGetAllowFileAccessFromFileURLs(mNativePtr); }
    public void setAllowFileAccessFromFileURLs(boolean flag) { nativeSetAllowFileAccessFromFileURLs(mNativePtr, flag); }

    public boolean getDeveloperExtrasEnabled() { return nativeGetDeveloperExtrasEnabled(mNativePtr); }
    public void setDeveloperExtrasEnabled(boolean flag) { nativeSetDeveloperExtrasEnabled(mNativePtr, flag); }

    public boolean getJavaScriptCanOpenWindowsAutomatically() {
        return nativeGetJavaScriptCanOpenWindowsAutomatically(mNativePtr);
    }
    public void setJavaScriptCanOpenWindowsAutomatically(boolean flag) {
        nativeSetJavaScriptCanOpenWindowsAutomatically(mNativePtr, flag);
    }

    public boolean getDisableWebSecurity() { return nativeGetDisableWebSecurity(mNativePtr); }
    public void setDisableWebSecurity(boolean disable) { nativeSetDisableWebSecurity(mNativePtr, disable); }

    public boolean getAudiblePlaybackRequiresPageVisibility() {
        return nativeGetAudiblePlaybackRequiresPageVisibility(mNativePtr);
    }
    public void setAudiblePlaybackRequiresPageVisibility(boolean requires) {
        nativeSetAudiblePlaybackRequiresPageVisibility(mNativePtr, requires);
    }

    // Whether the zoom level of the web view scales only the text of the page, and not the whole page.
    public boolean getZoomTextOnly() { return nativeGetZoomTextOnly(mNativePtr); }
    public void setZoomTextOnly(boolean zoomTextOnly) { nativeSetZoomTextOnly(mNativePtr, zoomTextOnly); }

    /** Summit: the smallest size text is drawn at, in CSS pixels; 0 for none. */
    public int getMinimumFontSize() { return nativeGetMinimumFontSize(mNativePtr); }
    public void setMinimumFontSize(int pixels) { nativeSetMinimumFontSize(mNativePtr, pixels); }

    /** Summit: whether the page runs JavaScript (a site's "Block scripts" turns it off). */
    public boolean getJavaScriptEnabled() { return nativeGetJavaScriptEnabled(mNativePtr); }
    public void setJavaScriptEnabled(boolean enabled) { nativeSetJavaScriptEnabled(mNativePtr, enabled); }

    /** Summit: turns a WebKit feature (its glib identifier) on or off; false when WebKit has no such feature. */
    public boolean setFeatureEnabled(@NonNull String identifier, boolean enabled) {
        return nativeSetFeatureEnabled(mNativePtr, identifier, enabled);
    }

    public void setEncryptedMediaEnabled(boolean enabled) { nativeSetEncryptedMediaEnabled(mNativePtr, enabled); }
    private native void nativeSetEncryptedMediaEnabled(long nativePtr, boolean enabled);

    private native boolean nativeSetFeatureEnabled(long nativePtr, String identifier, boolean enabled);
    private native long nativeInit();
    private native void nativeDestroy(long nativePtr);
    public boolean setWebRTCIPPolicy(int policy) { return nativeSetWebRTCIPPolicy(mNativePtr, policy); }
    private native boolean nativeSetWebRTCIPPolicy(long nativePtr, int policy);
    private native String nativeGetUserAgentString(long nativePtr);
    private native void nativeSetUserAgentString(long nativePtr, String userAgent);
    private native boolean nativeGetMediaPlaybackRequiresUserGesture(long nativePtr);
    private native void nativeSetMediaPlaybackRequiresUserGesture(long nativePtr, boolean requires);
    private native boolean nativeGetAllowUniversalAccessFromFileURLs(long nativePtr);
    private native void nativeSetAllowUniversalAccessFromFileURLs(long nativePtr, boolean flag);
    private native boolean nativeGetAllowFileAccessFromFileURLs(long nativePtr);
    private native void nativeSetAllowFileAccessFromFileURLs(long nativePtr, boolean flag);
    private native boolean nativeGetDeveloperExtrasEnabled(long nativePtr);
    private native void nativeSetDeveloperExtrasEnabled(long nativePtr, boolean flag);
    private native boolean nativeGetJavaScriptCanOpenWindowsAutomatically(long nativePtr);
    private native void nativeSetJavaScriptCanOpenWindowsAutomatically(long nativePtr, boolean flag);
    private native boolean nativeGetDisableWebSecurity(long nativePtr);
    private native void nativeSetDisableWebSecurity(long nativePtr, boolean disable);
    private native boolean nativeGetAudiblePlaybackRequiresPageVisibility(long nativePtr);
    private native void nativeSetAudiblePlaybackRequiresPageVisibility(long nativePtr, boolean requires);
    private native boolean nativeGetJavaScriptEnabled(long nativePtr);
    private native void nativeSetJavaScriptEnabled(long nativePtr, boolean enabled);
    private native boolean nativeGetZoomTextOnly(long nativePtr);
    private native void nativeSetZoomTextOnly(long nativePtr, boolean zoomTextOnly);
    private native int nativeGetMinimumFontSize(long nativePtr);
    private native void nativeSetMinimumFontSize(long nativePtr, int pixels);
}
