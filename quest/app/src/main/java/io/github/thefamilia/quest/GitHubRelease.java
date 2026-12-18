package io.github.thefamilia.quest;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.*;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.function.IntConsumer;

/** The release tag, APK name and optional sha256sum file must all refer to the same build. */
final class GitHubRelease {
    interface Source {
        InputStream open(String url, int timeout) throws IOException;
    }

    private static final String REPO = BuildConfig.UPDATE_REPO;
    private static final String LATEST = "https://api.github.com/repos/" + REPO + "/releases/latest";
    private static final String VERSION = "[0-9]{1,9}\\.[0-9]{1,9}\\.[0-9]{1,9}";
    private static final int DOWNLOAD_TIMEOUT = 20000;
    final String version;
    final long size;
    private final String url, digest;
    private final Source source;

    private GitHubRelease(Source source, String tag, String name, long size, String digest) {
        this.source = source;
        version = tag.substring(1);
        url = "https://github.com/" + REPO + "/releases/download/" + tag + "/" + name;
        this.size = size;
        this.digest = digest;
    }

    static GitHubRelease latest(String installed, String skipped, int timeout) throws IOException, JSONException {
        return latest(GitHubRelease::open, installed, skipped, timeout);
    }

    static GitHubRelease latest(Source source, String installed, String skipped, int timeout) throws IOException, JSONException {
        JSONObject release = new JSONObject(text(source, LATEST, timeout, 256 * 1024));
        String tag = release.getString("tag_name");
        if (release.optBoolean("prerelease") || release.optBoolean("draft") || !tag.matches("v" + VERSION)
                || !installed.matches(VERSION) || tag.substring(1).equals(skipped)
                || !newer(tag.substring(1), installed)) return null;

        String name = "TheFamilia-Quest-" + tag + "-arm64-v8a.apk";
        JSONArray assets = release.getJSONArray("assets");
        JSONObject apk = null;
        boolean checksum = false;
        for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.getJSONObject(i);
            String file = asset.getString("name");
            if (file.equals(name)) apk = asset;
            if (file.equals(name + ".sha256")) checksum = true;
        }
        if (apk == null) return null;
        long size = apk.getLong("size");
        if (size <= 0 || size > 512L * 1024 * 1024) return null;
        String digest = apk.isNull("digest") ? "" : apk.getString("digest");
        if (digest.matches("sha256:[0-9a-fA-F]{64}")) digest = digest.substring(7);
        else if (!digest.isEmpty() || !checksum) return null;
        return new GitHubRelease(source, tag, name, size, digest);
    }

    private static boolean newer(String candidate, String installed) {
        String[] a = candidate.split("\\."), b = installed.split("\\.");
        for (int i = 0; i < a.length; i++) {
            int diff = Integer.parseInt(a[i]) - Integer.parseInt(b[i]);
            if (diff != 0) return diff > 0;
        }
        return false;
    }

    private static InputStream open(String url, int timeout) throws IOException {
        HttpURLConnection connection = (HttpURLConnection)new URL(url).openConnection();
        connection.setConnectTimeout(timeout);
        connection.setReadTimeout(timeout);
        connection.setRequestProperty("User-Agent", "TheFamilia-Quest");
        connection.setInstanceFollowRedirects(true);
        try {
            int status = connection.getResponseCode();
            if (status != HttpURLConnection.HTTP_OK) throw new IOException("HTTP " + status);
            return connection.getInputStream();
        } catch (IOException | RuntimeException e) {
            connection.disconnect();
            throw e;
        }
    }

    private static String text(Source source, String url, int timeout, int limit) throws IOException {
        try (InputStream in = source.open(url, timeout)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int n; (n = in.read(buffer)) != -1;) {
                if (out.size() + n > limit) throw new IOException("Oversized release metadata");
                out.write(buffer, 0, n);
            }
            return out.toString(StandardCharsets.UTF_8.name());
        }
    }

    void download(File apk, IntConsumer progress) throws IOException {
        String sha = digest;
        if (sha.isEmpty()) sha = text(source, url + ".sha256", DOWNLOAD_TIMEOUT, 512).trim().split("\\s+")[0];
        if (!sha.matches("[0-9a-fA-F]{64}")) throw new IOException("Invalid SHA-256");
        try (InputStream in = source.open(url, DOWNLOAD_TIMEOUT); OutputStream out = new FileOutputStream(apk)) {
            copyVerified(in, out, sha, progress);
        }
    }

    private void copyVerified(InputStream in, OutputStream out, String sha, IntConsumer progress) throws IOException {
        MessageDigest hash = GameFiles.sha256();
        byte[] buffer = new byte[64 * 1024];
        long count = 0;
        int percent = 0;
        for (int n; (n = in.read(buffer)) != -1;) {
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
            count += n;
            if (count > size) throw new IOException("Oversized APK");
            out.write(buffer, 0, n);
            hash.update(buffer, 0, n);
            int value = (int)(100 * count / size);
            if (value != percent) progress.accept(percent = value);
        }
        if (count != size || !GameFiles.hex(hash.digest()).equalsIgnoreCase(sha))
            throw new IOException("APK size or SHA-256 mismatch");
    }
}
