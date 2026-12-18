package io.github.thefamilia.quest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import static org.junit.Assert.*;

public class GameImportTest {
    @Rule public TemporaryFolder temp = new TemporaryFolder();
    private final Map<String, byte[]> content = new LinkedHashMap<>();
    private File base, save, old;
    private GameFiles files;
    private boolean cancel, committing;
    private static final String WAV = "Sounds/00010010.WAV";
    private static final String THEME = "Sounds/music/01 - main theme.ogg";

    private static byte[] bytes(String s) { return s.getBytes(StandardCharsets.UTF_8); }
    private static ByteArrayInputStream stream(String s) { return new ByteArrayInputStream(bytes(s)); }
    private static String hash(String s) { return GameFiles.hex(GameFiles.sha256().digest(bytes(s))); }

    @Before public void setup() throws Exception {
        base = temp.newFolder("app");
        save = put(base, "userdata/game/savegame/test", bytes("save"));
        old = put(base, "data/old", bytes("old"));
        files = new GameFiles(stream("[{\"file\":\"Game.exe\",\"sha256\":\"" + hash("exe") + "\"}]"),
                stream("{\"a1.dta\":[3,\"" + hash("dta") + "\"],\"wav\":[1,12],\"ogg\":[1,12]}"));
        content.put("GAME.EXE", bytes("exe"));
        content.put(WAV, bytes("RIFF\004\0\0\0WAVE"));
        content.put(THEME, bytes("OggSabcdefgh"));
        content.put("userdata/game/savegame/test", bytes("evil"));
        content.put("A1.DTA", bytes("dta"));
    }

    private static File put(File dir, String path, byte[] content) throws IOException {
        File file = new File(dir, path);
        Files.createDirectories(file.getParentFile().toPath());
        Files.write(file.toPath(), content);
        return file;
    }

    private GameImport job() {
        return new GameImport(base, files, new GameImport.Progress() {
            public void update(String name, long done, long total) throws IOException {
                if (cancel && done > 0) throw new InterruptedIOException();
            }
            public void beginCommit() { committing = true; }
        });
    }

    private GameImport.Input archive() throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            for (Map.Entry<String, byte[]> file : content.entrySet()) {
                zip.putNextEntry(new ZipEntry("Steam/Mafia/" + file.getKey()));
                zip.write(file.getValue());
                zip.closeEntry();
            }
        }
        return job -> job.archive(new ByteArrayInputStream(bytes.toByteArray()));
    }

    private void verify(boolean success) throws IOException {
        assertEquals(success, committing);
        assertArrayEquals(bytes("save"), Files.readAllBytes(save.toPath()));
        assertFalse(new File(base, ".familia-import").exists());
        assertFalse(new File(base, ".familia-previous").exists());
        assertFalse(new File(base, "data/userdata").exists());
        if (success) {
            assertFalse(old.exists());
            files.check(new File(base, "data"));
        } else assertArrayEquals(bytes("old"), Files.readAllBytes(old.toPath()));
    }

    @Test public void selectsNestedSteamFolderWithoutMergingBothExecutables() throws Exception {
        File source = temp.newFolder("Mafia");
        put(source, "Game.exe", bytes("outer launcher"));
        for (Map.Entry<String, byte[]> e : content.entrySet())
            put(source, "Mafia/" + e.getKey(), e.getValue());
        job().install(GameImport.local(source));
        verify(true);
        assertTrue(new File(source, "Mafia/A1.DTA").isFile());
    }

    @Test public void importsNestedZipWithMixedCaseAndLateMarker() throws Exception {
        content.put("Mafia/Game.exe", bytes("exe"));
        job().install(archive());
        verify(true);
        Files.write(new File(base, "data/Game.exe").toPath(), bytes("bad"));
        assertThrows(GameImport.Failure.class, () -> files.check(new File(base, "data")));
    }

    @Test public void refusesTraversalAndCaseCollisions() throws Exception {
        for (String path : new String[]{"../../userdata/game/savegame/test", "..\\Game.exe",
                "game.exe", "second/a1.dta"}) {
            content.put(path, bytes(path.contains("a1") ? "dta" : "exe"));
            assertThrows(GameImport.Failure.class, () -> job().install(archive()));
            verify(false);
            content.remove(path);
        }
    }

    @Test public void rejectsCorruptModulesArchivesAndSounds() throws Exception {
        for (String path : new String[]{"GAME.EXE", "A1.DTA", WAV, THEME}) {
            byte[] original = content.put(path, bytes("bad"));
            assertThrows(GameImport.Failure.class, () -> job().install(archive()));
            verify(false);
            content.put(path, original);
        }
    }

    @Test public void refusesIncompleteSourceAndNonZip() throws Exception {
        content.remove(THEME);
        assertThrows(GameImport.Failure.class, () -> job().install(archive()));
        assertThrows(GameImport.Failure.class, () -> job().install(j -> j.archive(stream("plain"))));
        verify(false);
    }

    @Test public void cancelLeavesGameAndProfileAlone() throws Exception {
        cancel = true;
        assertThrows(InterruptedIOException.class, () -> job().install(archive()));
        verify(false);
    }

    @Test public void recoversEitherSideOfPublication() throws Exception {
        File live = new File(base, "data"), previous = new File(base, ".familia-previous");
        Files.move(live.toPath(), previous.toPath());
        put(base, ".familia-import/partial", bytes("incomplete"));
        job().recover();
        verify(false);
        Files.move(live.toPath(), previous.toPath());
        File newer = put(live, "new", bytes("new"));
        job().recover();
        assertTrue(newer.isFile());
        assertFalse(previous.exists());
        assertTrue(save.isFile());
    }
}
