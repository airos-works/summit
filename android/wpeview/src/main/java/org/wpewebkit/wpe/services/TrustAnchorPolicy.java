package org.wpewebkit.wpe.services;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.cert.CertificateException;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.util.Base64;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;

/**
 * Public anchors must be trusted by both this build of Summit and Android. Where Android's list can't be updated,
 * Mozilla's alone counts, but for what the person switched off.
 */
final class TrustAnchorPolicy {
    private static final String BEGIN = "-----BEGIN CERTIFICATE-----";
    private static final String END = "-----END CERTIFICATE-----";

    private TrustAnchorPolicy() {}

    // Compare the base64 DER itself. The same CA may use a different filename
    // or line length, and Android appends a human-readable description.
    private static String encoded(String text) {
        return text.replace("\r", "").replace("\n", "").replace(" ", "").replace("\t", "");
    }

    // An authority is its name and its key. Its own certificate can be issued again with other dates or another serial
    // number, and Android keeps the older one: Android 13 has Google's roots so. "" for what is no certificate.
    private static String identity(String encoded) {
        try {
            X509Certificate certificate = (X509Certificate)CertificateFactory.getInstance("X.509")
                .generateCertificate(new ByteArrayInputStream(Base64.getDecoder().decode(encoded)));
            Base64.Encoder encoder = Base64.getEncoder();
            return encoder.encodeToString(certificate.getSubjectX500Principal().getEncoded()) + " " +
                encoder.encodeToString(certificate.getPublicKey().getEncoded());
        } catch (CertificateException | RuntimeException e) {
            return "";
        }
    }

    /** systemIsFrozen: Android's list is as old as the system image, so what it lacks says nothing. */
    static int write(String bundle, OutputStream out, File system, boolean systemIsFrozen, File removed, File user) throws IOException {
        // Mozilla's certificates, by their base64 DER.
        Map<String, String> allowed = new LinkedHashMap<>();
        for (String part : bundle.split(BEGIN)) {
            int end = part.indexOf(END);
            if (end != -1)
                allowed.put(encoded(part.substring(0, end)), BEGIN + part.substring(0, end) + END);
        }
        for (String line : bundle.split("\n")) {
            if (line.startsWith("# Summit-Distrust-After "))
                out.write((line + "\n").getBytes(StandardCharsets.US_ASCII));
        }
        int count = appendPublic(out, system, systemIsFrozen, removed, allowed);
        if (count == 0)
            throw new IOException("No public trust anchors");
        if (user != null)
            count += append(out, user);
        return count;
    }

    // The authorities the person switched off in Android, by the copies in its folder of those.
    private static Set<String> switchedOff(File removed) throws IOException {
        Set<String> off = new HashSet<>();
        File[] files = removed == null ? null : removed.listFiles();
        for (File file : files == null ? new File[0] : files) {
            String encoded = file.isFile() && file.canRead() ? encodedCertificate(read(file)) : null;
            if (encoded != null)
                off.add(identity(encoded));
        }
        return off;
    }

    private static String read(File file) throws IOException {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.US_ASCII);
    }

    private static String encodedCertificate(String pem) {
        int start = pem.indexOf(BEGIN);
        int end = pem.indexOf(END);
        return start < 0 || end <= start + BEGIN.length() ? null : encoded(pem.substring(start + BEGIN.length(), end));
    }

    /** Mozilla's authorities that the system has too, or all where its list is frozen, but for those the person switched
     *  off, in whichever copy. */
    private static int appendPublic(OutputStream out, File system, boolean systemIsFrozen, File removed, Map<String, String> allowed) throws IOException {
        Set<String> off = switchedOff(removed);
        Set<String> same = new HashSet<>();
        Set<String> others = new HashSet<>();
        File[] files = system.listFiles();
        for (File file : files == null ? new File[0] : files) {
            if (!file.isFile())
                continue;
            String encoded = encodedCertificate(read(file));
            // Switched off by its name, also when that folder can't be listed.
            if (removed != null && new File(removed, file.getName()).exists()) {
                if (encoded != null)
                    off.add(identity(encoded));
            } else if (!systemIsFrozen && encoded != null)
                (allowed.containsKey(encoded) ? same : others).add(encoded);
        }
        off.remove("");
        // Certificates are parsed only where their bytes don't decide.
        Set<String> identities = new HashSet<>();
        for (String other : others)
            identities.add(identity(other));
        identities.remove("");
        int count = 0;
        // Mozilla's copy is the one written: its limits name that one.
        for (Map.Entry<String, String> entry : allowed.entrySet()) {
            boolean requireIdentity = !systemIsFrozen && !same.contains(entry.getKey());
            if (requireIdentity || !off.isEmpty()) {
                String id = identity(entry.getKey());
                if (off.contains(id) || (requireIdentity && !identities.contains(id)))
                    continue;
            }
            out.write(entry.getValue().getBytes(StandardCharsets.US_ASCII));
            out.write('\n');
            count++;
        }
        return count;
    }

    /** Every certificate of a folder. */
    private static int append(OutputStream out, File directory) throws IOException {
        File[] files = directory.listFiles();
        if (files == null)
            return 0;
        int count = 0;
        for (File file : files) {
            if (!file.isFile())
                continue;
            String pem = read(file);
            int start = pem.indexOf(BEGIN);
            int end = pem.indexOf(END);
            if (start < 0 || end <= start + BEGIN.length())
                continue;
            out.write(pem.substring(start, end + END.length()).getBytes(StandardCharsets.US_ASCII));
            out.write('\n');
            count++;
        }
        return count;
    }
}
