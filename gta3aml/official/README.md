# GTA III AML 1.1 (official 1.8)

The official War Drum GTA III 1.8 APK (`com.rockstar.gta3`, versionCode 10, armeabi-v7a) with AML Core 1.4.1 added.

## What changed in the APK
- `com.rockstar.gta3.GTA3` loads `libAML.so` right after `libR1.so` (the game).
- `lib/armeabi-v7a/libAML.so` added (built from ThirtyFoxMCx00E1/AndroidModLoader, NDK r30).
- Re-signed with our own key (the War Drum signature is removed). Nothing else changed.

## Full APK (APK + OBB, no file manager needed)
`GTA3.1.8.AML1.4.1.Full.apk` (about 1.3 GB) has the OBB inside. On first start a setup screen
(`installer/ObbSetup.java`) copies it to `Android/obb/com.rockstar.gta3/` with a progress bar, then starts the game.
The app writes its own OBB folder, so this works on Android 11 to 14 without ZArchiver. Needs about 1.4 GB free on top of the APK.
Same signing key as the small APK.

## Install (small APK)
1. Back up saves: `Android/data/com.rockstar.gta3/files/` (gta3sf*.b).
2. Uninstall the original GTA III (signature differs).
3. Install `GTA3.1.8.AML1.4.1.apk`.
4. Put the OBB at `Internal storage/Android/obb/com.rockstar.gta3/main.5.com.rockstar.gta3.obb`.
5. Start the game once. AML creates `Android/data/com.rockstar.gta3/mods/`. Put mods there.

Without the OBB the game tries the Play download and license check, which fail on a re-signed APK.

## Notes
- 32-bit only. Phones with no 32-bit support (Pixel 7 and newer, some 2024+ phones) can't run it.
- Mods must target `libR1.so`. See `mods/README.txt`.
- Rebuild: `inject_aml.py` (small APK). The Full APK also adds `installer/ObbSetup.java` as `classes2.dex`, makes it the launcher activity, and stores the OBB at `assets/gta3aml/`.
- The icon and name are the original War Drum ones.
- Test mod: `mods/libGTA3Starter.so`, see `mods/GTA3Starter.md`.
