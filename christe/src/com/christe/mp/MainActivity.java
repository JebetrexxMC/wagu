package com.christe.mp;

import android.app.Activity;
import android.app.ActivityManager;
import android.database.Cursor;
import android.provider.OpenableColumns;
import android.provider.Settings;
import java.io.FileInputStream;
import java.util.zip.ZipInputStream;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.net.ConnectivityManager;
import android.net.NetworkInfo;
import android.net.Uri;
import android.app.PendingIntent;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.view.View;
import android.view.WindowManager;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileWriter;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.URL;
import java.util.Enumeration;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

// AML Multiplayer (was Christe Multiplayer; package com.christe.mp): a landscape WebView launcher (assets/www) for MP on
// GTA SA (AML, com.rockstargames.gtasa) and Vice City (com.rockstargames.gtavc / ViceLoader).
//  - the games are the ones already installed; they keep reading their own OBB
//    (Android/obb/com.rockstargames.gtasa/main.8 + patch.8), nothing is copied or repacked
//  - the server you pick goes to the game as Intent extras: libMP 5.02.76+ joins it from the title
//    (christe_join = "mp|name|port|host" or "omp|host|port|name", christe_nick = your name)
//  - Vice City: ViceLoader's local bridge (UDP 127.0.0.1:47790 "JOIN <port> <host>\t<pass>")
//  - its own files in Android/data/com.christe.mp/date2 (resources, libs, files, configs, mods, scripts)
//  - one app for both CPUs: arm64-v8a (GTA SA 2.10) or armeabi-v7a (GTA SA 2.00) picked from the device + the game
public class MainActivity extends Activity {
    static final String SA = "com.rockstargames.gtasa", VC = "com.rockstargames.gtavc", VL = "com.thirtyfoxmc.viceloader", MOQ = "com.thirtyfox.moquil";
    static final String[] DATE2_DIRS = { "resources", "libs", "files", "configs", "mods", "scripts", "logs" };
    WebView web;
    SharedPreferences prefs;
    BroadcastReceiver netRx;
    boolean lastOnline = true;

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); installStatus(i); }   // 1.4: edition switch
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("christe", MODE_PRIVATE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        immersive();
        web = new WebView(this);
        web.setBackgroundColor(Color.rgb(7, 8, 12));
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setDatabaseEnabled(true);
        s.setAllowFileAccess(true);
        s.setAllowFileAccessFromFileURLs(true);
        s.setMediaPlaybackRequiresUserGesture(false);
        s.setUserAgentString(s.getUserAgentString() + " AMLMultiplayer/1.3");
        web.addJavascriptInterface(new Bridge(), "Christe");
        web.setWebViewClient(new WebViewClient() {
            @Override public boolean shouldOverrideUrlLoading(WebView v, String url) {
                if (url.startsWith("file:///android_asset/")) return false;
                openLink(url); return true;
            }
        });
        web.setWebChromeClient(new WebChromeClient());
        setContentView(web);
        new Thread(new Runnable() { public void run() { setupDate2(); } }).start();
        if (b != null) web.restoreState(b);
        else web.loadUrl("file:///android_asset/www/index.html");
        netRx = new BroadcastReceiver() {
            @Override public void onReceive(Context c, Intent i) {
                boolean on = isOnline();
                if (on != lastOnline) { lastOnline = on; js("window.CX_net && CX_net(" + on + ")"); }
            }
        };
        registerReceiver(netRx, new IntentFilter(ConnectivityManager.CONNECTIVITY_ACTION));
    }

    void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
    }
    @Override public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) immersive(); }
    @Override protected void onResume() { super.onResume(); js("window.CX_resume && CX_resume()"); }
    @Override protected void onDestroy() { try { unregisterReceiver(netRx); } catch (Exception e) {} super.onDestroy(); }
    @Override protected void onSaveInstanceState(Bundle b) { super.onSaveInstanceState(b); web.saveState(b); }
    @Override public void onBackPressed() { web.evaluateJavascript("window.CX_back ? CX_back() : false", null); }

    void js(final String code) { runOnUiThread(new Runnable() { public void run() { if (web != null) web.evaluateJavascript(code, null); } }); }
    static String q(String s) {
        if (s == null) s = "";
        StringBuilder o = new StringBuilder("'");
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '\\' || c == '\'') o.append('\\').append(c);
            else if (c == '\n') o.append("\\n");
            else if (c == '\r') o.append("\\r");
            else if (c == 0x2028 || c == 0x2029 || c < 0x20) o.append(String.format("\\u%04x", (int) c));
            else o.append(c);
        }
        return o.append("'").toString();
    }
    void openLink(String url) {
        try { startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); }
        catch (Exception e) { toast("No app can open this link"); }
    }
    void toast(final String t) { runOnUiThread(new Runnable() { public void run() { Toast.makeText(MainActivity.this, t, Toast.LENGTH_SHORT).show(); } }); }

    boolean isOnline() {
        try {
            ConnectivityManager cm = (ConnectivityManager) getSystemService(CONNECTIVITY_SERVICE);
            NetworkInfo n = cm.getActiveNetworkInfo();
            return n != null && n.isConnected();
        } catch (Exception e) { return true; }
    }

    // ---- the files --------------------------------------------------------------------------
    File date2() {
        File f = getExternalFilesDir(null);              // Android/data/com.christe.mp/files
        File root = f != null ? f.getParentFile() : getFilesDir();
        return new File(root, "date2");                  // Android/data/com.christe.mp/date2
    }
    // 64-bit game (GTA SA 2.10 arm64-v8a) or 32-bit (GTA SA 2.00 armeabi-v7a)
    String gameAbi(String pkg) {
        try {
            ApplicationInfo ai = getPackageManager().getApplicationInfo(pkg, 0);
            String dir = ai.nativeLibraryDir != null ? ai.nativeLibraryDir : "";
            try {
                String p = (String) ApplicationInfo.class.getField("primaryCpuAbi").get(ai);
                if (p != null && p.length() > 0) return p;
            } catch (Throwable t) {}
            if (dir.endsWith("arm64") || dir.contains("arm64")) return "arm64-v8a";
            if (dir.endsWith("/arm") || dir.contains("armeabi")) return "armeabi-v7a";
        } catch (Exception e) {}
        return "";
    }
    String deviceAbi() {
        if (Build.VERSION.SDK_INT >= 21 && Build.SUPPORTED_64_BIT_ABIS != null && Build.SUPPORTED_64_BIT_ABIS.length > 0) return "arm64-v8a";
        return "armeabi-v7a";
    }
    String pickAbi() {
        String force = prefs.getString("abi", "auto");
        if ("arm64-v8a".equals(force) || "armeabi-v7a".equals(force)) return force;
        String g = gameAbi(SA);
        if (g.startsWith("arm64")) return "arm64-v8a";
        if (g.startsWith("armeabi")) return "armeabi-v7a";
        return deviceAbi();
    }
    JSONObject pkgInfo(String pkg) throws Exception {
        JSONObject o = new JSONObject();
        try {
            PackageInfo pi = getPackageManager().getPackageInfo(pkg, 0);
            o.put("installed", true); o.put("version", pi.versionName == null ? "" : pi.versionName); o.put("abi", gameAbi(pkg));
        } catch (PackageManager.NameNotFoundException e) { o.put("installed", false); }
        return o;
    }
    // the OBB files of a game: Android/obb (the normal place) and Android_unprotected (some phones / file managers)
    JSONArray obbCheck(String pkg, String[] names) throws Exception {
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath();
        String[] dirs = { sd + "/Android/obb/" + pkg, sd + "/Android_unprotected/obb/" + pkg, sd + "/Android_unprotected/data/" + pkg + "/obb", sd + "/Android/data/" + pkg + "/obb" };
        JSONArray a = new JSONArray();
        for (String n : names) {
            JSONObject o = new JSONObject(); o.put("name", n); o.put("found", false); o.put("visible", false);
            for (String d : dirs) {
                File dir = new File(d), f = new File(d, n);
                if (dir.canRead()) o.put("visible", true);
                if (f.isFile()) { o.put("found", true); o.put("path", f.getAbsolutePath()); o.put("size", f.length()); break; }
            }
            a.put(o);
        }
        return a;
    }
    File ownObb() {
        File d = getObbDir();
        if (d == null) return null;
        d.mkdirs();
        File best = null;
        File[] l = d.listFiles();
        if (l != null) for (File f : l) if (f.getName().startsWith("main.") && f.getName().endsWith(".com.christe.mp.obb") && !f.getName().contains(".8.") && f.length() < (100L << 20) && (best == null || f.lastModified() > best.lastModified())) best = f;
        return best;
    }
    synchronized JSONObject setupDate2() {
        JSONObject r = new JSONObject();
        try {
            File d = date2();
            for (String n : DATE2_DIRS) new File(d, n).mkdirs();
            File readme = new File(d, "README.txt");
            if (!readme.exists()) write(readme, "Christe Multiplayer - date2\n\nChriste Multiplayer's own folder, apart from GTA SA's Android/data/com.rockstargames.gtasa,\nso the two never clash.\n\n resources/  launcher pictures, sounds, startup.mp4 (your own boot video)\n libs/       libMP.so for this phone (arm64-v8a = GTA SA 2.10, armeabi-v7a = GTA SA 2.00)\n files/      downloads\n configs/    christe.ini\n mods/       mods to copy into GTA SA's AML mods folder\n scripts/    Lua / CLEO scripts\n logs/       launcher log\n\nThe game itself keeps its OBB in Android/obb/com.rockstargames.gtasa (main.8 + patch.8).\nChriste Multiplayer's own OBB (optional): Android/obb/com.christe.mp/main.<n>.com.christe.mp.obb (a zip, unpacked into resources/).\n");
            String abi = pickAbi();
            String lib = abi.startsWith("arm64") ? "libMP64.so" : "libMP32.so";
            File out = new File(d, "libs/" + abi + "/libMP.so");
            long have = prefs.getLong("lib_" + abi, 0);
            int ver = 0; try { ver = getPackageManager().getPackageInfo(getPackageName(), 0).versionCode; } catch (Exception e) {}
            if (!out.isFile() || have != ver) {
                try {
                    out.getParentFile().mkdirs();
                    copy(mpLib(lib.equals("libMP64.so")), new FileOutputStream(out));
                    prefs.edit().putLong("lib_" + abi, ver).apply();
                    r.put("lib", "installed");
                } catch (Exception e) { r.put("lib", "not in this APK"); }
            } else r.put("lib", "ok");
            r.put("libPath", out.getAbsolutePath());
            File obb = ownObb();
            if (obb != null) {
                String key = obb.getName() + ":" + obb.length() + ":" + obb.lastModified();
                if (!key.equals(prefs.getString("obb_done", ""))) {
                    int n = unzip(obb, new File(d, "resources"));
                    prefs.edit().putString("obb_done", key).apply();
                    r.put("obbUnpacked", n);
                }
                r.put("obb", obb.getAbsolutePath());
            }
            writeIni();
            r.put("ok", true); r.put("path", d.getAbsolutePath());
        } catch (Exception e) { try { r.put("ok", false); r.put("err", String.valueOf(e)); } catch (Exception x) {} }
        return r;
    }
    void writeIni() {
        try {
            File ini = new File(date2(), "configs/christe.ini");
            write(ini, "[Christe]\nname=" + prefs.getString("nick", "") + "\nabi=" + pickAbi() + "\ndevice_abi=" + deviceAbi() + "\nsa_package=" + prefs.getString("sa_pkg", SA) + "\nregion=" + prefs.getString("region", "auto") + "\n");
        } catch (Exception e) {}
    }
    static void write(File f, String t) throws Exception { f.getParentFile().mkdirs(); FileWriter w = new FileWriter(f); w.write(t); w.close(); }
    static void copy(InputStream in, OutputStream out) throws Exception {
        byte[] b = new byte[65536]; int n;
        try { while ((n = in.read(b)) > 0) out.write(b, 0, n); } finally { in.close(); out.close(); }
    }
    static int unzip(File zip, File to) {
        int n = 0;
        try {
            ZipFile z = new ZipFile(zip);
            String base = to.getCanonicalPath();
            for (Enumeration<? extends ZipEntry> e = z.entries(); e.hasMoreElements();) {
                ZipEntry en = e.nextElement();
                File f = new File(to, en.getName());
                if (!f.getCanonicalPath().startsWith(base)) continue;   // no ../ out of resources/
                if (en.isDirectory()) { f.mkdirs(); continue; }
                f.getParentFile().mkdirs();
                copy(z.getInputStream(en), new FileOutputStream(f)); n++;
            }
            z.close();
        } catch (Exception e) {}
        return n;
    }

    // ---- start a game -------------------------------------------------------------------------
    String launch(String pkg, String join, String nick) {
        Intent i = getPackageManager().getLaunchIntentForPackage(pkg);
        if (i == null) return "missing";
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        if (join != null && join.length() > 0) i.putExtra("christe_join", join);
        if (nick != null && nick.length() > 0) i.putExtra("christe_nick", nick);
        i.putExtra("christe_abi", pickAbi());
        i.putExtra("christe_date2", date2().getAbsolutePath());
        try { startActivity(i); return "ok"; } catch (Exception e) { return "error: " + e.getMessage(); }
    }
    static void udp(String host, int port, String msg) {
        try {
            DatagramSocket s = new DatagramSocket();
            byte[] b = msg.getBytes("UTF-8");
            s.send(new DatagramPacket(b, b.length, InetAddress.getByName(host), port));
            s.close();
        } catch (Exception e) {}
    }

    // ---- 1.5.1: the MP account files (account.txt + auth_service.txt + accounts.txt + auth_device.txt), the same ones
    // libMP keeps in files/TYFMC/MP. A login here is written there (and in the GTA SA / VC MP folders this app can
    // reach): libMP reads them again within 3 s and shows the account online. dev = the game's phone id, so the
    // saved login made here is valid in the game too (the bot ties a saved login to its phone id).
    java.util.List<File> acctDirs() {
        java.util.List<File> o = new java.util.ArrayList<File>();
        File own = new File(gameData(), "files/TYFMC/MP"); own.mkdirs(); o.add(own);
        String[] roots = { "/storage/emulated/0/Android/data", "/storage/emulated/0/Android_unprotected/data" };
        String[] pkgs = { "com.rockstargames.gtasa", "com.rockstargames.gtavc" };
        for (String r : roots) for (String k : pkgs) {
            File mp = new File(r + "/" + k + "/files/TYFMC/MP");
            if (mp.isDirectory() && mp.canWrite()) o.add(mp);
        }
        return o;
    }
    static String acctVal(File f, String key) {
        try {
            java.io.BufferedReader r = new java.io.BufferedReader(new java.io.FileReader(f)); String l;
            while ((l = r.readLine()) != null) if (l.startsWith(key + "=")) { r.close(); return l.substring(key.length() + 1).trim(); }
            r.close();
        } catch (Exception e) {}
        return "";
    }
    static void acctPut(File d, String name, String body) { try { FileWriter w = new FileWriter(new File(d, name)); w.write(body); w.close(); } catch (Exception e) {} }
    static boolean hex32(String t) { return t != null && t.matches("[0-9a-f]{32}"); }
    String acctDevId() {
        File own = acctDirs().get(0);
        String id = acctVal(new File(own, "auth_device.txt"), "dev");
        if (!hex32(id)) id = acctVal(new File(own, "auth_service.txt"), "dev");
        for (File d : acctDirs()) { if (hex32(id)) break; id = acctVal(new File(d, "auth_device.txt"), "dev"); }
        if (!hex32(id)) { byte[] b = new byte[16]; new java.security.SecureRandom().nextBytes(b); StringBuilder sb = new StringBuilder(); for (byte x : b) sb.append(String.format("%02x", x)); id = sb.toString(); }
        String body = "# MP login: random id of this phone (keeps a Discord /gen across a game restart)\ndev=" + id + "\n";
        for (File d : acctDirs()) if (!id.equals(acctVal(new File(d, "auth_device.txt"), "dev"))) acctPut(d, "auth_device.txt", body);
        return id;
    }
    JSONObject acctReadJson() {
        JSONObject o = new JSONObject();
        try {
            File own = acctDirs().get(0), sv = new File(own, "auth_service.txt"), ac = new File(own, "account.txt");
            String user = acctVal(ac, "user"); if (user.isEmpty()) user = acctVal(sv, "user");
            String login = acctVal(sv, "login"); if (!hex32(login)) login = acctVal(ac, "login");
            o.put("dir", own.getAbsolutePath()); o.put("user", user); o.put("login", hex32(login) ? login : "");
            o.put("discord", acctVal(sv, "discord")); o.put("users", acctVal(sv, "users")); o.put("dev", acctDevId());
            o.put("at", Math.max(sv.lastModified(), ac.lastModified())); o.put("dirs", acctDirs().size());
        } catch (Exception e) {}
        return o;
    }
    void acctWriteAll(String user, String login, String discord) {
        user = user == null ? "" : user.replaceAll("[\\r\\n=]", "").trim(); if (!hex32(login)) login = "";
        discord = discord == null ? "" : discord.replaceAll("[\\r\\n]", "");
        File own = acctDirs().get(0);
        java.util.List<String> us = new java.util.ArrayList<String>();
        if (!user.isEmpty()) us.add(user);
        for (String x : acctVal(new File(own, "auth_service.txt"), "users").split(",")) { x = x.trim(); boolean dup = x.isEmpty(); for (String y : us) if (y.equalsIgnoreCase(x)) dup = true; if (!dup && us.size() < 3) us.add(x); }
        StringBuilder csv = new StringBuilder(); for (String x : us) { if (csv.length() > 0) csv.append(','); csv.append(x); }
        String dev = acctDevId();
        String svc = "# MP login service (5.00.05): keeps this phone logged in (game, Moquil, MP Textdraw Editor).\n# No password in here. Don't share this file. Deleted? Open the game: it is made again.\n" +
            "dev=" + dev + "\nuser=" + user + "\nlogin=" + login + "\ndiscord=" + discord + "\nusers=" + csv + "\nupdated=" + (System.currentTimeMillis() / 1000) + "\n";
        String acc = "# MP login: the account on this phone (no password is kept). Keep this file when you update the mod:\n# the game logs you in by itself. Delete it (or log out) to use another account.\nuser=" + user + "\n" + (login.isEmpty() ? "" : "login=" + login + "\n");
        StringBuilder al = new StringBuilder(); for (String x : us) al.append(x).append('\n');
        for (File d : acctDirs()) { acctPut(d, "auth_service.txt", svc); acctPut(d, "account.txt", acc); if (al.length() > 0) acctPut(d, "accounts.txt", al.toString()); }
        log("1.5.1: account files written (" + (user.isEmpty() ? "logged out" : user) + ", " + acctDirs().size() + " MP folders)");
    }

    class Bridge {
        @JavascriptInterface public String acctRead() { return acctReadJson().toString(); }   // 1.5.1
        @JavascriptInterface public String acctDev() { return acctDevId(); }
        @JavascriptInterface public void acctWrite(String user, String login, String discord) { acctWriteAll(user, login, discord); }
        @JavascriptInterface public String info() {
            try {
                JSONObject o = new JSONObject();
                o.put("deviceAbi", deviceAbi()); o.put("abi", pickAbi()); o.put("abiMode", prefs.getString("abi", "auto"));
                JSONArray abis = new JSONArray(); if (Build.SUPPORTED_ABIS != null) for (String a : Build.SUPPORTED_ABIS) abis.put(a); o.put("abis", abis);
                o.put("sdk", Build.VERSION.SDK_INT); o.put("android", Build.VERSION.RELEASE); o.put("model", Build.MANUFACTURER + " " + Build.MODEL);
                String saPkg = prefs.getString("sa_pkg", SA);
                o.put("saPkg", saPkg); o.put("sa", pkgInfo(saPkg)); o.put("vc", pkgInfo(VC)); o.put("vl", pkgInfo(VL)); o.put("moquil", pkgInfo(MOQ));
                o.put("saObb", obbCheck(SA, new String[] { "main.8.com.rockstargames.gtasa.obb", "patch.8.com.rockstargames.gtasa.obb" }));
                File vcDir = new File(Environment.getExternalStorageDirectory(), "Android/obb/" + VC);
                String vcMain = "main.0.com.rockstargames.gtavc.obb";
                File[] vl = vcDir.listFiles(); if (vl != null) for (File f : vl) if (f.getName().startsWith("main.")) vcMain = f.getName();
                o.put("vcObb", obbCheck(VC, new String[] { vcMain }));
                File own = ownObb(); o.put("ownObb", own == null ? "" : own.getAbsolutePath()); o.put("ownObbDir", getObbDir() == null ? "" : getObbDir().getAbsolutePath());
                o.put("date2", date2().getAbsolutePath()); o.put("online", isOnline());
                o.put("version", getPackageManager().getPackageInfo(getPackageName(), 0).versionName);
                o.put("hasLib32", has("libs/libMP32.so")); o.put("hasLib64", has("libs/libMP64.so"));
                return o.toString();
            } catch (Exception e) { return "{}"; }
        }
        boolean has(String a) { try { getAssets().open(a).close(); return true; } catch (Exception e) { return false; } }
        @JavascriptInterface public boolean online() { return isOnline(); }
        @JavascriptInterface public void copy(final String t) {   // 1.5.4: invite code / link
            runOnUiThread(new Runnable() { public void run() { try {
                android.content.ClipboardManager cm = (android.content.ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                if (cm != null) cm.setPrimaryClip(android.content.ClipData.newPlainText("MP invite", t));
            } catch (Exception e) { } } });
        }
        @JavascriptInterface public String setup() { return setupDate2().toString(); }
        @JavascriptInterface public void set(String k, String v) {
            prefs.edit().putString(k, v).apply();
            if ("abi".equals(k)) new Thread(new Runnable() { public void run() { setupDate2(); } }).start(); else writeIni();
        }
        @JavascriptInterface public String startupVideo() {
            File f = new File(date2(), "resources/startup.mp4");
            return f.isFile() && f.length() > 1000 ? Uri.fromFile(f).toString() : "";
        }
        // GET in Java: no CORS for api.open.mp and the GitHub files
        @JavascriptInterface public void get(final String id, final String url) {
            new Thread(new Runnable() { public void run() {
                int code = 0; String body = "";
                try {
                    HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
                    c.setConnectTimeout(8000); c.setReadTimeout(12000);
                    c.setRequestProperty("User-Agent", "AMLMultiplayer/1.3 (Android)");
                    c.setRequestProperty("Accept", "application/json, text/plain, */*");
                    code = c.getResponseCode();
                    InputStream in = code < 400 ? c.getInputStream() : c.getErrorStream();
                    if (in != null) {
                        ByteArrayOutputStream bo = new ByteArrayOutputStream(); byte[] b = new byte[16384]; int n;
                        while ((n = in.read(b)) > 0 && bo.size() < 4 * 1024 * 1024) bo.write(b, 0, n);
                        in.close(); body = bo.toString("UTF-8");
                    }
                    c.disconnect();
                } catch (Exception e) { code = 0; body = String.valueOf(e.getMessage()); }
                js("window.CX_got && CX_got(" + q(id) + "," + code + "," + q(body) + ")");
            }}).start();
        }
        // SA-MP / open.mp query ping ('p' packet), -1 = no answer
        @JavascriptInterface public void ping(final String id, final String host, final int port) {
            new Thread(new Runnable() { public void run() {
                int ms = -1;
                try {
                    InetAddress a = InetAddress.getByName(host);
                    byte[] ip = a.getAddress();
                    byte[] p = new byte[15];
                    p[0] = 'S'; p[1] = 'A'; p[2] = 'M'; p[3] = 'P';
                    if (ip.length == 4) { p[4] = ip[0]; p[5] = ip[1]; p[6] = ip[2]; p[7] = ip[3]; }
                    p[8] = (byte) (port & 255); p[9] = (byte) (port >> 8); p[10] = 'p';
                    p[11] = 1; p[12] = 2; p[13] = 3; p[14] = 4;
                    DatagramSocket s = new DatagramSocket(); s.setSoTimeout(1500);
                    long t0 = System.nanoTime();
                    s.send(new DatagramPacket(p, p.length, a, port));
                    byte[] r = new byte[64]; DatagramPacket rp = new DatagramPacket(r, r.length);
                    s.receive(rp);
                    ms = (int) ((System.nanoTime() - t0) / 1000000L);
                    s.close();
                } catch (Exception e) {}
                js("window.CX_ping && CX_ping(" + q(id) + "," + ms + ")");
            }}).start();
        }
        // game: "sa" | "vc"; join: "mp|name|port|host" / "omp|host|port|name" / ""
        @JavascriptInterface public String play(String game, String join, String nick, String pass) {
            prefs.edit().putString("nick", nick == null ? "" : nick).apply(); writeIni();
            if ("vc".equals(game)) {
                String r = launch(VL, "", nick);
                if (!"ok".equals(r)) r = launch(VC, join, nick);
                if ("ok".equals(r) && join != null && join.length() > 0) {
                    final String[] f = join.split("\\|", -1);
                    if (f.length >= 3) {
                        final String host = "omp".equals(f[0]) ? f[1] : (f.length > 3 ? f[3] : "");
                        final String port = f[2]; final String pw = pass == null ? "" : pass;
                        new Thread(new Runnable() { public void run() {
                            for (int i = 0; i < 6; i++) {   // ViceLoader's overlay comes up a few seconds after the game
                                try { Thread.sleep(2500); } catch (Exception e) {}
                                udp("127.0.0.1", 47790, "JOIN " + port + " " + host + "\t" + pw);
                            }
                        }}).start();
                    }
                }
                return r;
            }
            String pkg = prefs.getString("sa_pkg", SA);
            { String need = editionNeed(pkg); if (need.length() > 0) return "edition:" + need + ":" + editionText(need); }
            if (join != null && join.startsWith("coop|")) {   // Co-op runs in-app: libMP joins the CoopFusion32 server (1.3.1)
                String why = inAppProblem(pkg); if (why.length() > 0) return "noinapp:" + why;
                return launchInApp(pkg, join, nick);
            }
            String why = inAppProblem(pkg);   // 1.4: always the GTA SA added to AML Multiplayer, never the GTA SA app
            if (why.length() == 0) return launchInApp(pkg, join, nick);
            log("in-app GTA SA not possible: " + why);
            return "noinapp:" + why;
        }
        @JavascriptInterface public String obb() { return obbStatus().toString(); }
        @JavascriptInterface public void autoSetup(final String id) { new Thread(new Runnable() { public void run() {   // 1.5.2
            JSONObject r = MainActivity.this.autoSetup(id);
            progress(id, r.optBoolean("ready") ? "done" : "error", 1, 1, r.toString());
        }}).start(); }
        @JavascriptInterface public void obbCopy(final String id) { new Thread(new Runnable() { public void run() { copyGameObb(id); } }).start(); }
        @JavascriptInterface public void obbImport(String id) { importId = id; pickObb(); }
        @JavascriptInterface public void obbAccess() { askObbAccess(); }
        @JavascriptInterface public void gameAdd(String id) { importId = id; pickApk(); }
        @JavascriptInterface public void obbDownload(final String id) { new Thread(new Runnable() { public void run() { downloadGameFiles(id, false, false); } }).start(); }   // 1.5
        @JavascriptInterface public void gameDownload(final String id) { new Thread(new Runnable() { public void run() { downloadGameFiles(id, true, false); } }).start(); }   // 1.5: OBBs + GTA SA .apk
        @JavascriptInterface public void vcDownload(final String id) { new Thread(new Runnable() { public void run() { downloadGameFiles(id, false, true); } }).start(); }   // 1.5
        @JavascriptInterface public void editionSwitch(String id, String to) { switchEdition(id, "32".equals(to) ? "32" : "64"); }
        @JavascriptInterface public void gameRemove() { File f = importedApk(); f.setWritable(true); f.delete(); prefs.edit().putString("gamelib_stamp", "").apply(); }
        @JavascriptInterface public void mpFiles(final String id) { new Thread(new Runnable() { public void run() { downloadMpFiles(id); } }).start(); }
        @JavascriptInterface public String engine() {
            try {
                JSONObject o = new JSONObject();
                String pkg = prefs.getString("sa_pkg", SA);
                o.put("mode", "christe"); o.put("problem", inAppProblem(pkg));
                o.put("proc64", proc64()); o.put("mpFiles", new File(gameData(), "files/TYFMC/MP").isDirectory());
                o.put("mods", new File(gameData(), "mods").getAbsolutePath());
                File c = new File(date2(), "logs/game_crash.txt");
                if (c.isFile() && c.lastModified() > prefs.getLong("crash_seen", 0)) { o.put("crash", readHead(c, 1200)); }
                return o.toString();
            } catch (Exception e) { return "{}"; }
        }
        @JavascriptInterface public void crashSeen() { prefs.edit().putLong("crash_seen", System.currentTimeMillis()).apply(); }
        // 1.3 Co-op (CoopFusion32): server info over TCP ("INFO" -> INFO|name|players|max|version), LAN discovery over UDP
        @JavascriptInterface public void coopInfo(final String id, final String host, final int port) { new Thread(new Runnable() { public void run() { js("window.CX_coop && CX_coop(" + q(id) + "," + coopQuery(host, port).toString() + ")"); } }).start(); }
        @JavascriptInterface public void coopLan(final String id) { new Thread(new Runnable() { public void run() { js("window.CX_coopLan && CX_coopLan(" + q(id) + "," + coopDiscover().toString() + ")"); } }).start(); }
        @JavascriptInterface public String coopReady() { return coopProblem(); }
        @JavascriptInterface public void lan(final String id) { new Thread(new Runnable() { public void run() { lanScan(id); } }).start(); }
        @JavascriptInterface public String playApp(String join, String nick) { return "off"; }   // 1.4: no hand-off to the GTA SA app
        @JavascriptInterface public boolean openApp(String pkg) { return "ok".equals(launch(pkg, "", "")); }
        @JavascriptInterface public void open(String url) { openLink(url); }
        @JavascriptInterface public void toast(String t) { MainActivity.this.toast(t); }
        @JavascriptInterface public void exit() { runOnUiThread(new Runnable() { public void run() { moveTaskToBack(true); } }); }
        @JavascriptInterface public void log(String t) { MainActivity.this.log(t); }
    }

    void log(String t) {
        try { FileWriter w = new FileWriter(new File(date2(), "logs/christe_log.txt"), true); w.write(t + "\n"); w.close(); } catch (Exception e) {}
    }
    static String readHead(File f, int max) {
        try { FileInputStream in = new FileInputStream(f); byte[] b = new byte[max]; int n = in.read(b); in.close(); return n > 0 ? new String(b, 0, n, "UTF-8") : ""; } catch (Exception e) { return ""; }
    }

    // ---- 1.1: GTA SA inside Christe (Game, process ":game") ---------------------------------
    File gameData() { File f = getExternalFilesDir(null); return f != null ? f.getParentFile() : getFilesDir(); }   // Android/data/com.christe.mp
    static boolean proc64() {
        if (Build.VERSION.SDK_INT >= 23) return android.os.Process.is64Bit();
        String a = System.getProperty("os.arch", ""); return a.contains("64");
    }
    // ---- 1.4: one APK, two CPU modes. Android runs an app in one CPU mode, picked at install. AML Multiplayer carries
    // lib/arm64-v8a/libMP64.so and lib/armeabi-v7a/libMP32.so, and for a GTA SA with no arm64-v8a (GTA SA 2.00) it
    // reinstalls its own APK with the 32-bit CPU override (the same as "adb install --abi armeabi-v7a"); Android keeps
    // that override for later updates. Switching back reinstalls with arm64-v8a. Nothing is downloaded.
    static boolean has32() { return Build.VERSION.SDK_INT >= 21 && Build.SUPPORTED_32_BIT_ABIS != null && Build.SUPPORTED_32_BIT_ABIS.length > 0; }
    static boolean has64() { return Build.VERSION.SDK_INT >= 21 && Build.SUPPORTED_64_BIT_ABIS != null && Build.SUPPORTED_64_BIT_ABIS.length > 0; }
    static String procAbi() { return proc64() ? "arm64-v8a" : "armeabi-v7a"; }
    String edition() { return proc64() ? "64" : (has64() ? "32" : "32only"); }   // 32only = a 32-bit phone
    // which game CPUs a GTA SA has: "64", "32", "both" or ""
    static String apkAbis(java.util.List<String> apks) {
        boolean a64 = false, a32 = false;
        for (String a : apks) { a64 |= zipHas(a, "lib/arm64-v8a/libGTASA.so"); a32 |= zipHas(a, "lib/armeabi-v7a/libGTASA.so"); }
        return a64 && a32 ? "both" : a64 ? "64" : a32 ? "32" : "";
    }
    // "" = this edition runs the added GTA SA, "32" / "64" = switch to that edition, "no32" / "no64" = this phone can't
    String editionNeed(String pkg) {
        ApplicationInfo ai = gameAi(pkg); if (ai == null) return "";
        String g = apkAbis(apks(ai));
        if (g.length() == 0 && !isImported(ai)) { String a = gameAbi(pkg); g = a.startsWith("arm64") ? "64" : a.startsWith("armeabi") ? "32" : ""; }
        if (g.length() == 0 || "both".equals(g) || g.equals(proc64() ? "64" : "32")) return "";
        if ("32".equals(g)) return has32() ? "32" : "no32";
        return has64() ? "64" : "no64";
    }
    static String editionText(String need) {
        if ("32".equals(need)) return "This GTA SA is 32-bit (GTA SA 2.00, no arm64-v8a). AML Multiplayer switches itself to 32-bit mode to run it: Android asks once to reinstall AML Multiplayer, your settings, game files and the added GTA SA stay.";
        if ("64".equals(need)) return "This GTA SA is 64-bit (GTA SA 2.10, arm64-v8a). AML Multiplayer switches itself back to 64-bit mode to run it: Android asks once to reinstall AML Multiplayer, everything stays.";
        if ("no32".equals(need)) return "This GTA SA is 32-bit only, and this phone can't run 32-bit apps at all. Add GTA SA 2.10 (64-bit, arm64-v8a).";
        if ("no64".equals(need)) return "This GTA SA is 64-bit only, and this phone is 32-bit. Add GTA SA 2.00 (32-bit, armeabi-v7a).";
        return "";
    }
    // reinstalls this same APK in the other CPU mode (no download)
    void switchEdition(final String id, final String to) {
        new Thread(new Runnable() { public void run() {
            try {
                File apk = new File(getApplicationInfo().sourceDir);
                progress(id, "copy", 0, apk.length(), "32".equals(to) ? "32-bit mode" : "64-bit mode");
                prefs.edit().putString("edition_to", to).commit();
                installApk(apk, "32".equals(to) ? "armeabi-v7a" : "arm64-v8a", id);
            } catch (Exception e) { progress(id, "error", 0, 0, String.valueOf(e.getMessage())); }
        }}).start();
    }
    // the hidden SessionParams.abiOverride ("pm install --abi"); lifts the hidden-API check first if needed
    static boolean setAbiOverride(Object sp, String abi) {
        try { sp.getClass().getField("abiOverride").set(sp, abi); return true; } catch (Throwable t) {}
        try {
            java.lang.reflect.Method forName = Class.class.getDeclaredMethod("forName", String.class);
            java.lang.reflect.Method gdm = Class.class.getDeclaredMethod("getDeclaredMethod", String.class, Class[].class);
            Class<?> vm = (Class<?>) forName.invoke(null, "dalvik.system.VMRuntime");
            java.lang.reflect.Method rt = (java.lang.reflect.Method) gdm.invoke(vm, "getRuntime", null);
            java.lang.reflect.Method ex = (java.lang.reflect.Method) gdm.invoke(vm, "setHiddenApiExemptions", new Class[] { String[].class });
            ex.invoke(rt.invoke(null), new Object[] { new String[] { "L" } });
            sp.getClass().getField("abiOverride").set(sp, abi); return true;
        } catch (Throwable t) { return false; }
    }
    static final String ACT_INSTALLED = "com.christe.mp.INSTALL_STATUS";
    void installApk(File apk, String abi, String id) throws Exception {
        if (Build.VERSION.SDK_INT >= 26 && !getPackageManager().canRequestPackageInstalls()) {
            toast("Allow AML Multiplayer to install apps, then tap Switch again");
            startActivity(new Intent("android.settings.MANAGE_UNKNOWN_APP_SOURCES", Uri.parse("package:" + getPackageName())));
            progress(id, "error", 0, 0, "Allow \"Install unknown apps\" for AML Multiplayer, then tap Switch again");
            return;
        }
        android.content.pm.PackageInstaller pk = getPackageManager().getPackageInstaller();
        android.content.pm.PackageInstaller.SessionParams sp = new android.content.pm.PackageInstaller.SessionParams(android.content.pm.PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        sp.setAppPackageName(getPackageName()); sp.setSize(apk.length());
        if (!setAbiOverride(sp, abi)) { progress(id, "error", 0, 0, "This Android doesn't let AML Multiplayer change its CPU mode. On a PC: adb install -r --abi " + abi + " AMLMultiplayer.apk"); return; }
        int sid = pk.createSession(sp);
        android.content.pm.PackageInstaller.Session se = pk.openSession(sid);
        InputStream in = new FileInputStream(apk); OutputStream out = se.openWrite("base.apk", 0, apk.length());
        byte[] b = new byte[1 << 16]; int n; while ((n = in.read(b)) > 0) out.write(b, 0, n);
        se.fsync(out); in.close(); out.close();
        Intent i = new Intent(this, MainActivity.class).setAction(ACT_INSTALLED).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        int fl = PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? (1 << 25) : 0);   // FLAG_MUTABLE: the installer adds its status
        se.commit(PendingIntent.getActivity(this, sid, i, fl).getIntentSender());
        se.close();
        progress(id, "done", apk.length(), apk.length(), "Android asks to reinstall AML Multiplayer in " + ("armeabi-v7a".equals(abi) ? "32-bit" : "64-bit") + " mode");
    }
    // the installer's answer (singleTask: onNewIntent)
    boolean installStatus(Intent i) {
        if (i == null || !ACT_INSTALLED.equals(i.getAction())) return false;
        int st = i.getIntExtra(android.content.pm.PackageInstaller.EXTRA_STATUS, -999);
        if (st == android.content.pm.PackageInstaller.STATUS_PENDING_USER_ACTION) {
            Intent c = (Intent) i.getParcelableExtra(Intent.EXTRA_INTENT); if (c != null) { c.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK); startActivity(c); }
        } else if (st != android.content.pm.PackageInstaller.STATUS_SUCCESS) {
            String m = i.getStringExtra(android.content.pm.PackageInstaller.EXTRA_STATUS_MESSAGE);
            toast("The switch didn't install" + (m != null ? ": " + m : ""));
            log("edition install failed: " + st + " " + m);
        }
        return true;
    }
    // the MP library: lib/<abi>/ inside this APK (both CPUs are in it; Android only unpacks the current one)
    InputStream mpLib(boolean is64) throws Exception {
        String n = is64 ? "libMP64.so" : "libMP32.so", abi = is64 ? "arm64-v8a" : "armeabi-v7a";
        File f = new File(getApplicationInfo().nativeLibraryDir, n); if (f.isFile()) return new FileInputStream(f);
        try {
            final ZipFile z = new ZipFile(getApplicationInfo().sourceDir); java.util.zip.ZipEntry e = z.getEntry("lib/" + abi + "/" + n);
            if (e != null) return new java.io.FilterInputStream(z.getInputStream(e)) { @Override public void close() throws java.io.IOException { super.close(); z.close(); } };
            z.close();
        } catch (Exception e) {}
        return getAssets().open("libs/" + n);   // older builds
    }
    // "" = the installed GTA SA can run inside AML Multiplayer, else why not (1.2: only real blockers)
    String inAppProblem(String pkg) {
        ApplicationInfo ai = gameAi(pkg);
        if (ai == null) return "GTA SA is not added to AML Multiplayer yet (Settings > Storage > Add GTA SA)";
        String abi = proc64() ? "arm64-v8a" : "armeabi-v7a";
        if (new File(gameLibDir(abi), "libGTASA.so").isFile()) return "";
        if (!isImported(ai) && ai.nativeLibraryDir != null && new File(ai.nativeLibraryDir, "libGTASA.so").isFile() && gameAbi(pkg).startsWith(proc64() ? "arm64" : "armeabi")) return "";
        for (String apk : apks(ai)) if (zipHas(apk, "lib/" + abi + "/libGTASA.so")) return "";
        String need = editionNeed(pkg); if (need.length() > 0) return editionText(need);
        return "this GTA SA has no " + abi + " game (" + (proc64() ? "this edition needs GTA SA 2.10, 64-bit" : "this edition needs GTA SA 2.00, 32-bit") + ")";
    }
    static java.util.List<String> apks(ApplicationInfo ai) {
        java.util.List<String> l = new java.util.ArrayList<String>(); l.add(ai.sourceDir);
        if (ai.splitSourceDirs != null) for (String x : ai.splitSourceDirs) l.add(x);
        return l;
    }
    // 1.3: "Add GTA SA" - the AML GTA SA APK picked by the player, copied into AML Multiplayer (read-only: Android 14
    // only loads code from read-only files). With it GTA SA does not have to be installed at all.
    File importedApk() { return new File(getDir("game", MODE_PRIVATE), "gtasa.apk"); }
    boolean isImported(ApplicationInfo ai) { return ai != null && importedApk().getAbsolutePath().equals(ai.sourceDir); }
    ApplicationInfo gameAi(String pkg) {
        File imp = importedApk();
        if (imp.isFile()) {   // 1.4: only the GTA SA added to AML Multiplayer, never the installed GTA SA app
            try {
                PackageInfo pi = getPackageManager().getPackageArchiveInfo(imp.getAbsolutePath(), 0);
                if (pi != null) { ApplicationInfo ai = pi.applicationInfo; ai.sourceDir = ai.publicSourceDir = imp.getAbsolutePath(); ai.splitSourceDirs = null; ai.nativeLibraryDir = null; return ai; }
            } catch (Exception e) {}
        }
        String link = prefs.getString("game_linked", "");   // 1.5.2: automatic setup linked an installed GTA SA (split APK)
        if (link.length() > 0) {
            try { ApplicationInfo ai = getPackageManager().getApplicationInfo(link, 0); if (new File(ai.sourceDir).canRead()) return ai; } catch (Exception e) {}
        }
        return null;
    }
    // ---- 1.5.2: automatic game setup (no picking / uploading the GTA SA .apk or the OBB by hand) ----
    // GTA SA: an installed GTA SA AML app (any package whose APK has lib/<abi>/libGTASA.so) or a GTA SA .apk lying in
    // Download / GTASA / the storage root is added by itself: a single APK is copied in (read-only, like Add GTA SA),
    // a split install is linked (its APKs are read where Android keeps them). Game files: the OBB is read IN PLACE
    // (Android/obb/<game>, Android_unprotected, Download, GTASA, the storage root) - nothing is copied. On Android 11+
    // reading Android/obb of another app needs "Install unknown apps" for AML Multiplayer (REQUEST_INSTALL_PACKAGES).
    static final String[] OBB_SPOTS = { "Download", "GTASA", "", "Android_unprotected/obb/com.rockstargames.gtasa" };
    File looseObb(String kind) {
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath(), n = kind + ".8.com.rockstargames.gtasa.obb";
        for (String d : OBB_SPOTS) { File f = new File(d.length() == 0 ? sd : sd + "/" + d, n); if (f.isFile() && f.canRead() && f.length() > 0) return f; }
        return null;
    }
    boolean obbBlocked() {   // the game's own OBB is there but Android hides it from AML Multiplayer
        if (Build.VERSION.SDK_INT < 30) return false;
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath();
        File f = new File(sd + "/Android/obb/" + prefs.getString("sa_pkg", SA), "main.8." + prefs.getString("sa_pkg", SA) + ".obb");
        if (f.canRead()) return false;
        try { return !getPackageManager().canRequestPackageInstalls(); } catch (Exception e) { return true; }
    }
    java.util.List<String[]> gameCandidates() {   // {kind, package or path, label}
        java.util.List<String[]> l = new java.util.ArrayList<String[]>();
        String want = proc64() ? "arm64-v8a" : "armeabi-v7a", other = proc64() ? "armeabi-v7a" : "arm64-v8a";
        java.util.List<String> pk = new java.util.ArrayList<String>();
        pk.add(prefs.getString("sa_pkg", SA)); if (!pk.contains(SA)) pk.add(SA);
        try { for (ApplicationInfo ai : getPackageManager().getInstalledApplications(0)) if (!pk.contains(ai.packageName) && ai.packageName.toLowerCase().contains("gtasa")) pk.add(ai.packageName); } catch (Exception e) {}
        for (int pass = 0; pass < 2; pass++)
            for (String p : pk) {
                try {
                    ApplicationInfo ai = getPackageManager().getApplicationInfo(p, 0);
                    boolean hit = false;
                    for (String a : apks(ai)) if (zipHas(a, "lib/" + (pass == 0 ? want : other) + "/libGTASA.so")) hit = true;
                    if (!hit && pass == 0 && ai.nativeLibraryDir != null && new File(ai.nativeLibraryDir, "libGTASA.so").isFile() && ai.nativeLibraryDir.contains(proc64() ? "arm64" : "arm")) hit = true;
                    if (hit) l.add(new String[] { "app", p, p });
                } catch (Exception e) {}
            }
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath();
        for (String d : new String[] { sd + "/Download", sd + "/GTASA", sd, new File(date2(), "files").getAbsolutePath() }) {
            File[] fs = new File(d).listFiles(); if (fs == null) continue;
            for (File f : fs) {
                String n = f.getName().toLowerCase();
                if (!f.isFile() || !n.endsWith(".apk") || !(n.contains("gta") || n.contains("sa")) || f.length() < (10L << 20)) continue;
                if (zipHas(f.getAbsolutePath(), "lib/" + want + "/libGTASA.so") || zipHas(f.getAbsolutePath(), "lib/" + other + "/libGTASA.so")) l.add(new String[] { "file", f.getAbsolutePath(), f.getName() });
            }
        }
        return l;
    }
    JSONObject autoSetup(String id) {
        JSONObject r = new JSONObject();
        try {
            migrateObb();
            String how = "";
            if (gameAi(prefs.getString("sa_pkg", SA)) != null) how = "already";
            else {
                for (String[] c : gameCandidates()) {
                    if (c[0].equals("app")) {
                        ApplicationInfo ai = getPackageManager().getApplicationInfo(c[1], 0);
                        if (ai.splitSourceDirs == null || ai.splitSourceDirs.length == 0) {
                            if (copyApkIn(new FileInputStream(ai.sourceDir), new File(ai.sourceDir).length(), id)) { how = "copied " + c[1]; break; }
                        } else {
                            prefs.edit().putString("game_linked", c[1]).putString("sa_pkg", c[1]).putString("gamelib_stamp", "").apply();
                            how = "linked " + c[1]; break;
                        }
                    } else if (copyApkIn(new FileInputStream(c[1]), new File(c[1]).length(), id)) { how = "copied " + c[2]; break; }
                }
            }
            r.put("game", how);
            String obb = ownObbFile("main").isFile() ? "own" : gameObb("main") != null ? "in place" : "";
            r.put("obb", obb);
            r.put("obbBlocked", obb.length() == 0 && obbBlocked());
            r.put("ready", gameAi(prefs.getString("sa_pkg", SA)) != null && obb.length() > 0);
            log("1.5.2 automatic setup: game=" + how + " obb=" + obb + " blocked=" + r.optBoolean("obbBlocked"));
        } catch (Exception e) { try { r.put("err", String.valueOf(e.getMessage())); } catch (Exception x) {} }
        return r;
    }
    // the same checks as Add GTA SA, for an APK read from a stream (installed app or a file found on the phone)
    boolean copyApkIn(InputStream in, long total, String id) {
        File to = importedApk(), tmp = new File(to.getPath() + ".part");
        try {
            OutputStream out = new FileOutputStream(tmp);
            byte[] b = new byte[1 << 20]; int r; long done = 0, last = 0;
            while ((r = in.read(b)) > 0) { out.write(b, 0, r); done += r; if (done - last > (8 << 20)) { last = done; progress(id, "copy", done, total, "GTA SA"); } }
            in.close(); out.close();
            java.util.List<String> one = new java.util.ArrayList<String>(); one.add(tmp.getAbsolutePath());
            String g = apkAbis(one);
            PackageInfo pi = getPackageManager().getPackageArchiveInfo(tmp.getAbsolutePath(), 0);
            if (pi == null || g.length() == 0 || ("32".equals(g) && !has32()) || ("64".equals(g) && !has64())) { tmp.delete(); return false; }
            if (to.isFile()) { to.setWritable(true); to.delete(); }
            tmp.renameTo(to); to.setReadOnly();
            prefs.edit().putString("game_src", "auto").putString("game_linked", "").putString("gamelib_stamp", "").apply();
            log("GTA SA added automatically: " + pi.packageName + " " + pi.versionName + " " + to.length());
            return true;
        } catch (Exception e) { tmp.delete(); log("automatic GTA SA copy: " + e); return false; }
    }
    // 1.3: the game files folder for the fastman92 settings, relative to Android/obb (see GameEnv)
    String obbDirFor() {
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath(), o = "com.rockstargames.gtasa", g = prefs.getString("sa_pkg", SA);
        if (ownObbFile("main").isFile()) return getPackageName();
        if (new File(sd + "/Android_unprotected/obb/" + g, "main.8." + g + ".obb").isFile()) return "../../Android_unprotected/obb/" + g;
        if (new File(sd + "/Android/obb/" + g, "main.8." + g + ".obb").canRead()) return g;
        if (!g.equals(o) && new File(sd + "/Android/obb/" + o, "main.8." + o + ".obb").canRead()) return o;
        if (new File(sd + "/GTASA", "main.8." + o + ".obb").isFile()) return "../../GTASA";
        if (new File(sd + "/Download", "main.8." + o + ".obb").isFile()) return "../../Download";   // 1.5.2
        if (new File(sd, "main.8." + o + ".obb").isFile()) return "../..";
        return getPackageName();
    }
    File gameLibDir(String abi) { return new File(getDir("gamelib", MODE_PRIVATE), abi); }
    // 1.2: the game's native libraries (libGTASA, libAML, libImmEmulatorJ, ...) for this CPU, unpacked from its APK
    // into AML Multiplayer's own folder: it works for split APKs, compressed libs and a game installed as the other ABI
    File unpackGameLibs(String pkg, String abi) {
        File dir = gameLibDir(abi);
        try {
            ApplicationInfo ai = gameAi(pkg); if (ai == null) return dir;
            File src = new File(ai.sourceDir);
            String stamp = ai.sourceDir + ":" + src.length() + ":" + src.lastModified() + ":" + abi;
            if (stamp.equals(prefs.getString("gamelib_stamp", "")) && new File(dir, "libGTASA.so").isFile()) return dir;
            dir.mkdirs(); for (File f : dir.listFiles()) f.delete();
            String pre = "lib/" + abi + "/"; int n = 0;
            for (String apk : apks(ai)) {
                ZipFile z = new ZipFile(apk);
                for (Enumeration<? extends ZipEntry> e = z.entries(); e.hasMoreElements();) {
                    ZipEntry en = e.nextElement(); String nm = en.getName();
                    if (!nm.startsWith(pre) || !nm.endsWith(".so") || nm.indexOf('/', pre.length()) >= 0) continue;
                    copy(z.getInputStream(en), new FileOutputStream(new File(dir, nm.substring(pre.length())))); n++;
                }
                z.close();
            }
            if (n == 0 && ai.nativeLibraryDir != null && new File(ai.nativeLibraryDir).isDirectory()) {   // libs only in the installed folder
                File[] fs = new File(ai.nativeLibraryDir).listFiles();
                if (fs != null) for (File f : fs) if (f.getName().endsWith(".so")) { copy(new FileInputStream(f), new FileOutputStream(new File(dir, f.getName()))); n++; }
            }
            for (File f : dir.listFiles()) { f.setReadable(true, false); f.setExecutable(true, false); }
            prefs.edit().putString("gamelib_stamp", stamp).apply();
            log("game libs unpacked: " + n + " for " + abi);
        } catch (Exception e) { log("game libs: " + e); }
        return dir;
    }
    // 1.2: the AML mods next to GTA SA (SAUtils, CamFX, ...) come along when they can be read; libMP is our own
    void copyGameMods(String pkg, File mods) {
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath();
        String[] dirs = { sd + "/Android/data/" + pkg + "/mods", sd + "/Android_unprotected/data/" + pkg + "/mods" };
        for (String d : dirs) {
            File[] fs = new File(d).listFiles(); if (fs == null) continue;
            for (File f : fs) {
                String n = f.getName();
                if (!f.isFile() || !n.endsWith(".so") || n.equalsIgnoreCase("libMP.so")) continue;
                File to = new File(mods, n);
                if (to.isFile() && to.length() == f.length()) continue;
                try { copy(new FileInputStream(f), new FileOutputStream(to)); log("mod copied: " + n); } catch (Exception e) {}
            }
        }
    }
    static boolean zipHas(String zip, String name) { try { ZipFile z = new ZipFile(zip); boolean h = z.getEntry(name) != null; z.close(); return h; } catch (Exception e) { return false; } }
    static boolean dexHas(String apk, String cls) {
        try {
            byte[] needle = cls.getBytes("UTF-8");
            ZipFile z = new ZipFile(apk);
            for (Enumeration<? extends ZipEntry> e = z.entries(); e.hasMoreElements();) {
                ZipEntry en = e.nextElement(); String n = en.getName();
                if (!n.startsWith("classes") || !n.endsWith(".dex")) continue;
                InputStream in = z.getInputStream(en); byte[] buf = new byte[1 << 20]; int keep = 0, r;
                while ((r = in.read(buf, keep, buf.length - keep)) > 0) {
                    int len = keep + r;
                    outer: for (int i = 0; i + needle.length <= len; i++) { for (int j = 0; j < needle.length; j++) if (buf[i + j] != needle[j]) continue outer; in.close(); z.close(); return true; }
                    keep = Math.min(needle.length, len); System.arraycopy(buf, len - keep, buf, 0, keep);
                }
                in.close();
            }
            z.close();
        } catch (Exception e) {}
        return false;
    }
    String launchInApp(String pkg, String join, String nick) {
        try {
            ApplicationInfo ai = gameAi(pkg);
            if (ai == null) return "error: GTA SA is not added";
            String abi = proc64() ? "arm64-v8a" : "armeabi-v7a";
            File gl = unpackGameLibs(pkg, abi);
            migrateObb();
            GameEnv.save(this, pkg, ai, abi, gl.getAbsolutePath(), obbDirFor());
            // AML in Christe reads Android/data/com.christe.mp/mods: libMP for this CPU goes there
            File mods = new File(gameData(), "mods"); mods.mkdirs();
            File lib = new File(mods, "libMP.so");

            int ver = 0; try { ver = getPackageManager().getPackageInfo(getPackageName(), 0).versionCode; } catch (Exception e) {}
            File off = new File(mods, "libMP.so.coop");
            if (off.isFile() && !lib.isFile()) off.renameTo(lib);
            if (!lib.isFile() || prefs.getInt("modlib", 0) != ver || !procAbi().equals(prefs.getString("modlib_abi", ""))) { try { copy(mpLib(proc64()), new FileOutputStream(lib)); prefs.edit().putInt("modlib", ver).putString("modlib_abi", procAbi()).apply(); } catch (Exception e) { log("libMP copy: " + e); } }
            copyGameMods(pkg, mods);
            setupCoop(mods, join, nick);
            new File(gameData(), "files").mkdirs(); new File(gameData(), "configs").mkdirs();
            killGame();
            Intent i = new Intent().setClassName(getPackageName(), "com.christe.mp.Game");
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            if (join != null && join.length() > 0) i.putExtra("christe_join", join);
            if (nick != null && nick.length() > 0) i.putExtra("christe_nick", nick);
            i.putExtra("christe_abi", proc64() ? "arm64-v8a" : "armeabi-v7a");
            i.putExtra("christe_date2", date2().getAbsolutePath());
            i.putExtra("christe_ingame", true);
            startActivity(i);
            log("in-app GTA SA started: " + pkg + " join=" + join);
            return "ok";
        } catch (Exception e) { log("in-app start failed: " + e); return "error: " + e.getMessage(); }
    }
    // ---- Co-op (CoopFusion32 servers): libMP joins them itself (crossplay, 1.3.1), on 32-bit and 64-bit GTA SA.
    // The collaborator's CoopFusion32 mod is not copied, changed or switched in; only 1.3 leftovers are cleaned up.
    String coopProblem() { return ""; }
    void setupCoop(File mods, String join, String nick) {
        File old = new File(mods, "libCoopFusion32.so"), mp = new File(mods, "libMP.so"), off = new File(mods, "libMP.so.coop");
        if (old.isFile() && prefs.getBoolean("coop13", true)) { old.delete(); prefs.edit().putBoolean("coop13", false).apply(); }   // the copy AML Multiplayer 1.3 put there
        if (off.isFile()) { if (!mp.isFile()) off.renameTo(mp); else off.delete(); }
        if (join != null && join.startsWith("coop|")) log("co-op session through libMP: " + join);
    }
    JSONObject coopQuery(String host, int port) {
        JSONObject o = new JSONObject();
        try {
            o.put("ok", false);
            long t0 = System.nanoTime();
            java.net.Socket so = new java.net.Socket(); so.connect(new java.net.InetSocketAddress(host, port), 2500); so.setSoTimeout(2500);
            so.getOutputStream().write("INFO\n".getBytes("UTF-8")); so.getOutputStream().flush();
            java.io.BufferedReader r = new java.io.BufferedReader(new java.io.InputStreamReader(so.getInputStream(), "UTF-8"));
            String line = null; so.setSoTimeout(700);
            try { line = r.readLine(); } catch (Exception e) {}   // a stock CoopFusion32 server answers nothing to INFO: being reachable is enough
            so.close();
            o.put("ms", (int) ((System.nanoTime() - t0) / 1000000L));
            if (line != null && line.startsWith("INFO|")) {
                String[] f = line.split("\\|", -1);
                o.put("ok", true); o.put("name", f.length > 1 ? f[1] : host);
                o.put("players", f.length > 2 ? parse(f[2]) : 0); o.put("max", f.length > 3 ? parse(f[3]) : 0); o.put("ver", f.length > 4 ? f[4] : "");
            } else { o.put("ok", true); o.put("name", host); o.put("ver", ""); }
        } catch (Exception e) { try { o.put("err", String.valueOf(e.getMessage())); } catch (Exception x) {} }
        return o;
    }
    static int parse(String v) { try { return Integer.parseInt(v.trim()); } catch (Exception e) { return 0; } }
    JSONArray coopDiscover() {
        JSONArray out = new JSONArray();
        try {
            DatagramSocket s = new DatagramSocket(); s.setBroadcast(true); s.setSoTimeout(200);
            byte[] q = "COOP_DISCOVER".getBytes("UTF-8");
            java.util.LinkedHashSet<String> hosts = new java.util.LinkedHashSet<String>();
            hosts.add("255.255.255.255"); hosts.add("192.168.43.1"); hosts.add("192.168.49.1"); hosts.add("172.20.10.1"); hosts.add("127.0.0.1");
            try {
                for (Enumeration<java.net.NetworkInterface> en = java.net.NetworkInterface.getNetworkInterfaces(); en.hasMoreElements();) {
                    java.net.NetworkInterface ni = en.nextElement();
                    if (!ni.isUp() || ni.isLoopback()) continue;
                    for (java.net.InterfaceAddress ia : ni.getInterfaceAddresses()) if (ia.getBroadcast() != null) hosts.add(ia.getBroadcast().getHostAddress());
                }
            } catch (Exception e) {}
            for (int port = 6768; port <= 6771; port++) for (String h : hosts) { try { s.send(new DatagramPacket(q, q.length, InetAddress.getByName(h), port)); } catch (Exception e) {} }
            java.util.HashSet<String> seen = new java.util.HashSet<String>();
            long end = System.currentTimeMillis() + 1600; byte[] b = new byte[512];
            while (System.currentTimeMillis() < end) {
                DatagramPacket p = new DatagramPacket(b, b.length);
                try { s.receive(p); } catch (Exception e) { continue; }
                String m = new String(b, 0, p.getLength(), "UTF-8").trim();
                if (!m.startsWith("COOP_HERE|")) continue;
                String[] f = m.split("\\|", -1); if (f.length < 3) continue;
                String host = p.getAddress().getHostAddress(); if (!seen.add(host + ":" + f[2])) continue;
                JSONObject o = new JSONObject();
                o.put("host", host); o.put("name", f[1]); o.put("port", parse(f[2]));
                o.put("players", f.length > 3 ? parse(f[3]) : 0); o.put("max", f.length > 4 ? parse(f[4]) : 0); o.put("ver", f.length > 5 ? f[5] : "");
                out.put(o);
            }
            s.close();
        } catch (Exception e) {}
        return out;
    }
    void killGame() {
        try {
            ActivityManager am = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
            for (ActivityManager.RunningAppProcessInfo p : am.getRunningAppProcesses())
                if ((getPackageName() + ":game").equals(p.processName)) android.os.Process.killProcess(p.pid);
        } catch (Exception e) {}
    }

    // ---- 1.1: Christe's own OBB (Android/obb/com.christe.mp/main.8 + patch.8.com.christe.mp.obb) ----
    static final String[] OBB_KIND = { "main", "patch" };
    File gameObb(String kind) {
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath(), g = prefs.getString("sa_pkg", SA), n = kind + ".8." + g + ".obb";
        String[] dirs = { sd + "/Android/obb/" + g, sd + "/Android_unprotected/obb/" + g, sd + "/Android_unprotected/data/" + g + "/obb" };
        for (String d : dirs) { File f = new File(d, n); if (f.isFile() && f.canRead()) return f; }
        if (!g.equals(SA)) { File f = new File(sd + "/Android/obb/" + SA, kind + ".8." + SA + ".obb"); if (f.isFile() && f.canRead()) return f; }
        return looseObb(kind);   // 1.5.2: GTASA, Download, the storage root (read in place)
    }
    File ownObbFile(String kind) { File d = getObbDir(); if (d == null) d = new File(Environment.getExternalStorageDirectory(), "Android/obb/" + getPackageName()); d.mkdirs(); return new File(d, kind + ".8.com.rockstargames.gtasa.obb"); }
    // 1.3: the AML loaders open <kind>.8.com.rockstargames.gtasa.obb; 1.1/1.2 saved <kind>.8.com.christe.mp.obb
    void migrateObb() {
        for (String k : OBB_KIND) {
            File n = ownObbFile(k), old = new File(n.getParentFile(), k + ".8.com.christe.mp.obb");
            if (old.isFile() && !n.isFile()) old.renameTo(n);
        }
    }
    JSONObject obbStatus() {
        JSONObject o = new JSONObject();
        try {
            migrateObb();
            for (String k : OBB_KIND) {
                JSONObject e = new JSONObject();
                File own = ownObbFile(k), g = gameObb(k);
                e.put("own", own.isFile() ? own.length() : 0); e.put("ownPath", own.getAbsolutePath());
                e.put("game", g != null ? g.length() : 0); e.put("gamePath", g != null ? g.getAbsolutePath() : "");
                o.put(k, e);
            }
            o.put("ready", ownObbFile("main").isFile() || gameObb("main") != null);
            o.put("canAsk", Build.VERSION.SDK_INT >= 23);
            o.put("obbBlocked", !ownObbFile("main").isFile() && gameObb("main") == null && obbBlocked());   // 1.5.2
            o.put("gameLinked", prefs.getString("game_linked", ""));
            ApplicationInfo ai = gameAi(prefs.getString("sa_pkg", SA));
            o.put("gameAdded", ai != null); o.put("gameImported", isImported(ai));
            if (ai != null) { File a = new File(ai.sourceDir); o.put("gameSize", a.length()); try { PackageInfo gp = getPackageManager().getPackageArchiveInfo(a.getAbsolutePath(), 0); if (gp != null && gp.versionName != null) o.put("gameVersion", gp.versionName); } catch (Exception e) {} }
            o.put("gameNeed", has64() && has32() ? "any GTA SA AML .apk: 2.10 (64-bit) or 2.00 (32-bit), AML Multiplayer switches its CPU mode to fit" : has64() ? "GTA SA 2.10 AML (64-bit, this phone has no 32-bit mode)" : "GTA SA 2.00 AML (32-bit)");
            String pk = prefs.getString("sa_pkg", SA); String need = editionNeed(pk);
            o.put("edition", edition()); o.put("has32", has32()); o.put("editionNeed", need); o.put("editionText", editionText(need));
            if (ai != null) { String g = apkAbis(apks(ai)); o.put("gameAbi", "both".equals(g) ? "32-bit + 64-bit" : "64".equals(g) ? "64-bit (arm64-v8a)" : "32".equals(g) ? "32-bit only (armeabi-v7a)" : ""); }
        } catch (Exception e) {}
        return o;
    }
    void progress(String id, String state, long done, long total, String msg) {
        js("window.CX_prog && CX_prog(" + q(id) + "," + q(state) + "," + done + "," + total + "," + q(msg) + ")");
    }
    void copyGameObb(String id) {
        long total = 0, done = 0;
        for (String k : OBB_KIND) { File g = gameObb(k); if (g != null) total += g.length(); }
        if (total == 0) { progress(id, "error", 0, 0, "The GTA SA game files can't be read from here. Allow access or import the files."); return; }
        try {
            for (String k : OBB_KIND) {
                File g = gameObb(k); if (g == null) continue;
                File o = ownObbFile(k), tmp = new File(o.getPath() + ".part");
                if (o.isFile() && o.length() == g.length()) { done += g.length(); continue; }
                InputStream in = new FileInputStream(g); OutputStream out = new FileOutputStream(tmp);
                byte[] b = new byte[1 << 20]; int n; long last = 0;
                while ((n = in.read(b)) > 0) { out.write(b, 0, n); done += n; if (done - last > (8 << 20)) { last = done; progress(id, "copy", done, total, k); } }
                in.close(); out.close();
                o.delete(); tmp.renameTo(o);
            }
            progress(id, "done", total, total, "Game files ready");
        } catch (Exception e) { progress(id, "error", done, total, String.valueOf(e.getMessage())); }
    }
    // ---- 1.5: game files + GTA SA straight from the wagu releases (no picking / uploading big files by hand) ----
    // main.8 + patch.8 (release v5.02.74) into AML Multiplayer's own OBB folder, the GTA SA AML .apk for this CPU
    // (release v5.02.77: 2.10 on 64-bit, 2.00 on 32-bit) as the in-app copy, Vice City's main.11 OBB (v4.13.51).
    // Resumes a cut download (HTTP Range), checks the free space first, never touches the installed games.
    static final String REL = "https://github.com/JebetrexxMC/wagu/releases/download/";
    static final String URL_MAIN = REL + "v5.02.74/main.8.com.rockstargames.gtasa.obb";
    static final String URL_PATCH = REL + "v5.02.74/patch.8.com.rockstargames.gtasa.obb";
    static final String URL_SA64 = REL + "v5.02.77/GTASA.2.10.AML1.4.0.FLA7.6.Unprot.Fix.apk";
    static final String URL_SA32 = REL + "v5.02.77/GTASA.2.00.AML1.4.0.FLA7.6.Unprot.apk";
    static final String URL_VC = REL + "v4.13.51/main.11.com.rockstargames.gtavc.obb";
    long headSize(String url) {
        try {
            java.net.HttpURLConnection c = (java.net.HttpURLConnection) new java.net.URL(url).openConnection();
            c.setRequestMethod("HEAD"); c.setInstanceFollowRedirects(true); c.setConnectTimeout(15000); c.setReadTimeout(15000);
            c.setRequestProperty("User-Agent", "AMLMultiplayer");
            long n = c.getContentLength(); try { n = Long.parseLong(c.getHeaderField("Content-Length")); } catch (Exception e) {}
            c.disconnect(); return n;
        } catch (Exception e) { return -1; }
    }
    // one file: url -> to (via to.part, resumed); base / total = the whole job's progress
    boolean fetch(String id, String url, File to, String label, long base, long total) throws Exception {
        File tmp = new File(to.getPath() + ".part");
        to.getParentFile().mkdirs();
        for (int attempt = 0; attempt < 6; attempt++) {
            long have = tmp.isFile() ? tmp.length() : 0;
            java.net.HttpURLConnection c = (java.net.HttpURLConnection) new java.net.URL(url).openConnection();
            c.setInstanceFollowRedirects(true); c.setConnectTimeout(20000); c.setReadTimeout(30000);
            c.setRequestProperty("User-Agent", "AMLMultiplayer");
            if (have > 0) c.setRequestProperty("Range", "bytes=" + have + "-");
            try {
                int code = c.getResponseCode();
                if (code == 416) { c.disconnect(); break; }   // already complete
                if (code != 200 && code != 206) throw new java.io.IOException("HTTP " + code + " for " + label);
                if (code == 200) have = 0;   // no resume on this server: from the start
                InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(tmp, have > 0);
                byte[] b = new byte[1 << 20]; int n; long done = have, last = 0;
                while ((n = in.read(b)) > 0) { out.write(b, 0, n); done += n; if (done - last > (4 << 20)) { last = done; progress(id, "download", base + done, total, label); } }
                in.close(); out.close(); c.disconnect();
                break;
            } catch (java.io.IOException e) {
                c.disconnect();
                if (attempt == 5) throw e;
                log("download " + label + " cut (" + e.getMessage() + "), resuming");
                try { Thread.sleep(2000L * (attempt + 1)); } catch (InterruptedException ie) {}
            }
        }
        if (to.isFile()) { to.setWritable(true); to.delete(); }
        return tmp.renameTo(to);
    }
    long freeAt(File d) { try { d.mkdirs(); android.os.StatFs st = new android.os.StatFs(d.getAbsolutePath()); return st.getAvailableBytes(); } catch (Exception e) { return Long.MAX_VALUE; } }
    void downloadGameFiles(String id, boolean withApk, boolean withVc) {
        try {
            java.util.List<String[]> jobs = new java.util.ArrayList<String[]>();
            File m = ownObbFile("main"), p = ownObbFile("patch");
            if (!m.isFile() && gameObb("main") == null) jobs.add(new String[] { URL_MAIN, m.getAbsolutePath(), "main.8 OBB" });
            if (!p.isFile() && gameObb("patch") == null) jobs.add(new String[] { URL_PATCH, p.getAbsolutePath(), "patch.8 OBB" });
            if (withApk) jobs.add(new String[] { proc64() ? URL_SA64 : URL_SA32, new File(importedApk().getPath() + ".dl").getAbsolutePath(), proc64() ? "GTA SA 2.10 (64-bit)" : "GTA SA 2.00 (32-bit)" });
            if (withVc) { File vd = getObbDir() == null ? new File(Environment.getExternalStorageDirectory(), "Android/obb/" + getPackageName()) : getObbDir(); jobs.add(new String[] { URL_VC, new File(new File(vd, "vc"), "main.11.com.rockstargames.gtavc.obb").getAbsolutePath(), "Vice City OBB" }); }
            if (jobs.isEmpty()) { progress(id, "done", 1, 1, "Game files are already there"); return; }
            long total = 0; long[] sz = new long[jobs.size()];
            for (int i = 0; i < jobs.size(); i++) { sz[i] = headSize(jobs.get(i)[0]); if (sz[i] > 0) total += sz[i]; }
            File obbDir = m.getParentFile();
            if (total > 0 && freeAt(obbDir) < total + (200L << 20)) { progress(id, "error", 0, total, "Not enough free space: " + (total >> 20) + " MB needed"); return; }
            long base = 0;
            for (int i = 0; i < jobs.size(); i++) {
                String[] j = jobs.get(i); File to = new File(j[1]);
                if (!fetch(id, j[0], to, j[2], base, total)) throw new java.io.IOException("could not save " + j[2]);
                base += sz[i] > 0 ? sz[i] : to.length();
                if (to.getName().endsWith(".dl")) {   // the GTA SA .apk: the same checks as Add GTA SA
                    PackageInfo pi = getPackageManager().getPackageArchiveInfo(to.getAbsolutePath(), 0);
                    java.util.List<String> one = new java.util.ArrayList<String>(); one.add(to.getAbsolutePath());
                    if (pi == null || apkAbis(one).length() == 0) { to.delete(); throw new java.io.IOException("the downloaded GTA SA is not a game APK"); }
                    File dst = importedApk(); if (dst.isFile()) { dst.setWritable(true); dst.delete(); }
                    to.renameTo(dst); dst.setReadOnly();
                    prefs.edit().putString("game_src", "imported").putString("gamelib_stamp", "").apply();
                    log("GTA SA downloaded: " + pi.packageName + " " + pi.versionName + " " + dst.length());
                }
            }
            progress(id, "done", total, total, "Game files ready - tap Play");
        } catch (Exception e) { progress(id, "error", 0, 0, "Download failed: " + e.getMessage() + " (tap again to resume)"); }
    }
    String importId = "";
    static final int REQ_OBB = 41, REQ_APK = 42;
    void pickApk() {
        runOnUiThread(new Runnable() { public void run() {
            try {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
                startActivityForResult(i, REQ_APK);
            } catch (Exception e) { toast("No file picker on this phone"); }
        }});
    }
    void importApk(final Uri uri, final String id) {
        new Thread(new Runnable() { public void run() {
            File to = importedApk(), tmp = new File(to.getPath() + ".part");
            long total = 0, done = 0;
            try {
                try { Cursor c = getContentResolver().query(uri, null, null, null, null); if (c != null && c.moveToFirst()) total = c.getLong(c.getColumnIndex(OpenableColumns.SIZE)); if (c != null) c.close(); } catch (Exception e) {}
                InputStream in = getContentResolver().openInputStream(uri); OutputStream out = new FileOutputStream(tmp);
                byte[] b = new byte[1 << 20]; int r; long last = 0;
                while ((r = in.read(b)) > 0) { out.write(b, 0, r); done += r; if (done - last > (4 << 20)) { last = done; progress(id, "copy", done, total, "GTA SA"); } }
                in.close(); out.close();
                String abi = proc64() ? "arm64-v8a" : "armeabi-v7a";
                PackageInfo pi = getPackageManager().getPackageArchiveInfo(tmp.getAbsolutePath(), 0);
                if (pi == null) { tmp.delete(); progress(id, "error", 0, 0, "That file is not an APK"); return; }
                java.util.List<String> one = new java.util.ArrayList<String>(); one.add(tmp.getAbsolutePath());
                String g = apkAbis(one);
                if (g.length() == 0) { tmp.delete(); progress(id, "error", 0, 0, "This APK has no GTA SA game inside (no lib/arm64-v8a or lib/armeabi-v7a libGTASA.so)"); return; }
                if ("32".equals(g) && !has32()) { tmp.delete(); progress(id, "error", 0, 0, editionText("no32")); return; }
                if ("64".equals(g) && !has64()) { tmp.delete(); progress(id, "error", 0, 0, editionText("no64")); return; }
                if (!g.equals("both") && !g.equals(proc64() ? "64" : "32")) log("GTA SA added for the other edition: " + g + "-bit (no " + abi + ")");
                if (!dexHas(tmp.getAbsolutePath(), "com/fastman92/main_activity_launcher")) log("imported APK has no fastman92 launcher code: " + pi.packageName);
                if (to.isFile()) { to.setWritable(true); to.delete(); }
                tmp.renameTo(to); to.setReadOnly();
                prefs.edit().putString("game_src", "imported").putString("gamelib_stamp", "").apply();
                log("GTA SA added: " + pi.packageName + " " + pi.versionName + " " + to.length());
                progress(id, "done", done, done, "GTA SA " + (pi.versionName == null ? "" : pi.versionName) + " added");
            } catch (Exception e) { tmp.delete(); progress(id, "error", done, total, String.valueOf(e.getMessage())); }
        }}).start();
    }
    void pickObb() {
        runOnUiThread(new Runnable() { public void run() {
            try {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
                i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                startActivityForResult(i, REQ_OBB);
            } catch (Exception e) { toast("No file picker on this phone"); }
        }});
    }
    @Override protected void onActivityResult(int req, int res, final Intent data) {
        super.onActivityResult(req, res, data);
        if (req == REQ_APK) {
            if (res != RESULT_OK || data == null || data.getData() == null) { progress(importId, "cancel", 0, 0, ""); return; }
            importApk(data.getData(), importId); return;
        }
        if (req != REQ_OBB) return;
        if (res != RESULT_OK || data == null) { progress(importId, "cancel", 0, 0, ""); return; }
        final java.util.ArrayList<Uri> uris = new java.util.ArrayList<Uri>();
        if (data.getClipData() != null) for (int i = 0; i < data.getClipData().getItemCount(); i++) uris.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        final String id = importId;
        new Thread(new Runnable() { public void run() {
            long total = 0, done = 0; int ok = 0;
            String[] names = new String[uris.size()]; long[] sizes = new long[uris.size()];
            for (int i = 0; i < uris.size(); i++) {
                names[i] = ""; sizes[i] = 0;
                try { Cursor c = getContentResolver().query(uris.get(i), null, null, null, null); if (c != null && c.moveToFirst()) { names[i] = c.getString(c.getColumnIndex(OpenableColumns.DISPLAY_NAME)); sizes[i] = c.getLong(c.getColumnIndex(OpenableColumns.SIZE)); } if (c != null) c.close(); } catch (Exception e) {}
                total += sizes[i];
            }
            try {
                for (int i = 0; i < uris.size(); i++) {
                    String n = names[i] == null ? "" : names[i].toLowerCase();
                    String kind = n.startsWith("patch") ? "patch" : n.startsWith("main") ? "main" : "";
                    if (kind.length() == 0 || !n.endsWith(".obb")) continue;
                    File o = ownObbFile(kind), tmp = new File(o.getPath() + ".part");
                    InputStream in = getContentResolver().openInputStream(uris.get(i)); OutputStream out = new FileOutputStream(tmp);
                    byte[] b = new byte[1 << 20]; int r; long last = 0;
                    while ((r = in.read(b)) > 0) { out.write(b, 0, r); done += r; if (done - last > (8 << 20)) { last = done; progress(id, "copy", done, total, kind); } }
                    in.close(); out.close(); o.delete(); tmp.renameTo(o); ok++;
                }
                progress(id, ok > 0 ? "done" : "error", total, total, ok > 0 ? ok + " game file(s) imported" : "Pick the main.8 / patch.8 game files");
            } catch (Exception e) { progress(id, "error", done, total, String.valueOf(e.getMessage())); }
        }}).start();
    }
    void askObbAccess() {
        runOnUiThread(new Runnable() { public void run() {
            try {
                if (Build.VERSION.SDK_INT >= 23) requestPermissions(new String[] { "android.permission.READ_EXTERNAL_STORAGE", "android.permission.WRITE_EXTERNAL_STORAGE" }, 7);
                // Android 11+: an app allowed to install apps may read other apps' Android/obb
                if (Build.VERSION.SDK_INT >= 26 && !getPackageManager().canRequestPackageInstalls())
                    startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + getPackageName())));
            } catch (Exception e) { toast("Open Settings > Apps > AML Multiplayer > Install unknown apps"); }
        }});
    }

    // ---- 1.1: the MP files (files/TYFMC/MP) for the GTA SA inside Christe, from the wagu repo -----------
    void downloadMpFiles(String id) {
        File to = new File(gameData(), "files/TYFMC/MP"); to.mkdirs();
        long done = 0, total = 0; int n = 0;
        try {
            HttpURLConnection c = (HttpURLConnection) new URL("https://raw.githubusercontent.com/JebetrexxMC/wagu/main/assets/MP/MP.zip").openConnection();
            c.setConnectTimeout(10000); c.setReadTimeout(30000); c.setRequestProperty("User-Agent", "AMLMultiplayer/1.3 (Android)");
            total = c.getContentLength();
            final long[] got = { 0 };
            final long tot = total; final String fid = id;
            InputStream raw = new java.io.FilterInputStream(c.getInputStream()) {
                long last = 0;
                @Override public int read(byte[] b, int o, int l) throws java.io.IOException { int r = super.read(b, o, l); if (r > 0) { got[0] += r; if (got[0] - last > (2 << 20)) { last = got[0]; progress(fid, "download", got[0], tot, "MP files"); } } return r; }
            };
            ZipInputStream z = new ZipInputStream(new java.io.BufferedInputStream(raw, 1 << 16));
            String base = to.getCanonicalPath();
            for (ZipEntry e; (e = z.getNextEntry()) != null;) {
                String nm = e.getName(); int at = nm.indexOf("assets/MP/"), cut = 10;
                if (at < 0) { at = nm.indexOf("TYFMC/MP/"); cut = 9; }
                if (at < 0) continue;
                String rel = nm.substring(at + cut); if (rel.length() == 0) continue;
                File f = new File(to, rel); if (!f.getCanonicalPath().startsWith(base)) continue;
                if (e.isDirectory()) { f.mkdirs(); continue; }
                f.getParentFile().mkdirs();
                OutputStream out = new FileOutputStream(f); byte[] b = new byte[65536]; int r;
                while ((r = z.read(b)) > 0) out.write(b, 0, r);
                out.close(); n++;
            }
            z.close(); c.disconnect();
            progress(id, "done", total, total, n + " MP files ready");
        } catch (Exception e) { progress(id, "error", done, total, String.valueOf(e.getMessage())); }
    }

    // ---- 1.1: LAN servers (MP's own query, the same as the game: PKT_QUERY 14 -> PKT_INFO 15) ---------
    void lanScan(String id) {
        JSONArray out = new JSONArray();
        try {
            DatagramSocket s = new DatagramSocket(); s.setBroadcast(true); s.setSoTimeout(150);
            byte[] q = new byte[5]; int t0 = (int) (System.currentTimeMillis() & 0x7fffffff);
            q[0] = 14; q[1] = (byte) t0; q[2] = (byte) (t0 >> 8); q[3] = (byte) (t0 >> 16); q[4] = (byte) (t0 >> 24);
            int[] ports = { 1922, 1923, 1924, 1930, 1931, 1932, 1933, 1934 };
            java.util.LinkedHashSet<String> hosts = new java.util.LinkedHashSet<String>();
            hosts.add("255.255.255.255"); hosts.add("192.168.43.1"); hosts.add("192.168.49.1"); hosts.add("172.20.10.1"); hosts.add("127.0.0.1");
            try {
                for (Enumeration<java.net.NetworkInterface> en = java.net.NetworkInterface.getNetworkInterfaces(); en.hasMoreElements();) {
                    java.net.NetworkInterface ni = en.nextElement();
                    if (!ni.isUp() || ni.isLoopback() || ni.getName().startsWith("rmnet") || ni.getName().startsWith("ccmni")) continue;
                    for (java.net.InterfaceAddress ia : ni.getInterfaceAddresses()) {
                        if (!(ia.getAddress() instanceof java.net.Inet4Address)) continue;
                        if (ia.getBroadcast() != null) hosts.add(ia.getBroadcast().getHostAddress());
                        byte[] a = ia.getAddress().getAddress();
                        for (int h = 1; h < 255; h++) hosts.add((a[0] & 255) + "." + (a[1] & 255) + "." + (a[2] & 255) + "." + h);
                    }
                }
            } catch (Exception e) {}
            for (int port : ports) for (String h : hosts) { try { s.send(new DatagramPacket(q, q.length, InetAddress.getByName(h), port)); } catch (Exception e) {} }
            java.util.HashSet<String> seen = new java.util.HashSet<String>();
            long end = System.currentTimeMillis() + 1800;
            byte[] b = new byte[1024];
            while (System.currentTimeMillis() < end) {
                DatagramPacket p = new DatagramPacket(b, b.length);
                try { s.receive(p); } catch (Exception e) { continue; }
                int len = p.getLength(); if (len < 42 || b[0] != 15) continue;
                String key = p.getAddress().getHostAddress() + ":" + p.getPort(); if (!seen.add(key)) continue;
                JSONObject o = new JSONObject();
                o.put("host", p.getAddress().getHostAddress()); o.put("port", p.getPort());
                int rt = (b[1] & 255) | ((b[2] & 255) << 8) | ((b[3] & 255) << 16) | ((b[4] & 255) << 24);
                o.put("ping", Math.max(1, (int) ((System.currentTimeMillis() & 0x7fffffff) - rt)));
                o.put("players", b[7] & 255); o.put("max", b[8] & 255); o.put("region", b[9] & 255);
                o.put("name", cstr(b, 10, 32));
                if (len >= 43) o.put("locked", b[42] != 0);
                if (len >= 44) o.put("icon", b[43] & 255);
                if (len >= 68) o.put("lang", cstr(b, 44, 24));
                if (len >= 72 + 8 + 1 + 24) { o.put("cc", cstr(b, 72, 8)); o.put("modeCol", b[80] & 255); o.put("mode", cstr(b, 81, 24)); }
                if (len >= 105 + 96) o.put("tags", cstr(b, 105, 96));
                if (len >= 201 + 160) o.put("desc", cstr(b, 201, 160));
                out.put(o);
            }
            s.close();
        } catch (Exception e) {}
        js("window.CX_lan && CX_lan(" + q(id) + "," + q(out.toString()) + ")");
    }
    static String cstr(byte[] b, int at, int n) {
        int e = at; while (e < at + n && e < b.length && b[e] != 0) e++;
        try { return new String(b, at, e - at, "UTF-8"); } catch (Exception x) { return ""; }
    }
}
