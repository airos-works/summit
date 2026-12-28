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

import android.graphics.Bitmap;
import android.graphics.Color;
import android.util.Log;

import androidx.annotation.ColorInt;
import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.UiThread;

import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.HashSet;
import java.util.Set;

/**
 * WebKitWebView is an owning JNI proxy for a native WebKitWebView object.
 */
public final class WebKitWebView {
    // Mirrors WebKitScriptDialogType.
    public static final int SCRIPT_DIALOG_ALERT = 0;
    public static final int SCRIPT_DIALOG_CONFIRM = 1;
    public static final int SCRIPT_DIALOG_PROMPT = 2;
    public static final int SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM = 3;

    // Values mapped to WebKitSnapshotRegion by nativeCaptureSnapshot. WebPage checks the region.
    public static final int SNAPSHOT_REGION_VISIBLE = 0;
    public static final int SNAPSHOT_REGION_FULL_DOCUMENT = 1;

    // The isolated world of the scripts that warnInConsole runs.
    private static final String CONSOLE_WORLD = "WPEView";

    // Mirrors WebKitFindOptions.
    public static final int FIND_OPTIONS_CASE_INSENSITIVE = 1;
    public static final int FIND_OPTIONS_AT_WORD_STARTS = 1 << 1;
    public static final int FIND_OPTIONS_BACKWARDS = 1 << 3;
    public static final int FIND_OPTIONS_WRAP_AROUND = 1 << 4;

    // What a permission request asks for, as a set of these flags, which the native side maps WebKit's requests to.
    public static final int PERMISSION_LOCATION = 1;
    public static final int PERMISSION_NOTIFICATIONS = 1 << 1;
    public static final int PERMISSION_LOCAL_NETWORK = 1 << 2;
    public static final int PERMISSION_LOOPBACK = 1 << 3;
    public static final int PERMISSION_CAMERA = 1 << 4;
    public static final int PERMISSION_MICROPHONE = 1 << 5;
    public static final int PERMISSION_CLIPBOARD = 1 << 6;
    public static final int PERMISSION_PROTECTED_MEDIA = 1 << 7;

    // Mirrors WebKitPermissionState.
    public static final int PERMISSION_STATE_GRANTED = 0;
    public static final int PERMISSION_STATE_DENIED = 1;
    public static final int PERMISSION_STATE_PROMPT = 2;

    // Mirrors WebKitWebProcessTerminationReason.
    public static final int WEB_PROCESS_CRASHED = 0;
    public static final int WEB_PROCESS_EXCEEDED_MEMORY_LIMIT = 1;
    public static final int WEB_PROCESS_TERMINATED_BY_API = 2;

    private long mNativePtr = 0;
    private final WPEView wpeView;
    private final WPEInputMethodContext inputMethodContext;
    private final WebKitSettings settings;
    private final WebKitNetworkSession networkSession;
    // The downloads of the view's pages that wait for the listener to set their destination or cancel them.
    private final Set<WebKitDownload> undecidedDownloads = new HashSet<>();
    // The file chooser requests taken from WebKit and not answered yet.
    private final Set<Long> fileChoosers = new HashSet<>();
    // The color chooser requests taken from WebKit and not ended yet.
    private final Set<Long> colorChoosers = new HashSet<>();

    public long getNativePtr() { return mNativePtr; }

    // Summit: public, for the app's own calls into the engine (WebExtensions).
    public long getWebKitWebViewPtr() { return mNativePtr != 0 ? nativeGetWebKitWebViewPtr(mNativePtr) : 0; }

    public WebKitWebView(@NonNull WPEDisplay display, @NonNull WebKitWebContext context, @Nullable WPEToplevel toplevel,
                         @Nullable WebKitNetworkSession networkSession, @Nullable WebKitSettings settings) {
        this.networkSession = networkSession;
        this.settings = settings;
        mNativePtr = nativeInit(
            display.getNativePtr(), context.getWebKitWebContextPtr(), toplevel != null ? toplevel.getNativePtr() : 0,
            networkSession != null ? networkSession.getNativePtr() : 0, settings != null ? settings.getNativePtr() : 0);
        wpeView = new WPEView(nativeGetWPEView(mNativePtr));
        inputMethodContext = new WPEInputMethodContext(WPEInputMethodContext.getForView(wpeView));
    }

    /**
     * Makes the view of a new window that the page in {@code relatedView} asks for, in {@link Listener#onCreateWindow}
     * of {@code relatedView}, which returns it: WebKit puts the page of the window only in a view made then. It shares
     * the display, the web context and the network session of {@code relatedView}.
     */
    public WebKitWebView(@NonNull WebKitWebView relatedView, @Nullable WebKitSettings settings) {
        if (relatedView.mNativePtr == 0)
            throw new IllegalStateException("The related WebKitWebView was destroyed");
        this.networkSession = relatedView.networkSession;
        this.settings = settings;
        mNativePtr = nativeInitRelated(relatedView.mNativePtr, settings != null ? settings.getNativePtr() : 0);
        wpeView = new WPEView(nativeGetWPEView(mNativePtr));
        inputMethodContext = new WPEInputMethodContext(WPEInputMethodContext.getForView(wpeView));
    }

    public @NonNull WPEView getWPEView() { return wpeView; }

    public @NonNull WPEInputMethodContext getInputMethodContext() { return inputMethodContext; }

    public @Nullable WebKitSettings getSettings() { return settings; }

    public @Nullable WebKitNetworkSession getNetworkSession() { return networkSession; }

    public void loadUrl(@NonNull String url) {
        if (mNativePtr != 0) {
            nativeLoadUrl(mNativePtr, url);
        }
    }

    // The addresses that the app may download: those of the web, and the data and blobs of the pages. The network
    // process reads any other that WebKit can load, such as a file: address, as the app, which may then save its own
    // files, as its cookies, where other apps read them.
    private static final String[] downloadSchemes = {"http:", "https:", "data:", "blob:"};

    /**
     * Downloads the address in the network session of the view. The listener hears of the download in
     * {@link Listener#onDownloadStarted}, as of those of the pages, as requested by the app. An address that the app
     * may not download comes at once as failed.
     */
    public void downloadUri(@NonNull String uri) {
        if (mNativePtr == 0)
            return;
        for (String scheme : downloadSchemes) {
            if (startsWithScheme(uri, scheme)) {
                nativeDownloadUri(mNativePtr, uri);
                return;
            }
        }
        onDownloadFailedBeforeResponse(uri, WebKitDownload.ERROR_UNKNOWN,
                                       "Only http, https, data and blob addresses can be downloaded");
    }

    /** Ends a download asked for with {@link #downloadUri} that the listener was not told of yet: it comes as failed. */
    public void cancelDownloadUri(@NonNull String uri) {
        if (mNativePtr != 0)
            nativeCancelDownloadUri(mNativePtr, uri);
    }

    // Whether the address has the scheme, given in lower case with its colon. WebKit reads the scheme up to the first
    // colon, with ASCII letters in either case, so only those are compared without regard to case.
    private static boolean startsWithScheme(@NonNull String uri, @NonNull String scheme) {
        if (uri.length() < scheme.length())
            return false;
        for (int i = 0; i < scheme.length(); i++) {
            char c = uri.charAt(i);
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (c != scheme.charAt(i))
                return false;
        }
        return true;
    }

    public void loadHtml(@NonNull String content, @NonNull String baseUri) {
        if (mNativePtr != 0) {
            nativeLoadHtml(mNativePtr, content, baseUri);
        }
    }

    // Shows the content in place of the page at contentUri, which stays the address of the view. While a failed load is
    // reported, it takes the entry of that load in the Back/Forward list, and at other times a new one. A reload loads
    // contentUri. A null base is about:blank.
    public void loadAlternateHtml(@NonNull String content, @NonNull String contentUri, @Nullable String baseUri) {
        if (mNativePtr != 0) {
            nativeLoadAlternateHtml(mNativePtr, content, contentUri, baseUri);
        }
    }

    public void stopLoading() {
        if (mNativePtr != 0) {
            nativeStopLoading(mNativePtr);
        }
    }

    public void reload() {
        if (mNativePtr != 0) {
            nativeReload(mNativePtr);
        }
    }

    public void reloadBypassCache() {
        if (mNativePtr != 0) {
            nativeReloadBypassCache(mNativePtr);
        }
    }

    public void goBack() {
        if (mNativePtr != 0) {
            nativeGoBack(mNativePtr);
        }
    }

    public void goForward() {
        if (mNativePtr != 0) {
            nativeGoForward(mNativePtr);
        }
    }

    public void terminateWebProcess() {
        if (mNativePtr != 0) {
            nativeTerminateWebProcess(mNativePtr);
        }
    }

    /** Empties the back/forward list but for the page shown. Returns false if the engine cannot. */
    public boolean clearBackForwardList() { return mNativePtr != 0 && nativeClearBackForwardList(mNativePtr); }

    /** A command of the last context menu, by its bit. Returns false if the menu does not have it. */
    public boolean contextCommand(int command) { return mNativePtr != 0 && nativeContextCommand(mNativePtr, command); }

    public @Nullable byte[] saveState() { return mNativePtr != 0 ? nativeSaveState(mNativePtr) : null; }

    // Restores the Back/Forward list and loads its current page. Returns false if WebKit cannot read the state, or if
    // it has no page.
    public boolean restoreState(@NonNull byte[] state) {
        return mNativePtr != 0 && nativeRestoreState(mNativePtr, state);
    }

    public boolean canGoBack() { return mNativePtr != 0 && nativeCanGoBack(mNativePtr); }

    /** Summit: a header of the response of the page's main resource, or null. */
    public @Nullable String getMainResourceHeader(@NonNull String name) {
        return mNativePtr != 0 ? nativeGetMainResourceHeader(mNativePtr, name) : null;
    }

    /** Summit: the TLS errors and certificate chain of the page's document (see WebPage.getTLSInfo), or null. */
    public @Nullable String getTLSInfo() { return mNativePtr != 0 ? nativeGetTLSInfo(mNativePtr) : null; }

    public boolean canGoForward() { return mNativePtr != 0 && nativeCanGoForward(mNativePtr); }

    public void setMuted(boolean muted) {
        if (mNativePtr != 0)
            nativeSetIsMuted(mNativePtr, muted);
    }

    /** The process that shows the page, or 0 when there is none or the engine does not tell. */
    public int getWebProcessId() { return mNativePtr != 0 ? nativeGetWebProcessId(mNativePtr) : 0; }

    public boolean isMuted() { return mNativePtr != 0 && nativeIsMuted(mNativePtr); }

    /** Ends the page's use of devices: 1 the camera, 2 the microphone, 3 both. */
    public void stopCapture(int devices) {
        if (mNativePtr != 0)
            nativeStopCapture(mNativePtr, devices);
    }

    /**
     * Highlights the matches of {@code text} in the page, counting up to {@code maxMatchCount} of them, and selects the
     * first one from the start of the selection of the page, or of the page, but not the selected text itself, or with
     * {@link #FIND_OPTIONS_BACKWARDS} the last one before. {@link Listener#onFindResult} tells the result.
     */
    public void findSearch(@NonNull String text, int options, int maxMatchCount) {
        if (mNativePtr != 0)
            nativeFindSearch(mNativePtr, text, options, maxMatchCount);
    }

    /** Takes the highlights of the matches away. */
    public void findFinish() {
        if (mNativePtr != 0)
            nativeFindFinish(mNativePtr);
    }

    public void setZoomLevel(double zoomLevel) {
        if (mNativePtr != 0)
            nativeSetZoomLevel(mNativePtr, zoomLevel);
    }

    // Global Privacy Control for the pages this view loads from now on: -1 the engine's default, 0 off, 1 on.
    public void setNavigationUserAgent(@Nullable String agent) {
        if (mNativePtr != 0)
            nativeSetNavigationUserAgent(mNativePtr, agent);
    }

    public void setGlobalPrivacyControl(int policy) {
        if (mNativePtr != 0)
            nativeSetGlobalPrivacyControl(mNativePtr, policy);
    }

    // WebKitAutoplayPolicy: 0 allow, 1 allow without sound, 2 deny; -1 for WebKit's default. Pages loaded from now on
    // get it.
    public void setAutoplayPolicy(int policy) {
        if (mNativePtr != 0)
            nativeSetAutoplayPolicy(mNativePtr, policy);
    }

    // Pinch zoom: the page's scale, its smallest (a desktop page shown whole), and scaling about a point of the view
    // (logical pixels).
    public double getPageScale() { return mNativePtr != 0 ? nativeGetPageScale(mNativePtr) : 1; }
    public double getMinimumPageScale() { return mNativePtr != 0 ? nativeGetMinimumPageScale(mNativePtr) : 1; }
    public void scalePage(double scale, int centerX, int centerY) {
        if (mNativePtr != 0)
            nativeScalePage(mNativePtr, scale, centerX, centerY);
    }

    // Starts a spare web process for a navigation the browser expects (Summit's engine; nothing with another).
    public void prewarmProcess() {
        if (mNativePtr != 0)
            nativePrewarmProcess(mNativePtr);
    }

    // Android's screen readers (summit#315): the page's accessibility tree as JSON, as air/OS's screen reader gets it
    // (WebPageAccessibilityHaiku.cpp), actions on its nodes, and what changed while a screen reader listens.
    public interface AccessibilityListener {
        // The tree asked for, or an empty string: none (no page yet), or accessibility was turned off.
        void onAccessibilityTree(@NonNull String json);
        // The node that took the focus (or 0), what the page's live regions say, the nodes that changed by
        // themselves ({"nodes": [...]}, or empty) and whether anything else changed (ask for the tree again).
        void onAccessibilityChanged(long focusedNode, @NonNull String announcement, boolean assertive,
                                    @NonNull String nodes, boolean treeChanged);
    }

    private volatile AccessibilityListener accessibilityListener = null;

    public void setAccessibilityListener(@Nullable AccessibilityListener listener) { accessibilityListener = listener; }

    // Asks for the tree (enabled false: no more of it, accessibility goes off in the page). False without an engine
    // that has it.
    public boolean requestAccessibilityTree(boolean enabled) {
        return mNativePtr != 0 && nativeRequestAccessibilityTree(mNativePtr, enabled);
    }

    public void performAccessibilityAction(long node, int action) {
        if (mNativePtr != 0)
            nativeAccessibilityAction(mNativePtr, node, action);
    }

    // The main frame's scroll offset in CSS pixels as the page scrolls (Summit's toolbars hide as the page scrolls
    // down, as Chrome's and Firefox's do).
    public interface ScrollListener {
        void onPageScroll(int x, int y);
    }

    private volatile ScrollListener scrollListener = null;

    // False without an engine that reports scrolling.
    public boolean setScrollListener(@Nullable ScrollListener listener) {
        scrollListener = listener;
        return mNativePtr != 0 && nativeSetScrollHandler(mNativePtr, listener != null);
    }

    // How much of the view's bottom the browser's toolbars cover, in logical pixels. False without an engine that has it.
    public boolean setObscuredBottom(float bottom) {
        return mNativePtr != 0 && nativeSetObscuredBottom(mNativePtr, bottom);
    }

    // The size of the uncovered part of the view while the toolbars are shown, in logical pixels.
    public void setSmallViewport(float width, float height) {
        if (mNativePtr != 0)
            nativeSetSmallViewport(mNativePtr, width, height);
    }

    @Keep
    private void onPageScroll(int x, int y) {
        ScrollListener currentListener = scrollListener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onPageScroll(x, y));
    }

    @Keep
    private void onAccessibilityTree(String json) {
        AccessibilityListener currentListener = accessibilityListener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onAccessibilityTree(json));
    }

    @Keep
    private void onAccessibilityChanged(long focusedNode, String announcement, boolean assertive, String nodes,
                                        boolean treeChanged) {
        AccessibilityListener currentListener = accessibilityListener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onAccessibilityChanged(focusedNode, announcement,
                                                                                    assertive, nodes, treeChanged));
    }

    public void setBackgroundColor(@ColorInt int color) {
        if (mNativePtr != 0) {
            Color rgba = Color.valueOf(color);
            nativeSetBackgroundColor(mNativePtr, rgba.red(), rgba.green(), rgba.blue(), rgba.alpha());
        }
    }

    // A maxWidth or maxHeight of 0 or less leaves that side unlimited. WebView checks the arguments.
    @UiThread
    public void captureSnapshot(int region, int maxWidth, int maxHeight, @NonNull SnapshotCallback callback) {
        if (mNativePtr == 0) {
            MainLooperDispatcher.postLater(() -> callback.onResult(null));
            return;
        }
        nativeCaptureSnapshot(mNativePtr, region, maxWidth, maxHeight, new SnapshotCallbackHolder(callback));
    }

    /** Summit: the page's document as the server sent it; null when there is none. */
    public void getSource(@NonNull EvalCallback callback) {
        if (mNativePtr != 0)
            nativeGetSource(mNativePtr, new EvalCallbackHolder(callback));
        else
            callback.onResult(null);
    }

    public void evaluateJavascript(@NonNull String script, @Nullable EvalCallback callback) {
        evaluateJavascriptInWorld(null, script, callback);
    }

    public void evaluateJavascriptInWorld(@Nullable String world, @NonNull String script, @Nullable EvalCallback callback) {
        if (mNativePtr == 0) {
            if (callback != null) {
                callback.onResult("null");
            }
            return;
        }
        nativeEvaluateJavascript(mNativePtr, script, world, callback != null ? new EvalCallbackHolder(callback) : null);
    }

    /** Summit: runs the body of an async function in a named world, and gives what it returns once that is there. */
    public void callAsyncJavascriptInWorld(@NonNull String world, @NonNull String body, @Nullable EvalCallback callback) {
        if (mNativePtr != 0)
            nativeCallAsyncJavascript(mNativePtr, body, world, callback != null ? new EvalCallbackHolder(callback) : null);
        else if (callback != null)
            callback.onResult("null");
    }

    /**
     * Shows a warning in the console of the page, as its developers see it in the Web Inspector. The script that logs
     * it runs in a world of its own, so the scripts of the page neither see it nor change what it does.
     */
    public void warnInConsole(@NonNull String message) {
        if (mNativePtr != 0)
            nativeEvaluateJavascript(mNativePtr, "console.warn(" + JSONObject.quote(message) + ")", CONSOLE_WORLD,
                                     null);
    }

    public void destroy() {
        // Nothing else would end the downloads that still wait for a destination. Those already started go on.
        for (WebKitDownload download : new ArrayList<>(undecidedDownloads))
            download.cancel();
        // Must run before nativeDestroy: the listener cleanup needs the live IM context.
        inputMethodContext.setListener(null);
        for (long requestPtr : new ArrayList<>(fileChoosers))
            fileChooserCancel(requestPtr);
        for (long requestPtr : new ArrayList<>(colorChoosers))
            colorChooserCancel(requestPtr);
        if (mNativePtr != 0) {
            nativeDestroy(mNativePtr);
            mNativePtr = 0;
        }
        inputMethodContext.invalidate();
        wpeView.invalidate();
    }

    @FunctionalInterface
    public interface SnapshotCallback {
        void onResult(@Nullable Bitmap bitmap);
    }

    public interface EvalCallback {
        void onResult(@Nullable String result);
    }

    public interface Listener {
        void onClose();
        void onPageStarted(@NonNull String url);
        void onPageFinished(@NonNull String url);
        void onURLChanged(@NonNull String uri);
        void onLoadProgress(double progress);
        void onTitleChanged(@NonNull String title);
        void onHistoryChanged(@NonNull String uri, boolean canGoBack, boolean canGoForward);
        void onReceivedHttpError(@NonNull String uri, @NonNull String method, @NonNull String mimeType, int statusCode,
                                 boolean isMainFrame);
        void onReceivedError(@NonNull String uri, @NonNull String method, int errorCode, @NonNull String description);
        /**
         * A script of the page opens a dialog, and waits until it is answered once with {@link #scriptDialogAnswer}.
         * If this throws, the dialog is cancelled unless it was answered.
         */
        void onScriptDialog(long dialogId, int type, @Nullable String url, @Nullable String message,
                            @NonNull String defaultText);
        void onWebProcessTerminated(int reason);

        /**
         * Asks for the view of a new window that the page opens, made with
         * {@link #WebKitWebView(WebKitWebView, WebKitSettings)} before this returns, or null to open none.
         */
        @Nullable
        WebKitWebView onCreateWindow(boolean isUserGesture);

        default boolean onRequestOffTheRecord(@NonNull String uri) { return false; }
        default boolean shouldCancelNavigation(@NonNull String uri, @NonNull String method, boolean mainFrame) {
            return mainFrame && shouldCancelMainFrameNavigation(uri, method);
        }
        default boolean shouldCancelMainFrameNavigation(@NonNull String uri, @NonNull String method) { return false; }

        /**
         * Summit (#912): the page is the answer to a sent form, and to show it the form is sent again. Return true to
         * keep the decision, for {@link WebKitWebView#answerFormResend} once; false sends the form.
         */
        default boolean onFormResend(@NonNull String uri, boolean mainFrame, long decision) { return false; }

        boolean shouldOverrideUrlLoading(@NonNull String uri, @NonNull String method, boolean isMainFrame,
                                         boolean hasGesture, boolean isRedirect, boolean isLinkClick);
        void onDownloadStarted(@NonNull WebKitDownload download);
        /** Whether a download that the app asked for may go on to the address its server sends it to. */
        default boolean onDownloadRedirect(@NonNull String requestedUri, @NonNull String uri) { return true; }

        /**
         * A file field of the page asks for files, on the main thread. Returns whether the request is taken, to be
         * answered later with {@link #fileChooserSelect} or {@link #fileChooserCancel}; one that is not is cancelled.
         */
        boolean onRunFileChooser(long requestPtr, @NonNull String[] mimeTypes, boolean selectMultiple);
        /**
         * A color field of the page asks for a color, on the main thread. Returns whether the request is taken, to be
         * ended later with {@link #colorChooserFinish} or {@link #colorChooserCancel}; one that is not is cancelled.
         */
        boolean onRunColorChooser(long requestPtr, @ColorInt int color, boolean supportsAlpha);
        /** The page ended a color chooser request that was taken, for example because the field went away. */
        void onColorChooserFinished(long requestPtr);

        // The scheme is the one of the address that is loaded, also when a proxy asks.
        void onHttpAuthRequest(long requestId, @NonNull String host, int port, @NonNull String scheme,
                               @NonNull String realm, boolean isProxy, boolean isRetry, boolean isBasic);
        void onHttpAuthRequestCancelled(long requestId);

        void onPlayingAudioChanged(boolean isPlayingAudio);

        /** The page started or stopped using devices: 1 the camera, 2 the microphone, 3 both. */
        void onCaptureChanged(int devices);

        /**
         * The web process of the page stopped answering in time, or answers again. WebKit makes it responsive again
         * after it reports the end of the process with {@link #onWebProcessTerminated}.
         */
        void onWebProcessResponsiveChanged(boolean isResponsive);

        /**
         * Answers a search with the number of matches in the page, 0 if none was found, or -1 if there are more than
         * the search could count, and the selected match's position among them from 0, or -1 if it is not known.
         * WebKit answers each search once, in the order they were asked for, also when the web process ends meanwhile.
         */
        void onFindResult(int matchCount, int matchIndex);
        /**
         * The page asks for permission to use {@code resources}, a set of {@code PERMISSION_*} flags, for the origin of
         * its main document. It waits until it is answered once with {@link #permissionRequestAnswer}.
         */
        void onPermissionRequest(long requestId, int resources, @NonNull String origin);
        /**
         * A request that was not answered ended with the document that asked, or with its web process, and was denied.
         * Answers to it do nothing.
         */
        void onPermissionRequestCancelled(long requestId);
        /**
         * The page asks what a request for {@code resource}, a {@code PERMISSION_*} flag, would get, on the main
         * thread. Returns whether the query is taken, to be answered later with {@link #permissionStateQueryAnswer};
         * WebKit answers one that is not.
         */
        boolean onQueryPermissionState(long queryId, int resource, @NonNull String origin);
        /**
         * The page shows a notification, for the origin of its main document, with its title and body cut to what
         * Android shows, and its tag, if it has one. The listener clicks it or closes it later with
         * {@link #notificationClick} and {@link #notificationClose}, on the main thread.
         */
        void onShowNotification(long notificationId, @NonNull String origin, @NonNull String title,
                                @NonNull String body, @Nullable String tag);
        /**
         * WebKit closed a notification that was shown and not closed with {@link #notificationClose}: the page closed
         * it, showed another one with its tag, or went away. This comes while WebKit runs, which the listener must not
         * reenter, for example by destroying the view.
         */
        void onNotificationClosed(long notificationId);
        /**
         * The icons of the page changed, as {@link #getPageIcon} gives them: a new page committed, with none of the
         * icons of the old one, or the page got the icons that WebKit keeps for its address or loaded its own.
         */
        void onPageIconsChanged();
        /**
         * The page's context menu, for what is under it (empty strings for what is not): a link and its text, an
         * image, a video or audio element, an editable field, a selection, and what {@link #contextCommand} can
         * do there (a bit for each). The page did not prevent it.
         */
        default void onContextMenu(@NonNull String linkUrl, @NonNull String linkText, @NonNull String imageUrl,
                                   @NonNull String mediaUrl, boolean editable, boolean selection, int commands) {}
    }

    private @Nullable Listener listener;

    public void setListener(@Nullable Listener listener) { this.listener = listener; }

    @Keep
    private void onClose() {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(currentListener::onClose);
    }

    @Keep
    private void onLoadStarted(String url) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onPageStarted(url));
    }

    @Keep
    private void onLoadFinished(String url) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onPageFinished(url));
    }

    @Keep
    private void onUriChanged(String uri) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onURLChanged(uri));
    }

    @Keep
    private void onEstimatedLoadProgress(double progress) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onLoadProgress(progress));
    }

    @Keep
    private void onTitleChanged(String title) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onTitleChanged(title));
    }

    @Keep
    private void onHistoryChanged(String uri, boolean canGoBack, boolean canGoForward) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onHistoryChanged(uri, canGoBack, canGoForward));
    }

    @Keep
    private void onReceivedHttpError(String uri, String method, String mimeType, int statusCode, boolean isMainFrame) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(
                () -> currentListener.onReceivedHttpError(uri, method, mimeType, statusCode, isMainFrame));
    }

    @Keep
    private void onLoadFailed(String uri, String method, int errorCode, String description) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onReceivedError(uri, method, errorCode, description));
    }

    @Keep
    private void onScriptDialog(long dialogId, int type, String url, String message, String defaultText) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onScriptDialog(dialogId, type, url, message, defaultText));
        else
            scriptDialogAnswer(dialogId, false, null);
    }

    @Keep
    private void onWebProcessTerminated(int reason) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onWebProcessTerminated(reason));
    }

    // WebKit needs the view of the new window before this returns, so the listener is called right away. Like every
    // signal of the view, this comes on the main thread, which runs WebKit's main loop.
    @Keep
    private long onCreateWindow(boolean isUserGesture) {
        Listener currentListener = listener;
        WebKitWebView newView = currentListener != null ? currentListener.onCreateWindow(isUserGesture) : null;
        return newView != null && newView.mNativePtr != 0 ? newView.getWebKitWebViewPtr() : 0;
    }

    @Keep
    private boolean shouldCancelNavigation(String uri, String method, boolean mainFrame) {
        Listener currentListener = listener;
        return currentListener != null && currentListener.shouldCancelNavigation(uri, method, mainFrame);
    }

    // Given right away, as above.
    @Keep
    private boolean onFormResend(String uri, boolean mainFrame, long decision) {
        Listener currentListener = listener;
        return currentListener != null && currentListener.onFormResend(uri, mainFrame, decision);
    }

    /** Sends the form that {@link Listener#onFormResend} kept, or not. */
    public void answerFormResend(long decision, boolean send) { nativeAnswerFormResend(mNativePtr, decision, send); }

    @Keep
    private boolean onRequestOffTheRecord(String uri) {
        Listener currentListener = listener;
        return currentListener != null && currentListener.onRequestOffTheRecord(uri);
    }

    // WebKit waits for the answer, so it is given right away, on the main thread, where WebKit runs.
    @Keep
    private boolean shouldOverrideUrlLoading(String uri, String method, boolean isMainFrame, boolean hasGesture,
                                             boolean isRedirect, boolean isLinkClick) {
        Listener currentListener = listener;
        return currentListener != null &&
            currentListener.shouldOverrideUrlLoading(uri, method, isMainFrame, hasGesture, isRedirect, isLinkClick);
    }

    // The download waits until the listener sets its destination or cancels it, maybe later, or until the view is
    // destroyed.
    @Keep
    private void onDownloadStarted(long downloadPtr, String uri, String suggestedFilename, String mimeType,
                                   long contentLength, boolean hasGesture, @Nullable String requestedUri) {
        WebKitDownload download =
            new WebKitDownload(downloadPtr, uri, suggestedFilename, mimeType, contentLength, hasGesture, requestedUri);
        Listener currentListener = listener;
        if (currentListener == null) {
            download.cancel();
            return;
        }
        undecidedDownloads.add(download);
        download.setDecidedCallback(() -> undecidedDownloads.remove(download));
        MainLooperDispatcher.post(() -> currentListener.onDownloadStarted(download));
    }

    @Keep
    private boolean onDownloadRedirect(String requestedUri, String uri) {
        Listener currentListener = listener;
        return currentListener == null || currentListener.onDownloadRedirect(requestedUri, uri);
    }

    // A download that the app asked for (downloadUri) failed before its response. The listener is told of it as of one
    // that already failed, which it reports once it is started. It is told later, also of an address that downloadUri
    // refused, as of any download, so that the app can first note what it asked for.
    @Keep
    private void onDownloadFailedBeforeResponse(String uri, int errorCode, String description) {
        Listener currentListener = listener;
        if (currentListener == null)
            return;
        WebKitDownload download = WebKitDownload.failedBeforeResponse(uri, errorCode, description);
        MainLooperDispatcher.postLater(() -> currentListener.onDownloadStarted(download));
    }

    /**
     * Answers a script dialog reported via {@link Listener#onScriptDialog}: {@code confirm} for a confirmation, and
     * {@code text} for a prompt, null when it is cancelled. Only the first answer counts, and none counts once the view
     * is destroyed, which cancels the dialogs that are left.
     */
    public void scriptDialogAnswer(long dialogId, boolean confirm, @Nullable String text) {
        if (mNativePtr != 0)
            nativeScriptDialogAnswer(mNativePtr, dialogId, confirm, text);
    }

    @Nullable
    public String translationOrigin(@NonNull String directory, @NonNull String modelHashes) {
        return mNativePtr == 0 ? null : nativeTranslationOrigin(mNativePtr, directory, modelHashes);
    }

    /** Answers a message of a world script ({@link #addWorldScript}): null fails the page's promise. Any thread. */
    public interface ScriptMessageReply {
        void reply(@Nullable String value);
    }

    /** Hears the messages of a world script's handler, on the main thread, and answers each once. */
    public interface ScriptMessageHandler {
        void onScriptMessage(@NonNull String body, @NonNull ScriptMessageReply reply);
    }

    private final HashMap<String, ScriptMessageHandler> scriptMessageHandlers = new HashMap<>();

    /** {@link #addWorldScript(String, String, String, ScriptMessageHandler, boolean, boolean)} in the main frame only. */
    public boolean addWorldScript(@NonNull String world, @NonNull String name, @NonNull String script,
                                  @NonNull ScriptMessageHandler handler) {
        return addWorldScript(world, name, script, handler, false, false);
    }

    /**
     * Runs {@code script} at the end of the loading of every page of this view, or when its document starts
     * ({@code atStart}), in the main frame, or every frame when {@code allFrames}, in the world {@code world}, which the page's own scripts cannot reach. There
     * {@code window.webkit.messageHandlers[name].postMessage(body)} returns a promise of the string {@code handler}
     * answers with. False if the view's pages do not use its own content manager (a window another page opened, whose
     * frames run the scripts of its opener's, and whose messages come to the opener's handlers) or the name is taken.
     */
    public boolean addWorldScript(@NonNull String world, @NonNull String name, @NonNull String script,
                                  @NonNull ScriptMessageHandler handler, boolean allFrames, boolean atStart) {
        if (mNativePtr == 0 || scriptMessageHandlers.containsKey(name) ||
            !nativeAddWorldScript(mNativePtr, world, name, script, allFrames, atStart))
            return false;
        scriptMessageHandlers.put(name, handler);
        return true;
    }

    /** The next pages do without the script of this handler, which keeps hearing the pages that are open. */
    public void removeWorldScript(@NonNull String name) {
        if (mNativePtr != 0)
            nativeRemoveWorldScript(mNativePtr, name);
    }

    /** The app's style sheet {@code name}, for pages of these URL patterns, in the page shown too. None: taken away. */
    public boolean setUserStyle(@NonNull String name, @NonNull String css, @NonNull List<String> patterns) {
        return mNativePtr != 0 && nativeSetUserStyle(mNativePtr, name, css, String.join("\n", patterns));
    }

    /** A video of the page in the app's own window: each picture, or null when it ended. On the main thread. */
    public interface PictureInPictureListener {
        void onFrame(@Nullable Bitmap picture, boolean paused, double time, double duration, boolean muted);
    }

    private PictureInPictureListener pictureInPictureListener = null;
    // One is shown while the other is filled.
    private final Bitmap[] pictureInPictureBitmaps = new Bitmap[3];
    private int pictureInPictureBitmapIndex = 0;

    /** False without an engine that has it. The video is the one marked {@code data-summit-pip=token}. */
    public boolean enterPictureInPicture(@NonNull String token, int width, int height,
                                         @NonNull PictureInPictureListener listener) {
        pictureInPictureListener = listener;
        return mNativePtr != 0 && nativeEnterPictureInPicture(mNativePtr, token, width, height);
    }

    /** "toggle", "play", "pause", "seek:" and "skip:" with seconds: as the person's own action. */
    public void pictureInPictureCommand(@NonNull String command) {
        if (mNativePtr != 0)
            nativePictureInPictureCommand(mNativePtr, command);
    }

    /** The video goes on in the page. The listener is not called again. */
    public void exitPictureInPicture() {
        pictureInPictureListener = null;
        java.util.Arrays.fill(pictureInPictureBitmaps, null);
        if (mNativePtr != 0)
            nativeExitPictureInPicture(mNativePtr);
    }

    @Keep
    private Bitmap pictureInPictureBitmap(int width, int height) {
        pictureInPictureBitmapIndex = (pictureInPictureBitmapIndex + 1) % pictureInPictureBitmaps.length;
        Bitmap bitmap = pictureInPictureBitmaps[pictureInPictureBitmapIndex];
        if (bitmap == null || bitmap.getWidth() != width || bitmap.getHeight() != height) {
            bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            pictureInPictureBitmaps[pictureInPictureBitmapIndex] = bitmap;
        }
        return bitmap;
    }

    @Keep
    private void onPictureInPictureFrame(Bitmap picture, boolean paused, double time, double duration, boolean muted) {
        PictureInPictureListener current = pictureInPictureListener;
        if (current != null)
            current.onFrame(picture, paused, time, duration, muted);
    }

    @Keep
    private void onScriptMessage(long replyId, String name, String body) {
        ScriptMessageHandler handler = scriptMessageHandlers.get(name);
        if (handler == null) {
            scriptMessageReply(replyId, null);
            return;
        }
        ScriptMessageReply reply = value -> MainLooperDispatcher.post(() -> scriptMessageReply(replyId, value));
        MainLooperDispatcher.post(() -> handler.onScriptMessage(body != null ? body : "", reply));
    }

    private void scriptMessageReply(long replyId, @Nullable String value) {
        if (mNativePtr != 0)
            nativeScriptMessageReply(mNativePtr, replyId, value);
    }

    // Called by WebKit on the main thread, where its main loop runs. The request is taken first, so that it is
    // cancelled if anything fails.
    @Keep
    private void onRunFileChooser(long requestPtr, String[] mimeTypes, boolean selectMultiple) {
        fileChoosers.add(requestPtr);
        boolean taken = false;
        try {
            Listener currentListener = listener;
            taken = currentListener != null && currentListener.onRunFileChooser(requestPtr, mimeTypes, selectMultiple);
        } finally {
            if (!taken)
                fileChooserCancel(requestPtr);
        }
    }

    /**
     * Answers a file chooser request reported via {@link Listener#onRunFileChooser} with the paths of local files. A
     * request that was already answered, or cancelled when the view was destroyed, is left alone.
     */
    public void fileChooserSelect(long requestPtr, @NonNull String[] paths) {
        if (fileChoosers.remove(requestPtr))
            nativeFileChooserSelect(requestPtr, paths);
    }

    /** The host of the frame asking for a folder, empty if unknown, null for a regular file request. */
    public @Nullable String folderRequest(long requestPtr) {
        return fileChoosers.contains(requestPtr) ? nativeFolderRequest(requestPtr) : null;
    }

    /** The capture attribute of a field that asks: 0 without it, 1 for user, 2 for environment. */
    public int fileChooserCapture(long requestPtr) {
        return fileChoosers.contains(requestPtr) ? nativeFileChooserCapture(requestPtr) : 0;
    }

    /** Cancels a file chooser request reported via {@link Listener#onRunFileChooser}, if it is not answered yet. */
    public void fileChooserCancel(long requestPtr) {
        if (fileChoosers.remove(requestPtr))
            nativeFileChooserCancel(requestPtr);
    }

    // Called by WebKit on the main thread, where its main loop runs. The request is taken first, so that it is
    // cancelled if anything fails.
    @Keep
    private void onRunColorChooser(long requestPtr, int color, boolean supportsAlpha) {
        colorChoosers.add(requestPtr);
        boolean taken = false;
        try {
            Listener currentListener = listener;
            taken = currentListener != null && currentListener.onRunColorChooser(requestPtr, color, supportsAlpha);
        } finally {
            if (!taken)
                colorChooserCancel(requestPtr);
        }
    }

    // WebKit tells the end of every request, also of the ones ended here, which are not reported again.
    @Keep
    private void onColorChooserFinished(long requestPtr) {
        if (!colorChoosers.remove(requestPtr))
            return;
        Listener currentListener = listener;
        if (currentListener != null)
            currentListener.onColorChooserFinished(requestPtr);
    }

    /** Gives the field of a color chooser request that is not ended a color, which the page gets at once. */
    public void colorChooserSetColor(long requestPtr, @ColorInt int color) {
        if (colorChoosers.contains(requestPtr)) {
            Color rgba = Color.valueOf(color);
            nativeColorChooserSetColor(requestPtr, rgba.red(), rgba.green(), rgba.blue(), rgba.alpha());
        }
    }

    /** Ends a color chooser request with the color set last, if it is not ended yet. */
    public void colorChooserFinish(long requestPtr) {
        if (colorChoosers.remove(requestPtr))
            nativeColorChooserFinish(requestPtr);
    }

    /** Ends a color chooser request with the color its field had, if it is not ended yet. */
    public void colorChooserCancel(long requestPtr) {
        if (colorChoosers.remove(requestPtr))
            nativeColorChooserCancel(requestPtr);
    }

    @Keep
    private void onAuthenticate(long requestId, String host, int port, String scheme, String realm, boolean isProxy,
                                boolean isRetry, boolean isBasic) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(
                ()
                    -> currentListener.onHttpAuthRequest(
                        requestId, host, port, scheme, realm, isProxy, isRetry, isBasic));
        else
            nativeAuthenticationCancel(mNativePtr, requestId);
    }

    @Keep
    private void onAuthenticationCancelled(long requestId) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onHttpAuthRequestCancelled(requestId));
    }

    @Keep
    private void onFindResult(int matchCount, int matchIndex) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onFindResult(matchCount, matchIndex));
    }

    @Keep
    private void onIsPlayingAudioChanged(boolean isPlayingAudio) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onPlayingAudioChanged(isPlayingAudio));
    }

    @Keep
    private void onCaptureChanged(int devices) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onCaptureChanged(devices));
    }

    @Keep
    private void onIsWebProcessResponsiveChanged(boolean isResponsive) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onWebProcessResponsiveChanged(isResponsive));
    }

    @Keep
    private void onPermissionRequest(long requestId, int resources, String origin) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onPermissionRequest(requestId, resources, origin));
        else
            permissionRequestAnswer(requestId, false);
    }

    @Keep
    private void onPermissionRequestCancelled(long requestId) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onPermissionRequestCancelled(requestId));
    }

    // WebKit answers a query that is not taken when this returns, so the listener is called right away, on the main
    // thread, where WebKit runs.
    @Keep
    private boolean onQueryPermissionState(long queryId, int resource, String origin) {
        Listener currentListener = listener;
        return currentListener != null && currentListener.onQueryPermissionState(queryId, resource, origin);
    }

    @Keep
    private void onContextMenu(String linkUrl, String linkText, String imageUrl, String mediaUrl, boolean editable,
                               boolean selection, int commands) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onContextMenu(linkUrl, linkText, imageUrl, mediaUrl, editable,
                                                                          selection, commands));
    }

    @Keep
    private void onShowNotification(long notificationId, String origin, String title, String body,
                                    @Nullable String tag) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(
                () -> currentListener.onShowNotification(notificationId, origin, title, body, tag));
        else
            notificationClose(notificationId);
    }

    @Keep
    private void onNotificationClosed(long notificationId) {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(() -> currentListener.onNotificationClosed(notificationId));
    }

    @Keep
    private void onPageIconsChanged() {
        Listener currentListener = listener;
        if (currentListener != null)
            MainLooperDispatcher.post(currentListener::onPageIconsChanged);
    }

    /**
     * The icon of the page that best fits a square of size by size pixels: of the images it has, the smallest whose
     * longer side is at least size, scaled down to fit, or else the biggest, as it is. Null while the page has none.
     */
    public @Nullable Bitmap getPageIcon(int size) {
        return mNativePtr != 0 ? nativeGetPageIcon(mNativePtr, size) : null;
    }

    /** Tells the page that the user tapped a notification, unless it is closed. */
    public void notificationClick(long notificationId) {
        if (mNativePtr != 0)
            nativeNotificationClick(mNativePtr, notificationId);
    }

    /** Closes a notification that is not closed yet, which the listener then does not hear of. */
    public void notificationClose(long notificationId) {
        if (mNativePtr != 0)
            nativeNotificationClose(mNativePtr, notificationId);
    }

    /**
     * Answers a request reported via {@link Listener#onPermissionRequest}. Only the first answer counts, and none
     * counts once the request ended, or the view is destroyed, which denies the requests that are left.
     */
    public void permissionRequestAnswer(long requestId, boolean allow) {
        if (mNativePtr != 0)
            nativePermissionRequestAnswer(mNativePtr, requestId, allow);
    }

    /**
     * Answers a query taken in {@link Listener#onQueryPermissionState} with a {@code PERMISSION_STATE_*} value. Only
     * the first answer counts, and none counts once the page loaded another document.
     */
    public void permissionStateQueryAnswer(long queryId, int state) {
        if (mNativePtr != 0)
            nativePermissionStateQueryAnswer(mNativePtr, queryId, state);
    }

    /**
     * Answers a request reported via {@link Listener#onHttpAuthRequest} with these credentials. Only the first answer
     * counts, and none counts once WebKit cancelled the request, because its load ended or another one started.
     */
    public void authenticate(long requestId, @NonNull String username, @NonNull String password) {
        if (mNativePtr != 0)
            nativeAuthenticate(mNativePtr, requestId, username, password);
    }

    /**
     * Answers a request reported via {@link Listener#onHttpAuthRequest} without credentials, so that the load goes on
     * and shows what the server sent with its request for them, such as its 401 page.
     */
    public void cancelAuthentication(long requestId) {
        if (mNativePtr != 0)
            nativeAuthenticationCancel(mNativePtr, requestId);
    }

    private static class SnapshotCallbackHolder {
        private final SnapshotCallback callback;

        SnapshotCallbackHolder(@NonNull SnapshotCallback callback) { this.callback = callback; }

        // Called from the native snapshot thread, or from the main thread if that thread could not be started, which
        // fills the returned bitmap's pixels in place. commitResult can be called from any thread: it posts the
        // callback to the main thread.
        @Keep
        public @Nullable Bitmap createBitmap(int width, int height) {
            try {
                return Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            } catch (OutOfMemoryError | RuntimeException error) {
                Log.e("WPEAndroid", "Cannot create snapshot bitmap", error);
                return null;
            }
        }

        @Keep
        public void commitResult(@Nullable Bitmap bitmap) {
            MainLooperDispatcher.postLater(() -> callback.onResult(bitmap));
        }
    }

    private static class EvalCallbackHolder {
        private final EvalCallback callback;

        EvalCallbackHolder(EvalCallback callback) { this.callback = callback; }

        @Keep
        public void commitResult(String result) {
            MainLooperDispatcher.post(() -> callback.onResult(result));
        }
    }

    private native long nativeInit(long displayPtr, long contextPtr, long toplevelPtr, long networkSessionPtr,
                                   long settingsPtr);
    private native long nativeInitRelated(long relatedPtr, long settingsPtr);
    private native void nativeDestroy(long nativePtr);
    private native void nativeLoadUrl(long nativePtr, String url);
    private native void nativeDownloadUri(long nativePtr, String uri);
    private native void nativeCancelDownloadUri(long nativePtr, String uri);
    private native void nativeLoadHtml(long nativePtr, String content, String baseUri);
    private native void nativeLoadAlternateHtml(long nativePtr, String content, String contentUri,
                                                @Nullable String baseUri);
    private native void nativeStopLoading(long nativePtr);
    private native void nativeReload(long nativePtr);
    private native void nativeReloadBypassCache(long nativePtr);
    private native void nativeGoBack(long nativePtr);
    private native void nativeGoForward(long nativePtr);
    private native long nativeGetWPEView(long nativePtr);
    private native long nativeGetWebKitWebViewPtr(long nativePtr);
    private native void nativeSetZoomLevel(long nativePtr, double zoomLevel);
    private native void nativeSetAutoplayPolicy(long nativePtr, int policy);
    private native void nativeSetGlobalPrivacyControl(long nativePtr, int policy);
    private native void nativeSetNavigationUserAgent(long nativePtr, @Nullable String agent);
    private native double nativeGetPageScale(long nativePtr);
    private native double nativeGetMinimumPageScale(long nativePtr);
    private native void nativeScalePage(long nativePtr, double scale, int centerX, int centerY);
    private native void nativePrewarmProcess(long nativePtr);
    private native boolean nativeRequestAccessibilityTree(long nativePtr, boolean enabled);
    private native boolean nativeSetScrollHandler(long nativePtr, boolean enabled);
    private native boolean nativeSetObscuredBottom(long nativePtr, float bottom);
    private native void nativeSetSmallViewport(long nativePtr, float width, float height);
    private native void nativeAccessibilityAction(long nativePtr, long node, int action);
    private native void nativeSetBackgroundColor(long nativePtr, float red, float green, float blue, float alpha);
    private native void nativeCaptureSnapshot(long nativePtr, int region, int maxWidth, int maxHeight,
                                              @NonNull SnapshotCallbackHolder callbackHolder);
    private native void nativeGetSource(long nativePtr, EvalCallbackHolder callback);
    private native void nativeEvaluateJavascript(long nativePtr, String script, @Nullable String worldName,
                                                 @Nullable EvalCallbackHolder callbackHolder);
    private native void nativeCallAsyncJavascript(long nativePtr, String body, @Nullable String worldName,
                                                 @Nullable EvalCallbackHolder callbackHolder);
    private native void nativeScriptDialogAnswer(long nativePtr, long dialogId, boolean confirm, @Nullable String text);
    private native String nativeTranslationOrigin(long nativePtr, String directory, String modelHashes);
    private native boolean nativeAddWorldScript(long nativePtr, String world, String name, String script,
                                                boolean allFrames, boolean atStart);
    private native void nativeRemoveWorldScript(long nativePtr, String name);
    private native boolean nativeSetUserStyle(long nativePtr, String name, String css, String patterns);
    private native boolean nativeEnterPictureInPicture(long nativePtr, String token, int width, int height);
    private native void nativePictureInPictureCommand(long nativePtr, String command);
    private native void nativeExitPictureInPicture(long nativePtr);
    private native void nativeScriptMessageReply(long nativePtr, long replyId, @Nullable String value);
    private native void nativeTerminateWebProcess(long nativePtr);
    private native boolean nativeClearBackForwardList(long nativePtr);
    private native boolean nativeContextCommand(long nativePtr, int command);
    private native byte[] nativeSaveState(long nativePtr);
    private native boolean nativeRestoreState(long nativePtr, @NonNull byte[] state);
    private native void nativeAnswerFormResend(long nativePtr, long decision, boolean send);
    private native boolean nativeCanGoBack(long nativePtr);
    private native String nativeGetMainResourceHeader(long nativePtr, String name);
    private native String nativeGetTLSInfo(long nativePtr);
    private native String nativeGetTLSFailure(long nativePtr, String uri);

    /** Summit (#938): as getTLSInfo, for the last main frame load that a certificate stopped, if it was for uri; else null. */
    public @Nullable String getTLSFailure(@NonNull String uri) {
        return mNativePtr != 0 ? nativeGetTLSFailure(mNativePtr, uri) : null;
    }
    private native boolean nativeCanGoForward(long nativePtr);
    private native void nativeFileChooserSelect(long requestPtr, @NonNull String[] paths);
    private native void nativeFileChooserCancel(long requestPtr);
    private native int nativeFileChooserCapture(long requestPtr);
    private native @Nullable String nativeFolderRequest(long requestPtr);
    private native void nativeColorChooserSetColor(long requestPtr, float red, float green, float blue, float alpha);
    private native void nativeColorChooserFinish(long requestPtr);
    private native void nativeColorChooserCancel(long requestPtr);
    private native void nativeAuthenticate(long nativePtr, long requestId, String username, String password);
    private native void nativeAuthenticationCancel(long nativePtr, long requestId);
    private native void nativeSetIsMuted(long nativePtr, boolean muted);
    private native boolean nativeIsMuted(long nativePtr);
    private native void nativeStopCapture(long nativePtr, int devices);
    private native int nativeGetWebProcessId(long nativePtr);
    private native void nativeFindSearch(long nativePtr, @NonNull String text, int options, int maxMatchCount);
    private native void nativeFindFinish(long nativePtr);
    private native void nativePermissionRequestAnswer(long nativePtr, long requestId, boolean allow);
    private native void nativePermissionStateQueryAnswer(long nativePtr, long queryId, int state);
    private native void nativeNotificationClick(long nativePtr, long notificationId);
    private native void nativeNotificationClose(long nativePtr, long notificationId);
    private native @Nullable Bitmap nativeGetPageIcon(long nativePtr, int size);
}
