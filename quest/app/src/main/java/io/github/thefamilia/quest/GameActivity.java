package io.github.thefamilia.quest;

import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.os.Bundle;
import android.os.Process;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

public final class GameActivity extends SDLActivity {
    static final String CHECKED = "checkedForUpdate";
    // Held until the native game process exits, including while paused.
    private FileOutputStream lock;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        // Horizon may start the VR component directly. Redirect before SDL
        // starts its main thread on resume. Keep scripted tests offline.
        boolean checked = getIntent().getBooleanExtra(CHECKED, false) || testMode() != null;
        if (checked) {
            try {
                File base = getExternalFilesDir(null);
                if (base != null && (lock = GameStorage.acquire(this)) != null) {
                    GameStorage.manifest(this).check(new File(base, "data"));
                    return;
                }
            } catch (IOException | RuntimeException error) {
                Log.w("FamiliaImport", "Game files unavailable", error);
                if (lock != null) {
                    try { lock.close(); } catch (IOException ignored) {}
                    lock = null;
                }
            }
        }
        startActivity(new Intent(this, InstallerActivity.class)
                .putExtra(InstallerActivity.SHOW_INSTALLER, checked)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        finish();
    }

    private String testMode() {
        if ((getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) == 0) return null;
        String test = getIntent().getStringExtra("test");
        return "ride".equals(test) || "menu".equals(test) || "park".equals(test) ? test : null;
    }

    @Override
    protected String[] getArguments() {
        // Developer smoke tests use the same scripted controls as the handheld port.
        String test = testMode();
        if (test != null) {
            // Test drives can autosave. Keep them away from the user's game.
            File root = getExternalFilesDir(null);
            File scratch = new File(getCacheDir(), "quest-test");
            try {
                for (String name : new String[]{"registry.txt", "game/savegame/mafia000.sav"}) {
                    File src = new File(root, "userdata/" + name);
                    File dst = new File(scratch, name);
                    Files.createDirectories(dst.getParentFile().toPath());
                    if (src.isFile()) Files.copy(src.toPath(), dst.toPath(), StandardCopyOption.REPLACE_EXISTING);
                    else Files.deleteIfExists(dst.toPath());
                }
            } catch (IOException error) {
                throw new IllegalStateException("Cannot prepare isolated test profile", error);
            }
            return new String[]{test, scratch.getAbsolutePath()};
        }
        return new String[0];
    }

    @Override
    protected void onDestroy() {
        // LS3D, the guest address reservation and the Win32 state live for one process.
        boolean closing = isFinishing() && lock != null;
        super.onDestroy();
        if (closing) Process.killProcess(Process.myPid());
    }
}
