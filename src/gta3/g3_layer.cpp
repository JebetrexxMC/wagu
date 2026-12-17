// 5.02.86: MP for GTA III 1.8 (official War Drum port, libR1.so, armv7) with AML.
// The same libMP32.so runs in San Andreas, Vice City and GTA III. GTA III is the same War Drum engine as Vice City
// mobile (reVC / re3 class layouts, CRunningScript, CHud, CFont, CSprite2d, RenderWare names), so the Vice City layer
// (src/vc/vc_layer.cpp) is compiled a second time here with MP_G3 and its namespace renamed to G3. MP_G3 switches:
//   - libR1.so, com.rockstar.gta3, files/TYFMC/MP/gta3.ini, g3_servers.txt, MP_GAME_III (GTA III servers only:
//     mp_server --game iii, the "iii" list tag; SA / VC phones are refused and the other way round)
//   - script engine: CRunningScript condition byte 0x78, floats as int16 fixed point (x16, the PS2 format)
//   - data: weapons 0-12, cars 90-150, peds 1-89, 4 weathers, GTA III missions / cutscenes (g3_data.h), 3 hospitals
//   - functions with other signatures: CHud::SetHelpMessage(text, quick), CExplosion::AddExplosion (no sound / radius),
//     CBulletTraces::AddTrace(start, end); no CPed::Dress, no CGame::currArea, no streamed anim blocks
//   - the interface: the native top bar ... / Chat / Mic / ML and a MODS page in the main menu (g3_ui.inc)
#define MP_G3 1

// every header the layer includes, first: they are #pragma once, so the namespace rename below can't touch them
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include <cmath>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <algorithm>
#include "../net/client.h"
#include "../net/server.h"
#include "../net/safezone.h"
#include "../net/vcmp.h"
#include "g3_data.h"
#include "../vc/vc_puppet.h"
#include "../game/locofacing.h"
#include "../vc/vc_save.h"
#include "../ui/filepick.h"
#include "../../imgui/stb_image.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "../ui/floatmenu.h"
#include "../ui/ui_common.h"
#include "../ui/mpkit.h"
#include "../audio/voice.h"
#include "../net/serverlist.h"

#define VC G3
#include "../vc/vc_layer.cpp"
