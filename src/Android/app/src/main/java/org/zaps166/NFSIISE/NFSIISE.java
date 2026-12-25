package org.zaps166.NFSIISE;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.os.Bundle;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

public class NFSIISE extends SDLActivity {
    public static final String ACTION_TOGGLE_WIDESCREEN = "org.zaps166.NFSIISE.action.TOGGLE_WIDESCREEN";
    private static final int DISPLAY_MODE_WIDESCREEN = 3;

    private static volatile boolean sGameRunning = false;

    public static boolean isGameRunning() {
        return sGameRunning;
    }

    private static native int nativeToggleWidescreen();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (!mBrokenLibraries) {
            sGameRunning = true;
        }
        handleStartupIntent(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        if (intent != null) {
            setIntent(intent);
        }
        if (consumeToggleIntent(intent)) {
            new AlertDialog.Builder(this)
                .setTitle(R.string.widescreen_title)
                .setMessage(R.string.widescreen_close_game)
                .setCancelable(false)
                .setPositiveButton(android.R.string.ok, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                    }
                })
                .show();
        }
    }

    @Override
    protected void onDestroy() {
        sGameRunning = false;
        super.onDestroy();
    }

    private void handleStartupIntent(Intent intent) {
        if (!consumeToggleIntent(intent) || mBrokenLibraries) {
            return;
        }
        final int mode = nativeToggleWidescreen();
        if (mode < 0) {
            Toast.makeText(this, R.string.widescreen_failed, Toast.LENGTH_SHORT).show();
        } else if (mode == DISPLAY_MODE_WIDESCREEN) {
            Toast.makeText(this, R.string.widescreen_on, Toast.LENGTH_SHORT).show();
        } else {
            Toast.makeText(this, R.string.widescreen_off, Toast.LENGTH_SHORT).show();
        }
    }

    private static boolean consumeToggleIntent(Intent intent) {
        if (intent == null || !ACTION_TOGGLE_WIDESCREEN.equals(intent.getAction())) {
            return false;
        }
        intent.setAction(null);
        return true;
    }
}
