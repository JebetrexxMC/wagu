# GTA III AML 1.0.0

GTA III for Android with AML (AndroidModLoader), so the AML line now covers GTA III, San Andreas and Vice City.

- Engine: re3 (GTA III source port), Android port [codepdbh/re3-android-port-evolved](https://github.com/codepdbh/re3-android-port-evolved) v1.0.7: SDL2, OpenGL ES, OpenAL + mpg123 audio, touch controls, gamepad.
  Same re3 code base as [AndroidModLoader-MR/re3](https://github.com/AndroidModLoader-MR/re3) (fork of GTAmodding re3), plus the Android skeleton.
- AML: built from [ThirtyFoxMCx00E1/AndroidModLoader](https://github.com/ThirtyFoxMCx00E1/AndroidModLoader) (AML Core 1.4.1, ARMPatch, GlossHook), loaded right after `libre3.so`, before the game thread starts.
- Package `com.thirtyfoxmc.gta3aml`, app name "GTA III AML". It installs next to the SA and VC apps.

## Install

1. Install `GTA3-AML.apk` (release asset or the "GTA III AML" Actions artifact).
2. Open it once and allow "All files access".
3. Copy your own PC GTA III files (data, models, audio, anim, txd, text, ...) to `Internal storage/GTA3AML/`. No game files are in the APK.
4. AML mods (`.so`) go in `Android/data/com.thirtyfoxmc.gta3aml/mods/`, configs in `.../configs/`.

Mods find the game with `aml->GetLib("libre3.so")` and `aml->GetSym(lib, "<symbol>")`. re3 is built with `-fvisibility=default`, so its C++ symbols are exported.

## Build

```bash
export JAVA_HOME=...   # 17+
export ANDROID_HOME=... # platform 35, build-tools 35, cmake 3.22.1
export NDK_HOME=...     # r27 (CI) or r30 (tested for AML + libre3)
bash gta3aml/build.sh   # -> gta3aml/GTA3-AML.apk
```

`build.sh` fetches the pinned port and AML commits, builds AML with ndk-build (with NDK r27+/r30 fixes: no `-mfloat-abi`/`-mthumb` on arm64, `PAGE_SIZE`), applies `overlay.py`, and runs Gradle `assembleStandardRelease`.
Set `KEYSTORE` / `KEYPASS` to sign with your own key. CI: `.github/workflows/gta3aml.yml` (secrets `VL_KEYSTORE` / `VL_KEYPASS`).

## Other files

- `scm/main_gta3_pal_1.40.txt`: decompiled GTA III main.scm (PAL 1.40), from JebetrexxMC/HiveMQ `main-gta-3-pal-1-40...rar`. Reference for GTA III mission and co-op scripting.
- openrw and plugin-sdk are not used in the build. openrw is an unfinished GTA III engine, and plugin-sdk targets the PC executables (ASI/CLEO), not Android.

Not tested on a device yet.
