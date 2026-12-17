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

/** First run: copies the OBB bundled in the APK to Android/obb/com.rockstar.gta3/, then starts the game. */
public class ObbSetup extends Activity {
    static final String NAME = "main.5.com.rockstar.gta3.obb";
    static final long SIZE = 1304295404L;
    static final String ASSET = "gta3aml/" + NAME;
    TextView text;
    ProgressBar bar;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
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

    void startGame() {
        Intent i = new Intent();
        i.setClassName(getPackageName(), "com.rockstar.gta3.GTA3");
        startActivity(i);
        finish();
    }
}
