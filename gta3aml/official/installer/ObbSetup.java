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

/** The launcher of both GTA III AML APKs (1.3).
 *  Full APK, first run: copies the OBB bundled in the APK to Android/obb/com.rockstar.gta3/, then starts the game.
 *  Small APK (no OBB inside), 1.3.8: downloads the OBB from GitHub (release gta3-data) into Android/obb/com.rockstar.gta3/
 *  with a progress bar; a stopped download goes on where it stopped (HTTP Range on the .part file).
 *  Every start: installs the mods bundled at assets/gta3aml/mods/ (libGTA3Starter.so, libMP32.so) into
 *  Android/data/com.rockstar.gta3/mods/ (AML's mods folder). A mod the user turned off (name.so.off) is left alone.
 *  A mod deleted on purpose stays deleted until the APK brings a different build of it (mods/.gta3aml_installed
 *  keeps name + size); a new build replaces the old file (so an update of the APK updates MP too). */
public class ObbSetup extends Activity {
    static final String NAME = "main.5.com.rockstar.gta3.obb";
    static final long SIZE = 1304295404L;
    static final String ASSET = "gta3aml/" + NAME;
    static final String URL = "https://github.com/JebetrexxMC/wagu/releases/download/gta3-data/" + NAME;
    TextView text;
    ProgressBar bar;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        Immersive.apply(this);
        installMods();
        File dir = getObbDir();
        final File obb = new File(dir, NAME);
        if (obb.isFile() && obb.length() == SIZE) { startGame(); return; }
        final boolean bundled = hasBundledObb();   // false = the small APK: download it from GitHub

        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER);
        l.setBackgroundColor(Color.BLACK);
        l.setPadding(60, 60, 60, 60);
        text = new TextView(this);
        text.setTextColor(Color.WHITE);
        text.setTextSize(18);
        text.setGravity(Gravity.CENTER);
        text.setText(bundled ? "GTA III AML\nInstalling game data (first start only)..." : "GTA III AML\nDownloading OBB from GitHub (first start only)...\nConnecting...");
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        l.addView(text);
        l.addView(bar, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        setContentView(l);

        dir.mkdirs();
        long free = new StatFs(dir.getAbsolutePath()).getAvailableBytes();
        long have = new File(obb.getPath() + ".part").length();
        if (free < SIZE - have + 50L * 1024 * 1024) {
            text.setText("Not enough free space.\nNeed about 1.4 GB free, have " + (free / (1024 * 1024)) + " MB.\nFree some space and open the game again.");
            return;
        }
        new Thread(new Runnable() { public void run() { if (bundled) copy(obb); else download(obb); } }).start();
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

    void ui(final String t, final int p) {
        runOnUiThread(new Runnable() { public void run() { if (p >= 0) bar.setProgress(p); text.setText(t); } });
    }

    /** 1.3.8: the small APK. Downloads the OBB from GitHub, resumes a stopped download, retries by itself. */
    void download(File obb) {
        File tmp = new File(obb.getPath() + ".part");
        int tries = 0;
        while (true) {
            long done = tmp.isFile() ? tmp.length() : 0;
            if (done > SIZE) { tmp.delete(); done = 0; }
            if (done == SIZE) break;
            java.net.HttpURLConnection c = null;
            try {
                java.net.URL u = new java.net.URL(URL);
                for (int hop = 0; hop < 6; ++hop) {   // github.com -> objects.githubusercontent.com (https -> https)
                    c = (java.net.HttpURLConnection) u.openConnection();
                    c.setInstanceFollowRedirects(false);
                    c.setConnectTimeout(15000); c.setReadTimeout(30000);
                    c.setRequestProperty("User-Agent", "GTA3AML");
                    if (done > 0) c.setRequestProperty("Range", "bytes=" + done + "-");
                    int code = c.getResponseCode();
                    if (code / 100 == 3) { String loc = c.getHeaderField("Location"); c.disconnect(); c = null; if (loc == null) break; u = new java.net.URL(u, loc); continue; }
                    break;
                }
                if (c == null) throw new java.io.IOException("no download link");
                int code = c.getResponseCode();
                if (code == 200 && done > 0) { done = 0; }   // the server sent the whole file: start again
                else if (code != 200 && code != 206) throw new java.io.IOException("HTTP " + code);
                try (InputStream in = c.getInputStream(); FileOutputStream out = new FileOutputStream(tmp, done > 0)) {
                    byte[] buf = new byte[1 << 16];
                    long t0 = System.currentTimeMillis(), d0 = done, lastUi = 0; int n;
                    while ((n = in.read(buf)) > 0) {
                        out.write(buf, 0, n);
                        done += n;
                        long now = System.currentTimeMillis();
                        if (now - lastUi > 250) {
                            lastUi = now;
                            long kbs = (done - d0) / Math.max(1, (now - t0)) ;   // bytes per ms = KB/s
                            ui("GTA III AML\nDownloading OBB from GitHub (first start only)...\n" + (done >> 20) + " / " + (SIZE >> 20) + " MB  (" + kbs + " KB/s)\nKeep the app open. Wi-Fi is best.", (int) (done * 1000 / SIZE));
                        }
                    }
                    out.getFD().sync();
                }
                tries = 0;
            } catch (Exception e) {
                ++tries;
                final long mb = (tmp.length() >> 20);
                ui("GTA III AML\nDownload stopped (" + e.getMessage() + ").\n" + mb + " / " + (SIZE >> 20) + " MB kept.\nTrying again in 5 s... Turn on Wi-Fi or mobile data.", -1);
                try { Thread.sleep(5000); } catch (InterruptedException ie) { return; }
            } finally { if (c != null) c.disconnect(); }
        }
        if (tmp.length() != SIZE || !tmp.renameTo(obb)) {
            tmp.delete();
            ui("Download failed (size check). Open the game again to retry.", -1);
            return;
        }
        runOnUiThread(new Runnable() { public void run() { startGame(); } });
    }

    boolean hasBundledObb() {
        try { String[] l = getAssets().list("gta3aml"); if (l != null) for (String n : l) if (NAME.equals(n)) return true; } catch (Exception ignored) { }
        return false;
    }

    static long assetSize(android.content.res.AssetManager am, String path) {
        try (android.content.res.AssetFileDescriptor fd = am.openFd(path)) { long n = fd.getLength(); if (n >= 0) return n; }   // stored (not compressed) in the APK
        catch (Exception ignored) { }
        try (InputStream in = am.open(path)) { long n = 0; byte[] b = new byte[1 << 16]; int r; while ((r = in.read(b)) > 0) n += r; return n; }
        catch (Exception e) { return -1; }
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
            StringBuilder now = new StringBuilder();
            for (String line : had.split("\n")) { String n = line.contains(":") ? line.substring(0, line.indexOf(':')) : line;
                boolean bundled = false; for (String b : list) if (b.equals(n)) bundled = true;
                if (!line.isEmpty() && !bundled) now.append(line).append('\n'); }   // other names: kept as they were
            for (String name : list) {
                if (!name.endsWith(".so")) continue;
                File dst = new File(mods, name);
                long size = assetSize(getAssets(), "gta3aml/mods/" + name);
                String tag = name + ":" + size;
                boolean sameBefore = ("\n" + had).contains("\n" + tag + "\n");
                boolean off = new File(mods, name + ".off").exists();
                if (off || sameBefore || (dst.exists() && dst.length() == size)) {
                    now.append(tag).append('\n'); continue;   // the user's choice / already this build
                }
                File tmp = new File(mods, name + ".part");
                try (InputStream in = getAssets().open("gta3aml/mods/" + name); FileOutputStream out = new FileOutputStream(tmp)) {
                    byte[] buf = new byte[1 << 16]; int n;
                    while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                }
                if (dst.exists()) dst.delete();
                if (tmp.renameTo(dst)) now.append(tag).append('\n'); else tmp.delete();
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
