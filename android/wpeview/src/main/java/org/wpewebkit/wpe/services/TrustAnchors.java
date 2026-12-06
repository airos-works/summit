/**
 * Summit (#480): the certificate authorities that page loads trust.
 *
 * The engine's OpenSSL would read /system/etc/security/cacerts, which stays as the system image shipped it: since
 * Android 14 the roots are updated through the Conscrypt module (/apex/com.android.conscrypt/cacerts), so a root that
 * Android removes would stay trusted, and system authorities the person turned off in Settings › Security would be
 * trusted too. OpenSSL's SSL_CERT_DIR cannot point it elsewhere: app processes run with AT_SECURE set, so OpenSSL
 * ignores the variable. Instead the network process writes the authorities Android itself trusts (the
 * "AndroidCAStore" key store: the module's roots when it has them, without the ones turned off) to a file when it
 * starts, and its native code makes them the TLS backend's default database (EntryPoint.cpp). It follows the rules
 * of Android's TrustedCertificateStore (what the "AndroidCAStore" key store reads), on the files themselves, which is
 * faster than the key store (about 450 ms on an emulator): the module's folder when it exists, else the
 * system's; without the system authorities the person turned off (cacerts-removed); with the ones the person
 * installed (cacerts-added) only when Summit's setting says so (the marker file files/tls/trust-user-cas, written by
 * the app's UserCertificates).
 */
package org.wpewebkit.wpe.services;

import android.content.Context;
import android.os.Process;
import android.util.Log;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.file.Files;

final class TrustAnchors {
    private static final String LOGTAG = "WPENetworkProcess";
    private static final File MODULE_CERTIFICATES = new File("/apex/com.android.conscrypt/cacerts");
    private static final File SYSTEM_CERTIFICATES = new File("/system/etc/security/cacerts");

    private TrustAnchors() {}

    /** Writes the anchors to the cache folder and returns the file, or null (OpenSSL's default store is used). */
    static @Nullable File write(@NonNull Context context) {
        long start = System.nanoTime();
        try {
            File system = MODULE_CERTIFICATES.isDirectory() ? MODULE_CERTIFICATES : SYSTEM_CERTIFICATES;
            File userData = new File("/data/misc/user/" + Process.myUid() / 100000);
            File removed = new File(userData, "cacerts-removed");
            boolean userAuthorities = new File(context.getFilesDir(), "tls/trust-user-cas").exists();
            File target = new File(context.getCacheDir(), "tls-anchors.pem");
            File temporary = new File(context.getCacheDir(), "tls-anchors.pem." + Process.myPid());
            int count = 0;
            // Each file holds one certificate in PEM, followed by its description as text, which PEM readers skip.
            try (FileOutputStream out = new FileOutputStream(temporary)) {
                count += append(out, system, removed.isDirectory() ? removed : null);
                if (userAuthorities)
                    count += append(out, new File(userData, "cacerts-added"), null);
            }
            // Written afresh at every start, never reused: nothing else decides what this process trusts.
            if (count == 0 || !temporary.renameTo(target)) {
                temporary.delete();
                return null;
            }
            Log.i(LOGTAG, "TLS anchors: " + count + " authorities from " + system +
                              (userAuthorities ? " and the user's" : "") + " in " +
                              (System.nanoTime() - start) / 1000000 + " ms");
            return target;
        } catch (Exception e) {
            Log.e(LOGTAG, "Cannot write the TLS anchors", e);
            return null;
        }
    }

    private static int append(@NonNull FileOutputStream out, @NonNull File directory, @Nullable File removed)
        throws java.io.IOException {
        File[] files = directory.listFiles();
        if (files == null)
            return 0;
        int count = 0;
        for (File file : files) {
            if (!file.isFile() || (removed != null && new File(removed, file.getName()).exists()))
                continue;
            out.write(Files.readAllBytes(file.toPath()));
            out.write('\n');
            count++;
        }
        return count;
    }
}
