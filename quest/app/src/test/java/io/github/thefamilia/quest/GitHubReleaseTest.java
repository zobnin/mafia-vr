package io.github.thefamilia.quest;

import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

import static org.junit.Assert.*;

public class GitHubReleaseTest {
    private static final String NAME = "TheFamilia-Quest-v0.10.0-arm64-v8a.apk";
    private static final String URL = "https://github.com/" + BuildConfig.UPDATE_REPO + "/releases/download/v0.10.0/" + NAME;
    private static final String SHA = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    private final JSONObject apk = new JSONObject(), release = new JSONObject();
    private final JSONArray assets = new JSONArray();
    private String content = "abc", checksum;
    @Rule public TemporaryFolder files = new TemporaryFolder();

    @Before public void setUp() throws Exception {
        apk.put("name", NAME).put("size", 3).put("digest", "sha256:" + SHA);
        assets.put(new JSONObject().put("name", "other.apk")).put(apk);
        release.put("tag_name", "v0.10.0").put("assets", assets);
    }

    private InputStream fetch(String url, int timeout) {
        String body;
        if (url.equals("https://api.github.com/repos/" + BuildConfig.UPDATE_REPO + "/releases/latest")) {
            assertEquals(2500, timeout);
            body = release.toString();
        } else if (url.equals(URL + ".sha256") && checksum != null) body = checksum;
        else if (url.equals(URL)) body = content;
        else throw new AssertionError(url);
        return new ByteArrayInputStream(body.getBytes(StandardCharsets.UTF_8));
    }

    private GitHubRelease latest() throws Exception {
        return GitHubRelease.latest(this::fetch, "0.9.9", "", 2500);
    }

    @Test public void comparesNumericVersionsAndSkipsOnlyOneRelease() throws Exception {
        assertEquals("0.10.0", latest().version);
        assertNull(GitHubRelease.latest(this::fetch, "0.10.0", "", 2500));
        assertNull(GitHubRelease.latest(this::fetch, "1.0.0", "", 2500));
        assertNull(GitHubRelease.latest(this::fetch, "0.9.9", "0.10.0", 2500));
        assertNotNull(GitHubRelease.latest(this::fetch, "0.9.8", "0.9.9", 2500));
    }

    @Test public void ignoresDraftsPreviewsAndUnrelatedApks() throws Exception {
        release.put("draft", true);
        assertNull(latest());
        release.put("draft", false).put("prerelease", true);
        assertNull(latest());
        release.put("prerelease", false).put("tag_name", "v0.10.0-beta");
        apk.put("name", NAME.replace("0.10.0", "0.10.0-beta"));
        assertNull(latest());
        release.put("tag_name", "v0.10.0");
        assertNull(latest());
    }

    @Test public void usesReleaseDigestAndReportsProgress() throws Exception {
        File file = files.newFile();
        int[] progress = {0};
        latest().download(file, value -> progress[0] = value);
        assertEquals(100, progress[0]);
        assertArrayEquals(content.getBytes(StandardCharsets.UTF_8), Files.readAllBytes(file.toPath()));
    }

    @Test public void fallsBackOnlyToMatchingChecksumFile() throws Exception {
        apk.remove("digest");
        assets.put(new JSONObject().put("name", "other.apk.sha256"));
        assertNull(latest());
        assets.put(new JSONObject().put("name", NAME + ".sha256"));
        checksum = SHA + "  " + NAME + "\n";
        latest().download(files.newFile(), value -> {});
        checksum = "invalid";
        assertThrows(IOException.class, () -> latest().download(files.newFile(), value -> {}));
        apk.put("digest", "sha256:broken");
        assertNull(latest());
    }

    @Test public void rejectsTruncatedOversizedAndCorruptApks() throws Exception {
        for (String invalid : new String[]{"ab", "abcd", "bad"}) {
            content = invalid;
            assertThrows(IOException.class, () -> latest().download(files.newFile(), value -> {}));
        }
    }

    @Test public void cancellationStopsTransfer() throws Exception {
        GitHubRelease update = latest();
        File file = files.newFile();
        Thread.currentThread().interrupt();
        try {
            assertThrows(InterruptedIOException.class, () -> update.download(file, value -> {}));
            assertEquals(0, file.length());
        } finally {
            Thread.interrupted();
        }
    }
}
