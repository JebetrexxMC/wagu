package com.thirtyfoxmc.gta3aml;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.os.Bundle;
import android.os.StatFs;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

/** First run: copies the OBB bundled in the APK to Android/obb/com.rockstar.gta3/, then starts the game.
 *  Every start: installs the mods bundled at assets/gta3aml/mods/ into Android/data/com.rockstar.gta3/mods/
 *  (AML's mods folder) if they are missing. A mod the user turned off (name.so.off) or deleted on purpose
 *  (each bundled mod is installed only once, see mods/.gta3aml_installed) is left alone. */
public class ObbSetup extends Activity {
    static final String NAME = "main.5.com.rockstar.gta3.obb";
    static final long SIZE = 1304295404L;
    static final String ASSET = "gta3aml/" + NAME;
    TextView text;
    ProgressBar bar;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        Immersive.apply(this);
        installMods();
        File dir = getObbDir();
        final File obb = new File(dir, NAME);
        if (obb.isFile() && obb.length() == SIZE) { startGame(); return; }

        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER);
        l.setBackgroundColor(Color.BLACK);
        l.setPadding(60, 60, 60, 60);
        text = new TextView(this);
        text.setTextColor(Color.WHITE);
        text.setTextSize(18);
        text.setGravity(Gravity.CENTER);
        text.setText("GTA III AML\nInstalling game data (first start only)...");
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        l.addView(text);
        l.addView(bar, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        setContentView(l);

        dir.mkdirs();
        long free = new StatFs(dir.getAbsolutePath()).getAvailableBytes();
        if (free < SIZE + 50L * 1024 * 1024) {
            text.setText("Not enough free space.\nNeed about 1.4 GB free, have " + (free / (1024 * 1024)) + " MB.\nFree some space and open the game again.");
            return;
        }
        new Thread(new Runnable() { public void run() { copy(obb); } }).start();
    }

    void copy(File obb) {
        File tmp = new File(obb.getPath() + ".part");
        try (InputStream in = getAssets().open(ASSET); FileOutputStream out = new FileOutputStream(tmp)) {
            byte[] buf = new byte[1 << 20];
            long done = 0; int n, last = -1;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
                done += n;
                final int p = (int) (done * 1000 / SIZE);
                if (p != last) { last = p; final long mb = done >> 20;
                    runOnUiThread(new Runnable() { public void run() {
                        bar.setProgress(p);
                        text.setText("GTA III AML\nInstalling game data (first start only)...\n" + mb + " / " + (SIZE >> 20) + " MB");
                    } });
                }
            }
            out.getFD().sync();
        } catch (final Exception e) {
            tmp.delete();
            runOnUiThread(new Runnable() { public void run() { text.setText("Copy failed: " + e + "\nOpen the game again to retry."); } });
            return;
        }
        if (tmp.length() != SIZE || !tmp.renameTo(obb)) {
            tmp.delete();
            runOnUiThread(new Runnable() { public void run() { text.setText("Copy failed (size check). Open the game again to retry."); } });
            return;
        }
        runOnUiThread(new Runnable() { public void run() { startGame(); } });
    }

    void installMods() {
        try {
            String[] list = getAssets().list("gta3aml/mods");
            if (list == null || list.length == 0) return;
            File ext = getExternalFilesDir(null);
            if (ext == null) return;
            File mods = new File(ext.getParentFile(), "mods");
            mods.mkdirs();
            File done = new File(mods, ".gta3aml_installed");
            String had = "";
            if (done.isFile()) { byte[] d = new byte[(int) done.length()]; java.io.FileInputStream f = new java.io.FileInputStream(done); f.read(d); f.close(); had = new String(d, "UTF-8"); }
            StringBuilder now = new StringBuilder(had);
            for (String name : list) {
                if (!name.endsWith(".so")) continue;
                File dst = new File(mods, name);
                boolean installedBefore = ("\n" + had).contains("\n" + name + "\n");
                if (dst.exists() || new File(mods, name + ".off").exists() || installedBefore) continue;  // keep the user's choice
                File tmp = new File(mods, name + ".part");
                try (InputStream in = getAssets().open("gta3aml/mods/" + name); FileOutputStream out = new FileOutputStream(tmp)) {
                    byte[] buf = new byte[1 << 16]; int n;
                    while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                }
                if (tmp.renameTo(dst)) now.append(name).append('\n'); else tmp.delete();
            }
            FileOutputStream o = new FileOutputStream(done); o.write(now.toString().getBytes("UTF-8")); o.close();
        } catch (Exception ignored) { }
    }

    void startGame() {
        Intent i = new Intent();
        i.setClassName(getPackageName(), "com.rockstar.gta3.GTA3");
        startActivity(i);
        finish();
    }
}
