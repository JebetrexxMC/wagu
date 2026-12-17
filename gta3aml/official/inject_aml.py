#!/usr/bin/env python3
"""Build GTA III AML 1.3 from the official GTA III 1.8 APK (War Drum, com.rockstar.gta3, armeabi-v7a).

Usage: inject_aml.py <grand-theft-auto-3-v1.8.apk> <armeabi-v7a/libAML.so> <out-unsigned.apk> [--full <main.5.com.rockstar.gta3.obb>]
Needs java, javac, d8 and env APKTOOL (apktool.jar), ANDROID_JAR (android.jar API 26+), D8 (default d8).
After: zipalign -p -f 4 out-unsigned.apk aligned.apk && apksigner sign --ks KEY --out GTA3.1.8.AML1.2.apk aligned.apk
"""
import glob, os, shutil, subprocess, sys, tempfile, zipfile

src_apk, aml_so, out_apk = sys.argv[1:4]
obb = sys.argv[sys.argv.index("--full") + 1] if "--full" in sys.argv else None
here = os.path.dirname(os.path.abspath(__file__))
apktool = os.environ.get("APKTOOL", "apktool.jar")
android_jar = os.environ["ANDROID_JAR"]
work = tempfile.mkdtemp()
subprocess.run(["java", "-jar", apktool, "d", "-f", src_apk, "-o", f"{work}/dec"], check=True)

def patch(path, old, new):
    s = open(path).read()
    if s.count(old) != 1:
        sys.exit(f"{path}: pattern not found once; not the 1.8 APK?")
    open(path, "w").write(s.replace(old, new))

IMM = "    invoke-static {p0}, Lcom/thirtyfoxmc/gta3aml/Immersive;->apply(Landroid/app/Activity;)V\n"
gta3 = f"{work}/dec/smali/com/rockstar/gta3/GTA3.smali"
old = '    const-string v0, "R1"\n\n    invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V\n'
patch(gta3, old, old + '\n    const-string v0, "AML"\n\n    invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V\n')
sup = "    invoke-super {p0, p1}, Lcom/wardrumstudios/utils/WarMedia;->onCreate(Landroid/os/Bundle;)V\n"
patch(gta3, sup, sup + "\n" + IMM)
hide = ".method public hideSystemUI()V\n    .locals 2\n\n    .prologue\n"
patch(f"{work}/dec/smali/com/nvidia/devtech/NvEventQueueActivity.smali", hide, hide + IMM + "\n")

man = f"{work}/dec/AndroidManifest.xml"
s = open(man).read()
app = '<application android:icon="@drawable/icon" android:isGame="true" android:label="GTA: III">'
s = s.replace(app, app.replace(">", ' android:resizeableActivity="true">') +
              '\n        <meta-data android:name="android.max_aspect" android:value="3.0"/>'
              '\n        <meta-data android:name="android.notch_support" android:value="true"/>'
              '\n        <meta-data android:name="notch.config" android:value="landscape"/>')
s = s.replace('android:screenOrientation="landscape"',
              'android:maxAspectRatio="3.0" android:resizeableActivity="true" android:screenOrientation="landscape"')
act = '        <activity android:exported="false" android:label="GTA: III" android:name="com.thirtyfoxmc.gta3aml.ObbSetup" ' \
      'android:maxAspectRatio="3.0" android:resizeableActivity="true" android:screenOrientation="landscape" ' \
      'android:theme="@android:style/Theme.NoTitleBar.Fullscreen"/>\n'
s = s.replace('        <activity android:configChanges=', act + '        <activity android:configChanges=', 1)
if True:  # 1.3: ObbSetup is the launcher of both APKs (it installs the bundled mods; small APK: no OBB copy)
    i = s.index('android:name=".GTA3"'); a = s.index("<intent-filter>", i); b = s.index("</activity>", i)
    filters = s[a:b]
    s = s[:a] + s[b:]
    s = s.replace(act, act.replace('android:exported="false"', 'android:exported="true"')[:-3] + ">\n            " + filters + "</activity>\n")
perm = '<uses-permission android:name="android.permission.BLUETOOTH"/>'
s = s.replace(perm, perm + '\n    <uses-permission android:name="android.permission.RECORD_AUDIO"/>'   # 1.3: MP voice chat
                         '\n    <uses-permission android:name="android.permission.MODIFY_AUDIO_SETTINGS"/>', 1)
open(man, "w").write(s)
subprocess.run(["java", "-jar", apktool, "b", f"{work}/dec", "-o", f"{work}/built.apk"], check=True)
built = zipfile.ZipFile(f"{work}/built.apk")
rep = {n: built.read(n) for n in ("classes.dex", "AndroidManifest.xml")}

os.makedirs(f"{work}/cls"); os.makedirs(f"{work}/dex2")
subprocess.run(["javac", "-source", "8", "-target", "8", "-bootclasspath", android_jar, "-d", f"{work}/cls"]
               + glob.glob(f"{here}/installer/*.java"), check=True)
subprocess.run([os.environ.get("D8", "d8"), "--min-api", "24", "--lib", android_jar, "--output", f"{work}/dex2"]
               + glob.glob(f"{work}/cls/**/*.class", recursive=True), check=True)

def add(out, name, data):
    zi = zipfile.ZipInfo(name, (2019, 5, 15, 12, 13, 0)); zi.external_attr = 0o644 << 16
    out.writestr(zi, data, compress_type=zipfile.ZIP_DEFLATED)

src = zipfile.ZipFile(src_apk)
with zipfile.ZipFile(out_apk, "w") as out:
    for i in src.infolist():
        if not i.filename.startswith("META-INF/"):
            out.writestr(i, rep.get(i.filename) or src.read(i), compress_type=i.compress_type)
    add(out, "classes2.dex", open(f"{work}/dex2/classes.dex", "rb").read())
    add(out, "lib/armeabi-v7a/libAML.so", open(aml_so, "rb").read())
    # 1.3: both APKs bundle the mods (libGTA3Starter.so + bin/libMP32.so), stored; ObbSetup installs / updates them
    bundled = sorted(glob.glob(f"{here}/mods/*.so"))
    mp = os.path.join(here, "..", "..", "bin", "libMP32.so")
    if os.path.isfile(mp) and "--no-mp" not in sys.argv: bundled.append(mp)
    for m in bundled:
        zi = zipfile.ZipInfo("assets/gta3aml/mods/" + os.path.basename(m), (2019, 5, 15, 12, 13, 0)); zi.external_attr = 0o644 << 16
        out.writestr(zi, open(m, "rb").read(), compress_type=zipfile.ZIP_STORED)
    if obb:
        zi = zipfile.ZipInfo("assets/gta3aml/main.5.com.rockstar.gta3.obb", (2019, 5, 15, 12, 13, 0)); zi.external_attr = 0o644 << 16
        with open(obb, "rb") as f, out.open(zi, "w", force_zip64=True) as w:
            shutil.copyfileobj(f, w, 1 << 24)
shutil.rmtree(work)
print("wrote", out_apk)
