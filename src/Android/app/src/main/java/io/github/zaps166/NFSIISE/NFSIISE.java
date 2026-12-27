package io.github.zaps166.NFSIISE;

import android.os.Bundle;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

public class NFSIISE extends SDLActivity {
    private static final String[] BUNDLED_TEXT_FILES = {
        "text.eng", "text.fre", "text.ger", "text.ita", "text.spa", "text.swe"
    };

    private static volatile boolean sGameRunning = false;

    public static boolean isGameRunning() {
        return sGameRunning;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (!mBrokenLibraries) {
            installBundledTranslations();
            sGameRunning = true;
        }
    }

    @Override
    protected void onDestroy() {
        sGameRunning = false;
        super.onDestroy();
    }

    private void installBundledTranslations() {
        final File targetRoot = getExternalFilesDir(null);
        if (targetRoot == null || (!targetRoot.isDirectory() && !targetRoot.mkdirs())) {
            Log.w("NFSIISE", "Cannot access the game data directory for bundled translations.");
            return;
        }
        final byte[] buffer = new byte[16 * 1024];
        for (String name : BUNDLED_TEXT_FILES) {
            final File destination = new File(targetRoot, name);
            try (InputStream input = getAssets().open(name);
                 OutputStream output = new FileOutputStream(destination)) {
                int count;
                while ((count = input.read(buffer)) != -1) {
                    output.write(buffer, 0, count);
                }
            } catch (IOException exception) {
                Log.w("NFSIISE", "Cannot install bundled translation " + name, exception);
            }
        }
    }
}
