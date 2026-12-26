#!/usr/bin/env python3
# 3.34: builds release/MP-<v>-client.zip, release/MP-<v>-full.zip and release/HiveMQ-kit-<v>.zip
# 5.01.03: + release/MP-<v>-Package.zip and release/INSTALL.txt; needs bin/ViceLoader.apk (CI artifact)
# from bin/, assets/MP, docs/ and the HiveMQ/ folder (same layout as the 3.32 zips).
import os, sys, zipfile
V = sys.argv[1]
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
def tree(z, src, dst, skip=()):
    for d, _, fs in os.walk(src):
        for f in sorted(fs):
            p = os.path.join(d, f); rel = os.path.relpath(p, src)
            if any(rel.startswith(s) for s in skip): continue
            z.write(p, dst + "/" + rel.replace(os.sep, "/"))
# 5.01.16: the neon backgrounds/flags are built into libMP*.so (neon_embed writes them to files/TYFMC/MP/neon on start),
# so the zips leave the loose copies out: the 1080p background pushed MP.zip / the client zip past GitHub's 100 MB.
ASKIP = ("MP.zip", "neon/nb_bg1080.png", "neon/nb_bg.png", "neon/nb_flags.png",
         "Screenshot_",   # 5.02.01: the README preview picture (not used by the game)
         # 5.02.01: the same file as moonloader/lib/fAwesome6.lua (2.9 MB); a mod's own lib/ is searched after
         # moonloader/lib, so HassleHUD gets the same file - MP.zip was 101.8 MB with it
         "moonloader/lua_scripts/Hasslehud/lib/fAwesome6.lua")
# 5.02.01: the zips committed to the repo (assets/MP/MP.zip, release/MP-<v>-client.zip) leave out the APKs too:
# they are separate release assets, and MP.zip reached 99.75 MB of GitHub's 100 MB file limit.
REPO_LIMIT = 95 * 1024 * 1024
def zf(path): return zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9)
old = zipfile.ZipFile("release/MP-3.32-client.zip")
inst = old.read("MP-3.31-client/INSTALL.txt").decode("utf-8", "replace").replace("3.31", V).replace("3.32", V)
admin = zipfile.ZipFile("release/MP-3.32-full.zip").read("MP-3.32/ADMIN_KEY_README.txt")
MOD = """MP moderators (3.35.2)
======================
Moderators are NOT the admin key (admin.txt).

3.35.2: the MP moderator key. Put Android/data/com.rockstargames.gtasa/files/TYFMC/MP/moderator.txt
(the MP moderator key on one line, get it from the MP owner) on your phone and you are "[MOD] your name"
on every updated MP server, with any name - no server list needed.

Or a server owner picks their own moderators:

Server owner (VPS / Termux / Oracle): make moderator.txt next to mp_server, one line per moderator:
    # name  key (8+ characters, no spaces)
    Juan   juan-secret-key-123
  (or mp_server ... --mods /path/to/moderator.txt; a server hosted in the game reads
   Android/data/com.rockstargames.gtasa/files/TYFMC/MP/moderators_server.txt)

Moderator (phone): put the same key in Android/data/com.rockstargames.gtasa/files/TYFMC/MP/moderator.txt
(just the key on one line) and join with that player name. You get "[MOD] name" in the name tag,
chat and kill feed, and can kick / mute players and switch cheats on that server (ban = admin only).

3.40.1: the name Trunk is reserved for moderators (like SENJI for the admin).
Only a phone with moderator.txt holding an MP moderator key (or a key the server owner
listed for Trunk: "Trunk  MOD:<key>" or "Trunk  <key>") can join as Trunk. It shows as
"[MOD] Trunk" in the name tag, chat, kill feed and player list, with the moderator permissions
on the 4 default servers. Without the key the name box says "Reserved (moderator)" and every
3.40.1 server refuses the join. Spaces / line breaks around the key don't matter any more.
"""
kit_skip = ("oracle/", "cloud/")   # the kit zip keeps the 3.33 file set; the full repo has everything
with zf("release/MP-%s-client.zip" % V) as z:
    c = "MP-%s-client" % V
    # 3.59: both APKs (5.02.01: no longer inside, they are release assets: MP-Voice.apk, MP-Textdraw-Editor.apk)
    z.writestr(c + "/INSTALL.txt", inst); z.writestr(c + "/MODERATOR_README.txt", MOD)
    z.write("bin/libMP64.so", c + "/lib/arm64-v8a/libMP64.so"); z.write("bin/libMP32.so", c + "/lib/armeabi-v7a/libMP32.so")
    tree(z, "assets/MP", c + "/files/TYFMC/MP", ASKIP)   # 4.12.7: files/TYFMC/MP
with zf("release/HiveMQ-kit-%s.zip" % V) as z: tree(z, "HiveMQ", "HiveMQ-kit", kit_skip)
# 5.01.03: the full zip = lib/<abi>/libMP*.so (MonetLoader built in, no separate libmonetloader.so), assets/MP,
# apks/ (ViceLoader.apk + the helper apps) and INSTALL.txt from tools/INSTALL_template.txt. mp_selftest.lua stays inside
# assets/MP/moonloader/tests (no loose copy next to the zip).
def find_apk(n):
    for d in ("bin", "release", "viceloader/build"):
        if os.path.isfile(os.path.join(d, n)): return os.path.join(d, n)
    return None
VL = find_apk("ViceLoader.apk")
if not VL: sys.exit("ViceLoader.apk missing: put the CI build (gh run download <viceloader run>) in bin/ViceLoader.apk")
APKS = [(n, find_apk(n)) for n in ("ViceLoader.apk", "Moquil.apk", "MP-Voice.apk", "MP-Textdraw-Editor.apk")]
APKS = [(n, a) for n, a in APKS if a]
INST = open("tools/INSTALL_template.txt", encoding="utf-8").read().replace("{V}", V)
# 5.02.44: the menu song is no longer shipped (it streams from Host/Media like solo.m4a / dz_ambient.mp3; MP deletes
# an old files/TYFMC/MP/neon_mainmenu.mp3). music=True is kept for the call sites but does nothing.
MUSIC = "Host/Media/neon_mainmenu.mp3"
def full_zip(path, with_vl=True, package=False, apks=True, music=False):
    with zf(path) as z:
        f = ("MP-%s-Package" if package else "MP-%s") % V
        for n, a in (APKS if apks else []):
            if n == "ViceLoader.apk" and not with_vl: continue
            z.write(a, f + "/apks/" + n)
        z.write("bin/libMP64.so", f + "/lib/arm64-v8a/libMP64.so"); z.write("bin/libMP32.so", f + "/lib/armeabi-v7a/libMP32.so")
        tree(z, "assets/MP", f + "/assets/MP", ASKIP)
        if False and music and os.path.isfile(MUSIC):
            z.write(MUSIC, f + "/assets/MP/neon_mainmenu.mp3")
            z.writestr(f + "/assets/MP/neon_mainmenu.mp3.ok", "%d\n" % os.path.getsize(MUSIC))
        inst = INST
        if package:
            inst = inst.replace("  assets/MP/   ", "  " + ("MP_%s.zip" % V).ljust(33) + "the same release as one zip (lib + assets + apks + INSTALL.txt)\n  assets/MP/   ", 1)
            z.write("release/MP-%s-full.zip" % V, f + "/MP_%s.zip" % V)
        if not apks: inst += "\nThis zip has no apks/ folder: download ViceLoader.apk, Moquil.apk, MP-Voice.apk and\nMP-Textdraw-Editor.apk from the release page (https://github.com/JebetrexxMC/wagu/releases/latest).\n"
        z.writestr(f + "/INSTALL.txt", inst)
full_zip("release/MP-%s-full.zip" % V, music=True)
full_zip("release/MP-%s-Package.zip" % V, package=True, music=True)   # the full zip + everything unpacked next to it
open("release/INSTALL.txt", "w", encoding="utf-8").write(INST)
# 4.13.20: assets/MP/MP.zip = the full zip, the direct download link of the Discord /changelog post.
# 5.01.03: without ViceLoader.apk there (GitHub refuses files over 100 MB in the repo); the release zip has it
full_zip("assets/MP/MP.zip", with_vl=False, apks=False)   # 5.02.01: no APKs (release assets)
for _p in ("assets/MP/MP.zip", "release/MP-%s-client.zip" % V):
    # 5.02.98: a warning, not an exit - the HassleHUD frames + neon/intl pictures pushed MP.zip to 160 MB; the
    # oversized zip stays a release asset only (don't commit it), the release itself still gets built
    if os.path.getsize(_p) > REPO_LIMIT: print("WARNING: %s is %d bytes, over the %d limit for files in the repo: release asset only, don't commit it" % (_p, os.path.getsize(_p), REPO_LIMIT))
print("release/MP-%s-Package.zip" % V, os.path.getsize("release/MP-%s-Package.zip" % V))
for n in ("client", "full"): print("release/MP-%s-%s.zip" % (V, n), os.path.getsize("release/MP-%s-%s.zip" % (V, n)))
print("release/HiveMQ-kit-%s.zip" % V, os.path.getsize("release/HiveMQ-kit-%s.zip" % V))
# 4.05.4: keep docs/release.json on the new version (it was stuck at 4.01, so the website's
# downloads/ still handed out the 4.01 files). The website builds downloads/ from this file.
import json, datetime, re as _re
_rp = "docs/release.json"; _r = json.load(open(_rp))
_sup = []
try:
    _m = _re.search(r"SUPPORTED = \[([^\]]*)\]", open("tools/make_versions.py").read())
    _sup = [x.strip().strip("'\"") for x in _m.group(1).split(",") if x.strip()]
except Exception: pass
_r["tag_name"] = "v" + V; _r["name"] = "MP Multiplayer " + V
_r["published_at"] = datetime.date.today().isoformat()
if _sup: _r["also_supported"] = ", ".join("v" + x for x in _sup if x != V)
_r["assets"] = [{"name": n, "size": os.path.getsize(n), "download_count": 0} for n in (
    "bin/libMP32.so", "bin/libMP64.so", "release/MP-%s-full.zip" % V, "release/MP-%s-client.zip" % V,
    "release/HiveMQ-kit-%s.zip" % V, "release/MP-Textdraw-Editor.apk", "release/MP-Voice.apk", "release/Moquil.apk", VL) if n and os.path.isfile(n)]
json.dump(_r, open(_rp, "w"), indent=1); open(_rp, "a").write("\n")
print(_rp, _r["tag_name"])
