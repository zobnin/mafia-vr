package io.github.thefamilia.quest;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.text.format.Formatter;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;
import android.widget.*;

import java.io.*;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipException;

public final class InstallerActivity extends Activity {
    static final String SHOW_INSTALLER = "showInstaller";
    private static final int FILE = 1, DIRECTORY = 2;
    private File base, inbox;
    private boolean installed;
    private long required = 0;
    private GameImport.Input picked;
    private TextView title, message, space, hint;
    private ProgressBar progress;
    private LinearLayout files;
    private Button play, cancel;
    private final Runnable refresh = this::render;
    private final Runnable updateRefresh = this::renderUpdate;

    // Survive panel recreation and temporary switches to the system picker.
    // The worker holds the application context only, never the activity.
    private static final class Job implements GameImport.Progress {
        enum Phase { CHECKING, COPYING, CANCELLED, COMMITTING, FINISHED }
        volatile Phase phase;
        String file = "", result;
        long done, total;
        boolean installed, autoStart, resumeGame;
        long required;

        Job(boolean importing) { phase = importing ? Phase.COPYING : Phase.CHECKING; }

        synchronized void cancel() {
            if (phase == Phase.COPYING) phase = Phase.CANCELLED;
        }

        @Override public synchronized void beginCommit() throws IOException {
            if (phase == Phase.CANCELLED) throw new InterruptedIOException();
            phase = Phase.COMMITTING;
        }

        @Override public synchronized void update(String name, long bytes, long total) throws IOException {
            if (phase == Phase.CANCELLED) throw new InterruptedIOException();
            file = name;
            this.total = total;
            done = bytes;
        }
    }
    private static Job job;

    @Override protected void attachBaseContext(Context base) {
        super.attachBaseContext(base);
        // Keep Android's Cancel label and file sizes in English in the launcher only.
        Configuration config = new Configuration();
        config.setLocale(Locale.ENGLISH);
        applyOverrideConfiguration(config);
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        base = getExternalFilesDir(null);
        File[] media = getExternalMediaDirs();
        if (media.length > 0 && media[0] != null) {
            File dir = new File(media[0], "Import");
            if (dir.isDirectory() || dir.mkdirs()) inbox = dir;
        }
        if (state == null && job == null && AppUpdate.current == null && base != null
                && !getIntent().getBooleanExtra(SHOW_INSTALLER, false)) {
            AppUpdate.current = new AppUpdate(this);
        }
        setContentView(R.layout.installer);
        title = findViewById(R.id.title);
        message = findViewById(R.id.message);
        progress = findViewById(R.id.progress);
        space = findViewById(R.id.space);
        files = findViewById(R.id.files);
        hint = findViewById(R.id.hint);
        play = findViewById(R.id.play);
        cancel = findViewById(R.id.cancel);
        play.setOnClickListener(view -> launch());
        cancel.setOnClickListener(view -> {
            if (job != null) job.cancel();
        });
        findViewById(R.id.file).setOnClickListener(view -> pick(FILE));
        findViewById(R.id.folder).setOnClickListener(view -> pick(DIRECTORY));
        AppUpdate update = AppUpdate.current;
        if (update != null) {
            findViewById(R.id.update).setOnClickListener(view -> update.download());
            findViewById(R.id.later).setOnClickListener(view -> update.dismiss(false));
            findViewById(R.id.skip).setOnClickListener(view -> update.dismiss(true));
        } else if (job == null && base != null) start(null);
    }

    private void launch() {
        Intent game = new Intent(this, GameActivity.class).setAction(Intent.ACTION_MAIN)
                .putExtra(GameActivity.CHECKED, true)
                .addCategory("com.oculus.intent.category.VR").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(game);
        finishAndRemoveTask();
    }

    private void pick(int request) {
        Intent picker = new Intent(request == FILE ? Intent.ACTION_OPEN_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT_TREE);
        if (request == FILE) picker.setType("*/*").addCategory(Intent.CATEGORY_OPENABLE);
        picker.putExtra(DocumentsContract.EXTRA_INITIAL_URI, DocumentsContract.buildDocumentUri(
                "com.android.externalstorage.documents", "primary:Download"));
        try {
            startActivityForResult(picker, request);
        } catch (ActivityNotFoundException | SecurityException e) {
            message.setVisibility(View.VISIBLE);
            message.setText(R.string.no_picker);
        }
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result == RESULT_OK && data != null && data.getData() != null &&
                (request == FILE || request == DIRECTORY)) {
            GameImport.Input input = Sources.document(getApplicationContext().getContentResolver(),
                    data.getData(), request == DIRECTORY);
            // Activity recreation can overlap the initial installation check.
            if (job != null) picked = input;
            else confirm(input);
        }
    }

    private void confirm(GameImport.Input input) {
        if (job != null || base == null) return;
        if (!new File(base, "data").exists()) {
            start(input);
            return;
        }
        new AlertDialog.Builder(this).setTitle(R.string.replace).setMessage(R.string.preserve)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.install, (dialog, which) -> start(input)).show();
    }

    private void start(GameImport.Input input) {
        if (job != null) return;
        Job current = job = new Job(input != null);
        Context context = getApplicationContext();
        File root = base;
        new Thread(() -> {
            try (FileOutputStream lock = GameStorage.acquire(context)) {
                if (lock == null) {
                    if (input == null) current.resumeGame = true;
                    else current.result = context.getString(R.string.busy);
                    return;
                }
                GameFiles catalog = GameStorage.manifest(context);
                current.required = catalog.bytes + GameImport.RESERVE;
                GameImport importer = new GameImport(root, catalog, current);
                File live = new File(root, "data");
                if (input == null) {
                    importer.recover();
                    if (!live.exists()) return;
                    catalog.check(live);
                    current.installed = current.autoStart = true;
                } else {
                    try {
                        importer.install(input);
                        current.installed = true;
                        current.result = context.getString(R.string.complete);
                    } finally {
                        if (!current.installed) {
                            try {
                                catalog.check(live);
                                current.installed = true;
                            } catch (IOException ignored) {}
                        }
                    }
                }
            } catch (GameImport.Failure e) {
                switch (e.reason) {
                    case SPACE: current.result = context.getString(R.string.nospace); break;
                    case INVALID: current.result = context.getString(R.string.wrong, e.getMessage()); break;
                    case MISSING: current.result = context.getString(R.string.missing, e.getMessage()); break;
                    case AMBIGUOUS: current.result = context.getString(R.string.ambiguous); break;
                    case ZIP: current.result = context.getString(R.string.zip); break;
                }
            } catch (IOException | RuntimeException e) {
                boolean cancelled = current.phase == Job.Phase.CANCELLED;
                if (!cancelled) Log.w("FamiliaImport", "Import failed", e);
                current.result = context.getString(cancelled ? R.string.cancelled :
                        e instanceof ZipException || e instanceof EOFException ? R.string.zip : R.string.failed);
            } finally {
                synchronized (current) { current.phase = Job.Phase.FINISHED; }
            }
        }, "FamiliaImport").start();
        render();
    }

    @Override protected void onResume() {
        super.onResume();
        if (AppUpdate.current != null) {
            AppUpdate.current.refresh = updateRefresh;
            renderUpdate();
        } else render();
    }

    @Override protected void onPause() {
        message.removeCallbacks(refresh);
        if (AppUpdate.current != null && AppUpdate.current.refresh == updateRefresh) AppUpdate.current.refresh = null;
        super.onPause();
    }

    @Override public void onBackPressed() {
        if (AppUpdate.current != null) AppUpdate.current.dismiss(false);
        else if (job != null) job.cancel();
        else super.onBackPressed();
    }

    private String size(long bytes) { return Formatter.formatShortFileSize(this, bytes); }

    private void renderUpdate() {
        AppUpdate update = AppUpdate.current;
        if (update.phase == AppUpdate.Phase.CONTINUE) {
            update.refresh = null;
            AppUpdate.current = null;
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            findViewById(R.id.update_actions).setVisibility(View.GONE);
            message.setText("");
            if (base != null) start(null);
            else render();
            return;
        }
        boolean offer = update.phase == AppUpdate.Phase.OFFER;
        boolean download = update.phase == AppUpdate.Phase.DOWNLOADING;
        boolean installing = update.phase == AppUpdate.Phase.INSTALLING;
        if (download || installing) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        findViewById(R.id.choices).setVisibility(View.GONE);
        play.setVisibility(View.GONE);
        cancel.setVisibility(View.GONE);
        findViewById(R.id.update_actions).setVisibility(update.staging() ? View.GONE : View.VISIBLE);
        findViewById(R.id.update).setVisibility(offer ? View.VISIBLE : View.GONE);
        findViewById(R.id.skip).setVisibility(offer ? View.VISIBLE : View.GONE);
        Button later = findViewById(R.id.later);
        later.setText(offer ? R.string.update_later : download || installing ? android.R.string.cancel : R.string.update_continue);
        progress.setVisibility(offer || update.phase == AppUpdate.Phase.FAILED ? View.GONE : View.VISIBLE);
        progress.setIndeterminate(!download);
        progress.setProgress(update.percent);
        title.setText(R.string.update_title);
        switch (update.phase) {
            case CHECKING:
                message.setText(R.string.update_checking);
                break;
            case OFFER:
                message.setText(getString(R.string.update_offer, update.release.version, size(update.release.size)));
                break;
            case DOWNLOADING:
                message.setText(getString(R.string.update_downloading, update.release.version, update.percent));
                break;
            case INSTALLING:
                message.setText(R.string.update_confirm);
                update.confirm(this);
                break;
            case FAILED:
                message.setText(R.string.update_failed);
                break;
        }
    }

    private void render() {
        message.removeCallbacks(refresh);
        boolean running = job != null && job.phase != Job.Phase.FINISHED;
        progress.setVisibility(running ? View.VISIBLE : View.GONE);
        findViewById(R.id.choices).setVisibility(!running && base != null ? View.VISIBLE : View.GONE);
        play.setVisibility(View.GONE);
        cancel.setVisibility(View.GONE);
        message.setVisibility(View.VISIBLE);
        title.setText(R.string.title);
        if (running) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            long done, total;
            String file;
            Job.Phase phase;
            synchronized (job) {
                phase = job.phase;
                done = job.done;
                total = job.total;
                file = job.file;
            }
            int percent = (int)Math.min(99, 100 * done / Math.max(1, total));
            progress.setIndeterminate(done == 0 || phase == Job.Phase.COMMITTING);
            progress.setProgress(percent);
            if (phase == Job.Phase.CANCELLED) message.setText(R.string.cancelling);
            else if (phase == Job.Phase.COMMITTING) message.setText(R.string.finishing);
            else if (file.isEmpty()) message.setText(R.string.scanning);
            else message.setText(getString(R.string.progress, file, percent, size(done), size(total)));
            if (phase == Job.Phase.COPYING) cancel.setVisibility(View.VISIBLE);
            message.postDelayed(refresh, 180);
            return;
        }
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (base == null) {
            message.setText(R.string.failed);
            return;
        }
        if (job != null) {
            message.setText(job.result);
            installed = job.installed;
            required = job.required;
            boolean launch = job.resumeGame || (job.autoStart && picked == null &&
                    !getIntent().getBooleanExtra(SHOW_INSTALLER, false) && Sources.inbox(inbox).isEmpty());
            job = null;
            if (launch) {
                launch();
                return;
            }
        }
        if (message.length() == 0) message.setVisibility(View.GONE);
        if (installed) {
            title.setText(R.string.ready);
            play.setVisibility(View.VISIBLE);
        }
        space.setVisibility(required > 0 ? View.VISIBLE : View.GONE);
        space.setText(getString(R.string.space, size(base.getUsableSpace()), size(required)));
        files.removeAllViews();
        List<File> candidates = Sources.inbox(inbox);
        findViewById(R.id.inbox).setVisibility(candidates.isEmpty() ? View.GONE : View.VISIBLE);
        for (File file : candidates) {
            Button button = new Button(this, null, 0, R.style.ImportButton);
            button.setText(file.getName());
            button.setOnClickListener(view -> confirm(GameImport.local(file)));
            files.addView(button);
        }
        if (inbox != null) hint.setText(getString(R.string.usb, "Android/media/" + getPackageName() + "/Import"));
        if (picked != null) {
            GameImport.Input input = picked;
            picked = null;
            confirm(input);
        }
    }
}
