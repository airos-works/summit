package org.wpewebkit.wpe.services;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

import static org.junit.Assert.*;

public class TrustAnchorPolicyTest {
    @Rule public TemporaryFolder temp = new TemporaryFolder();

    private static String pem(String base64) {
        return "-----BEGIN CERTIFICATE-----\n" + base64 + "\n-----END CERTIFICATE-----\n";
    }

    private static void write(File folder, String name, String text) throws IOException {
        Files.write(new File(folder, name).toPath(), text.getBytes(StandardCharsets.US_ASCII));
    }

    @Test public void intersectionAndOptIn() throws IOException {
        File system = temp.newFolder(), removed = temp.newFolder(), user = temp.newFolder();
        String one = pem("YWJjZGVm"), two = pem("ZGVm"), userRoot = pem("Y2E=");
        String cutoff = "# Summit-Distrust-After digest 20260415235959Z\n";
        String shipped = one + cutoff + two + pem("YWJj");
        write(system, "aaa.0", pem("YWJj\r\nZGVm") + "description");
        write(system, "bbb.0", two);
        write(system, "ccc.0", pem("Y2Nk"));
        write(removed, "bbb.0", two);
        write(user, "ddd.0", userRoot);

        ByteArrayOutputStream out = new ByteArrayOutputStream();
        assertEquals(1, TrustAnchorPolicy.write(shipped, out, system, removed, null));
        assertEquals(cutoff + pem("YWJj\r\nZGVm"), out.toString("US-ASCII"));
        out.reset();
        assertEquals(2, TrustAnchorPolicy.write(shipped, out, system, removed, user));
        assertEquals(cutoff + pem("YWJj\r\nZGVm") + userRoot, out.toString("US-ASCII"));
    }

    @Test public void noCommonRoots() throws IOException {
        File system = temp.newFolder();
        write(system, "aaa.0", pem("YWJj"));
        assertThrows(IOException.class, () ->
            TrustAnchorPolicy.write(pem("Y2E="), new ByteArrayOutputStream(), system, null, null));
    }
}
