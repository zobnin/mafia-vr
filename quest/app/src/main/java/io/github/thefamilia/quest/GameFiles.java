package io.github.thefamilia.quest;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.*;

/** The executable hashes come from this APK's translator, never from the import. */
final class GameFiles {
    static final class Part {
        final String name, hash;
        final long size;
        Part(String name, long size, String hash) {
            this.name = name;
            this.size = size;
            this.hash = hash;
        }
        boolean module() { return size == 0; }
    }

    final Map<String, Part> parts = new LinkedHashMap<>();
    final int voices, music;
    final long bytes;

    GameFiles(InputStream modules, InputStream steam) throws IOException {
        try {
            JSONArray binaries = new JSONArray(new String(modules.readAllBytes(), StandardCharsets.UTF_8));
            for (int i = 0; i < binaries.length(); ++i) {
                JSONObject item = binaries.getJSONObject(i);
                String name = item.getString("file");
                parts.put(key(name), new Part(name, 0, item.getString("sha256")));
            }
            JSONObject data = new JSONObject(new String(steam.readAllBytes(), StandardCharsets.UTF_8));
            JSONArray wav = data.getJSONArray("wav"), ogg = data.getJSONArray("ogg");
            voices = wav.getInt(0);
            music = ogg.getInt(0);
            long total = wav.getLong(1) + ogg.getLong(1);
            for (Iterator<String> it = data.keys(); it.hasNext();) {
                String name = it.next();
                if (!name.contains(".")) continue;
                JSONArray item = data.getJSONArray(name);
                long size = item.getLong(0);
                parts.put(key(name), new Part(name, size, item.getString(1)));
                total += size;
            }
            bytes = total;
            if (!parts.containsKey("game.exe") || !parts.containsKey("a1.dta"))
                throw new IOException("Incomplete game manifest");
        } catch (JSONException e) {
            throw new IOException("Cannot read game manifest", e);
        }
    }

    static String key(String value) { return value.toLowerCase(Locale.ROOT); }

    static MessageDigest sha256() {
        try { return MessageDigest.getInstance("SHA-256"); }
        catch (NoSuchAlgorithmException e) { throw new AssertionError(e); }
    }

    static String hex(byte[] bytes) {
        StringBuilder out = new StringBuilder(bytes.length * 2);
        for (byte b : bytes) out.append(Character.forDigit((b & 255) >> 4, 16)).append(Character.forDigit(b & 15, 16));
        return out.toString();
    }

    // Small launch check, including existing installations copied by install.sh.
    // Only the four translated modules need to be rehashed on each launch.
    void check(File data) throws IOException {
        byte[] buffer = new byte[65536];
        for (Part part : parts.values()) {
            File file = new File(data, part.name);
            if (!file.isFile()) throw new GameImport.Failure(GameImport.Problem.MISSING, part.name);
            if (part.module() && file.length() <= 16 * 1024 * 1024) {
                MessageDigest digest = sha256();
                try (InputStream in = new FileInputStream(file)) {
                    for (int n; (n = in.read(buffer)) != -1;) digest.update(buffer, 0, n);
                }
                if (hex(digest.digest()).equals(part.hash)) continue;
            } else if (file.length() == part.size) continue;
            throw new GameImport.Failure(GameImport.Problem.INVALID, part.name);
        }
        File sounds = new File(data, "sounds");
        if (!new File(sounds, "00010010.wav").isFile() ||
                !new File(sounds, "MUSIC/01 - Main Theme.ogg").isFile())
            throw new GameImport.Failure(GameImport.Problem.MISSING, "sounds");
    }
}
