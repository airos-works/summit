package org.wpewebkit.wpe.services;

import android.content.ContextWrapper;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import org.freedesktop.gstreamer.GStreamer;

import java.io.File;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

/** One private Android UID for each web process. */
public final class IsolatedWebProcessService extends WebProcessService {
    // Fontconfig opens its file by name, including on worker threads.
    private ParcelFileDescriptor fontConfig;

    private ParcelFileDescriptor openFontConfig() throws ErrnoException, IOException {
        FileDescriptor fd = Os.memfd_create("fonts.conf", OsConstants.MFD_CLOEXEC);
        try (InputStream data = getAssets().open("fontconfig/fonts.conf");
             FileOutputStream stream = new FileOutputStream(fd)) {
            data.transferTo(stream);
            stream.flush();
            Os.lseek(fd, 0, OsConstants.SEEK_SET);
            return ParcelFileDescriptor.dup(fd);
        } finally {
            Os.close(fd);
        }
    }

    @Override
    protected void setupServiceEnvironment() {
        if (!Process.isIsolated())
            throw new IllegalStateException("Expected an isolated web service");
        try {
            fontConfig = openFontConfig();
        } catch (ErrnoException | IOException e) {
            throw new IllegalStateException("Cannot open the packaged font configuration", e);
        }
        String unused = "/dev/null";
        setupNativeEnvironment(new String[] {
            "HOME", unused, "TMP", unused, "TEMP", unused, "TMPDIR", unused,
            "XDG_DATA_DIRS", unused, "XDG_DATA_HOME", unused, "XDG_CONFIG_HOME", unused,
            "XDG_RUNTIME_DIR", unused, "XDG_CACHE_HOME", unused, "XDG_CONFIG_DIRS", unused,
            "SUMMIT_ISOLATED_RENDERER", "1", "WEBKIT_SKIA_ENABLE_CPU_RENDERING", "1",
            "FONTCONFIG_FILE", "/proc/self/fd/" + fontConfig.getFd()
        });
        try {
            GStreamer.init(new ContextWrapper(this) {
                @Override public File getFilesDir() { return null; }
                @Override public File getCacheDir() { return null; }
            });
        } catch (Exception e) {
            throw new IllegalStateException("Cannot load media libraries", e);
        }
    }
}
