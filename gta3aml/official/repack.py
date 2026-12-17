#!/usr/bin/env python3
"""GTA III AML 1.3: update an already built GTA III AML APK (small or Full) without the official game APK.

Usage: repack.py <in.apk> <out-unsigned.apk> [--res <apktool-built.apk>] [--put <entry>=<file> ...] [--mod <file.so> ...]
  --res   take AndroidManifest.xml, resources.arsc and res/ from this APK (apktool d -s / edit the manifest / apktool b)
  --put   replace or add one entry (e.g. classes2.dex=dex2/classes.dex for the rebuilt installer/*.java)
  --mod   bundle a mod at assets/gta3aml/mods/<name>, stored (not compressed: ObbSetup reads its size from openFd)
Everything else is copied as it is, without META-INF/ (the old signature). Then:
  zipalign -p -f 4 out-unsigned.apk aligned.apk && apksigner sign --ks <keystore> --out out.apk aligned.apk
"""
import os, shutil, sys, zipfile

src_apk, out_apk = sys.argv[1], sys.argv[2]
args = sys.argv[3:]
def opt(name):
    return [args[i + 1] for i, a in enumerate(args) if a == name and i + 1 < len(args)]
res = opt("--res")
puts = dict(p.split("=", 1) for p in opt("--put"))
mods = {"assets/gta3aml/mods/" + os.path.basename(m): m for m in opt("--mod")}
DATE = (2019, 5, 15, 12, 13, 0)

def from_res(n):
    return n == "AndroidManifest.xml" or n == "resources.arsc" or n.startswith("res/")

def entry(name, compress):
    zi = zipfile.ZipInfo(name, DATE); zi.external_attr = 0o644 << 16; zi.compress_type = compress
    return zi

src = zipfile.ZipFile(src_apk)
r = zipfile.ZipFile(res[0]) if res else None
with zipfile.ZipFile(out_apk, "w", allowZip64=True) as out:
    for i in src.infolist():
        n = i.filename
        if n.startswith("META-INF/") or n in puts or n in mods or (r and from_res(n)):
            continue
        with src.open(i) as rd, out.open(i, "w", force_zip64=i.file_size > 0x7fffffff) as w:
            shutil.copyfileobj(rd, w, 1 << 24)
    if r:
        for i in r.infolist():
            if from_res(i.filename):
                # resources.arsc must stay uncompressed (Android 11+ refuses a compressed one)
                c = zipfile.ZIP_STORED if i.filename == "resources.arsc" else i.compress_type
                out.writestr(entry(i.filename, c), r.read(i))
    for n, f in puts.items():
        out.writestr(entry(n, zipfile.ZIP_DEFLATED), open(f, "rb").read())
    for n, f in mods.items():
        out.writestr(entry(n, zipfile.ZIP_STORED), open(f, "rb").read())
print("wrote", out_apk)
