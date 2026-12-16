package org.wpewebkit.wpe.services;

import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashSet;
import java.util.Set;

/** Public anchors must be trusted by both this build of Summit and Android. */
final class TrustAnchorPolicy {
    private static final String BEGIN = "-----BEGIN CERTIFICATE-----";
    private static final String END = "-----END CERTIFICATE-----";

    private TrustAnchorPolicy() {}

    // Compare the base64 DER itself. The same CA may use a different filename
    // or line length, and Android appends a human-readable description.
    private static String encoded(String text) {
        return text.replace("\r", "").replace("\n", "").replace(" ", "").replace("\t", "");
    }

    static int write(String bundle, OutputStream out, File system, File removed, File user) throws IOException {
        Set<String> allowed = new HashSet<>();
        for (String part : bundle.split(BEGIN)) {
            int end = part.indexOf(END);
            if (end != -1)
                allowed.add(encoded(part.substring(0, end)));
        }
        for (String line : bundle.split("\n")) {
            if (line.startsWith("# Summit-Distrust-After "))
                out.write((line + "\n").getBytes(StandardCharsets.US_ASCII));
        }
        int count = append(out, system, removed, allowed);
        if (count == 0)
            throw new IOException("No common public trust anchors");
        if (user != null)
            count += append(out, user, null, null);
        return count;
    }

    private static int append(OutputStream out, File directory, File removed, Set<String> allowed) throws IOException {
        File[] files = directory.listFiles();
        if (files == null)
            return 0;
        int count = 0;
        for (File file : files) {
            if (!file.isFile() || (removed != null && new File(removed, file.getName()).exists()))
                continue;
            String pem = new String(Files.readAllBytes(file.toPath()), StandardCharsets.US_ASCII);
            int start = pem.indexOf(BEGIN);
            int end = pem.indexOf(END);
            if (start < 0 || end <= start + BEGIN.length())
                continue;
            if (allowed != null && !allowed.contains(encoded(pem.substring(start + BEGIN.length(), end))))
                continue;
            out.write(pem.substring(start, end + END.length()).getBytes(StandardCharsets.US_ASCII));
            out.write('\n');
            count++;
        }
        return count;
    }
}
