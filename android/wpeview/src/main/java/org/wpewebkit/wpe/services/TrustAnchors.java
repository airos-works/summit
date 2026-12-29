/** Summit (#408, #480) uses the public roots that both Mozilla NSS and Android trust.
 * Android 13 has its list in the system image, as of its release: there Mozilla's alone counts (#1305).
 * The Conscrypt module, when available, reflects system removals. Respect disabled
 * authorities and add user-installed roots only when the setting is enabled.
 */
package org.wpewebkit.wpe.services;

import android.content.Context;
import android.os.Build;
import android.os.Process;
import android.util.Log;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;

final class TrustAnchors {
    private static final String LOGTAG = "WPENetworkProcess";
    private static final File MODULE_CERTIFICATES = new File("/apex/com.android.conscrypt/cacerts");
    private static final File SYSTEM_CERTIFICATES = new File("/system/etc/security/cacerts");

    private TrustAnchors() {}

    /** Writes the anchors to the cache folder and returns the file, or null on failure. */
    static @Nullable File write(@NonNull Context context) {
        long start = System.nanoTime();
        File target = new File(context.getCacheDir(), "tls-anchors.pem");
        try {
            File system = MODULE_CERTIFICATES.isDirectory() ? MODULE_CERTIFICATES : SYSTEM_CERTIFICATES;
            File userData = new File("/data/misc/user/" + Process.myUid() / 100000);
            File removed = new File(userData, "cacerts-removed");
            boolean userAuthorities = new File(context.getFilesDir(), "tls/trust-user-cas").exists();
            File temporary = new File(context.getCacheDir(), "tls-anchors.pem." + Process.myPid());
            boolean systemIsFrozen = Build.VERSION.SDK_INT == Build.VERSION_CODES.TIRAMISU;
            int count;
            try (InputStream bundle = context.getAssets().open("ct/roots.pem");
                 FileOutputStream out = new FileOutputStream(temporary)) {
                count = TrustAnchorPolicy.write(new String(bundle.readAllBytes(), StandardCharsets.US_ASCII),
                    out, system, systemIsFrozen, removed,
                    userAuthorities ? new File(userData, "cacerts-added") : null);
            }
            // Written afresh at every start, never reused: nothing else decides what this process trusts. The new file
            // takes the old one's place at once, as a Tor tab's network process has the same.
            if (count == 0 || !temporary.renameTo(target)) {
                temporary.delete();
                target.delete();
                return null;
            }
            Log.i(LOGTAG, "TLS anchors: " + count + " authorities from Mozilla" +
                              (systemIsFrozen ? "" : " and " + system) +
                              (userAuthorities ? " and the user's" : "") + " in " +
                              (System.nanoTime() - start) / 1000000 + " ms");
            return target;
        } catch (Exception e) {
            Log.e(LOGTAG, "Cannot write the TLS anchors", e);
            target.delete();
            return null;
        }
    }
}
