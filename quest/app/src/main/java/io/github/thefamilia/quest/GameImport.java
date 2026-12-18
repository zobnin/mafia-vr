package io.github.thefamilia.quest;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** One import, under the same process lock as the game. Only data/ can be replaced. */
final class GameImport {
    interface Input { void read(GameImport job) throws IOException; }
    interface Source { InputStream open() throws IOException; }
    interface Progress {
        void update(String name, long done, long total) throws IOException;
        void beginCommit() throws IOException;
    }
    enum Problem { INVALID, MISSING, AMBIGUOUS, SPACE, ZIP }
    static final class Failure extends IOException {
        final Problem reason;
        Failure(Problem reason, String name) { super(name); this.reason = reason; }
    }

    static final long RESERVE = 128L << 20;
    private final GameFiles files;
    private final Progress progress;
    private final File base, live, stage, backup;
    private final byte[] buffer = new byte[256 * 1024];
    private long copied, expanded, spaceCheck;
    private int entries;

    // Steam can put a second Game.exe in the parent of the actual installation.
    // Keep each source root separate even when the ZIP stores a1.dta last.
    private static final class Root {
        final File dir;
        final Set<String> names = new HashSet<>();
        int wav, ogg;
        Root(File dir) { this.dir = dir; }
    }
    private final Map<String, Root> roots = new HashMap<>();

    GameImport(File base, GameFiles files, Progress progress) {
        this.base = base;
        this.files = files;
        this.progress = progress;
        live = new File(base, "data");
        stage = new File(base, ".familia-import");
        backup = new File(base, ".familia-previous");
    }

    private static void remove(File dir) throws IOException {
        if (Files.isDirectory(dir.toPath(), LinkOption.NOFOLLOW_LINKS)) {
            File[] children = dir.listFiles();
            if (children == null) throw new IOException("Cannot list " + dir);
            for (File file : children) remove(file);
        }
        Files.deleteIfExists(dir.toPath());
    }

    // Same-filesystem renames. After a crash either restore the old tree or
    // finish cleaning up after a published, already verified replacement.
    void recover() throws IOException {
        if (backup.exists()) {
            if (!live.exists()) Files.move(backup.toPath(), live.toPath(), StandardCopyOption.ATOMIC_MOVE);
            else remove(backup);
        }
        if (stage.exists()) remove(stage);
    }

    void install(Input input) throws IOException {
        recover();
        if (base.getUsableSpace() < files.bytes + RESERVE) throw new Failure(Problem.SPACE, "");
        Files.createDirectory(stage.toPath());
        try {
            input.read(this);
            Root selected = null;
            for (Root root : roots.values()) {
                if (!root.names.contains("a1.dta")) continue;
                if (selected != null) throw new Failure(Problem.AMBIGUOUS, "");
                selected = root;
            }
            if (selected == null) throw new Failure(Problem.MISSING, "a1.dta");
            files.check(selected.dir);
            if (selected.wav < files.voices || selected.ogg < files.music)
                throw new Failure(Problem.MISSING, selected.wav < files.voices ? "sounds/*.wav" : "sounds/MUSIC/*.ogg");
            progress.beginCommit();
            if (live.exists()) Files.move(live.toPath(), backup.toPath(), StandardCopyOption.ATOMIC_MOVE);
            Files.move(selected.dir.toPath(), live.toPath(), StandardCopyOption.ATOMIC_MOVE);
        } finally {
            recover();
        }
    }

    static Input local(File source) {
        return job -> {
            if (Files.isSymbolicLink(source.toPath())) throw new IOException("Invalid source");
            if (source.isDirectory()) job.folder(source, "");
            else job.archive(new FileInputStream(source));
        };
    }

    boolean enter(String path) throws IOException {
        progress.update("", copied, files.bytes);
        switch (GameFiles.key(path)) {
            case "mafia": case "mafia/mafia":
            case "sounds": case "mafia/sounds": case "mafia/mafia/sounds":
            case "sounds/music": case "mafia/sounds/music": case "mafia/mafia/sounds/music":
                return true;
            default: return false;
        }
    }

    private void folder(File dir, String prefix) throws IOException {
        File[] children = dir.listFiles();
        if (children == null) throw new IOException("Cannot list source folder");
        for (File child : children) {
            if (Files.isSymbolicLink(child.toPath())) continue;
            String path = prefix + child.getName();
            if (child.isDirectory()) {
                if (enter(path)) folder(child, path + "/");
            } else add(path, () -> new FileInputStream(child));
        }
    }

    void archive(InputStream input) throws IOException {
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(input, buffer.length))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                // Also bound the decompressed bytes of files we do not install.
                accept(entry.getName(), () -> zip, true);
            }
            if (entries == 0) throw new Failure(Problem.ZIP, "");
        }
    }

    void add(String path, Source source) throws IOException { accept(path, source, false); }

    private void accept(String path, Source source, boolean zip) throws IOException {
        if (++entries > 30000 || path.length() > 1024) throw new Failure(Problem.INVALID, "ZIP");
        String clean = path.replace('\\', '/');
        while (clean.startsWith("./")) clean = clean.substring(2);
        if (clean.startsWith("/") || clean.indexOf(':') >= 0 || clean.indexOf('\0') >= 0 ||
                Arrays.asList(clean.split("/")).contains(".."))
            throw new Failure(Problem.INVALID, "ZIP");
        int start = clean.lastIndexOf('/') + 1;
        String prefix = GameFiles.key(clean.substring(0, start));
        String name = clean.substring(start);
        String key = GameFiles.key(name);
        GameFiles.Part part = files.parts.get(key);
        String subdir = "";
        if (part != null) name = part.name;
        else if (key.endsWith(".wav") && prefix.endsWith("sounds/")) subdir = "sounds/";
        else if (key.endsWith(".ogg") && prefix.endsWith("sounds/music/")) subdir = "sounds/MUSIC/";
        else {
            if (zip) transfer(source.open(), null, null);
            return;
        }
        String rootKey = prefix.substring(0, prefix.length() - subdir.length());
        Root root = roots.get(rootKey);
        if (root == null) {
            if (roots.size() >= 8) throw new Failure(Problem.AMBIGUOUS, "");
            root = new Root(new File(stage, Integer.toString(roots.size())));
            Files.createDirectories(new File(root.dir, "sounds/MUSIC").toPath());
            roots.put(rootKey, root);
        }
        if (!root.names.add(subdir + key)) throw new Failure(Problem.AMBIGUOUS, name);
        if (key.equals("00010010.wav")) name = key;
        if (key.equals("01 - main theme.ogg")) name = "01 - Main Theme.ogg";
        File dest = new File(root.dir, subdir + name);
        if (zip) transfer(source.open(), dest, part);
        else try (InputStream in = source.open()) { transfer(in, dest, part); }
        if (key.endsWith(".wav")) root.wav++;
        if (key.endsWith(".ogg")) root.ogg++;
    }

    private void transfer(InputStream in, File dest, GameFiles.Part part) throws IOException {
        String name = dest == null ? "" : dest.getName();
        // Hash only the selected root's EXE and DLLs in GameFiles.check.
        // A different launcher beside the nested Steam folder is irrelevant.
        MessageDigest hash = part != null && !part.module() ? GameFiles.sha256() : null;
        long max = part != null && !part.module() ? part.size : 64L << 20;
        long length = 0;
        ByteBuffer audio = dest != null && part == null ?
                ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN) : null;
        progress.update(name, copied, files.bytes);
        try (OutputStream out = dest != null ? Files.newOutputStream(dest.toPath(), StandardOpenOption.CREATE_NEW) : null) {
            for (int n; (n = in.read(buffer)) != -1;) {
                expanded += n;
                if (expanded > (4L << 30)) throw new Failure(Problem.INVALID, "ZIP");
                if (out != null) {
                    length += n;
                    if (length > max) throw new Failure(Problem.INVALID, name);
                    out.write(buffer, 0, n);
                    if (hash != null) hash.update(buffer, 0, n);
                    if (audio != null && audio.hasRemaining()) audio.put(buffer, 0, Math.min(n, audio.remaining()));
                    copied += n;
                    if (copied >= spaceCheck) {
                        if (base.getUsableSpace() < RESERVE) throw new Failure(Problem.SPACE, "");
                        spaceCheck = copied + (16L << 20);
                    }
                }
                progress.update(name, copied, files.bytes);
            }
        }
        if (audio != null) {
            boolean wav = GameFiles.key(name).endsWith(".wav");
            // RIFF length excludes the first eight bytes. Ogg pages have no file length.
            if (audio.hasRemaining() || (wav ?
                    audio.getInt(0) != 0x46464952 || audio.getInt(8) != 0x45564157 ||
                            Integer.toUnsignedLong(audio.getInt(4)) + 8 != length :
                    audio.getInt(0) != 0x5367674f))
                throw new Failure(Problem.INVALID, name);
        }
        if (hash != null && !GameFiles.hex(hash.digest()).equals(part.hash))
            throw new Failure(Problem.INVALID, name);
    }
}
