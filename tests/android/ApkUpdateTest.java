package org.kobalt.android;

import static org.junit.Assert.*;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import org.junit.Test;

public class ApkUpdateTest {
    private static final String DIGEST = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    private static byte[] copy(long size, String digest) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        ApkUpdate.verifiedCopy(new ByteArrayInputStream(new byte[]{97,98,99}), out, size, digest, ignored -> {});
        return out.toByteArray();
    }
    @Test public void onlyTheCompleteExpectedDownloadPasses() throws Exception {
        assertArrayEquals(new byte[]{97,98,99}, copy(3, DIGEST));
        assertThrows(IOException.class, () -> copy(2, DIGEST));
        assertThrows(IOException.class, () -> copy(4, DIGEST));
        assertThrows(IOException.class, () -> copy(3, DIGEST.replace('a', 'b')));
    }
}
