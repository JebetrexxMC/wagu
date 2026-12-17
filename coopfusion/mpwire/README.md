# MP Wire 1: CoopFusion32 <-> MP crossplay link

Send this folder to the CoopFusion32 author. It adds the CoopFusion32 side of the link with libMP. libMP 5.02.85 already has its side (`src/net/coopgate.cpp`).

## What it adds

libMP already joins CoopFusion32 servers as a normal co-op player, so position, cars, shots and damage already cross over. MP Wire adds these on top:

| Feature | Before | With MP Wire |
|---|---|---|
| Chat between MP phones and CoopFusion32 players | none (CoopFusion32 had no chat) | both ways |
| Who is an MP player | unknown | `[MP]` tag in the CoopFusion32 chat feed, MP player count in the panel |
| Handshake | none | `WIRE` hello / answer, so each side knows the other speaks MP Wire |

Everything is additive. A stock CoopFusion32 build, a stock server, or an older libMP just ignores the new lines, and crossplay keeps working the way it does now, without chat.

## Protocol (same TCP line protocol, port 6767)

```
client -> server   WIRE|1|<brand>|<version>         brand: CF = CoopFusion32, MP = libMP
server -> client   WIRE|1|CF|CoopFusion32           answer: the link is on
server -> clients  WIRE_PEER|<id>|<brand>           sent to everybody, and to a new player for everybody already wired
client -> server   CHAT|<text>                      max 120 printable ASCII characters, no '|', no line breaks
server -> clients  CHAT|<id>|<name>|<brand>|<text>  relayed to everybody except the sender, max 1 line per 400 ms per player
```

## How the friend applies it

From the root of the CoopFusion32 source (the folder with `Android.mk`):

```sh
git apply coopfusion-mpwire.patch      # or: patch -p1 < coopfusion-mpwire.patch
./build.sh                             # NDK r26+ (tested with r30)
```

The patch adds `coopfusion/transport/mp_wire.h` and `mp_wire.cpp` (also in `files/` if he'd rather copy them by hand) and changes these files:

| File | Change |
|---|---|
| `transport/coop_client.h/.cpp` | `MpWire::Link m_wire`; sends `WIRE` after `WELCOME`; `ParseLine` gives MP Wire lines to the link first; new `SendChat()`, `DrainChats()`, `RecentChats()`, `MpWired()`, `IsMpPlayer()`, `MpPlayerCount()` |
| `transport/embedded_server.cpp` | Host LAN answers `WIRE`, sends `WIRE_PEER`, relays `CHAT` |
| `server/index.mjs` | the Node server does the same |
| `runtime.cpp` | Chat button in the panel when MP Wire is on (uses the built-in keyboard), "MP crossplay: on (N MP players)" line, chat feed on the HUD (last 6 lines, 12 s, MP players in blue with `[MP]`) |
| `Android.mk` | `cf-cpp-files-under` instead of `all-cpp-files-under`, which newer NDKs don't have (before this, `transport/`, `world/` and `imgui/` were not compiled) |
| `world/game_hooks.cpp`, `runtime.cpp` | two small build fixes in the uploaded source: a forward declaration of `CaptureVehicleExtendedState` and `#include "ui/ui_common.h"` for `UI::S` |

Servers must be updated too (the Node server or the in-game Host LAN), because they relay the chat. Players on a stock server still play together, just without chat.

## Prebuilt

`prebuilt/armeabi-v7a/libCoopFusion32.so` is the uploaded CoopFusion32 source with this patch applied, built with NDK r30 (`APP_ABI armeabi-v7a`, `android-21`). Use it for testing until the author ships his own build.

## Test

`test/mpwire/mpwire_test.cpp` runs libMP's real `CoopGate` against the real CoopFusion32 `CoopClient`, on the host:

1. Patched Node server: all checks pass (handshake, `WIRE_PEER`, MP chat -> CF, CF chat -> MP ghost, players on both sides).
2. Patched Host LAN (`EmbeddedServer`): all checks pass.
3. Stock Node server: no chat, everything else still works.

Build commands are at the top of the test file.
