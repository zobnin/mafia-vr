package io.github.thefamilia.quest;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONException;

import java.io.*;
import java.util.Arrays;

/** Lives in :installer. Only a resumed panel may launch VR or show system confirmation. */
final class AppUpdate {
    private static final int CHECK_MS = 2500;
    private static final String TAG = "FamiliaUpdate";
    enum Phase { CHECKING, OFFER, DOWNLOADING, INSTALLING, FAILED, CONTINUE }
    static AppUpdate current;

    private final Context app;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Runnable timeout = () -> checked(null);
    private Thread worker;
    private Intent confirmation;
    private int sessionId = -1;
    private PackageInfo installed;
    Runnable refresh;
    Phase phase = Phase.CHECKING;
    GitHubRelease release;
    int percent;

    AppUpdate(Context context) {
        app = context.getApplicationContext();
        ui.postDelayed(timeout, CHECK_MS);
        worker = new Thread(() -> {
            GitHubRelease found = null;
            try {
                found = check();
            } catch (IOException | JSONException | PackageManager.NameNotFoundException | RuntimeException e) {
                Log.i(TAG, "Skipping update check: " + e);
            }
            GitHubRelease result = found;
            ui.post(() -> checked(result));
        }, "CheckFamiliaUpdate");
        worker.start();
    }

    private GitHubRelease check() throws IOException, JSONException, PackageManager.NameNotFoundException {
        // Reopening the launcher while the game is paused should resume the existing game.
        try (FileOutputStream lock = GameStorage.acquire(app)) {
            if (lock == null) return null;
        }
        // A process killed during download may have left a partial APK behind.
        File[] stale = app.getCacheDir().listFiles((dir, name) -> name.startsWith("familia-update-") && name.endsWith(".apk"));
        if (stale != null) for (File file : stale) file.delete();
        installed = app.getPackageManager().getPackageInfo(app.getPackageName(), PackageManager.GET_SIGNING_CERTIFICATES);
        String skipped = app.getSharedPreferences("updates", Context.MODE_PRIVATE).getString("skipped", "");
        return GitHubRelease.latest(installed.versionName, skipped, CHECK_MS);
    }

    private void checked(GitHubRelease result) {
        if (phase != Phase.CHECKING) return;
        ui.removeCallbacks(timeout);
        release = result;
        show(result == null ? Phase.CONTINUE : Phase.OFFER);
    }

    private void show(Phase next) {
        phase = next;
        if (refresh != null) refresh.run();
    }

    void dismiss(boolean skipVersion) {
        if (phase == Phase.INSTALLING) {
            if (sessionId < 0) return;
            abandon();
        }
        if (skipVersion && phase == Phase.OFFER)
            app.getSharedPreferences("updates", Context.MODE_PRIVATE).edit().putString("skipped", release.version).apply();
        ui.removeCallbacks(timeout);
        worker.interrupt();
        show(Phase.CONTINUE);
    }

    void download() {
        if (phase != Phase.OFFER) return;
        show(Phase.DOWNLOADING);
        worker = new Thread(() -> {
            File apk = null;
            try {
                apk = File.createTempFile("familia-update-", ".apk", app.getCacheDir());
                release.download(apk, value -> ui.post(() -> {
                    if (phase != Phase.DOWNLOADING) return;
                    percent = value;
                    show(Phase.DOWNLOADING);
                }));
                verify(apk);
                File ready = apk;
                ui.post(() -> install(ready));
            } catch (IOException | RuntimeException e) {
                if (apk != null) apk.delete();
                ui.post(() -> {
                    if (phase == Phase.DOWNLOADING) fail(e);
                });
            }
        }, "DownloadFamiliaUpdate");
        worker.start();
    }

    private void verify(File apk) throws IOException {
        PackageInfo candidate = app.getPackageManager().getPackageArchiveInfo(
                apk.getPath(), PackageManager.GET_SIGNING_CERTIFICATES);
        if (candidate == null || !app.getPackageName().equals(candidate.packageName)
                || !release.version.equals(candidate.versionName)
                || candidate.getLongVersionCode() <= installed.getLongVersionCode()
                || candidate.signingInfo == null || installed.signingInfo == null
                || !Arrays.equals(candidate.signingInfo.getApkContentsSigners(), installed.signingInfo.getApkContentsSigners()))
            throw new IOException("Unexpected APK package, version or signer");
    }

    private void install(File apk) {
        if (phase != Phase.DOWNLOADING) {
            apk.delete();
            return;
        }
        show(Phase.INSTALLING);
        new Thread(() -> {
            try (FileOutputStream lock = GameStorage.acquire(app)) {
                if (lock == null) throw new IOException("Game is running");
                stage(apk);
            } catch (IOException | RuntimeException e) {
                ui.post(() -> fail(e));
            } finally {
                apk.delete();
            }
        }, "InstallFamiliaUpdate").start();
    }

    private void stage(File apk) throws IOException {
        PackageInstaller installer = app.getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        params.setAppPackageName(app.getPackageName());
        params.setSize(apk.length());
        params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED);
        int id = installer.createSession(params);
        try (PackageInstaller.Session session = installer.openSession(id)) {
            try (InputStream in = new FileInputStream(apk); OutputStream out = session.openWrite("base.apk", 0, apk.length())) {
                byte[] buffer = new byte[64 * 1024];
                for (int n; (n = in.read(buffer)) != -1;) out.write(buffer, 0, n);
                session.fsync(out);
            }
            // Only the system gets the mutable callback. The receiver is private to this app.
            Intent result = new Intent(app, InstallResult.class);
            PendingIntent status = PendingIntent.getBroadcast(app, id, result, PendingIntent.FLAG_MUTABLE);
            ui.post(() -> {
                sessionId = id;
                show(Phase.INSTALLING);
            });
            session.commit(status.getIntentSender());
        } catch (IOException | RuntimeException e) {
            installer.abandonSession(id);
            throw e;
        }
    }

    boolean staging() {
        return phase == Phase.INSTALLING && sessionId < 0;
    }

    private void abandon() {
        try {
            app.getPackageManager().getPackageInstaller().abandonSession(sessionId);
        } catch (RuntimeException e) {
            Log.i(TAG, "Could not abandon install session: " + e);
        }
    }

    public static final class InstallResult extends BroadcastReceiver {
        @Override public void onReceive(Context context, Intent intent) {
            if (current == null || current.phase != Phase.INSTALLING ||
                    intent.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -1) != current.sessionId) return;
            int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                current.confirmation = intent.getParcelableExtra(Intent.EXTRA_INTENT, Intent.class);
                if (current.confirmation != null) {
                    current.show(Phase.INSTALLING);
                    return;
                }
            } else if (status == PackageInstaller.STATUS_SUCCESS || status == PackageInstaller.STATUS_FAILURE_ABORTED) {
                current.show(Phase.CONTINUE);
                return;
            }
            current.fail(new IOException("Install status " + status + ": " +
                    intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE)));
        }
    }

    void confirm(Activity panel) {
        if (confirmation == null) return;
        Intent intent = confirmation;
        confirmation = null;
        try {
            panel.startActivity(intent);
        } catch (RuntimeException e) {
            abandon();
            fail(e);
        }
    }

    private void fail(Exception e) {
        Log.w(TAG, "Update failed", e);
        show(Phase.FAILED);
    }
}
