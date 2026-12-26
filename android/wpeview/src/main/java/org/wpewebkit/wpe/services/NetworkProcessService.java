/**
 * Copyright (C) 2022 Igalia S.L. <info@igalia.com>
 *   Author: Fernando Jimenez Moreno <fjimenez@igalia.com>
 *   Author: Loïc Le Page <llepage@igalia.com>
 *   Author: Jani Hautakangas <jani@igalia.com>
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

package org.wpewebkit.wpe.services;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.wifi.WifiManager;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.util.Log;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.wpewebkit.wpe.WPEProcessType;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

public class NetworkProcessService extends WPEService {
    private static final String LOGTAG = "WPENetworkProcess";

    // Held while the engine's mDNS responder runs (WebRTC host candidates): Wi-Fi drops multicast packets for apps
    // without it. Each process runs one service.
    private static volatile @Nullable WifiManager.MulticastLock multicastLock = null;

    @Override
    protected void setupServiceEnvironment() {
        // To debug the sub-process with Android Studio (Java and native code), you must:
        // 1- Uncomment the following instruction to wait for the debugger before loading native code.
        // 2- Force the dual debugger (Java + Native) in Run/Debug configuration (the automatic detection won't work).
        // 3- Launch the application (:tools:minibrowser for example).
        // 4- Click on "Attach Debugger to Android Process" and select this service process from the list.

        // android.os.Debug.waitForDebugger();

        Context context = getApplicationContext();
        // TMPDIR: Android has no /tmp, GLib's default; Blobs stored in IndexedDB go through a temporary file.
        String cachePath = context.getCacheDir().getAbsolutePath();
        List<String> envStrings = new ArrayList<>(
            Arrays.asList("XDG_RUNTIME_DIR", cachePath, "TMPDIR", cachePath, "TMP", cachePath, "TEMP", cachePath));
        // Summit (#480): combine the shipped public roots with Android's trust choices.
        File anchors = TrustAnchors.write(context);
        if (anchors != null) {
            envStrings.add("SUMMIT_TLS_ANCHORS");
            envStrings.add(anchors.getAbsolutePath());
        }

        // Summit: the list of sites that ask for https only. The engine maps the file.
        ServiceUtils.installAssets(context, context.getAssets(), "hsts", false);
        File preload = new File(context.getFilesDir(), "hsts/preload.bin");
        if (preload.isFile()) {
            envStrings.add("SUMMIT_HSTS_PRELOAD");
            envStrings.add(preload.getAbsolutePath());
        }

        // Summit (#461): the network process owns the compiled-script cache; web processes read their site's
        // files through it and send it what they compile (SummitBytecodeCache.cpp in the engine).
        envStrings.add("WEBKIT_HAIKU_BYTECODE_CACHE");
        envStrings.add(WebProcessService.bytecodeCacheDirectory(context).getAbsolutePath());

        setupNativeEnvironment(envStrings.toArray(new String[0]));

        // Summit: register before taking the initial snapshot. Deliver callbacks on
        // this same looper so startup cannot overwrite a newer network change.
        ConnectivityManager manager = context.getSystemService(ConnectivityManager.class);
        if (manager != null) {
            try {
                manager.registerDefaultNetworkCallback(new ConnectivityManager.NetworkCallback() {
                    @Override
                    public void onAvailable(@NonNull Network network) {
                        setNetworkAvailable(true);
                    }

                    @Override
                    public void onLost(@NonNull Network network) {
                        setNetworkAvailable(false);
                    }
                }, new Handler(Looper.getMainLooper()));
                setNetworkAvailable(manager.getActiveNetwork() != null);
            } catch (RuntimeException e) {
                Log.w(LOGTAG, "Cannot monitor the default network", e);
            }
        }

        WifiManager wifi = (WifiManager)context.getSystemService(Context.WIFI_SERVICE);
        if (wifi != null) {
            multicastLock = wifi.createMulticastLock("Summit mDNS");
            multicastLock.setReferenceCounted(false);
        }
    }

    // Called from native code (Multicast.cpp) when the engine's mDNS responder starts and stops.
    @Keep
    private static void setMulticastWanted(boolean wanted) {
        WifiManager.MulticastLock lock = multicastLock;
        if (lock == null)
            return;
        try {
            if (wanted)
                lock.acquire();
            else
                lock.release();
        } catch (RuntimeException e) {
            Log.e(LOGTAG, "Cannot change the multicast lock", e);
        }
    }

    @Override
    protected void initializeServiceMain(long pid, @NonNull ParcelFileDescriptor parcelFd) {
        Log.d(LOGTAG,
              "initializeServiceMain() pid: " + pid + ", fd: " + parcelFd + ", native value: " + parcelFd.getFd());
        initializeNativeMain(pid, WPEProcessType.NetworkProcess.getValue(), parcelFd.detachFd());
    }
}
