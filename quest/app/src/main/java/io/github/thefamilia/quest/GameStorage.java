package io.github.thefamilia.quest;

import android.content.Context;
import java.io.*;

final class GameStorage {
    static GameFiles manifest(Context context) throws IOException {
        try (InputStream modules = context.getAssets().open("modules.json");
             InputStream steam = context.getAssets().open("steam.json")) {
            return new GameFiles(modules, steam);
        }
    }

    // The game and the installation panel run in separate Android processes.
    static FileOutputStream acquire(Context context) throws IOException {
        FileOutputStream stream = context.openFileOutput("game.lock", Context.MODE_APPEND);
        try {
            if (stream.getChannel().tryLock() != null) return stream;
        } catch (IOException | RuntimeException e) {
            stream.close();
            throw e;
        }
        stream.close();
        return null;
    }
}
