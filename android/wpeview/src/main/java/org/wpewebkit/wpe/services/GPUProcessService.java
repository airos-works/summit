package org.wpewebkit.wpe.services;

import android.os.ParcelFileDescriptor;

import androidx.annotation.NonNull;

import org.wpewebkit.wpe.WPEProcessType;

/** Hosts WebKit's shared GPU process, with no web content or media plugins. */
public abstract class GPUProcessService extends WPEService {
    // A replacement can start while Android is still disposing its predecessor.
    // Allow both restarts in WebKit's crash window without reusing a live service.
    public static final class Slot0 extends GPUProcessService {}
    public static final class Slot1 extends GPUProcessService {}
    public static final class Slot2 extends GPUProcessService {}

    public static @NonNull Class<? extends GPUProcessService> forSlot(int slot) {
        switch (slot) {
        case 0: return Slot0.class;
        case 1: return Slot1.class;
        case 2: return Slot2.class;
        default: throw new IllegalStateException("No available GPU process slot");
        }
    }

    @Override
    protected void setupServiceEnvironment() {
        String cache = getCacheDir().getAbsolutePath();
        setupNativeEnvironment(new String[] {"XDG_RUNTIME_DIR", cache, "XDG_CACHE_HOME", cache, "TMPDIR", cache});
    }

    @Override
    protected void initializeServiceMain(long pid, @NonNull ParcelFileDescriptor parcelFd) {
        initializeNativeMain(pid, WPEProcessType.GPUProcess.getValue(), parcelFd.detachFd());
    }
}
