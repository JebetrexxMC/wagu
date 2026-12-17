#!/usr/bin/env python3
"""GTA III AML overlay for the re3 Android port (codepdbh/re3-android-port-evolved).

Run from the root of the re3 Android port checkout:
    python3 overlay.py <version_name> <version_code>

Changes (only what GTA III AML needs; the port itself stays as is):
  - app id com.thirtyfoxmc.gta3aml, name "GTA III AML", game folder /sdcard/GTA3AML
  - libAML.so is loaded right after libre3.so (before the game thread starts),
    so AML mods in Android/data/com.thirtyfoxmc.gta3aml/mods/ load like on SA/VC
  - re3 symbols stay visible (-fvisibility=default) so mods can GetSym() them
  - NDK from $GTA3AML_NDK when set, gwpAsan off, English permission text
"""
import re, sys, pathlib

ver = sys.argv[1] if len(sys.argv) > 1 else "1.0.0"
code = sys.argv[2] if len(sys.argv) > 2 else "1"
app = pathlib.Path("android/launcher/app")

def edit(path, pairs):
    p = pathlib.Path(path)
    s = p.read_text(encoding="utf-8")
    for old, new in pairs:
        if old not in s:
            sys.exit(f"overlay: '{old[:60]}' not found in {path}")
        s = s.replace(old, new, 1)
    p.write_text(s, encoding="utf-8")
    print("overlay:", path)

edit(app / "build.gradle", [
    ('applicationId "com.re3.game"', 'applicationId "com.thirtyfoxmc.gta3aml"'),
    ('versionCode 8', f'versionCode {code}'),
    ('versionName "1.0.7"', f'versionName "{ver}"'),
    ("        ndkVersion '27.2.12479018'\n", ""),
    ("    compileSdk 35\n",
     "    compileSdk 35\n"
     "    if (System.getenv('GTA3AML_NDK')) { ndkPath System.getenv('GTA3AML_NDK'); ndkVersion System.getenv('GTA3AML_NDK_VER') } else { ndkVersion '27.2.12479018' }\n"),
    ('"GAME_FOLDER_NAME", "\\"re3GTA\\""', '"GAME_FOLDER_NAME", "\\"GTA3AML\\""'),
    ("cppFlags '-O3', '-fvisibility=hidden'", "cppFlags '-O3', '-fvisibility=default'"),
])

edit(app / "src/main/res/values/strings.xml", [
    ('<string name="app_name">re3</string>', '<string name="app_name">GTA III AML</string>'),
])

edit(app / "src/main/AndroidManifest.xml", [
    ('        android:gwpAsanMode="always"\n', ''),
])

ga = app / "src/main/java/com/re3/game/GameActivity.java"
edit(ga, [
    ("        ensureGameControllerDb(gameDir);\n",
     "        ensureGameControllerDb(gameDir);\n"
     "        loadAML();\n"),
    ("    /** Called via JNI from CJavaWrapper::ExitGame()",
     "    /**\n"
     "     * GTA III AML: load libAML.so after libre3.so (loaded by super.onCreate()).\n"
     "     * The game thread starts later (SDL surface ready), so mods hook re3 before it runs.\n"
     "     * Mods: Android/data/<package>/mods/. A broken AML must not stop the game.\n"
     "     */\n"
     "    private static boolean sAMLLoaded = false;\n"
     "    private void loadAML() {\n"
     "        if (sAMLLoaded) return;\n"
     "        try {\n"
     "            System.loadLibrary(\"AML\");\n"
     "            sAMLLoaded = true;\n"
     "            android.util.Log.i(\"GTA3AML\", \"AML loaded\");\n"
     "        } catch (Throwable t) {\n"
     "            android.util.Log.e(\"GTA3AML\", \"AML not loaded\", t);\n"
     "        }\n"
     "    }\n\n"
     "    /** Called via JNI from CJavaWrapper::ExitGame()"),
    ('"Concedé el permiso \\"Todos los archivos\\" y volvé a abrir el juego.\\n"\n'
     '                        + "Copiá los archivos del juego en: Almacenamiento interno/" + GAME_FOLDER_NAME',
     '"Allow \\"All files access\\", then open the game again.\\n"\n'
     '                        + "Copy your PC GTA III files to: Internal storage/" + GAME_FOLDER_NAME'),
])
print("overlay: done (GTA III AML", ver, "code", code + ")")
