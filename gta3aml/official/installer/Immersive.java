package com.thirtyfoxmc.gta3aml;

import android.app.Activity;
import android.os.Build;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

/**
 * GTA III AML 1.2: real fullscreen on every phone.
 * - draws under the camera cutout / notch (layoutInDisplayCutoutMode = SHORT_EDGES / ALWAYS) so no side black bar
 * - hides the status and navigation bars (Android 11+ WindowInsetsController, older: immersive sticky flags)
 * - hides them again after the user swipes them in, the keyboard closes, or the game gets focus back
 * Reflection only: the APK is built against API 26.
 */
public final class Immersive {
    private static final int FLAGS = 0x1706; // LAYOUT_STABLE | LAYOUT_HIDE_NAVIGATION | LAYOUT_FULLSCREEN | HIDE_NAVIGATION | FULLSCREEN | IMMERSIVE_STICKY
    private static boolean listening = false;

    /** Safe from any thread: the work runs on the UI thread. */
    public static void apply(final Activity a) {
        if (a == null) return;
        try { a.runOnUiThread(new Runnable() { @Override public void run() { applyNow(a); } }); } catch (Throwable ignored) { }
    }

    static void applyNow(final Activity a) {
        try {
            final Window w = a.getWindow();
            if (w == null) return;
            w.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
            w.clearFlags(0x800); // FLAG_FORCE_NOT_FULLSCREEN
            if (Build.VERSION.SDK_INT >= 28) {
                try {
                    WindowManager.LayoutParams lp = w.getAttributes();
                    int mode = Build.VERSION.SDK_INT >= 30 ? 3 : 1; // ALWAYS : SHORT_EDGES
                    java.lang.reflect.Field f = WindowManager.LayoutParams.class.getField("layoutInDisplayCutoutMode");
                    if (f.getInt(lp) != mode) { f.setInt(lp, mode); w.setAttributes(lp); }
                } catch (Throwable ignored) { }
            }
            if (Build.VERSION.SDK_INT >= 30) {
                try {
                    w.getClass().getMethod("setDecorFitsSystemWindows", boolean.class).invoke(w, false);
                    Object c = Window.class.getMethod("getInsetsController").invoke(w);
                    if (c != null) {
                        Class<?> wic = Class.forName("android.view.WindowInsetsController");
                        Class<?> type = Class.forName("android.view.WindowInsets$Type");
                        int bars = (Integer) type.getMethod("statusBars").invoke(null) | (Integer) type.getMethod("navigationBars").invoke(null);
                        wic.getMethod("setSystemBarsBehavior", int.class).invoke(c, 2); // BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                        wic.getMethod("hide", int.class).invoke(c, bars);
                    }
                } catch (Throwable ignored) { }
            }
            final View d = w.getDecorView();
            if (d != null) {
                d.setSystemUiVisibility(FLAGS);
                if (!listening) {
                    listening = true;
                    d.setOnSystemUiVisibilityChangeListener(new View.OnSystemUiVisibilityChangeListener() {
                        @Override public void onSystemUiVisibilityChange(int v) {
                            if ((v & 0x6) != 0x6) d.postDelayed(new Runnable() { @Override public void run() { apply(a); } }, 2000);
                        }
                    });
                }
            }
        } catch (Throwable ignored) { }
    }
}
