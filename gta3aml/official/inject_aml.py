#!/usr/bin/env python3
"""Add AML to the official GTA III 1.8 APK (War Drum, com.rockstar.gta3, armeabi-v7a).

Usage: inject_aml.py <grand-theft-auto-3-v1.8.apk> <armeabi-v7a/libAML.so> <out-unsigned.apk>
Needs apktool.jar (APKTOOL env, default ./apktool.jar) and java.
After: zipalign -p -f 4 out-unsigned.apk aligned.apk && apksigner sign --ks KEY --out GTA3.1.8.AML.apk aligned.apk
"""
import os, shutil, subprocess, sys, tempfile, zipfile

src_apk, aml_so, out_apk = sys.argv[1:4]
apktool = os.environ.get("APKTOOL", "apktool.jar")
work = tempfile.mkdtemp()
subprocess.run(["java", "-jar", apktool, "d", "-f", src_apk, "-o", f"{work}/dec"], check=True)
smali = f"{work}/dec/smali/com/rockstar/gta3/GTA3.smali"
s = open(smali).read()
old = '    const-string v0, "R1"\n\n    invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V\n'
if s.count(old) != 1:
    sys.exit("loadLibrary(\"R1\") not found once; not the 1.8 APK?")
s = s.replace(old, old + '\n    const-string v0, "AML"\n\n    invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V\n')
open(smali, "w").write(s)
subprocess.run(["java", "-jar", apktool, "b", f"{work}/dec", "-o", f"{work}/built.apk"], check=True)
dex = zipfile.ZipFile(f"{work}/built.apk").read("classes.dex")

src = zipfile.ZipFile(src_apk)
with zipfile.ZipFile(out_apk, "w") as out:
    for i in src.infolist():
        if i.filename.startswith("META-INF/"):
            continue
        out.writestr(i, dex if i.filename == "classes.dex" else src.read(i), compress_type=i.compress_type)
    zi = zipfile.ZipInfo("lib/armeabi-v7a/libAML.so", (2019, 5, 15, 12, 13, 0))
    zi.external_attr = 0o644 << 16
    out.writestr(zi, open(aml_so, "rb").read(), compress_type=zipfile.ZIP_DEFLATED)
shutil.rmtree(work)
print("wrote", out_apk)
