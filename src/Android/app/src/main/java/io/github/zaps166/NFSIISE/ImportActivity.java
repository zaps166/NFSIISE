package io.github.zaps166.NFSIISE;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.DialogInterface;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public class ImportActivity extends Activity {
    private static final int REQUEST_PICK_ZIP = 1;
    private static final String IMPORT_TEMP_DIR = ".import-tmp";
    private static final String[] BUNDLED_TEXT_FILES = {
        "text.eng", "text.fre", "text.ger", "text.ita", "text.spa", "text.swe"
    };

    private AlertDialog progressDialog;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (NFSIISE.isGameRunning()) {
            showMessageAndFinish(getString(R.string.import_title), getString(R.string.import_close_game));
            return;
        }
        pickZip();
    }

    private void pickZip() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/zip");
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
            "application/zip", "application/x-zip-compressed", "application/octet-stream"
        });
        try {
            startActivityForResult(intent, REQUEST_PICK_ZIP);
        } catch (ActivityNotFoundException exception) {
            showMessageAndFinish(getString(R.string.import_title), getString(R.string.import_no_picker));
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQUEST_PICK_ZIP) {
            return;
        }
        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            finish();
            return;
        }
        importZip(data.getData());
    }

    private void importZip(final Uri uri) {
        progressDialog = new AlertDialog.Builder(this)
            .setTitle(R.string.import_title)
            .setMessage(R.string.importing)
            .setCancelable(false)
            .create();
        progressDialog.show();

        new Thread(new Runnable() {
            @Override
            public void run() {
                String error = null;
                try {
                    importZipFile(uri);
                } catch (Exception exception) {
                    String message = exception.getMessage();
                    error = message != null && !message.isEmpty() ? message : exception.getClass().getSimpleName();
                }
                final String finalError = error;
                runOnUiThread(new Runnable() {
                    @Override
                    public void run() {
                        if (isFinishing() || isDestroyed()) {
                            return;
                        }
                        if (progressDialog != null) {
                            progressDialog.dismiss();
                            progressDialog = null;
                        }
                        if (finalError == null) {
                            Toast.makeText(ImportActivity.this, R.string.import_success, Toast.LENGTH_SHORT).show();
                            startGame();
                            finish();
                        } else {
                            showMessageAndFinish(getString(R.string.import_title),
                                getString(R.string.import_failed, finalError));
                        }
                    }
                });
            }
        }, "NFSIISE-ZipImport").start();
    }

    private void showMessageAndFinish(String title, String message) {
        new AlertDialog.Builder(this)
            .setTitle(title)
            .setMessage(message)
            .setCancelable(false)
            .setPositiveButton(android.R.string.ok, new DialogInterface.OnClickListener() {
                @Override
                public void onClick(DialogInterface dialog, int which) {
                    finish();
                }
            })
            .show();
    }

    private void startGame() {
        Intent intent = new Intent(this, NFSIISE.class);
        intent.setAction(Intent.ACTION_MAIN);
        intent.addCategory(Intent.CATEGORY_LAUNCHER);
        startActivity(intent);
    }

    private void importZipFile(Uri uri) throws IOException {
        File targetRoot = getExternalFilesDir(null);
        if (targetRoot == null || (!targetRoot.isDirectory() && !targetRoot.mkdirs())) {
            throw new IOException(getString(R.string.import_no_storage));
        }

        File staging = new File(targetRoot, IMPORT_TEMP_DIR);
        deleteRecursively(staging);
        if (!staging.mkdirs()) {
            throw new IOException(getString(R.string.import_no_storage));
        }

        try {
            final String stagingPath = staging.getCanonicalPath();
            final InputStream rawInput = getContentResolver().openInputStream(uri);
            if (rawInput == null) {
                throw new IOException(getString(R.string.import_open_failed));
            }
            try (InputStream input = rawInput;
                 ZipInputStream zip = new ZipInputStream(input, StandardCharsets.UTF_8)) {
                final byte[] buffer = new byte[64 * 1024];
                ZipEntry entry;
                while ((entry = zip.getNextEntry()) != null) {
                    final String entryName = entry.getName();
                    final String normalized = normalizeEntryName(entryName);
                    if (normalized == null) {
                        throw new IOException(getString(R.string.import_invalid_zip));
                    }
                    if (normalized.isEmpty()) {
                        zip.closeEntry();
                        continue;
                    }
                    if (normalized.equals(IMPORT_TEMP_DIR) || normalized.startsWith(IMPORT_TEMP_DIR + "/")) {
                        throw new IOException(getString(R.string.import_invalid_zip));
                    }
                    if (isBundledTextFile(normalized)) {
                        zip.closeEntry();
                        continue;
                    }

                    final File destination = new File(staging, normalized);
                    final String destinationPath = destination.getCanonicalPath();
                    if (!destinationPath.startsWith(stagingPath + File.separator)) {
                        throw new IOException(getString(R.string.import_invalid_zip));
                    }

                    final boolean directory = entry.isDirectory() || entryName.endsWith("/") || entryName.endsWith("\\");
                    if (directory) {
                        if (!destination.isDirectory() && !destination.mkdirs()) {
                            throw new IOException(getString(R.string.import_no_storage));
                        }
                    } else {
                        final File parent = destination.getParentFile();
                        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
                            throw new IOException(getString(R.string.import_no_storage));
                        }
                        try (OutputStream output = new FileOutputStream(destination)) {
                            int count;
                            while ((count = zip.read(buffer)) != -1) {
                                output.write(buffer, 0, count);
                            }
                        }
                    }
                    zip.closeEntry();
                }
            }

            validateImportedData(staging);
            replaceWithImportedData(targetRoot, staging);
        } finally {
            deleteRecursively(staging);
        }
    }

    private static String normalizeEntryName(String name) {
        if (name == null) {
            return null;
        }
        final String normalized = name.replace('\\', '/');
        if (normalized.startsWith("/")) {
            return null;
        }
        final StringBuilder builder = new StringBuilder(normalized.length());
        for (String part : normalized.split("/")) {
            if (part.isEmpty() || part.equals(".")) {
                continue;
            }
            if (part.equals("..")) {
                return null;
            }
            if (builder.length() > 0) {
                builder.append('/');
            }
            builder.append(part);
        }
        return builder.toString();
    }

    private void validateImportedData(File root) throws IOException {
        final File gamedata = findChildIgnoreCase(root, "gamedata");
        final File fedata = findChildIgnoreCase(root, "fedata");
        final File pc = fedata == null ? null : findChildIgnoreCase(fedata, "pc");
        if (gamedata == null || !gamedata.isDirectory() || pc == null || !pc.isDirectory()) {
            throw new IOException(getString(R.string.import_missing_files));
        }
    }

    private static boolean isBundledTextFile(String name) {
        for (String textFile : BUNDLED_TEXT_FILES) {
            if (textFile.equalsIgnoreCase(name)) {
                return true;
            }
        }
        return false;
    }

    private void replaceWithImportedData(File targetRoot, File staging) throws IOException {
        final File[] existing = targetRoot.listFiles();
        if (existing != null) {
            for (File old : existing) {
                if (old.getName().equals(IMPORT_TEMP_DIR)) {
                    continue;
                }
                if (!deleteRecursively(old) && old.exists()) {
                    throw new IOException(getString(R.string.import_delete_failed));
                }
            }
        }
        final File[] entries = staging.listFiles();
        if (entries == null) {
            throw new IOException(getString(R.string.import_no_storage));
        }
        for (File source : entries) {
            final File destination = new File(targetRoot, source.getName());
            if (!source.renameTo(destination)) {
                copyRecursively(source, destination);
                deleteRecursively(source);
            }
        }
    }

    private static File findChildIgnoreCase(File directory, String name) {
        final File exact = new File(directory, name);
        if (exact.exists()) {
            return exact;
        }
        final File[] children = directory.listFiles();
        if (children != null) {
            for (File child : children) {
                if (child.getName().equalsIgnoreCase(name)) {
                    return child;
                }
            }
        }
        return null;
    }

    private static void copyRecursively(File source, File destination) throws IOException {
        if (source.isDirectory()) {
            if (!destination.isDirectory() && !destination.mkdirs()) {
                throw new IOException("Cannot create directory: " + destination.getPath());
            }
            final File[] children = source.listFiles();
            if (children != null) {
                for (File child : children) {
                    copyRecursively(child, new File(destination, child.getName()));
                }
            }
            return;
        }
        final File parent = destination.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
            throw new IOException("Cannot create directory: " + parent.getPath());
        }
        try (InputStream input = new FileInputStream(source);
             OutputStream output = new FileOutputStream(destination)) {
            final byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = input.read(buffer)) != -1) {
                output.write(buffer, 0, count);
            }
        }
    }

    private static boolean deleteRecursively(File file) {
        if (file == null || !file.exists()) {
            return true;
        }
        if (file.isDirectory()) {
            final File[] children = file.listFiles();
            if (children != null) {
                for (File child : children) {
                    deleteRecursively(child);
                }
            }
        }
        return file.delete();
    }
}
