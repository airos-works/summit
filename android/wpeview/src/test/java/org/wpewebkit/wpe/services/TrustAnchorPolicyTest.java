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

    // Made for this test: one authority issued twice (the older certificate has expired), its name with another key, and
    // its key with another name.
    private static final String OLD =
        "MIIBhDCCASqgAwIBAgIBATAKBggqhkjOPQQDAjAhMRAwDgYDVQQKDAdFeGFtcGxlMQ0wCwYDVQQDDARSb290MB4XDT" +
        "EwMDEwMTAwMDAwMFoXDTIwMDEwMTAwMDAwMFowITEQMA4GA1UECgwHRXhhbXBsZTENMAsGA1UEAwwEUm9vdDBZMBMG" +
        "ByqGSM49AgEGCCqGSM49AwEHA0IABImWYIcOjWhYMRhCq4MV5tuqI5O4suPz3lzGW2VIyN5StagwlogNzXqA7Ti6D2" +
        "dz50YAPWUnx6hcBBn3LNEboYGjUzBRMB0GA1UdDgQWBBTJQ4pFMMCrxGQtId6OmlAu64iArjAfBgNVHSMEGDAWgBTJ" +
        "Q4pFMMCrxGQtId6OmlAu64iArjAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0gAMEUCIQCdjIB7rpUcY+Twvw" +
        "zsTaO1VEibQA2nEPR5i/tZa8G58AIgHwQWiWNDxKGGCcc/WopbEL1mitQX72Xxn/S6vQskxvM=";
    private static final String NEW =
        "MIIBhDCCASqgAwIBAgIBAjAKBggqhkjOPQQDAjAhMRAwDgYDVQQKDAdFeGFtcGxlMQ0wCwYDVQQDDARSb290MB4XDT" +
        "I1MDEwMTAwMDAwMFoXDTQ1MDEwMTAwMDAwMFowITEQMA4GA1UECgwHRXhhbXBsZTENMAsGA1UEAwwEUm9vdDBZMBMG" +
        "ByqGSM49AgEGCCqGSM49AwEHA0IABImWYIcOjWhYMRhCq4MV5tuqI5O4suPz3lzGW2VIyN5StagwlogNzXqA7Ti6D2" +
        "dz50YAPWUnx6hcBBn3LNEboYGjUzBRMB0GA1UdDgQWBBTJQ4pFMMCrxGQtId6OmlAu64iArjAfBgNVHSMEGDAWgBTJ" +
        "Q4pFMMCrxGQtId6OmlAu64iArjAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0gAMEUCIEzUPxZslANQvIi5UH" +
        "nSC8h5TFYMteDRinxLoOWqLPS1AiEA7p/dYzuF7q6BGE3N/iqGlqMblqNyThyRyUxnw4VqUGU=";
    private static final String OTHER_KEY =
        "MIIBgzCCASqgAwIBAgIBAzAKBggqhkjOPQQDAjAhMRAwDgYDVQQKDAdFeGFtcGxlMQ0wCwYDVQQDDARSb290MB4XDT" +
        "I1MDEwMTAwMDAwMFoXDTQ1MDEwMTAwMDAwMFowITEQMA4GA1UECgwHRXhhbXBsZTENMAsGA1UEAwwEUm9vdDBZMBMG" +
        "ByqGSM49AgEGCCqGSM49AwEHA0IABMPgVHvaxAopICwC0Cd6f736XgTekZymDPcM4fsrnKET6luHU3DHbAOxBbW5TR" +
        "3GRN1xL8XF0hfWh9HWDCIXsBOjUzBRMB0GA1UdDgQWBBQqTZsgKNgOScxUTYkdivBhQqK2qzAfBgNVHSMEGDAWgBQq" +
        "TZsgKNgOScxUTYkdivBhQqK2qzAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0cAMEQCIDjglOf88YKKsGckXy" +
        "IyZtrHT4Og8r3Sx0xe7wZUud/uAiB4NPQcJJtapwzIvzdJYmQPIPwN7YlBIiCMrFY8C3NLnw==";
    private static final String OTHER_NAME =
        "MIIBiTCCAS6gAwIBAgIBBDAKBggqhkjOPQQDAjAjMRAwDgYDVQQKDAdFeGFtcGxlMQ8wDQYDVQQDDAZSb290IDIwHh" +
        "cNMjUwMTAxMDAwMDAwWhcNNDUwMTAxMDAwMDAwWjAjMRAwDgYDVQQKDAdFeGFtcGxlMQ8wDQYDVQQDDAZSb290IDIw" +
        "WTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASJlmCHDo1oWDEYQquDFebbqiOTuLLj895cxltlSMjeUrWoMJaIDc16gO" +
        "04ug9nc+dGAD1lJ8eoXAQZ9yzRG6GBo1MwUTAdBgNVHQ4EFgQUyUOKRTDAq8RkLSHejppQLuuIgK4wHwYDVR0jBBgw" +
        "FoAUyUOKRTDAq8RkLSHejppQLuuIgK4wDwYDVR0TAQH/BAUwAwEB/zAKBggqhkjOPQQDAgNJADBGAiEA+c7BMcEObS" +
        "E194ts6Zco84dCFyzGmQ5ojqSErgli+6ACIQDuTmM6VK5vhjVkB1XO4uAbXZxYWANBT3BjH29rCLihdQ==";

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
        assertEquals(1, TrustAnchorPolicy.write(shipped, out, system, false, removed, null));
        assertEquals(cutoff + one, out.toString("US-ASCII"));
        out.reset();
        assertEquals(2, TrustAnchorPolicy.write(shipped, out, system, false, removed, user));
        assertEquals(cutoff + one + userRoot, out.toString("US-ASCII"));
    }

    @Test public void noCommonRoots() throws IOException {
        File system = temp.newFolder();
        write(system, "aaa.0", pem("YWJj"));
        assertThrows(IOException.class, () ->
            TrustAnchorPolicy.write(pem("Y2E="), new ByteArrayOutputStream(), system, false, null, null));
    }

    private static String common(String shipped, File system, File removed) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        TrustAnchorPolicy.write(shipped, out, system, false, removed, null);
        return out.toString("US-ASCII");
    }

    private static void refused(String shipped, File system, File removed) {
        assertThrows(IOException.class, () -> common(shipped, system, removed));
    }

    // Android 13 has the older certificates of Google's roots. Mozilla's is the one written, and once.
    @Test public void sameAuthorityIssuedAgain() throws IOException {
        File system = temp.newFolder();
        write(system, "aaa.0", pem(OLD));
        write(system, "bbb.0", pem("bm90IGEgY2VydGlmaWNhdGU="));
        assertEquals(pem(NEW), common(pem(NEW), system, null));
        write(system, "aaa.1", pem(NEW));
        assertEquals(pem(NEW), common(pem(NEW), system, null));
    }

    @Test public void nameAloneOrKeyAloneIsAnotherAuthority() throws IOException {
        File system = temp.newFolder();
        write(system, "aaa.0", pem(NEW));
        refused(pem(OTHER_KEY), system, null);
        refused(pem(OTHER_NAME), system, null);
        // Neither is what only one side has.
        assertEquals(pem(NEW), common(pem(NEW) + pem(OTHER_KEY) + pem(OTHER_NAME), system, null));
        write(system, "aaa.1", pem(OTHER_KEY));
        write(system, "bbb.0", pem(OTHER_NAME));
        assertEquals(pem(NEW), common(pem(NEW), system, null));
    }

    // Off in Android: off in every copy, whichever of them Android has and whichever was switched off.
    @Test public void switchedOffInEveryCopy() throws IOException {
        for (String off : new String[] { OLD, NEW })
            for (String shipped : new String[] { OLD, NEW }) {
                File system = temp.newFolder(), removed = temp.newFolder();
                write(system, "aaa.0", pem(off));
                write(removed, "aaa.0", pem(off));
                refused(pem(shipped), system, removed);
                write(system, "aaa.1", pem(off.equals(OLD) ? NEW : OLD));
                refused(pem(shipped), system, removed);
                write(system, "bbb.0", pem(OTHER_KEY));
                assertEquals(pem(OTHER_KEY), common(pem(shipped) + pem(OTHER_KEY), system, removed));
            }
        // A copy there that says nothing: its name counts, and so does what the system has under it.
        File system2 = temp.newFolder(), removed2 = temp.newFolder();
        write(system2, "aaa.0", pem(OLD));
        write(system2, "aaa.1", pem(NEW));
        write(removed2, "aaa.0", "");
        refused(pem(NEW), system2, removed2);
        // After an update of Android its list has another copy than the folder of those switched off.
        File system = temp.newFolder(), removed = temp.newFolder();
        write(system, "aaa.1", pem(NEW));
        write(removed, "aaa.0", pem(OLD));
        refused(pem(NEW), system, removed);
    }

    // The person's own authorities follow the setting alone.
    @Test public void ownAuthorityStaysApart() throws IOException {
        File system = temp.newFolder(), removed = temp.newFolder(), user = temp.newFolder();
        write(system, "aaa.0", pem(NEW));
        write(system, "bbb.0", pem(OTHER_KEY));
        write(removed, "aaa.0", pem(NEW));
        write(user, "ccc.0", pem(OLD));
        String shipped = pem(NEW) + pem(OTHER_KEY);
        assertEquals(pem(OTHER_KEY), common(shipped, system, removed));
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        assertEquals(2, TrustAnchorPolicy.write(shipped, out, system, false, removed, user));
        assertEquals(pem(OTHER_KEY) + pem(OLD), out.toString("US-ASCII"));
    }

    private static String frozen(String shipped, File system, File removed) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        TrustAnchorPolicy.write(shipped, out, system, true, removed, null);
        return out.toString("US-ASCII");
    }

    // Android 13: what its list lacks counts, what only it has doesn't, and what is switched off stays off.
    @Test public void frozenSystemList() throws IOException {
        File system = temp.newFolder(), removed = temp.newFolder();
        String cutoff = "# Summit-Distrust-After digest 20260415235959Z\n";
        write(system, "aaa.0", pem(OLD));
        write(system, "bbb.0", pem("Y2Nk"));
        assertEquals(cutoff + pem(NEW) + pem(OTHER_NAME), frozen(pem(NEW) + cutoff + pem(OTHER_NAME), system, removed));
        // Only the older copy is there to be switched off.
        write(removed, "aaa.0", pem(OLD));
        assertEquals(pem(OTHER_NAME), frozen(pem(NEW) + pem(OTHER_NAME), system, removed));
        assertThrows(IOException.class, () -> frozen(pem(NEW), system, removed));
        // The folder's copy says nothing: the system's of that name does.
        write(removed, "aaa.0", "");
        assertEquals(pem(OTHER_NAME), frozen(pem(NEW) + pem(OTHER_NAME), system, removed));
    }
}
