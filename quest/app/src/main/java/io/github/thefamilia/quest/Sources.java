package io.github.thefamilia.quest;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;

import java.io.*;
import java.util.*;

/** Only the selected document tree or this app's USB inbox needs to be readable. */
final class Sources {
    private static InputStream open(ContentResolver resolver, Uri uri) throws IOException {
        if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) throw new IOException();
        InputStream stream = resolver.openInputStream(uri);
        if (stream == null) throw new FileNotFoundException();
        return stream;
    }

    static GameImport.Input document(ContentResolver resolver, Uri uri, boolean tree) {
        return job -> {
            if (tree) {
                list(job, resolver, uri, DocumentsContract.getTreeDocumentId(uri), "");
            } else {
                job.archive(open(resolver, uri));
            }
        };
    }

    private static void list(GameImport job, ContentResolver resolver, Uri tree, String parent,
                             String prefix) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent);
        String[] projection = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE};
        try (Cursor cursor = resolver.query(children, projection, null, null, null)) {
            if (cursor == null) throw new IOException();
            while (cursor.moveToNext()) {
                String id = cursor.getString(0), name = cursor.getString(1);
                if (id == null || name == null || name.contains("/") || name.contains("\\")) continue;
                String path = prefix + name;
                if (Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                    if (job.enter(path)) list(job, resolver, tree, id, path + "/");
                } else {
                    Uri uri = DocumentsContract.buildDocumentUriUsingTree(tree, id);
                    job.add(path, () -> open(resolver, uri));
                }
            }
        }
    }

    static List<File> inbox(File dir) {
        List<File> result = new ArrayList<>();
        File[] children = dir == null ? null : dir.listFiles();
        if (children == null) return result;
        boolean loose = false;
        for (File child : children) {
            String name = GameFiles.key(child.getName());
            if (name.equals("a1.dta")) loose = true;
            else if ((child.isDirectory() && !name.equals("sounds") && !name.startsWith(".")) ||
                    name.endsWith(".zip")) result.add(child);
        }
        result.sort(Comparator.comparing(File::getName, String.CASE_INSENSITIVE_ORDER));
        if (loose) result.add(0, dir);
        return result;
    }
}
