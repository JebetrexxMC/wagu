# GTA3 Starter (test mod)

`libGTA3Starter.so` (armeabi-v7a, for GTA III 1.8 `libR1.so`). Source in `src/GTA3Starter/`.

- About 10 seconds into gameplay it shows a help box: "AML is working. GTA3 Starter loaded." If you see it, AML and mods work.
- Optional Never Wanted cheat (off by default).

Install: copy `libGTA3Starter.so` to `Android/data/com.rockstar.gta3/mods/`.
Config after the first run: `Android/data/com.rockstar.gta3/configs/GTA3Starter.ini`

```
[General]
ShowLoadedMessage=1
[Cheats]
NeverWanted=0
```

Build: `cd src/GTA3Starter && ndk-build NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=Android.mk NDK_APPLICATION_MK=Application.mk`
