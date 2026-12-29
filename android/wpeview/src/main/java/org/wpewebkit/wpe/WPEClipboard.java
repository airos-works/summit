package org.wpewebkit.wpe;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.ContentResolver;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.PersistableBundle;
import android.text.Html;
import android.util.Log;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.UiThread;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.LinkedHashSet;
import java.util.Set;

/**
 * Android's clipboard, for the pages: what a page copies goes to the other apps, and what they copied to a page that
 * is given it. WPEClipboardAndroid.cpp is its native side. WebKit asks the person before a page may read, except when
 * the person pastes.
 * <p>Android tells the person about the first reading of what another app copied. So the content is read when WebKit
 * wants it and not before: that something else was copied, and of which kinds it is, Android tells without that.</p>
 */
@UiThread
public final class WPEClipboard {
    private static final String LOGTAG = "WPEClipboard";
    // In the description of what was copied here: its number.
    private static final String EXTRA_NUMBER = "org.wpewebkit.wpe.clip";
    // A clip goes to Android in one transaction, which holds a megabyte, two bytes for each character.
    private static final int MAX_CHARACTERS = 400_000;
    private static final int MAX_PICTURE_BYTES = 64 * 1024 * 1024;

    /** What the app adds. */
    public interface Host {
        /** An address where the app that pastes finds this content, or null. */
        @Nullable
        Uri offer(@NonNull String type, @NonNull byte[] content);

        /** Whether what the page in front copies is private, so that Android does not show it as it is copied. */
        boolean isPrivate();
    }

    private static @Nullable Host host;
    private static @Nullable ClipboardManager manager;
    private static final Handler again = new Handler(Looper.getMainLooper());
    private static long number = System.currentTimeMillis();
    // What the native side knows to be on the clipboard.
    private static String current = "";

    private WPEClipboard() {}

    public static void setHost(@Nullable Host newHost) { host = newHost; }

    /** The window has the focus: only then Android tells an app what is on the clipboard. */
    public static void refresh() {
        if (manager == null)
            return;
        ClipDescription description = manager.getPrimaryClipDescription();
        again.removeCallbacksAndMessages(null);
        // The clipboard may hear of the focus a little later than the window.
        if (description == null && !current.isEmpty())
            again.postDelayed(() -> look(manager.getPrimaryClipDescription()), 500);
        else
            look(description);
    }

    private static void look(@Nullable ClipDescription description) {
        String now = nameOf(description);
        if (now.equals(current))
            return;
        current = now;
        nativeChanged(formatsOf(description));
    }

    private static @NonNull String nameOf(@Nullable ClipDescription description) {
        if (description == null)
            return "";
        PersistableBundle extras = description.getExtras();
        long own = extras != null ? extras.getLong(EXTRA_NUMBER) : 0;
        return own != 0 ? "own " + own : "other " + description.getTimestamp();
    }

    /** As WebKit names them, one per line. */
    private static @NonNull String formatsOf(@Nullable ClipDescription description) {
        Set<String> formats = new LinkedHashSet<>();
        boolean picture = false;
        for (int i = 0; description != null && i < description.getMimeTypeCount(); i++) {
            String type = description.getMimeType(i);
            if (type.equals(ClipDescription.MIMETYPE_TEXT_HTML))
                formats.add(type);
            if (type.startsWith("image/")) {
                picture = true;
                formats.add(isRead(type) ? type : "image/png");
            }
        }
        // Only the content tells whether there is text too.
        if (description != null && (!picture || description.hasMimeType("text/plain"))) {
            formats.add("text/plain");
            formats.add("text/plain;charset=utf-8");
        }
        return String.join("\n", formats);
    }

    /** The kinds of pictures that WebKit takes; others are given to it as PNG. */
    private static boolean isRead(@Nullable String type) {
        return "image/png".equals(type) || "image/jpeg".equals(type) || "image/gif".equals(type);
    }

    /** WebKit uses the clipboard for the first time. Returns its formats. */
    @Keep
    private static @NonNull String attach() {
        Context context = WPERuntime.getInstance().getApplicationContext();
        manager = context != null ? context.getSystemService(ClipboardManager.class) : null;
        if (manager == null)
            return "";
        // Android calls this only while the app has the focus.
        manager.addPrimaryClipChangedListener(WPEClipboard::refresh);
        ClipDescription description = manager.getPrimaryClipDescription();
        current = nameOf(description);
        return formatsOf(description);
    }

    /** A page copied this, or cleared the clipboard. */
    @Keep
    private static void write(@Nullable String text, @Nullable String html, @Nullable byte[] png) {
        if (manager == null)
            return;
        ClipData clip = null;
        if (text != null || html != null || png != null) {
            String plain = text != null ? text : html != null ? Html.fromHtml(html, 0).toString() : "";
            if (html != null && plain.length() + html.length() > MAX_CHARACTERS)
                html = null;
            Uri address = null;
            String type = "image/png";
            if (png != null) {
                address = host != null ? host.offer(type, png) : null;
            } else if (plain.length() > MAX_CHARACTERS) {
                type = ClipDescription.MIMETYPE_TEXT_PLAIN;
                address = host != null ? host.offer(type, plain.getBytes(StandardCharsets.UTF_8)) : null;
                if (address == null) {
                    Log.w(LOGTAG, "Too much text for the clipboard");
                    return;
                }
            }
            if (address != null)
                clip = new ClipData("", new String[] {type}, new ClipData.Item(address));
            else
                clip = html != null ? ClipData.newHtmlText("", plain, html) : ClipData.newPlainText("", plain);
            PersistableBundle extras = new PersistableBundle();
            extras.putLong(EXTRA_NUMBER, ++number);
            if (host != null && host.isPrivate())
                extras.putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true);
            clip.getDescription().setExtras(extras);
        }
        String before = current;
        // Before Android tells of it.
        current = clip != null ? "own " + number : "";
        try {
            if (clip != null)
                manager.setPrimaryClip(clip);
            else
                manager.clearPrimaryClip();
        } catch (RuntimeException e) {
            current = before;
            Log.w(LOGTAG, "Cannot copy to the clipboard: " + e.getClass().getSimpleName());
        }
    }

    /** What is on the clipboard, in one of its formats. Empty: it cannot be read. */
    @Keep
    private static @NonNull byte[] read(@NonNull String format) {
        try {
            ClipData clip = manager != null ? manager.getPrimaryClip() : null;
            for (int i = 0; clip != null && i < clip.getItemCount(); i++) {
                byte[] content = read(clip.getItemAt(i), format);
                if (content != null)
                    return content;
            }
        } catch (Exception e) {
            // The other app may be gone, or not let this one read.
            Log.w(LOGTAG, "Cannot read the clipboard: " + e.getClass().getSimpleName());
        }
        return new byte[0];
    }

    private static @Nullable byte[] read(@NonNull ClipData.Item item, @NonNull String format) throws Exception {
        if (format.startsWith("image/"))
            return item.getUri() != null ? readPicture(item.getUri(), format) : null;
        CharSequence text = item.getText();
        if (format.equals(ClipDescription.MIMETYPE_TEXT_HTML)) {
            text = item.getHtmlText();
        } else if (text == null && item.getHtmlText() != null) {
            text = Html.fromHtml(item.getHtmlText(), 0);
        } else if (text == null && item.getUri() != null) {
            // The address of a file on the device is not for a page.
            Uri address = item.getUri();
            String type = resolver().getType(address);
            if ("http".equals(address.getScheme()) || "https".equals(address.getScheme()))
                text = address.toString();
            else if (type != null && type.startsWith("text/"))
                text = item.coerceToText(WPERuntime.getInstance().getApplicationContext());
        }
        return text != null ? text.toString().getBytes(StandardCharsets.UTF_8) : null;
    }

    private static @NonNull ContentResolver resolver() {
        return WPERuntime.getInstance().getApplicationContext().getContentResolver();
    }

    private static @Nullable byte[] readPicture(@NonNull Uri address, @NonNull String format) throws Exception {
        String type = resolver().getType(address);
        if (!ContentResolver.SCHEME_CONTENT.equals(address.getScheme()) || type == null || !type.startsWith("image/"))
            return null;
        ByteArrayOutputStream content = new ByteArrayOutputStream();
        try (InputStream input = resolver().openInputStream(address)) {
            byte[] part = new byte[65536];
            for (int size; input != null && (size = input.read(part)) > 0;) {
                content.write(part, 0, size);
                if (content.size() > MAX_PICTURE_BYTES)
                    return null;
            }
        }
        if (type.equals(format))
            return content.toByteArray();
        if (!format.equals("image/png") || isRead(type))
            return null;
        Bitmap bitmap = ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(content.toByteArray())),
                                                  (decoder, info, source) -> decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE));
        ByteArrayOutputStream png = new ByteArrayOutputStream();
        bitmap.compress(Bitmap.CompressFormat.PNG, 100, png);
        return png.toByteArray();
    }

    private static native void nativeChanged(@NonNull String formats);
}
