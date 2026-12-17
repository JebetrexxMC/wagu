# GTA III AML 1.2 (official 1.8)

The official War Drum GTA III 1.8 APK (`com.rockstar.gta3`, versionCode 10, armeabi-v7a) with AML Core 1.4.1 added.

## What changed in the APK
- `com.rockstar.gta3.GTA3` loads `libAML.so` right after `libR1.so` (the game).
- `lib/armeabi-v7a/libAML.so` added (built from ThirtyFoxMCx00E1/AndroidModLoader, NDK r30).
- Re-signed with our own key (the War Drum signature is removed). Nothing else changed.

## 1.3
- Both APKs carry `libGTA3Starter.so` and `libMP32.so` (MP 5.02.87) and install them into `Android/data/com.rockstar.gta3/mods/` at start (the setup screen is the launcher of both). A newer build in the APK replaces the old file; a mod you turned off stays off.
- `RECORD_AUDIO` added (MP voice chat).
- MP 5.02.87 in GTA III: floating icon bar (no text), ImGui windows, draggable bar, in the game and the main menu.
- New signing key: uninstall 1.2 first. `repack.py` updates a built APK (manifest / resources from `apktool b`, `classes2.dex`, bundled mods).

## Fullscreen (1.2)
1.1 ran letterboxed on 18:9 / 20:9 phones (black bar at the side) and the navigation bar could stay visible.
1.2 fixes this:
- Manifest: `android.max_aspect=3.0`, `android:maxAspectRatio="3.0"` and `resizeableActivity="true"`, so Android no longer caps the game at 16:9.
- `installer/Immersive.java` (in `classes2.dex`): draws under the camera cutout (`layoutInDisplayCutoutMode`), hides the status and navigation bars (WindowInsetsController on Android 11+, immersive sticky before), and hides them again after a swipe.
- Called from `GTA3.onCreate` and from `NvEventQueueActivity.hideSystemUI`, which the game calls on every focus change.
The game renders at the full surface size, so the picture fills the whole screen at any aspect ratio.

## Full APK (APK + OBB, no file manager needed)
`GTA3.1.8.AML1.2.Full.apk` (about 1.3 GB) has the OBB inside. On first start a setup screen
(`installer/ObbSetup.java`) copies it to `Android/obb/com.rockstar.gta3/` with a progress bar, then starts the game.
It also installs the bundled mods (`assets/gta3aml/mods/`, now `libGTA3Starter.so`) into `Android/data/com.rockstar.gta3/mods/`, once.
The app writes its own OBB folder, so this works on Android 11 to 14 without ZArchiver. Needs about 1.4 GB free on top of the APK.
Same signing key as the small APK.

## Install (small APK)
1. Back up saves: `Android/data/com.rockstar.gta3/files/` (gta3sf*.b).
2. Uninstall the original GTA III (signature differs).
3. Install `GTA3.1.8.AML1.2.apk`.
4. Start it with Wi-Fi or mobile data on: when the OBB is missing the setup screen shows "Downloading OBB from GitHub" and gets `main.5.com.rockstar.gta3.obb` (1.3 GB) from https://github.com/JebetrexxMC/wagu/releases/tag/gta3-data into `Android/obb/com.rockstar.gta3/` (resumes after a lost connection). You can also put it there by hand.
5. Start the game once. AML creates `Android/data/com.rockstar.gta3/mods/`. Put mods there.

The download runs before the game, because without the OBB the game tries the Play download and license check, which fail on a re-signed APK.

## Notes
- 32-bit only. Phones with no 32-bit support (Pixel 7 and newer, some 2024+ phones) can't run it.
- Mods must target `libR1.so`. See `mods/README.txt`.
- Rebuild: `inject_aml.py <apk> <libAML.so> <out.apk> [--full <obb>]`. It adds the AML load, the fullscreen patch, `classes2.dex` (`installer/*.java`, needs javac, d8 and ANDROID_JAR), and with `--full` makes ObbSetup the launcher and stores the OBB at `assets/gta3aml/`.
- Updating from 1.1 keeps saves (same key).
- The icon and name are the original War Drum ones.
- Test mod: `mods/libGTA3Starter.so`, see `mods/GTA3Starter.md`.
