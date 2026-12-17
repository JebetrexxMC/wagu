// 4.13.36: MP for GTA Vice City (libGTAVC.so). The same libMP32.so / libMP64.so runs in both games: in San Andreas
// the SA code starts (main.cpp OnModLoad), in Vice City only this file runs. Nothing here touches SA code or SA
// addresses: every game function is found by its exported name in libGTAVC.so (vc-android-sdk), and the class
// layouts come from reVC (JebetrexxMC/GTAviceCity: CPlaceable = vtable + CMatrix, position at +0x30 of the matrix).
// The network, the server and the protocol are MP's own (net/client.cpp); the phone tells the server it is a Vice City
// phone (PktJoin6.game = MP_GAME_ID), so it only joins Vice City servers (mp_server --game vc) and never meets SA players.
//
// What works in this first Vice City version:
//   - join a Vice City server from TYFMC/MP/vc.ini (Host / Port / Name / Password), auto re-join
//   - your position / heading / car sent 10 times a second; every other player is a ped in your game
//     (smoothly moved, re-made when the game removes it), with name tag and radar blip
//   - server and chat messages on the screen, join / leave / kill messages
//   - hospital safe zones of Vice City (net/safezone.h, the server drops hits there)
//   - mission / cutscene status of every player ("is on The Party", "watches a cutscene"), mission names from main.scm
//   - 4.13.36 b: Vice City script engine (opcodes, CRunningScript layout read from the real libGTAVC.so 32 / 64-bit),
//     real health / weapon / car model in the sync, the other players' cars (same model, locked, proof), time + weather
//     of the server, chat typing (Chat button -> phone keyboard, /commands go to the server), server dialogs
//     (message / input / list / password), damage + death, admin health / armour / money / teleport, name colours
//   - 4.13.37: every San Andreas sync in Vice City too: the other players are script chars in their own skin that walk /
//     run / sprint / crouch with the game's animations, hold their weapon, die and come back; bullet sync (tracers +
//     muzzle light from CWeapon::DoBulletImpact), projectiles (grenades / molotovs / rockets from CProjectileInfo),
//     explosions + fires (CExplosion / CFireManager, never shared in a safe zone), shooter-authoritative damage with
//     armour and kill credit, the full car rotation, car colours + health (PKT_VEH_STATE), passengers in a player's car,
//     carjacking, interiors (CGame::currArea), dropped weapon pickups, entity radar blips in the player's colour,
//     health / armour bars, AFK tags, the scoreboard ([ Players ]), the [ MP ] menu, SA-MP textdraws
// Not ported (docs/VICE_CITY_PLAN.md): voice chat, NPC traffic sync, SA clothes / gamemodes / co-op missions.
#include <sys/ioctl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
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
#include <string>
#include <vector>
#include <algorithm>
#include "../net/client.h"
#include "../net/server.h"     // MP_NowMs
#include "../net/online.h"     // 5.02.88: GTA III internet lobby + relay
#include "../net/safezone.h"
#include "../net/vcmp.h"      // 4.13.40: VC:MP-style gamemode (classes, teams, server cars)
#ifdef MP_G3
#include "../gta3/g3_data.h"   // 5.02.86: GTA III missions / cutscenes / police restarts under the VC names
#else
#include "vc_data.h"
#endif
#include "vc_puppet.h"   // 4.13.64
#include "../game/locofacing.h"   // 5.01.03: moonwalk fix
#include "vc_save.h"     // 5.00.02: save guard (CheckDataNotCorrupt crash)
#include "../ui/filepick.h"   // the phone keyboard dialog (game independent)
#include "../../imgui/stb_image.h"   // 4.13.38: title2.png / title_logo_connected2.png (implementation in hud.cpp)

// 5.02.86: this file is also built for GTA III 1.8 (src/gta3/g3_layer.cpp: MP_G3, namespace G3). GTA III runs the
// same War Drum engine as Vice City mobile (reVC / re3 layouts, CRunningScript, CHud, CFont), so one layer serves both.
#ifdef MP_G3
  #define MP_LIB        "libR1.so"
  #define MP_LN         "GTA III"
  #define MP_GAME_ID    MP_GAME_III
  #define MP_INI_NAME   "gta3.ini"
  #define MP_PKG        "com.rockstar.gta3"
  #define MP_LIST_FILE  "g3_servers.txt"
  #define MP_MY_SERVER  "My GTA III server"
  #define MP_ZONE_COUNT g_MPSafeZoneCountIII
  #define MP_GNAME      "GTA III"
  #define MP_GNAME_UP   "GTA III"
  #define MP_GNAME_FULL "GTA III"
  #define MP_GNAME_LAN  "Liberty City LAN"
  #define MP_GARG       "iii"
  #define MP_DEF_PORT   7779
  #define MP_DEF_PORT_S "7779"
#else
  #define MP_LIB        "libGTAVC.so"
  #define MP_LN         "Vice City"
  #define MP_GAME_ID    MP_GAME_VC
  #define MP_INI_NAME   "vc.ini"
  #define MP_PKG        "com.rockstargames.gtavc"
  #define MP_LIST_FILE  "vc_servers.txt"
  #define MP_MY_SERVER  "My Vice City server"
  #define MP_ZONE_COUNT g_MPSafeZoneCountVC
  #define MP_GNAME      "Vice City"
  #define MP_GNAME_UP   "VICE CITY"
  #define MP_GNAME_FULL "GTA Vice City"
  #define MP_GNAME_LAN  "VICE City LAN"
  #define MP_GARG       "vc"
  #define MP_DEF_PORT   7777
  #define MP_DEF_PORT_S "7777"
#endif

namespace VC
{
// ---- game types (reVC layouts) ------------------------------------------------------------------------------------
struct CVector { float x, y, z; };
struct RwV3d   { float x, y, z; };
struct CRGBA   { uint8_t r, g, b, a; };
struct CVector2D { float x, y; };
struct CRect   { float left, bottom, right, top; };   // reVC / VC order (Sprite2d DrawRect)
// CPlaceable: vtable, then CMatrix (RwMatrix: right, flags, up(= forward), pad, at, pad, pos, pad)
static inline float* MatRight(void* e) { return (float*)((uint8_t*)e + sizeof(void*) + 0x00); }
static inline float* MatFwd(void* e)   { return (float*)((uint8_t*)e + sizeof(void*) + 0x10); }
static inline float* MatUp(void* e)    { return (float*)((uint8_t*)e + sizeof(void*) + 0x20); }
static inline float* MatPos(void* e)   { return (float*)((uint8_t*)e + sizeof(void*) + 0x30); }
// 4.13.37: read from the real libGTAVC.so (both ABIs): CEntity::m_modelIndex (int16), CWeaponInfo (0x64 bytes, model +0x60)
#ifdef AML32
  enum { ENT_MODEL = 0x60 };
#else
  enum { ENT_MODEL = 0x70 };
#endif
enum { WINFO_MODEL = 0x60 };

enum { PEDTYPE_CIVMALE = 4, MI_MALE01 = 7 };

// ---- libGTAVC.so functions (by name) ------------------------------------------------------------------------------
static void* (*FindPlayerPed)() = nullptr;
static void* (*FindPlayerVehicle)() = nullptr;
// 5.02.96: the joystick and the aim button of the local player (CPad, same names in libGTAVC.so and libR1.so)
static void*   (*PadGetPad)(int) = nullptr;
static int16_t (*PadWalkLR)(void*) = nullptr;
static int16_t (*PadWalkUD)(void*) = nullptr;
static bool    (*PadTarget)(void*) = nullptr;
// 4.13.38: RenderWare + CSprite2d for the Vice City title images
struct RwImage { int32_t flags, width, height, depth, stride; uint8_t* cpPixels; void* palette; };
static RwImage* (*RwImageCreate)(int, int, int) = nullptr;
static RwImage* (*RwImageAllocatePixels)(RwImage*) = nullptr;
static int (*RwImageDestroy)(RwImage*) = nullptr;
static RwImage* (*RwImageFindRasterFormat)(RwImage*, int, int*, int*, int*, int*) = nullptr;
static void* (*RwRasterCreate)(int, int, int, int) = nullptr;
static void* (*RwRasterSetFromImage)(void*, RwImage*) = nullptr;
static void* (*RwTextureCreate)(void*) = nullptr;
static int (*RwRenderStateSet)(int, void*) = nullptr;
struct CSprite2d { void* tex; };
static char s_szDataDir[512] = "";               // files/TYFMC/MP (gtavc)
#ifdef MP_G3   // 5.02.92: GTA III's own gold titles (assets/MP/title3.png, title_logo_connected3.png)
  #define VC_TITLE_IMAGE     "title3.png"
  #define VC_TITLE_CONNECTED "title_logo_connected3.png"
#else
  #define VC_TITLE_IMAGE     "title2.png"
  #define VC_TITLE_CONNECTED "title_logo_connected2.png"
#endif
static uint64_t s_nLogoAt = 0, s_nFirstFrame = 0;  // title_logo_connected2.png shown since / first game frame
static void (*SpriteDraw)(CSprite2d*, const struct CRect&, const struct CRGBA&) = nullptr;
static void* (*AddPed)(int type, unsigned int mi, const CVector& at, int unk) = nullptr;
static void  (*RemovePed)(void* ped) = nullptr;
static void  (*PedSetModelIndex)(void* ped, unsigned int mi) = nullptr;   // 4.13.40: class skins (VC:MP CPlayerPed::SetModel)
static void  (*PedDress)(void* ped) = nullptr;            // 5.02.83: CPed::Dress (SetModelIndex + idle anim + state reset)
static void  (*PedDeleteRwObject)(void* ped) = nullptr;   // 5.02.83: CPed / CEntity::DeleteRwObject (old body off, refs right)
static void** s_pModelInfoPtrs = nullptr;                 // 5.02.83: CModelInfo::ms_modelInfoPtrs (skip skins with no model info)
static int   (*GetPedRef)(void* ped) = nullptr;
static void* (*GetPed)(int ref) = nullptr;
static void  (*PedTeleport)(void* ped, CVector at) = nullptr;
static void  (*SetHeading)(void* ent, float rad) = nullptr;
static void  (*RequestModel)(int mi, int flags) = nullptr;
static void  (*LoadAllRequestedModels)(bool onlyPriority) = nullptr;
static void  (*SetHelpMessage)(uint16_t* text, bool quick, bool showAlways, bool) = nullptr;
static void  (*FontSetScale)(float, float) = nullptr;
// 4.13.52: CFont::SetColor(CRGBA) / SetDropColor(CRGBA) - the source signature is by value (...E5CRGBA), but the mobile
// CRGBA has its own copy constructor, so the ABI passes it through a hidden pointer: the game READS r0 / x0 as a
// CRGBA*. 4.13.36 - 4.13.51 passed the 4 colour bytes in r0 -> SIGSEGV SEGV_ACCERR in CFont::SetDropColor
// (libGTAVC.so + 0x1E3190, fault address 0xFF000000 = {0,0,0,255}, LR in libMP32.so). Same as the vc-android-sdk
// examples now: a pointer to a CRGBA that lives for the call.
static void  (*FontSetColor)(const CRGBA*) = nullptr;
static void  (*FontSetDropColor)(const CRGBA*) = nullptr;
static void  (*FontSetDropShadow)(short) = nullptr;
static void  (*FontSetAlphaFade)(float) = nullptr;   // 5.02.88: GTA III scales SetColor alpha by Details.alphaFade (HUD fades leave it low -> only the black shadow showed)
static void  (*FontSetStyle)(short) = nullptr;
static void  (*FontSetJustifyOn)() = nullptr;
static void  (*FontPrint)(float, float, uint16_t*) = nullptr;
static float (*FontGetStringWidth)(uint16_t*, bool, bool) = nullptr;   // 4.13.64: centres the name tags (optional)
static bool  (*CalcScreenCoors)(const RwV3d& in, RwV3d* out, float* w, float* h, bool farClip) = nullptr;
static int   (*ScreenW)() = nullptr;
static int   (*ScreenH)() = nullptr;
static int   (*SetCoordBlip)(int type, CVector at, unsigned int color, int display) = nullptr;
static void  (*ClearBlip)(int idx) = nullptr;
static int*     pOnMissionFlag = nullptr;   // CTheScripts::OnAMissionFlag (offset into ScriptSpace)
static uint8_t* pScriptSpace = nullptr;     // CTheScripts::ScriptSpace
static bool*    pCutsceneRunning = nullptr; // CCutsceneMgr::ms_running
static void  (*ProcessOneCommand)(void* script) = nullptr;   // CRunningScript::ProcessOneCommand
static int   (*GetVehicleRef)(void* veh) = nullptr;
static void* (*GetVehicle)(int ref) = nullptr;
static int   (*PointerGetButton)(int finger, int button) = nullptr;
static void  (*PointerGetCoords)(int finger, int* x, int* y, float* pressure) = nullptr;
static void* (*GetWeaponInfo)(int type) = nullptr;                           // CWeaponInfo::GetWeaponInfo
static void  (*AddTrace)(CVector* a, CVector* b, int weapon, void* shooter) = nullptr;   // CBulletTraces::AddTrace
static int   (*SetEntityBlip)(int type, int handle, unsigned int color, int display) = nullptr;
static void  (*ChangeBlipScale)(int idx, int scale) = nullptr;
static void  (*ChangeBlipColour)(int idx, unsigned int color) = nullptr;   // 5.00.04: Set*Blip ignore the colour argument in VC
static void  (*ChangeBlipBrightness)(int idx, int bright) = nullptr;
static void  (*DrawRect)(const CRect& r, const CRGBA& c) = nullptr;
static void  (*FontSetCentreOn)() = nullptr;
static void  (*FontSetCentreOff)() = nullptr;
static void  (*FontSetRightOn)() = nullptr;
static void  (*FontSetRightOff)() = nullptr;
static void  (*FontSetCentreSize)(float) = nullptr;
static void  (*FontSetBgOff)() = nullptr;
static void  (*AddLight)(uint8_t type, CVector pos, CVector dir, float radius, float r, float g, float b, uint8_t fog, bool extra) = nullptr;
static int*  pCurrArea = nullptr;            // CGame::currArea (interior)
static int   s_nTeleportSlot = -1;                            // CEntity::Teleport(CVector) vtable slot (virtual)

// ---- the Vice City script engine ----------------------------------------------------------------------------------
// CRunningScript of GTA VC Android, read from libGTAVC.so (ProcessOneCommand / UpdateCompareFlag / CollectParameters,
// both ABIs) - the same as reVC: m_nIp is a uint32 OFFSET into CTheScripts::ScriptSpace (not a pointer like SA),
//                        armv7   arm64
//   m_nIp                0x10    0x18
//   m_anLocalVariables   0x30    0x38   (int32[18])
//   m_bCondResult        0x79    0x81
//   m_nAndOrState        0x80    0x88   (uint16)
//   m_bNotFlag           0x82    0x8A
// Parameter types (CollectParameters jump table): 1 = int32, 3 = local var (uint16 index), 6 = float (4 bytes on mobile).
// So our command bytes must be reachable as ScriptSpace + uint32: on arm64 they live in a page mapped above ScriptSpace.
#if defined(MP_G3) && defined(AML32)
  // 5.02.86: GTA III 1.8 armv7 (libR1.so ProcessOneCommand / UpdateCompareFlag): the condition byte is one lower
  enum { RS_IP = 0x10, RS_LOCALS = 0x30, RS_COND = 0x78, RS_ANDOR = 0x80, RS_NOT = 0x82 };
#elif defined(AML32)
  enum { RS_IP = 0x10, RS_LOCALS = 0x30, RS_COND = 0x79, RS_ANDOR = 0x80, RS_NOT = 0x82 };
#else
  enum { RS_IP = 0x18, RS_LOCALS = 0x38, RS_COND = 0x81, RS_ANDOR = 0x88, RS_NOT = 0x8A };
#endif
alignas(16) static uint8_t s_Thread[0x200];
static uint8_t* s_pCmd = nullptr;   // 256 bytes of command space
static bool InitScripts()
{
    if(!ProcessOneCommand || !pScriptSpace) return false;
#ifdef AML32
    static uint8_t buf[256]; s_pCmd = buf;   // 32-bit: ScriptSpace + ip wraps around 2^32 - any address works
#else
    const uintptr_t base = (uintptr_t)pScriptSpace;
    for(uintptr_t off = 0x10000000; off < 0xF0000000 && !s_pCmd; off += 0x10000000)
    {
        void* want = (void*)((base + off) & ~(uintptr_t)0xFFFF);
        void* m = mmap(want, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if(m == MAP_FAILED) continue;
        if((uintptr_t)m > base && (uintptr_t)m - base < 0xFFFFF000ull) s_pCmd = (uint8_t*)m;
        else munmap(m, 0x1000);
    }
    if(!s_pCmd) { logger->Info(MP_LN ": no command page within 4 GB of ScriptSpace - script commands off"); return false; }
#endif
    memset(s_Thread, 0, sizeof(s_Thread));
    return true;
}
// fmt: i = int, f = float, v = int* / float* out (local var), s = 8-byte text label (VC: raw, no type byte)
static bool Cmd(uint16_t op, const char* fmt, ...)
{
    if(!s_pCmd) return false;
    va_list ap; va_start(ap, fmt);
    uint8_t* b = s_pCmd; int n = 0; int nv = 0; uint32_t* outs[16];
    int32_t* locals = (int32_t*)(s_Thread + RS_LOCALS);
    memset(locals, 0, 18 * 4);
    b[n++] = (uint8_t)op; b[n++] = (uint8_t)(op >> 8);
    for(const char* f = fmt; *f && n < 240; ++f)
    {
        if(*f == 'i') { int32_t v = va_arg(ap, int); b[n++] = 1; memcpy(b + n, &v, 4); n += 4; }
#ifdef MP_G3
        else if(*f == 'f')
        {   // 5.02.86: GTA III keeps the PS2 script floats: type 6 = int16 fixed point (value * 16), 2 bytes
            double v = va_arg(ap, double) * 16.0; if(v > 32767.0) v = 32767.0; if(v < -32768.0) v = -32768.0;
            int16_t q = (int16_t)lround(v); b[n++] = 6; memcpy(b + n, &q, 2); n += 2;
        }
#else
        else if(*f == 'f') { float v = (float)va_arg(ap, double); b[n++] = 6; memcpy(b + n, &v, 4); n += 4; }
#endif
        else if(*f == 's') { const char* t = va_arg(ap, const char*); char k[8] = {}; strncpy(k, t ? t : "", 7); memcpy(b + n, k, 8); n += 8; }   // 5.00.04
        else if(*f == 'v' && nv < 16) { outs[nv] = va_arg(ap, uint32_t*); locals[nv] = (int32_t)*outs[nv]; b[n++] = 3; b[n++] = (uint8_t)nv; b[n++] = 0; ++nv; }
    }
    va_end(ap);
    *(uint32_t*)(s_Thread + RS_IP) = (uint32_t)((uintptr_t)s_pCmd - (uintptr_t)pScriptSpace);
    s_Thread[RS_COND] = 0; *(uint16_t*)(s_Thread + RS_ANDOR) = 0; s_Thread[RS_NOT] = 0;
    ProcessOneCommand(s_Thread);
    for(int i = 0; i < nv; ++i) *outs[i] = (uint32_t)locals[i];
    return s_Thread[RS_COND] != 0;
}
// opcodes: numbers and parameter counts from reVC (src/control/ScriptCommands.h + Script*.cpp)
enum : uint16_t
{
    OP_SET_PLAYER_COORDINATES = 0x0055, OP_CREATE_CAR = 0x00A5, OP_DELETE_CAR = 0x00A6, OP_CAR_SET_IDLE = 0x00A9,
    OP_SET_TIME_OF_DAY = 0x00C0, OP_ADD_SCORE = 0x0109, OP_IS_CAR_DEAD = 0x0119, OP_SET_PLAYER_HEADING = 0x0171,
    OP_FORCE_WEATHER_NOW = 0x01B6, OP_LOCK_CAR_DOORS = 0x020A, OP_SET_PLAYER_HEALTH = 0x0222, OP_GET_PLAYER_HEALTH = 0x0225,
    OP_GET_CAR_HEALTH = 0x0227, OP_CHANGE_CAR_COLOUR = 0x0229, OP_REQUEST_MODEL = 0x0247, OP_HAS_MODEL_LOADED = 0x0248,
    OP_SET_CHAR_PROOFS = 0x02AB, OP_SET_CAR_PROOFS = 0x02AC, OP_SET_CHAR_STAY_IN_SAME_PLACE = 0x0350,
    OP_ADD_ARMOUR_TO_PLAYER = 0x035E, OP_WARP_CHAR_FROM_CAR_TO_COORD = 0x0362, OP_WARP_CHAR_INTO_CAR = 0x036A,
    OP_LOAD_ALL_MODELS_NOW = 0x038B, OP_GET_CAR_MODEL = 0x0441, OP_GET_CURRENT_PLAYER_WEAPON = 0x046F,
    // 4.13.37 (checked against the Sanny Builder Vice City library: numbers, inputs / outputs, condition)
    OP_CREATE_CHAR = 0x009A, OP_DELETE_CHAR = 0x009B, OP_SET_CHAR_COORDINATES = 0x00A1, OP_SET_CHAR_HEADING = 0x0173,
    OP_SET_CAR_HEADING = 0x0175, OP_GIVE_WEAPON_TO_CHAR = 0x01B2, OP_SET_CURRENT_CHAR_WEAPON = 0x01B9,
    OP_SET_CHAR_OBJ_NO_OBJ = 0x011C, OP_SET_CHAR_OBJ_GOTO_COORD_ON_FOOT = 0x0211, OP_SET_CHAR_OBJ_RUN_TO_COORD = 0x0239,
    OP_SET_CHAR_OBJ_SPRINT_TO_COORD = 0x0502, OP_CREATE_CHAR_AS_PASSENGER = 0x01C8, OP_IS_CAR_PASSENGER_SEAT_FREE = 0x0431,
    OP_GET_PLAYER_CHAR = 0x01F5, OP_GET_DRIVER_OF_CAR = 0x046C, OP_HAS_CHAR_BEEN_DAMAGED_BY_CHAR = 0x051A,
    OP_CLEAR_CHAR_LAST_DAMAGE_ENTITY = 0x054E, OP_SET_CHAR_HEALTH = 0x0223, OP_GET_CHAR_HEALTH = 0x0226,
    OP_GET_CHAR_ARMOUR = 0x04DD, OP_IS_CHAR_DEAD = 0x0118, OP_SET_CHAR_CROUCH = 0x04EB, OP_IS_CHAR_DUCKING = 0x0597,
    OP_IS_CHAR_SHOOTING = 0x02E0, OP_SET_CHAR_CANT_BE_DRAGGED_OUT = 0x039E, OP_CLEAR_CHAR_THREAT_SEARCH = 0x01ED,
    OP_ADD_EXPLOSION = 0x020C, OP_START_SCRIPT_FIRE = 0x02CF, OP_REMOVE_SCRIPT_FIRE = 0x02D1,
    OP_CREATE_PICKUP_WITH_AMMO = 0x032B, OP_HAS_PICKUP_BEEN_COLLECTED = 0x0214, OP_REMOVE_PICKUP = 0x0215,
    OP_GET_CAR_COLOURS = 0x03F3, OP_SET_CAR_HEALTH = 0x0224, OP_GET_AMMO_IN_PLAYER_WEAPON = 0x0419,
#ifdef MP_G3
    OP_REMOVE_ALL_CHAR_WEAPONS = 0x0000,   // 5.02.86: GTA III has no REMOVE_ALL_CHAR_WEAPONS (0x048F is another command)
#else
    OP_REMOVE_ALL_CHAR_WEAPONS = 0x048F,   // 4.13.40: class spawn weapons
#endif
    OP_LOAD_ANIMATION = 0x04ED, OP_HAS_ANIMATION_LOADED = 0x04EE,   // 5.00.04: streamed IFP blocks (weapon / skater anims)
};
#ifdef MP_G3
static bool IsVcCarModel(int m) { return m >= 90 && m <= 150; }    // 5.02.86: GTA III cars (MI_LANDSTAL .. MI_GHOST)
#else
static bool IsVcCarModel(int m) { return m >= 130 && m <= 236; }
#endif

static void* s_hGame = nullptr;
template<typename T> static bool Sym(T& fn, const char* name, int& missing)
{
    fn = (T)aml->GetSym(s_hGame, name);
    if(!fn) { ++missing; logger->Info(MP_LN ": %s not found (that part is off)", name); }
    return fn != nullptr;
}

// ---- settings: TYFMC/MP/vc.ini ------------------------------------------------------------------------------------
struct Settings
{
    char host[128] = "";
    int  port = MP_DEF_PORT;
    char name[MP_NAME_LEN] = "Player";
    char password[MP_PASSWORD_LEN + 1] = "";
    int  remoteSkin = MI_MALE01;
    float textScale = 1.0f;
    int  blips = 1;
    int  nameTags = 1;     // 4.13.37
    char uid[MP_UID_LEN + 1] = "";   // 5.02.94: this phone's id (DeviceId=), so the server keeps our seat when the path changes
} cfg;
static char s_szIni[600] = "";

static void Trim(char* s)
{
    char* e = s + strlen(s);
    while(e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    char* b = s; while(*b == ' ' || *b == '\t') ++b;
    if(b != s) memmove(s, b, strlen(b) + 1);
}
static void LoadSettings()
{
    const char* base = aml->GetAndroidDataPath();
    char dir[512], path[600];
    snprintf(dir, sizeof(dir), "%s/TYFMC", base ? base : ""); mkdir(dir, 0777);
    snprintf(dir, sizeof(dir), "%s/TYFMC/MP", base ? base : ""); mkdir(dir, 0777);
    snprintf(path, sizeof(path), "%s/" MP_INI_NAME, dir);
    MP_CopyStr(s_szDataDir, dir, sizeof(s_szDataDir));
    MP_CopyStr(s_szIni, path, sizeof(s_szIni));
    FILE* f = fopen(path, "r");
    if(!f)
    {
        f = fopen(path, "w");
        if(f)
        {
            fputs("; MP for " MP_GNAME_FULL " (4.13.37). Only " MP_GNAME " servers (mp_server --game " MP_GARG ") take a " MP_GNAME " phone.\n"
                  "[VC]\n"
                  "; the server to join when the game starts (empty = play alone)\n"
                  "Host=\n"
                  "Port=" MP_DEF_PORT_S "\n"
                  "Name=Player\n"
                  "Password=\n"
                  "; model of the other players' peds (7 = a " MP_GNAME " man)\n"
                  "RemoteSkin=7\n"
                  "; text size on the screen\n"
                  "TextScale=1.0\n"
                  "; other players on the radar\n"
                  "Blips=1\n"
                  "; name tags + health bars over the other players\n"
                  "NameTags=1\n", f);
            fclose(f);
        }
        logger->Info(MP_LN ": wrote %s (set Host= to join a " MP_GNAME " server)", path);
        return;
    }
    char line[256];
    while(fgets(line, sizeof(line), f))
    {
        char* eq = strchr(line, '=');
        if(line[0] == ';' || line[0] == '#' || line[0] == '[' || !eq) continue;
        *eq = 0; char* k = line; char* v = eq + 1; Trim(k); Trim(v);
        if(!strcasecmp(k, "Host")) MP_CopyStr(cfg.host, v, sizeof(cfg.host));
        else if(!strcasecmp(k, "Port")) cfg.port = atoi(v) > 0 ? atoi(v) : 7777;
        else if(!strcasecmp(k, "Name") && v[0]) MP_CopyStr(cfg.name, v, sizeof(cfg.name));
        else if(!strcasecmp(k, "Password")) MP_CopyStr(cfg.password, v, sizeof(cfg.password));
        else if(!strcasecmp(k, "RemoteSkin")) cfg.remoteSkin = atoi(v) > 0 && atoi(v) < 110 ? atoi(v) : MI_MALE01;
        else if(!strcasecmp(k, "TextScale")) cfg.textScale = atof(v) > 0.2f && atof(v) < 5.0f ? (float)atof(v) : 1.0f;
        else if(!strcasecmp(k, "Blips")) cfg.blips = atoi(v);
        else if(!strcasecmp(k, "NameTags")) cfg.nameTags = atoi(v);
        else if(!strcasecmp(k, "DeviceId") && strlen(v) == MP_UID_LEN) MP_CopyStr(cfg.uid, v, sizeof(cfg.uid));
    }
    fclose(f);

    logger->Info(MP_LN ": vc.ini host '%s' port %d name '%s'", cfg.host, cfg.port, cfg.name);
}
static void SaveSettings()   // 4.13.37: the MP menu changes host / name / markers / tags
{
    if(!s_szIni[0]) return;
    FILE* f = fopen(s_szIni, "w");
    if(!f) return;
    fprintf(f, "; MP for " MP_GNAME_FULL " (4.13.37). Only " MP_GNAME " servers (mp_server --game " MP_GARG ") take a " MP_GNAME " phone.\n[VC]\n"
               "Host=%s\nPort=%d\nName=%s\nPassword=%s\nRemoteSkin=%d\nTextScale=%.2f\nBlips=%d\nNameTags=%d\nDeviceId=%s\n",
            cfg.host, cfg.port, cfg.name, cfg.password, cfg.remoteSkin, cfg.textScale, cfg.blips, cfg.nameTags, cfg.uid);
    fclose(f);
}
static void EnsureUid()
{
    if(strlen(cfg.uid) != MP_UID_LEN)
    {   // 5.02.94: first start -> make this phone's id (the San Andreas side has done this since 2.25). Without it the
        // server could not tell a re-join after a pause / screenshot / network switch from a new player: it made a
        // second player, and a few quick tries hit the "connection flood" check -> "Join refused: refused"
        srand((unsigned)(time(nullptr) ^ (uintptr_t)&cfg ^ (uintptr_t)MP_NowMs()));
        for(int i = 0; i < MP_UID_LEN; ++i) cfg.uid[i] = "0123456789abcdef"[rand() & 15];
        cfg.uid[MP_UID_LEN] = 0;
        SaveSettings();
    }
}

// ---- state --------------------------------------------------------------------------------------------------------
struct Remote
{
    bool    used = false;
    char    name[MP_NAME_LEN] = "";
    uint32_t color = 0xFFFFFFFF;  // ABGR (font); rgba keeps the server's RGBA for the radar
    uint32_t rgba = 0xFFFFFFFF;
    bool    hasSync = false;
    float   target[3] = {0, 0, 0}, cur[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float   stick = 0;            // 5.02.96: their joystick push 0..1 (X2_STICK)
    bool    aiming = false;       // 5.02.96: gun up (X2_AIMING)
    uint64_t at = 0;              // when the last sync came
    float   heading = 0;          // degrees
    bool    inCar = false;
    int     carModel = 0;         // the car they drive (Vice City model 130..236)
    int     carRef = -1;          // our copy of it
    int     pedRef = -1;          // script char handle of the avatar (the game may remove it: the handle says so)
    int     pedModel = -1;
    int     blip = -1, blipRef = -1;
    uint8_t status = 0;
    char    mission[9] = "";
    bool    named = false;
    // 4.13.37: full sync
    uint8_t health = 100, armour = 0, weapon = 0, flags = 0;
    uint16_t skin = 0;
    float   speed = 0;
    int     appliedWeapon = -1;
    bool    ducking = false, deadApplied = false;
    int     interior = 0;
    bool    hasVeh = false; int vehOwner = -1; int vehSeat = 0; int passCar = -1;
    bool    hasRot = false; float carFwd[3] = {0, 0, 0}, carUp[3] = {0, 0, 0};
    uint8_t paused = 0; int ping = 0; int score = 0;
    int     vsCol[2] = {-1, -1}, vsAppliedCol[2] = {-1, -1}; int vsHealth = -1; uint16_t vsModel = 0;
    float   lastGoto[2] = {0, 0}; uint64_t nextGoto = 0; int gotoMode = -1;
    uint64_t lastShot = 0, jackedUntil = 0; float shotDir[2] = {0, 0};
    // 4.13.64: San Andreas puppet control (vc_puppet.h)
    float   interval = 0; uint64_t gotoAt = 0, nextCalm = 0; float aim[3] = {0, 0, 0};
};
static Remote s_Players[256];
static void* s_AvPed[256];   // this frame's avatar entities (hooks: "was this explosion / fire made by an avatar")
static void* s_AvCar[256];
static MPClient s_Client;
static int s_nMyId = -1;
#ifdef MP_G3
static bool s_bJoinTried = false, s_bManualOff = true;   // 5.02.93: GTA III never joins by itself - only when you pick a server
#else
static bool s_bJoinTried = false, s_bManualOff = false;
#endif
static uint64_t s_nNextJoin = 0, s_nNextSync = 0, s_nNextBlips = 0, s_nLastFrame = 0;
static uint32_t s_nSeq = 0;
static int s_nSafeZone = -1;
static uint8_t s_nMyStatus = 0;
static uint64_t s_nNextStatus = 0;
static bool s_bDead = false;
static int  s_nLastHour = -1, s_nLastWeather = -1;
static bool s_bTyping = false;
enum { ASK_CHAT = 0, ASK_MENU, ASK_HOST, ASK_NAME, ASK_CLASS, ASK_LHOST, ASK_LPORT, ASK_LNAME, ASK_LPASS };   // 4.13.54: L* = launcher Add server
static int  s_nAsk = ASK_CHAT;
struct PendingDialog
{
    bool open = false; uint16_t id = 0; uint8_t style = 0; int items = 0;
    // 4.13.54: list / message dialogs are an ImGui window (tap a row, then the button) instead of "type the number"
    bool gui = false; int sel = 0;
    std::string caption, b1, b2, header;
    std::vector<std::string> lines;   // list rows (tabs kept: columns) or the message text
};
static PendingDialog s_Dialog;
enum { BTN_CHAT = 0, BTN_PLAYERS, BTN_MP, BTN_CLASS, BTN_COUNT };
static int s_Btn[BTN_COUNT][4];   // x, y, w, h (pixels); w 0 = hidden
static bool s_bScoreboard = false;
// 4.13.54: the ImGui floating menu (src/vc/vc_gui.inc) - false = it could not start, the old chat menu is used
static bool s_bGuiOk = false, s_bGuiMenu = false, s_bGuiClass = false;
static void VcVoicePacket(int id, uint16_t seq, uint8_t flags, const uint8_t* opus, int len);   // vc_gui.inc
static void VcLauncherText(int what, const std::string& t);                                      // vc_gui.inc
static void VoiceProcess();   // vc_gui.inc
static void VcVoiceReset();   // vc_gui.inc
// my state
static int s_nMyChar = -1, s_nMyWeapon = 0, s_nKills = 0;
static float s_LastPos[3] = {0, 0, 0}; static uint64_t s_nLastPosAt = 0;
static int s_nLastHitBy = -1, s_nLastHitWeapon = 255; static uint64_t s_nLastHitAt = 0;
static uint64_t s_nLastProjectile = 0, s_nNextInfo = 0, s_nNextVehState = 0, s_nLastExpSent = 0, s_nLastFireSent = 0;
static PktVehState s_LastVs; static bool s_bHaveVs = false;
// shots made by me this frame (hook -> PKT_SHOT)
static PktShot s_Shot; static float s_LastAim[3] = {0, 0, 0};
static bool s_bApplyingNet = false;   // our own ADD_EXPLOSION / START_SCRIPT_FIRE / replayed projectiles: never sent back
struct Foreign { float pos[3]; uint64_t at; };
static Foreign s_Foreign[16]; static int s_nForeign = 0;
struct NetFire { int handle; uint64_t until; };
static std::vector<NetFire> s_Fires;
struct NetPickup { uint16_t uid; int handle; };
static std::vector<NetPickup> s_Pickups;
static std::vector<PktTextDraw> s_TextDraws;
// ---- 4.13.40: VC:MP-style gamemode (net/vcmp.h): classes, teams, server cars, kill feed ----
struct VcmpCar { PktVcmpVeh v; int handle = -1; uint64_t sentAt = 0; bool freeSent = false; uint64_t wreckUntil = 0; };
static PktVcmpInfo s_VcInfo; static bool s_bVcmp = false;
static std::vector<PktVcmpClass> s_VcClasses;
static std::vector<VcmpCar> s_VcCars;
static int s_nMyClass = -1, s_nMyTeam = VCMP_TEAM_NONE;
static bool s_bClassAsked = false; static uint64_t s_nRespawnAt = 0, s_nNextCars = 0;
static uint8_t s_PlayerTeam[256];
struct KillLine { std::string killer, victim, weapon; uint32_t kc, vc; uint64_t at; };
static std::vector<KillLine> s_KillFeed;
static void VcmpDrop(); static void ShowClasses(); static void SpawnClass(int idx);
struct SpawnJob { int idx = -1; int stage = 0; uint64_t at = 0, until = 0; bool forced = false; };
static SpawnJob s_Spawn;

static uint32_t RgbaToAbgr(uint32_t c) { return 0xFF000000u | ((c >> 24) & 0xFF) | (((c >> 16) & 0xFF) << 8) | (((c >> 8) & 0xFF) << 16); }
#ifdef MP_G3
static int MapWeather(int sa)
{   // 5.02.86: San Andreas weather ids -> GTA III (0 sunny, 1 cloudy, 2 rainy, 3 foggy)
    switch(sa) { case 8: case 16: return 2; case 9: case 19: return 3; case 4: case 7: case 12: case 15: return 1; default: return 0; }
}
// GTA III weapons: 0 fist, 1 bat, 2 colt, 3 uzi, 4 shotgun, 5 AK, 6 M16, 7 sniper, 8 rocket, 9 flame, 10 molotov, 11 grenade, 12 detonator
static bool IsBlastWeapon(int w) { return w >= 8 && w <= 11; }
static bool ValidVcWeapon(int w) { return w >= 0 && w <= 12; }
#else
static int MapWeather(int sa)
{   // San Andreas weather ids -> Vice City (0 sunny, 1 cloudy, 2 rainy, 3 foggy, 4 extra sunny, 5 hurricane)
    switch(sa) { case 8: case 16: return 2; case 9: case 19: return 3; case 4: case 7: case 12: case 15: return 1;
                 case 11: case 17: case 18: return 4; default: return 0; }
}
// Vice City weapons: 12 grenade, 13 detonator grenade, 14 teargas, 15 molotov, 16 rocket, 30 rocket launcher, 31 flamethrower
static bool IsBlastWeapon(int w) { return (w >= 12 && w <= 16) || w == 30 || w == 31; }
static bool ValidVcWeapon(int w) { return w >= 0 && w <= 33; }
#endif

// 4.13.64: like San Andreas MP chat lines: a player line keeps the name apart (drawn in the player's colour, then ": ",
// then the message in white); text = the whole line (VICE Loader overlay, log)
struct ChatLine { std::string text; uint32_t color; uint64_t at; std::string prefix; uint32_t prefixColor = 0xFFFFFFFF; std::string body; };
static std::vector<ChatLine> s_Chat;
static uint32_t s_nMyColor = 0xFFFFFFFF;   // ABGR, my own colour from the server (name tag + my chat name)
static int s_nMyHp = 100, s_nMyArmour = 0;  // my own name tag
static void OverlayChat(uint32_t color, const char* text);   // 4.13.63: VICE Loader overlay (vc_overlay.inc)
static void Chat(uint32_t color, const char* fmt, ...)
{
    char buf[256]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    s_Chat.push_back({ buf, color, MP_NowMs() });
    OverlayChat(color, buf);
    if(s_Chat.size() > 30) s_Chat.erase(s_Chat.begin());
    logger->Info("" MP_GNAME " chat: %s", buf);
}
static void ChatPlayer(const char* name, uint32_t nameColor, const char* text)
{   // "Name: text" - the name in the player's colour, the text white (San Andreas MP)
    char buf[256]; snprintf(buf, sizeof(buf), "%s: %s", name, text);
    ChatLine l; l.text = buf; l.color = 0xFFFFFFFF; l.at = MP_NowMs(); l.prefix = name; l.prefixColor = nameColor ? (nameColor | 0xFF000000) : 0xFFFFFFFF; l.body = text;
    s_Chat.push_back(l);
    OverlayChat(0xFFFFFFFF, buf);
    if(s_Chat.size() > 30) s_Chat.erase(s_Chat.begin());
    logger->Info("" MP_GNAME " chat: %s", buf);
}
static void Help(const char* text)
{
    if(!SetHelpMessage) return;
    static uint16_t w[200]; int i = 0;
    for(; text[i] && i < 199; ++i) w[i] = (uint8_t)text[i];
    w[i] = 0;
#ifdef MP_G3
    ((void (*)(uint16_t*, bool))SetHelpMessage)(w, false);   // 5.02.86: GTA III CHud::SetHelpMessage(text, quick)
#else
    SetHelpMessage(w, false, false, false);
#endif
}

static void* RemotePed(Remote& r) { return (r.pedRef >= 0 && GetPed) ? GetPed(r.pedRef) : nullptr; }
static void* RemoteCar(Remote& r) { return (r.carRef >= 0 && GetVehicle) ? GetVehicle(r.carRef) : nullptr; }
static bool IsAvatar(void* e)
{
    if(!e) return false;
    for(int i = 0; i < 256; ++i) if(s_AvPed[i] == e || s_AvCar[i] == e) return true;
    return false;
}
static int WeaponModel(int w)
{
    if(w <= 0 || !ValidVcWeapon(w) || !GetWeaponInfo) return -1;
    uint8_t* wi = (uint8_t*)GetWeaponInfo(w);
    if(!wi) return -1;
    int m = *(int*)(wi + WINFO_MODEL);
    return m > 0 && m < 6500 ? m : -1;
}
static bool LoadModel(int m)
{
    if(m < 0) return false;
    if(Cmd(OP_HAS_MODEL_LOADED, "i", m)) return true;
    Cmd(OP_REQUEST_MODEL, "i", m); Cmd(OP_LOAD_ALL_MODELS_NOW, "");
    return Cmd(OP_HAS_MODEL_LOADED, "i", m);
}
// 5.00.04: VC streams weapon and some ped animations as their own IFP blocks (default.ide "weap" / ped anim file:
// the M4 and Ruger use "rifle"). The player's own weapon has its block loaded by the game, an avatar's did not: when an
// avatar near you held / aimed an M4 the game blended from a group whose animations were not in memory and crashed in
// CAnimManager::BlendAnimation (a read just above address 0, crash log 5.00.03). The block is loaded first (script owned,
// so the game keeps it), and an avatar stays unarmed until it is in memory.
static const char* VcWeaponAnimBlock(int w)
{
#ifdef MP_G3
    return nullptr; (void)w;   // 5.02.86: GTA III has every ped animation in ped.ifp (no streamed blocks, no 04ED)
#endif
    switch(w)
    {
    case 3: case 4: case 6: case 7: return "baseball";
    case 5: case 8: case 9: case 10: return "knife";
    case 11: return "chainsaw";
    case 12: case 13: case 14: case 15: return "grenade";
    case 17: case 22: case 24: return "colt45";
    case 18: return "python";
    case 19: return "shotgun";
    case 20: case 21: return "buddy";
    case 23: case 25: return "uzi";
    case 26: case 27: return "rifle";
    case 31: case 33: return "flame";
    case 32: return "m60";
    default: return nullptr;
    }
}
static const char* VcSkinAnimBlock(int skin)
{
#ifdef MP_G3
    return nullptr; (void)skin;
#endif
    switch(skin)
    {
    case 5: return "medic";
    case 7: return "man";
    case 17: case 18: case 19: case 20: case 38: case 39: case 40: case 41: case 57: case 58: case 59: case 60: return "sunbathe";
    case 77: case 78: return "skate";   // skaters move with the skate group only
    default: return nullptr;
    }
}
static bool LoadAnimBlock(const char* name)
{
    if(!name) return true;
    if(Cmd(OP_HAS_ANIMATION_LOADED, "s", name)) return true;
    Cmd(OP_LOAD_ANIMATION, "s", name); Cmd(OP_LOAD_ALL_MODELS_NOW, "");
    return Cmd(OP_HAS_ANIMATION_LOADED, "s", name);
}
#ifdef MP_G3
enum { MP_LAST_SKIN = 89 };    // 5.02.86: GTA III peds 1 .. 89 (MI_LAST_PED)
#else
enum { MP_LAST_SKIN = 106 };
#endif
static int SkinModel(const Remote& r) { return (r.skin >= 1 && r.skin <= MP_LAST_SKIN) ? r.skin : cfg.remoteSkin; }
static int MyChar()
{
    uint32_t h = 0;
    if(!s_pCmd) return -1;
    Cmd(OP_GET_PLAYER_CHAR, "iv", 0, &h);
    return (GetPed && GetPed((int)h)) ? (int)h : -1;
}
static void ClearRemoteBlip(Remote& r) { if(r.blip >= 0 && ClearBlip) ClearBlip(r.blip); r.blip = -1; r.blipRef = -1; }
static void DestroyAvatar(Remote& r)
{
    ClearRemoteBlip(r);
    if(RemotePed(r)) Cmd(OP_DELETE_CHAR, "i", r.pedRef);
    r.pedRef = -1; r.pedModel = -1; r.passCar = -1; r.appliedWeapon = -1; r.ducking = false; r.gotoMode = -1; r.deadApplied = false;
}
static void DestroyCar(Remote& r)
{
    void* car = RemoteCar(r);
    if(car)
    {
        float* q = MatPos(car); float* rt = MatRight(car);
        // never delete a car the local player sits in (the game would take the player with it)
        if(FindPlayerVehicle && FindPlayerVehicle() == car && s_nMyChar >= 0)
            Cmd(OP_WARP_CHAR_FROM_CAR_TO_COORD, "ifff", s_nMyChar, q[0] + rt[0] * 2.5f, q[1] + rt[1] * 2.5f, q[2]);
        if(RemotePed(r)) Cmd(OP_WARP_CHAR_FROM_CAR_TO_COORD, "ifff", r.pedRef, q[0] - rt[0] * 2.5f, q[1] - rt[1] * 2.5f, q[2]);
        Cmd(OP_DELETE_CAR, "i", r.carRef);
    }
    r.carRef = -1; r.vsAppliedCol[0] = r.vsAppliedCol[1] = -1;
}
static void DropRemote(Remote& r)
{
    DestroyCar(r);
    DestroyAvatar(r);
    r = Remote();
}
static void DropPickups() { for(auto& p : s_Pickups) Cmd(OP_REMOVE_PICKUP, "i", p.handle); s_Pickups.clear(); }
static void DropAll()
{
    for(auto& r : s_Players) if(r.used) DropRemote(r);
    for(auto& f : s_Fires) Cmd(OP_REMOVE_SCRIPT_FIRE, "i", f.handle);
    s_Fires.clear(); DropPickups(); s_TextDraws.clear();
    VcmpDrop();   // 4.13.40
    memset(s_AvPed, 0, sizeof(s_AvPed)); memset(s_AvCar, 0, sizeof(s_AvCar));
    s_nMyId = -1; s_bHaveVs = false; s_nKills = 0;
    VcVoiceReset();   // 4.13.54
}
static float Dist2D(const float* a, const float* b) { float x = a[0] - b[0], y = a[1] - b[1]; return sqrtf(x * x + y * y); }
static float Dist3(const float* a, const float* b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }
static bool NearForeign(const float* p)
{
    const uint64_t now = MP_NowMs();
    for(int i = 0; i < 16; ++i) if(s_Foreign[i].at && now - s_Foreign[i].at < 2500 && Dist3(s_Foreign[i].pos, p) < 8.f) return true;
    return false;
}
static void MarkForeign(const float* p) { Foreign& f = s_Foreign[s_nForeign++ % 16]; memcpy(f.pos, p, 12); f.at = MP_NowMs(); }

// ---- network events -----------------------------------------------------------------------------------------------
static void ReplayShot(Remote& r, const ShotEntry& e);
class Events : public INetEvents
{
public:
    void OnConnected(const PktWelcome& w) override
    {
        s_nMyId = w.yourId;
        char sn[33]; memcpy(sn, w.serverName, 32); sn[32] = 0;
        Chat(0xFF80FF80, "Connected to %s (" MP_GNAME ")", sn);
        Help("MP " MP_GNAME ": connected");
        s_nLogoAt = MP_NowMs();   // 4.13.38: title_logo_connected2.png
    }
    void OnVoice(int id, uint16_t seq, uint8_t flags, const uint8_t* opus, int len) override { VcVoicePacket(id, seq, flags, opus, len); }   // 4.13.54
    void OnRejected(uint8_t reason) override
    {
        const char* why = reason == REJECT_WRONG_GAME ? "this server is a GTA San Andreas server" :
                          reason == REJECT_PASSWORD ? "wrong password (vc.ini Password=)" :
                          reason == REJECT_FULL ? "the server is full" :
                          reason == REJECT_OUTDATED ? "update MP" :
                          reason == REJECT_BANNED ? "you are banned from this server" :
                          reason == REJECT_KICKED ? "too many joins in a short time - wait 30 s" :
                          reason == REJECT_NAME_RESERVED ? "this name is reserved - pick another name" : "refused";
        Chat(0xFF6060FF, "Join refused: %s", why);
        DropAll(); s_nNextJoin = MP_NowMs() + 30000;
    }
    void OnConnectFailed() override
    {
        Chat(0xFF6060FF, "No answer from %s:%d", cfg.host[0] ? cfg.host : "the internet lobby server", cfg.port);
        s_nNextJoin = MP_NowMs() + 15000;
#ifdef MP_G3
        // 5.02.88: your own server on another port (mp_server's default is 7777, GTA III's 7779): try the other one once
        static char s_last[128] = ""; static int s_tries = 0;
        if(cfg.host[0] && cfg.host[0] != '@' && !Online::IsRelayIp(cfg.host))
        {
            if(strcmp(s_last, cfg.host)) { MP_CopyStr(s_last, cfg.host, sizeof(s_last)); s_tries = 0; }
            if(s_tries < 1 && (cfg.port == 7779 || cfg.port == 7777))
            {
                ++s_tries; cfg.port = cfg.port == 7779 ? 7777 : 7779;
                Chat(0xFFC0C0C0, "Trying %s:%d", cfg.host, cfg.port);
                s_bJoinTried = false; s_nNextJoin = MP_NowMs() + 1500;
            }
        }
#endif
    }
    void OnLostConnection() override { Chat(0xFF6060FF, "Lost the connection - joining again"); DropAll(); s_nNextJoin = MP_NowMs() + 5000; }
    void OnPlayerJoin(const PktPlayerJoin& p) override
    {
        if(p.id == s_nMyId) return;
        Remote& r = s_Players[p.id];
        if(r.used) DropRemote(r);
        r.used = true; memcpy(r.name, p.name, MP_NAME_LEN); r.name[MP_NAME_LEN - 1] = 0;
        r.color = RgbaToAbgr(p.color); r.rgba = p.color ? p.color : 0xFFFFFFFF; r.named = true;
        Chat(0xFFC0C0C0, "%s joined", r.name);
    }
    void OnPlayerLeave(const PktPlayerLeave& p) override
    {
        Remote& r = s_Players[p.id];
        if(!r.used) return;
        Chat(0xFFC0C0C0, "%s left", r.name);
        DropRemote(r);
    }
    void OnSync(const PktSync& p, const SyncExt* ext) override
    {
        if(p.id == s_nMyId) return;
        Remote& r = s_Players[p.id];
        if(!r.used) { r.used = true; snprintf(r.name, sizeof(r.name), "Player %d", p.id); }
        const uint64_t now = MP_NowMs();
        r.inCar = (p.d.flags & SYNC_IN_CAR) != 0;
        r.carModel = r.inCar ? p.d.carModel : 0;
        float at[3]; memcpy(at, r.inCar ? p.d.carPos : p.d.pos, 12);
        float old[3]; memcpy(old, r.target, 12); const uint64_t oldAt = r.at;
        memcpy(r.target, at, 12);
        r.heading = r.inCar ? p.d.carHeading : p.d.heading;
        r.health = p.d.health; r.armour = p.d.armour; r.weapon = p.d.weapon; r.flags = p.d.flags; r.skin = p.d.skin; r.speed = p.d.speed;
        if(r.hasSync && r.at && now > r.at && now - r.at < 2000)   // their send interval (stale = 2.5 x this, like SA)
            r.interval = r.interval > 0 ? r.interval * 0.8f + (float)(now - r.at) * 0.2f : (float)(now - r.at);
        memcpy(r.aim, p.d.aim, 12);
        r.at = now;
        if(ext)
        {
            memcpy(r.vel, ext->vel, 12);
            r.hasRot = ext->carUp[0] != 0 || ext->carUp[1] != 0 || ext->carUp[2] != 0;
            memcpy(r.carFwd, ext->carFwd, 12); memcpy(r.carUp, ext->carUp, 12);
            r.hasVeh = ext->hasVeh != 0; r.vehOwner = ext->hasVeh ? ext->vehOwner : -1; r.vehSeat = ext->vehSeat;
            r.interior = ext->hasX2 ? ext->interior : 0;
            r.stick = 0; r.aiming = false;
            if(ext->hasX2 && (ext->x2flags & X2_STICK))
            {   // 5.02.96: walk / run from their joystick like San Andreas
                const float sx = ext->stickX / 127.0f, sy = ext->stickY / 127.0f, m = sqrtf(sx * sx + sy * sy);
                r.stick = m > 1.0f ? 1.0f : m;
            }
            if(ext->hasX2 && (ext->x2flags & X2_AIMING) && !r.inCar) r.aiming = true;
        }
        else if(r.hasSync && oldAt && now > oldAt)
        {   // an old phone: velocity from the position change
            const float s = 1000.f / (float)(now - oldAt);
            for(int i = 0; i < 3; ++i) r.vel[i] = (at[i] - old[i]) * s;
            r.hasRot = false; r.hasVeh = false;
        }
        if(!r.hasSync || Dist3(r.cur, r.target) > 30.f) { memcpy(r.cur, r.target, sizeof(r.cur)); }
        r.hasSync = true;
    }
    void OnChat(const PktChat& p) override
    {
        char t[MP_CHAT_LEN + 1]; memcpy(t, p.text, MP_CHAT_LEN); t[MP_CHAT_LEN] = 0;
        const char* n = p.id == s_nMyId ? cfg.name : (s_Players[p.id].used ? s_Players[p.id].name : "?");
        ChatPlayer(n, p.id == s_nMyId ? s_nMyColor : (s_Players[p.id].used ? s_Players[p.id].color : 0xFFFFFFFF), t);
    }
    void OnDeath(const PktDeath& p) override
    {
        auto nm = [](int id) -> const char* { return id == s_nMyId ? cfg.name : (s_Players[id].used ? s_Players[id].name : "someone"); };
        {   // 4.13.40: VC:MP-style kill feed (top right)
            auto col = [](int id) -> uint32_t { const int t = id == s_nMyId ? s_nMyTeam : (id >= 0 && id < 256 ? s_PlayerTeam[id] : VCMP_TEAM_NONE);
                                                if(t < VCMP_MAX_TEAMS) return RgbaToAbgr(g_VcmpTeamColor[t]);
                                                return id == s_nMyId ? 0xFFFFFFFF : (id < 256 && s_Players[id].color ? s_Players[id].color : 0xFFFFFFFF); };
            KillLine k; k.victim = nm(p.victim); k.vc = col(p.victim); k.at = MP_NowMs();
            if(p.killer != p.victim && p.killer < 255) { k.killer = nm(p.killer); k.kc = col(p.killer); } else k.kc = 0xFFFFFFFF;
            k.weapon = p.weapon < 34 ? g_VcWeaponName[p.weapon] : (k.killer.empty() ? "died" : "killed");
            s_KillFeed.push_back(k); if(s_KillFeed.size() > 5) s_KillFeed.erase(s_KillFeed.begin());
        }
        if(p.killer != p.victim && p.killer < 255) Chat(0xFF8080FF, "%s killed %s", nm(p.killer), nm(p.victim));
        else Chat(0xFF8080FF, "%s died", nm(p.victim));
        if(p.killer == s_nMyId && p.victim != s_nMyId) ++s_nKills;
    }
    void OnDamage(const PktDamage& d) override
    {   // the server only sends hits it allowed (not in a safe zone, not a team mate)
        if(d.target != s_nMyId || s_bDead || d.amount <= 0) return;
        s_nLastHitBy = d.from; s_nLastHitWeapon = d.weapon; s_nLastHitAt = MP_NowMs();
        uint32_t h = 0, a = 0; Cmd(OP_GET_PLAYER_HEALTH, "iv", 0, &h);
        int amount = (int)(d.amount + 0.5f);
        if(s_nMyChar >= 0) Cmd(OP_GET_CHAR_ARMOUR, "iv", s_nMyChar, &a);
        if(a > 0 && a < 1000)
        {   // armour takes it first (as in the game); ADD_ARMOUR_TO_PLAYER clamps, so a negative amount lowers it
            const int fromArmour = amount < (int)a ? amount : (int)a;
            Cmd(OP_ADD_ARMOUR_TO_PLAYER, "ii", 0, -fromArmour);
            amount -= fromArmour;
        }
        int nh = (int)h - amount; if(nh < 0) nh = 0;
        if(amount > 0) Cmd(OP_SET_PLAYER_HEALTH, "ii", 0, nh);
    }
    void OnAdminAct(const PktAdminAct& a) override
    {
        char t[MP_CHAT_LEN + 1]; memcpy(t, a.text, MP_CHAT_LEN); t[MP_CHAT_LEN] = 0;
        switch(a.act)
        {
        case AACT_HEALTH:   Cmd(OP_SET_PLAYER_HEALTH, "ii", 0, a.amount > 0 ? a.amount : 100); Chat(0xFF80FF80, "Health set to %d", a.amount); break;
        case AACT_ARMOUR:   Cmd(OP_ADD_ARMOUR_TO_PLAYER, "ii", 0, a.amount > 0 ? a.amount : 100); Chat(0xFF80FF80, "Armour +%d", a.amount); break;
        case AACT_MONEY:    Cmd(OP_ADD_SCORE, "ii", 0, a.amount); Chat(0xFF80FF80, "Money %+d", a.amount); break;
        case AACT_TELEPORT: Cmd(OP_SET_PLAYER_COORDINATES, "ifff", 0, a.pos[0], a.pos[1], a.pos[2]); Cmd(OP_SET_PLAYER_HEADING, "if", 0, a.heading); break;
        case AACT_PAY:      if(a.amount > 0) Cmd(OP_ADD_SCORE, "ii", 0, a.amount); Chat(0xFF80FF80, "%s %d (%s)", a.amount > 0 ? "Got $" : "Sent $", a.amount > 0 ? a.amount : -a.amount, t); break;
        default: if(t[0]) Chat(0xFF60C0FF, "%s", t); break;
        }
    }
    // 5.02.88: SA syncs that GTA III has too - server notifications (as a chat line) and the kick wait
    void OnNotify(const uint8_t* data, int len) override
    {
        if(!data || len < (int)sizeof(PktNotify)) return;
        PktNotify n; memcpy(&n, data, sizeof(n));
        if(n.op != NOTIFY_SHOW) return;
        n.title[sizeof(n.title) - 1] = 0; n.text[sizeof(n.text) - 1] = 0; n.sender[sizeof(n.sender) - 1] = 0;
        if(n.title[0]) Chat(0xFF80E0FF, "[%s] %s", n.title, n.text);
        else if(n.text[0]) Chat(0xFF80E0FF, "%s", n.text);
    }
    void OnKickWait(int seconds) override
    {
        if(seconds <= 0) return;
        Chat(0xFF6060FF, "You can join again in %d s", seconds);
        s_nNextJoin = MP_NowMs() + (uint64_t)seconds * 1000;
    }
    void OnKicked(const PktKicked& k) override
    {
        char why[MP_REASON_LEN + 1]; memcpy(why, k.reason, MP_REASON_LEN); why[MP_REASON_LEN] = 0;
        Chat(0xFF6060FF, "%s: %s", k.banned ? "Banned" : "Kicked", why[0] ? why : "-");
    }
    void OnDialog(const PktDialog& d) override
    {   // SA-MP style dialogs from the server's gamemodes. 4.13.54: list / message dialogs open as an ImGui window
        // (tap the row, then the button). Input / password ones (and every dialog when ImGui could not start) are
        // shown in the chat and answered with the phone keyboard.
        char cap[65]; memcpy(cap, d.caption, 64); cap[64] = 0;
        char b1[17], b2[17]; memcpy(b1, d.button1, 16); b1[16] = 0; memcpy(b2, d.button2, 16); b2[16] = 0;
        std::string info(d.info, strnlen(d.info, MP_DIALOG_INFO_LEN));
        const bool listStyle = d.style == DIALOG_STYLE_LIST || d.style == DIALOG_STYLE_TABLIST || d.style == DIALOG_STYLE_TABLIST_HEADERS;
        const bool gui = s_bGuiOk && (listStyle || d.style == DIALOG_STYLE_MSGBOX);
        if(s_Dialog.open && s_Dialog.gui == false && s_bTyping) { FilePick::TextReset(); s_bTyping = false; }
        s_Dialog = PendingDialog();
        s_Dialog.caption = cap; s_Dialog.b1 = b1[0] ? b1 : "OK"; s_Dialog.b2 = b2;
        if(!gui) Chat(0xFFFFE080, "[%s]", cap);
        int items = 0; size_t st = 0;
        while(st <= info.size())
        {
            size_t e = info.find('\n', st); if(e == std::string::npos) e = info.size();
            std::string line = info.substr(st, e - st);
            if(!gui || !listStyle) for(auto& c : line) if(c == '\t') c = ' ';
            std::string clean; for(size_t i = 0; i < line.size(); ++i)   // drop {RRGGBB} colour codes
            { if(line[i] == '{' && i + 7 < line.size() + 1 && line.find('}', i) == i + 7) { i += 7; continue; } clean += line[i]; }
            const bool first = st == 0;
            st = e + 1;
            if(clean.empty() && listStyle) continue;
            if(gui)
            {
                if(d.style == DIALOG_STYLE_TABLIST_HEADERS && first) s_Dialog.header = clean;
                else { s_Dialog.lines.push_back(clean); if(listStyle) ++items; }
                continue;
            }
            if(clean.empty()) continue;
            if(listStyle)
            {
                if(d.style == DIALOG_STYLE_TABLIST_HEADERS && items == 0 && first) Chat(0xFFC0C0C0, "  %s", clean.c_str());
                else Chat(0xFFFFFFFF, "%d. %s", ++items, clean.c_str());
            }
            else Chat(0xFFFFFFFF, "%s", clean.c_str());
        }
        s_Dialog.open = true; s_Dialog.id = d.dialogId; s_Dialog.style = d.style; s_Dialog.items = items; s_Dialog.gui = gui;
        if(gui) return;
        const bool list = items > 0;
        char title[128]; snprintf(title, sizeof(title), "%s%s", cap, list ? " - type the number" : (d.style == DIALOG_STYLE_MSGBOX ? " - OK" : ""));
        if(s_bTyping) FilePick::TextReset();
        FilePick::AskText(title, "", list ? 3 : 63, list);
        s_bTyping = true; s_nAsk = ASK_CHAT;
    }
    void OnServerMessage(const PktServerMsg& p) override
    {
        char t[MP_CHAT_LEN + 1]; memcpy(t, p.text, MP_CHAT_LEN); t[MP_CHAT_LEN] = 0;
        Chat(p.color ? p.color : 0xFFFFFF80, "%s", t);
    }
    void OnVcmp(const uint8_t* data, int len) override   // 4.13.40
    {
        if(len < 2) return;
        switch(data[1])
        {
        case VCMP_INFO:
            if(len < (int)sizeof(PktVcmpInfo)) return;
            VcmpDrop(); memcpy(&s_VcInfo, data, sizeof(s_VcInfo)); s_VcInfo.gameName[31] = 0;
            for(auto& t : s_VcInfo.teamName) t[15] = 0;
            s_bVcmp = true;
            Chat(0xFFFF80FF, "Gamemode: %s (%d classes, %d server cars)", s_VcInfo.gameName, s_VcInfo.classes, s_VcInfo.vehicles);
            break;
        case VCMP_CLASS:
            if(len < (int)sizeof(PktVcmpClass) || !s_bVcmp) return;
            { PktVcmpClass k; memcpy(&k, data, sizeof(k)); if(k.idx == s_VcClasses.size()) s_VcClasses.push_back(k); }
            break;
        case VCMP_VEH:
        {
            if(len < (int)sizeof(PktVcmpVeh) || !s_bVcmp) return;
            PktVcmpVeh v; memcpy(&v, data, sizeof(v));
            if(v.idx == s_VcCars.size()) { VcmpCar c; c.v = v; s_VcCars.push_back(c); break; }
            if(v.idx > s_VcCars.size()) return;
            VcmpCar& c = s_VcCars[v.idx];
            const bool back = c.v.state == VCMP_TAKEN && v.state == VCMP_PARKED;
            c.v = v; c.sentAt = 0; c.freeSent = false;
            if(back && c.handle >= 0)
            {   // respawn: the old copy goes, the streamer makes it again on its spawn (not if I sit in it: I take it again)
                void* mine = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
                if(!(mine && GetVehicleRef && GetVehicleRef(mine) == c.handle)) { Cmd(OP_DELETE_CAR, "i", c.handle); c.handle = -1; }
            }
            break;
        }
        case VCMP_PTEAM:
        {
            if(len < (int)sizeof(PktVcmpCmd)) return;
            PktVcmpCmd t; memcpy(&t, data, sizeof(t));
            s_PlayerTeam[t.idx] = t.team;
            if(t.idx == s_nMyId) { s_nMyTeam = t.team; break; }
            Remote& r = s_Players[t.idx];
            if(r.used && t.team < VCMP_MAX_TEAMS) { r.rgba = g_VcmpTeamColor[t.team]; r.color = RgbaToAbgr(r.rgba); ClearRemoteBlip(r); }
            break;
        }
        default: break;
        }
    }
    void OnSetColor(const PktSetColor& c) override
    {
        if(c.id == s_nMyId) { s_nMyColor = RgbaToAbgr(c.color); return; }
        Remote& r = s_Players[c.id];
        if(!r.used) return;
        r.color = RgbaToAbgr(c.color); r.rgba = c.color;
        ClearRemoteBlip(r);   // made again in the new colour
    }
    void OnPause(const PktPause& p) override { if(p.id != s_nMyId && s_Players[p.id].used) s_Players[p.id].paused = p.paused; }
    void OnWorld(const PktWorld& w) override
    {   // the server's clock + weather (1 game minute = 1 real second on every MP server)
        const int nowMin = w.hour * 60 + w.minute;
        if(s_nLastHour < 0 || abs(nowMin - s_nLastHour) > 3) { Cmd(OP_SET_TIME_OF_DAY, "ii", (int)w.hour, (int)w.minute); }
        s_nLastHour = nowMin;
        const int vw = MapWeather(w.weather);
        if(vw != s_nLastWeather) { Cmd(OP_FORCE_WEATHER_NOW, "i", vw); s_nLastWeather = vw; }
    }
    void OnStatus(const PktStatus& s) override
    {
        if(s.id == s_nMyId) return;
        Remote& r = s_Players[s.id];
        if(!r.used) return;
        char m[9]; memcpy(m, s.mission, 8); m[8] = 0;
        if((s.state & STATUS_MISSION) && !(r.status & STATUS_MISSION))
        {
            const char* t = m[0] ? VC_MissionTitle(m) : nullptr;
            Chat(0xFFFFC080, "%s started %s", r.name, t ? t : (m[0] ? m : "a mission"));
        }
        if((s.state & STATUS_CUTSCENE) && !(r.status & STATUS_CUTSCENE)) Chat(0xFFFFC080, "%s watches a cutscene", r.name);
        r.status = s.state; memcpy(r.mission, m, sizeof(r.mission));
    }
    // ---- 4.13.37: the rest of the SA syncs ----
    void OnShot(const PktShot& m) override
    {
        if(m.id == s_nMyId || !s_Players[m.id].used) return;
        const int n = m.count > MP_SHOT_MAX ? MP_SHOT_MAX : m.count;
        for(int i = 0; i < n; ++i) { ShotEntry e; memcpy(&e, &m.e[i], sizeof(e)); ReplayShot(s_Players[m.id], e); }
    }
    void OnVehState(const PktVehState& v) override
    {
        if(v.id == s_nMyId || !s_Players[v.id].used) return;
        Remote& r = s_Players[v.id];
        r.vsModel = v.model; r.vsCol[0] = v.col[0]; r.vsCol[1] = v.col[1]; r.vsHealth = v.health;
    }
    void OnExplosion(const PktExplosion& e) override
    {
        if(e.id == s_nMyId || e.expType > 11) return;
        float p[3]; memcpy(p, e.pos, 12);
        if(NearForeign(p)) return;   // the avatar's replayed rocket / grenade already blew up here
        if(MP_SafeZoneAt(p[0], p[1], p[2], MP_GAME_ID) >= 0) return;
        s_bApplyingNet = true;
        Cmd(OP_ADD_EXPLOSION, "fffi", p[0], p[1], p[2], (int)e.expType);
        s_bApplyingNet = false;
    }
    void OnFire(const PktFire& f) override
    {
        if(f.id == s_nMyId || s_Fires.size() >= 16) return;
        float p[3]; memcpy(p, f.pos, 12);
        if(MP_SafeZoneAt(p[0], p[1], p[2], MP_GAME_ID) >= 0) return;
        uint32_t h = 0;
        s_bApplyingNet = true;
        Cmd(OP_START_SCRIPT_FIRE, "fffv", p[0], p[1], p[2], &h);
        s_bApplyingNet = false;
        if(h) s_Fires.push_back({ (int)h, MP_NowMs() + 12000 });
    }
    void OnPickupAdd(const PktPickupAdd& a) override
    {
        for(auto& p : s_Pickups) if(p.uid == a.uid) return;
        if(!ValidVcWeapon(a.weapon) || s_Pickups.size() >= 64) return;
        const int model = WeaponModel(a.weapon);
        if(!LoadModel(model)) return;
        float p[3]; memcpy(p, a.pos, 12);
        uint32_t h = 0;
        Cmd(OP_CREATE_PICKUP_WITH_AMMO, "iiifffv", model, 3, (int)a.ammo, p[0], p[1], p[2], &h);
        if(h) s_Pickups.push_back({ a.uid, (int)h });
    }
    void OnPickupRemove(const PktPickupRemove& rm) override
    {
        for(size_t i = 0; i < s_Pickups.size(); ++i)
            if(s_Pickups[i].uid == rm.uid) { Cmd(OP_REMOVE_PICKUP, "i", s_Pickups[i].handle); s_Pickups.erase(s_Pickups.begin() + i); return; }
    }
    void OnPlayerInfo(const PktPlayerInfo& p) override
    {
        if(p.id == s_nMyId || !s_Players[p.id].used) return;
        s_Players[p.id].ping = p.ping; s_Players[p.id].score = p.score;
    }
    void OnJack(const PktJack& j) override
    {
        if(j.victim != s_nMyId) return;
        void* car = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
        if(!car || s_nMyChar < 0 || s_nSafeZone >= 0) return;
        float* q = MatPos(car); float* rt = MatRight(car);
        Cmd(OP_WARP_CHAR_FROM_CAR_TO_COORD, "ifff", s_nMyChar, q[0] - rt[0] * 2.2f, q[1] - rt[1] * 2.2f, q[2]);
        Chat(0xFF6060FF, "%s took your car", s_Players[j.from].used ? s_Players[j.from].name : "someone");
    }
    void OnTextDraw(const PktTextDraw& t) override
    {
        for(size_t i = 0; i < s_TextDraws.size(); ++i)
            if(s_TextDraws[i].tdId == t.tdId)
            {
                if(t.show) { memcpy(&s_TextDraws[i], &t, sizeof(t)); s_TextDraws[i].text[255] = 0; }
                else s_TextDraws.erase(s_TextDraws.begin() + i);
                return;
            }
        if(t.show && s_TextDraws.size() < 64) { PktTextDraw c; memcpy(&c, &t, sizeof(c)); c.text[255] = 0; s_TextDraws.push_back(c); }
    }
} s_Events;

// ---- my shots, projectiles, explosions, fires (hooks) -------------------------------------------------------------
static bool Online() { return s_Client.GetState() == NET_CONNECTED && s_nMyId >= 0; }
static void QueueShot(int kind, int weapon, const float* a, const float* b, float force)
{
    if(s_Shot.count >= MP_SHOT_MAX || !ValidVcWeapon(weapon)) return;
    ShotEntry e; e.kind = (uint8_t)kind; e.weapon = (uint8_t)weapon; memcpy(e.a, a, 12); memcpy(e.b, b, 12); e.force = force;
    memcpy(&s_Shot.e[s_Shot.count++], &e, sizeof(e));
    if(kind == 0) memcpy(s_LastAim, b, 12);
}
static void FlushShots()
{
    if(!s_Shot.count) return;
    s_Shot.type = PKT_SHOT; s_Shot.id = (uint8_t)s_nMyId;
    s_Client.Send(&s_Shot, MP_PKT_SHOT_HDR + s_Shot.count * (int)sizeof(ShotEntry));
    s_Shot.count = 0;
}
// the exact C++ types (CVector / CVector2D by value) so both ABIs pass them like the game does
DECL_HOOKv(VC_DoBulletImpact, void* self, void* shooter, void* victim, CVector* src, CVector* target, void* colpoint, CVector2D ahead)
{
    VC_DoBulletImpact(self, shooter, victim, src, target, colpoint, ahead);
    if(!Online() || !shooter || !src || !FindPlayerPed || shooter != FindPlayerPed()) return;
    const int weapon = self ? *(int*)self : 0;   // CWeapon::m_eWeaponType
    float a[3] = { src->x, src->y, src->z }, b[3] = { 0, 0, 0 };
    if(colpoint) memcpy(b, colpoint, 12);        // CColPoint::point (where it hit)
    if((!std::isfinite(b[0]) || (b[0] == 0 && b[1] == 0 && b[2] == 0)) && target) { b[0] = target->x; b[1] = target->y; b[2] = target->z; }
    if(!std::isfinite(b[0]) || (b[0] == 0 && b[1] == 0)) return;
    QueueShot(0, weapon, a, b, 0.f);
}
DECL_HOOK(bool, VC_AddProjectile, void* owner, int weapon, CVector pos, float force)
{
    if(!s_bApplyingNet && Online() && owner)
    {
        void* me = FindPlayerPed ? FindPlayerPed() : nullptr;
        void* mc = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
        if(owner == me || (mc && owner == mc))
        {
            const float* f = MatFwd(owner);
            float a[3] = { pos.x, pos.y, pos.z }, b[3] = { f[0], f[1], f[2] };
            QueueShot(owner == me ? 1 : 2, weapon, a, b, force);
            s_nLastProjectile = MP_NowMs();
        }
    }
    return VC_AddProjectile(owner, weapon, pos, force);
}
#ifdef MP_G3
DECL_HOOK(bool, VC_AddExplosion, void* ent, void* culprit, int type, const CVector& pos, uint32_t lifetime)   // 5.02.86: GTA III
  #define MP_EXP_ARGS ent, culprit, type, pos, lifetime
  #define MP_EXP_SYM "_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionTypeRK7CVectorj"
#else
DECL_HOOK(bool, VC_AddExplosion, void* ent, void* culprit, int type, const CVector& pos, uint32_t lifetime, uint8_t sound, float radius)
  #define MP_EXP_ARGS ent, culprit, type, pos, lifetime, sound, radius
  #define MP_EXP_SYM "_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionTypeRK7CVectorjhf"
#endif
{
    if(!s_bApplyingNet && Online() && culprit)
    {
        void* me = FindPlayerPed ? FindPlayerPed() : nullptr;
        void* mc = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
        float p[3] = { pos.x, pos.y, pos.z };
        if(culprit == me || (mc && culprit == mc))
        {
            const uint64_t now = MP_NowMs();
            if(type >= 0 && type <= 11 && now - s_nLastExpSent > 80)
            {
                PktExplosion e; e.type = PKT_EXPLOSION; e.id = (uint8_t)s_nMyId; e.expType = (uint8_t)type; memcpy(e.pos, p, 12);
                s_Client.Send(&e, sizeof(e)); s_nLastExpSent = now;
            }
        }
        else if(IsAvatar(culprit)) MarkForeign(p);
    }
    return VC_AddExplosion(MP_EXP_ARGS);
}
static void SendFire(const float* p, float size)
{
    const uint64_t now = MP_NowMs();
    if(now - s_nLastFireSent < 300) return;
    PktFire f; f.type = PKT_FIRE; f.id = (uint8_t)s_nMyId;
    const int sz = (int)(size + 0.5f); f.size = (uint8_t)(sz < 1 ? 1 : (sz > 4 ? 4 : sz));
    memcpy(f.pos, p, 12);
    s_Client.Send(&f, sizeof(f)); s_nLastFireSent = now;
}
DECL_HOOK(void*, VC_StartFirePos, void* self, CVector pos, float size, uint8_t propagation)
{
    void* ret = VC_StartFirePos(self, pos, size, propagation);
    if(!s_bApplyingNet && Online() && FindPlayerPed)
    {   // a fire on the ground: mine when it is near me and I hold the molotov / flamethrower or just threw something
        void* me = FindPlayerPed();
        float p[3] = { pos.x, pos.y, pos.z };
        if(me && Dist3(MatPos(me), p) < 25.f && (s_nMyWeapon == 15 || s_nMyWeapon == 31 || MP_NowMs() - s_nLastProjectile < 4000)) SendFire(p, size);
    }
    return ret;
}
DECL_HOOK(void*, VC_StartFireEnt, void* self, void* burning, void* culprit, float strength, uint8_t propagation)
{
    void* ret = VC_StartFireEnt(self, burning, culprit, strength, propagation);
    if(!s_bApplyingNet && Online() && burning && culprit && FindPlayerPed)
    {
        void* me = FindPlayerPed(); void* mc = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
        if((culprit == me || (mc && culprit == mc)) && !IsAvatar(burning)) SendFire(MatPos(burning), strength);
    }
    return ret;
}

// ---- shots of the other players (PKT_SHOT) ------------------------------------------------------------------------
static void ReplayShot(Remote& r, const ShotEntry& e)
{
    void* ped = RemotePed(r);
    if(!ped || !ValidVcWeapon(e.weapon)) return;
    CVector a = { e.a[0], e.a[1], e.a[2] }, b = { e.b[0], e.b[1], e.b[2] };
    if(!std::isfinite(a.x) || !std::isfinite(b.x) || fabsf(a.x) > 6000.f || fabsf(b.x) > 6000.f) return;
    const uint64_t now = MP_NowMs();
    if(e.kind == 0)
    {   // a bullet: the tracer from their gun to where it hit, a muzzle light, and they face that way
#ifdef MP_G3
        if(AddTrace) ((void (*)(CVector*, CVector*))AddTrace)(&a, &b);
#else
        if(AddTrace) AddTrace(&a, &b, e.weapon, ped);
#endif
        if(AddLight) { CVector d = { 0, 0, 0 }; AddLight(0, a, d, 3.0f, 1.0f, 0.8f, 0.4f, 0, false); }
        r.shotDir[0] = b.x - a.x; r.shotDir[1] = b.y - a.y; r.lastShot = now;
    }
    else if(VC_AddProjectile)
    {   // a thrown / fired projectile (grenade, molotov, rocket): made again by the avatar, never sent back
        void* owner = ped;
        if(e.kind == 2) { owner = RemoteCar(r); if(!owner) return; }
        else { r.shotDir[0] = b.x; r.shotDir[1] = b.y; r.lastShot = now; if(SetHeading) SetHeading(ped, atan2f(-b.x, b.y)); }
        s_bApplyingNet = true;
        VC_AddProjectile(owner, e.weapon, a, e.force);
        s_bApplyingNet = false;
    }
}

// ---- per frame: the other players ---------------------------------------------------------------------------------
static void SetupAvatar(Remote& r, int ref, int model)
{
    r.pedRef = ref; r.pedModel = model; r.appliedWeapon = -1; r.ducking = false; r.gotoMode = -1; r.deadApplied = false;
    // no proofs: the hits have to register (they go to the server, the avatar itself never loses health)
    Cmd(OP_SET_CHAR_HEALTH, "ii", ref, 1000);
    Cmd(OP_SET_CHAR_STAY_IN_SAME_PLACE, "ii", ref, 1);   // not pushed away / no fleeing when shot
    Cmd(OP_CLEAR_CHAR_THREAT_SEARCH, "i", ref);
    Cmd(OP_SET_CHAR_CANT_BE_DRAGGED_OUT, "ii", ref, 0);
    Cmd(OP_CLEAR_CHAR_LAST_DAMAGE_ENTITY, "i", ref);
}
static bool CheckAvatarHit(Remote& r, int id)
{   // shooter-authoritative damage like San Andreas: my hit on the avatar -> PKT_DAMAGE (the server checks + forwards)
    if(s_nMyChar < 0 || r.pedRef < 0) return false;
    if(!Cmd(OP_HAS_CHAR_BEEN_DAMAGED_BY_CHAR, "ii", r.pedRef, s_nMyChar)) return false;
    uint32_t hp = 1000; Cmd(OP_GET_CHAR_HEALTH, "iv", r.pedRef, &hp);
    const bool dead = Cmd(OP_IS_CHAR_DEAD, "i", r.pedRef);
    const float amount = dead ? 1000.f : (float)(1000 - (int)hp);
    Cmd(OP_CLEAR_CHAR_LAST_DAMAGE_ENTITY, "i", r.pedRef);
    if(amount > 0.5f && !IsBlastWeapon(s_nMyWeapon) && !r.paused && !(r.flags & SYNC_DEAD))
    {   // explosions / fire count on the victim's phone (its own copy of the explosion), never twice
        PktDamage d; d.type = PKT_DAMAGE; d.from = (uint8_t)s_nMyId; d.target = (uint8_t)id; d.weapon = (uint8_t)s_nMyWeapon;
        d.amount = amount > 200.f ? 200.f : amount;
        s_Client.Send(&d, sizeof(d));
    }
    return dead;
}
static void UpdateRemotes(uint64_t now, float dt)
{
    memset(s_AvPed, 0, sizeof(s_AvPed)); memset(s_AvCar, 0, sizeof(s_AvCar));
    if(!GetPed || !s_pCmd) return;
    void* me = FindPlayerPed ? FindPlayerPed() : nullptr;
    if(!me) return;
    const float* myPos = MatPos(me);
    const int myArea = pCurrArea ? *pCurrArea : 0;
    void* myCar = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
    const int myCarRef = (myCar && GetVehicleRef) ? GetVehicleRef(myCar) : -1;
    const float k = dt * 10.0f > 1.0f ? 1.0f : dt * 10.0f;
    for(int id = 0; id < 256; ++id)
    {
        Remote& r = s_Players[id];
        if(!r.used || !r.hasSync) continue;
        // where they are now: the last sync moved on by their velocity (max 0.5 s), smoothed
        float age = (float)(now - r.at) / 1000.f; if(age > 0.5f) age = 0.5f;
        float tgt[3]; for(int i = 0; i < 3; ++i) tgt[i] = r.target[i] + r.vel[i] * age;
        for(int i = 0; i < 3; ++i) r.cur[i] += (tgt[i] - r.cur[i]) * k;
        const bool hidden = (r.flags & (SYNC_MISSION | SYNC_CUTSCENE)) || (r.status & (STATUS_MISSION | STATUS_CUTSCENE));
        const bool want = !hidden && r.interior == myArea && Dist2D(myPos, tgt) < 300.f;
        if(!want) { DestroyCar(r); DestroyAvatar(r); continue; }
        void* ped = RemotePed(r);
        // dead: the avatar dies once, a new one comes when they are alive again
        if(r.flags & SYNC_DEAD)
        {
            if(ped && !r.deadApplied) { DestroyCar(r); ped = RemotePed(r); if(ped) Cmd(OP_SET_CHAR_HEALTH, "ii", r.pedRef, 0); r.deadApplied = true; }
            if(ped) s_AvPed[id] = ped;
            continue;
        }
        if(r.deadApplied) { DestroyAvatar(r); ped = nullptr; }
        const int model = SkinModel(r);
        // passenger in somebody's car (mine or another player's)
        int passCar = -1;
        if(r.inCar && r.hasVeh && r.vehOwner >= 0)
        {
            if(r.vehOwner == s_nMyId) passCar = myCarRef;
            else if(r.vehOwner < 256 && s_Players[r.vehOwner].used && RemoteCar(s_Players[r.vehOwner])) passCar = s_Players[r.vehOwner].carRef;
        }
        if(passCar >= 0)
        {
            if(r.carRef >= 0) DestroyCar(r);
            ped = RemotePed(r);
            if(!ped || r.passCar != passCar || r.pedModel != model)
            {
                DestroyAvatar(r);
                if(!LoadModel(model) || !LoadAnimBlock(VcSkinAnimBlock(model))) continue;   // 5.00.04: skater / beach anims
                int seat = -1;
                const int want0 = r.vehSeat >= 0 && r.vehSeat <= 2 ? r.vehSeat : 0;
                if(Cmd(OP_IS_CAR_PASSENGER_SEAT_FREE, "ii", passCar, want0)) seat = want0;
                for(int s = 0; s < 3 && seat < 0; ++s) if(Cmd(OP_IS_CAR_PASSENGER_SEAT_FREE, "ii", passCar, s)) seat = s;
                if(seat < 0) continue;
                uint32_t ref = 0;
                Cmd(OP_CREATE_CHAR_AS_PASSENGER, "iiiiv", passCar, PEDTYPE_CIVMALE, model, seat, &ref);
                if(!GetPed((int)ref)) continue;
                SetupAvatar(r, (int)ref, model); r.passCar = passCar;
                ped = RemotePed(r);
            }
            if(ped) { s_AvPed[id] = ped; Cmd(OP_SET_CHAR_HEALTH, "ii", r.pedRef, 1000); }
            continue;
        }
        if(r.passCar >= 0) { DestroyAvatar(r); ped = nullptr; }
        // the avatar: a script char in their skin
        if(ped && r.pedModel != model && !RemoteCar(r)) { DestroyAvatar(r); ped = nullptr; }
        if(!ped)
        {
            if(!LoadModel(model) || !LoadAnimBlock(VcSkinAnimBlock(model))) continue;   // 5.00.04: skater / beach anims
            uint32_t ref = 0;
            Cmd(OP_CREATE_CHAR, "iifffv", PEDTYPE_CIVMALE, model, tgt[0], tgt[1], tgt[2] - 1.0f, &ref);
            if(!GetPed((int)ref)) continue;
            DestroyCar(r);
            SetupAvatar(r, (int)ref, model);
            ped = RemotePed(r);
            if(!ped) continue;
        }
        s_AvPed[id] = ped;
        // my hits on them
        if(CheckAvatarHit(r, id) || Cmd(OP_IS_CHAR_DEAD, "i", r.pedRef)) { DestroyCar(r); DestroyAvatar(r); continue; }
        Cmd(OP_SET_CHAR_HEALTH, "ii", r.pedRef, 1000);
        // the weapon in their hands
        int w = ValidVcWeapon(r.weapon) ? r.weapon : 0;
        {   // 5.00.04: no weapon in the avatar's hands before its animations are in memory (M4 / Ruger crash)
            static uint64_t s_nAnimCheck[256]; static bool s_bAnimOk[256]; static int s_nAnimW[256];
            if(w && (w != s_nAnimW[id] || now >= s_nAnimCheck[id]))
            {   // new weapon: check now; not loaded yet: retry twice a second; loaded: re-check once a second
                s_nAnimW[id] = w;
                s_bAnimOk[id] = LoadAnimBlock(VcWeaponAnimBlock(w));
                s_nAnimCheck[id] = now + (s_bAnimOk[id] ? 1000 : 500);
            }
            if(w && !s_bAnimOk[id]) w = 0;
        }
        if(w != r.appliedWeapon)
        {
            if(w == 0 || LoadModel(WeaponModel(w)))
            {
                if(w) Cmd(OP_GIVE_WEAPON_TO_CHAR, "iii", r.pedRef, w, 9999);
                Cmd(OP_SET_CURRENT_CHAR_WEAPON, "ii", r.pedRef, w);
                r.appliedWeapon = w;
            }
            else r.appliedWeapon = w;   // no model for it: don't try every frame
        }
        const float rad = r.heading * 3.14159265f / 180.0f;
        // their car (driver): same model, their colours + health, unlocked (carjack), proof (only the server breaks it)
        void* car = RemoteCar(r);
        if(car && myCar == car)
        {   // I took it: tell them, the car is mine now
            uint32_t drv = 0; Cmd(OP_GET_DRIVER_OF_CAR, "iv", r.carRef, &drv);
            if((int)drv == s_nMyChar)
            {
                PktJack j; j.type = PKT_JACK; j.from = (uint8_t)s_nMyId; j.victim = (uint8_t)id; j.seat = 0;
                s_Client.Send(&j, sizeof(j));
                Cmd(OP_SET_CAR_PROOFS, "iiiiii", r.carRef, 0, 0, 0, 0, 0);
                r.carRef = -1; r.jackedUntil = now + 4000;
                continue;
            }
        }
        if(r.inCar && IsVcCarModel(r.carModel) && GetVehicle && now >= r.jackedUntil)
        {
            uint32_t cm = 0;
            if(car) Cmd(OP_GET_CAR_MODEL, "iv", r.carRef, &cm);
            if(car && ((int)cm != r.carModel || Cmd(OP_IS_CAR_DEAD, "i", r.carRef))) { DestroyCar(r); car = nullptr; }
            if(!RemotePed(r)) continue;
            if(!car && LoadModel(r.carModel))
            {
                uint32_t ref = 0;
                Cmd(OP_CREATE_CAR, "ifffv", r.carModel, r.cur[0], r.cur[1], r.cur[2] + 0.5f, &ref);
                car = GetVehicle((int)ref);
                if(car)
                {
                    r.carRef = (int)ref;
                    Cmd(OP_SET_CAR_PROOFS, "iiiiii", r.carRef, 1, 1, 1, 1, 1);
                    Cmd(OP_LOCK_CAR_DOORS, "ii", r.carRef, 1);
                    Cmd(OP_CAR_SET_IDLE, "i", r.carRef);
                    Cmd(OP_WARP_CHAR_INTO_CAR, "ii", r.pedRef, r.carRef);
                    r.vsAppliedCol[0] = r.vsAppliedCol[1] = -1;
                }
            }
            if(car)
            {
                s_AvCar[id] = car;
                if(r.hasRot)
                {   // the whole rotation (slopes, flips, bikes leaning): right = forward x up
                    float* f = MatFwd(car); float* u = MatUp(car); float* rt = MatRight(car);
                    memcpy(f, r.carFwd, 12); memcpy(u, r.carUp, 12);
                    rt[0] = f[1] * u[2] - f[2] * u[1]; rt[1] = f[2] * u[0] - f[0] * u[2]; rt[2] = f[0] * u[1] - f[1] * u[0];
                }
                else if(SetHeading) SetHeading(car, rad);
                CVector at = { r.cur[0], r.cur[1], r.cur[2] };
                if(s_nTeleportSlot >= 0) ((void(*)(void*, CVector))((*(void***)car)[s_nTeleportSlot]))(car, at);
                else { float* q = MatPos(car); q[0] = at.x; q[1] = at.y; q[2] = at.z; }
                // their colours + damage (PKT_VEH_STATE)
                if(r.vsModel == r.carModel && r.vsCol[0] >= 0 && (r.vsCol[0] != r.vsAppliedCol[0] || r.vsCol[1] != r.vsAppliedCol[1]))
                { Cmd(OP_CHANGE_CAR_COLOUR, "iii", r.carRef, r.vsCol[0], r.vsCol[1]); r.vsAppliedCol[0] = r.vsCol[0]; r.vsAppliedCol[1] = r.vsCol[1]; }
                if(r.vsHealth >= 0) Cmd(OP_SET_CAR_HEALTH, "ii", r.carRef, r.vsHealth < 300 ? 300 : (r.vsHealth > 1000 ? 1000 : r.vsHealth));
            }
            continue;
        }
        else if(car) { DestroyCar(r); ped = RemotePed(r); if(!ped) continue; }
        if(r.inCar) continue;   // jacked a moment ago: wait for their on-foot sync
        // crouch
        const bool duck = (r.flags & SYNC_DUCKING) != 0;
        if(duck != r.ducking) { Cmd(OP_SET_CHAR_CROUCH, "iii", r.pedRef, duck ? 1 : 0, duck ? 0x7FFFFFFF : 0); r.ducking = duck; }
        // 4.13.64: on foot like San Andreas MP (vc_puppet.h): the avatar is a puppet of the player's sync, not a street
        // ped walking to a point by itself. Gait from their speed, a goal 4 m ahead, catch-up gait, smooth correction,
        // stand still when the sync is late, face the aim while shooting, snap only when 4 m off.
        if(now >= r.nextCalm)
        {   // no own reactions (fleeing, fighting back, looking for threats) - like SA's empty decision maker
            Cmd(OP_CLEAR_CHAR_THREAT_SEARCH, "i", r.pedRef);
            Cmd(OP_SET_CHAR_STAY_IN_SAME_PLACE, "ii", r.pedRef, 1);
            r.nextCalm = now + 2000;
        }
        VcPuppet::In pin; memset(&pin, 0, sizeof(pin));
        const float* pp = MatPos(ped);
        memcpy(pin.cur, pp, 12); memcpy(pin.tgt, tgt, 12); memcpy(pin.vel, r.vel, 12);
        pin.heading = r.heading;
        { const float* fw = MatFwd(ped); float h = atan2f(-fw[0], fw[1]) * 57.2957795f; pin.pedHeading = h < 0 ? h + 360.0f : h; }
        pin.staleMs = (float)(now - r.at); pin.intervalMs = r.interval;
        pin.shooting = (r.flags & SYNC_SHOOTING) || now - r.lastShot < 600 || (r.aiming && r.weapon > 0);   // 5.02.96: + gun up
        pin.stick = r.stick;
        if(now - r.lastShot < 600) { pin.aimDir[0] = r.shotDir[0]; pin.aimDir[1] = r.shotDir[1]; }
        else if(r.aim[0] != 0 || r.aim[1] != 0) { pin.aimDir[0] = r.aim[0] - tgt[0]; pin.aimDir[1] = r.aim[1] - tgt[1]; }
        pin.dt = dt; pin.lastGait = r.gotoMode; memcpy(pin.lastGoal, r.lastGoto, 8);
        pin.msSinceGoal = (float)(now - r.gotoAt);
        const VcPuppet::Out po = VcPuppet::Step(pin);
        if(po.snap)
        {
            CVector at = { tgt[0], tgt[1], tgt[2] };
            if(PedTeleport) PedTeleport(ped, at); else { float* p = MatPos(ped); p[0] = at.x; p[1] = at.y; p[2] = at.z; }
            Cmd(OP_SET_CHAR_OBJ_NO_OBJ, "i", r.pedRef); r.gotoMode = 0;
            if(SetHeading) SetHeading(ped, rad);
            continue;
        }
        if(po.stop) { Cmd(OP_SET_CHAR_OBJ_NO_OBJ, "i", r.pedRef); r.gotoMode = 0; }
        if(po.issue)
        {
#ifdef MP_G3
            const uint16_t op = po.gait != VcPuppet::GAIT_WALK ? OP_SET_CHAR_OBJ_RUN_TO_COORD : OP_SET_CHAR_OBJ_GOTO_COORD_ON_FOOT;   // no 0502 in GTA III
#else
            const uint16_t op = po.gait == VcPuppet::GAIT_SPRINT ? OP_SET_CHAR_OBJ_SPRINT_TO_COORD
                              : po.gait == VcPuppet::GAIT_RUN ? OP_SET_CHAR_OBJ_RUN_TO_COORD : OP_SET_CHAR_OBJ_GOTO_COORD_ON_FOOT;
#endif
            Cmd(op, "iff", r.pedRef, po.goal[0], po.goal[1]);
            r.gotoMode = po.gait; r.lastGoto[0] = po.goal[0]; r.lastGoto[1] = po.goal[1]; r.gotoAt = now;
        }
        if(po.step[0] != 0 || po.step[1] != 0 || po.step[2] != 0)
        {   // nudge, keep the physics (SA NudgeEntity)
            float* q = MatPos(ped); q[0] += po.step[0]; q[1] += po.step[1]; q[2] += po.step[2];
        }
        if(po.turn && SetHeading) SetHeading(ped, po.newHeading * 3.14159265f / 180.0f);
    }
}

static void UpdateBlips()
{   // the radar blip sits on the avatar (moves with it, in the player's colour); a coordinate blip when there is no avatar
    for(int id = 0; id < 256; ++id)
    {
        Remote& r = s_Players[id];
        if(!r.used || !r.hasSync) continue;
        if(!cfg.blips) { ClearRemoteBlip(r); continue; }
        void* ped = RemotePed(r);
        const unsigned col = r.rgba ? r.rgba : 0xFFFFFFFF;
        if(ped && SetEntityBlip)
        {
            if(r.blip >= 0 && r.blipRef == r.pedRef) continue;
            ClearRemoteBlip(r);
            // 5.00.04: VC eBlipType is NONE 0, CAR 1, CHAR 2, OBJECT 3, COORD 4. It was 3 (OBJECT): the radar looked the
            // ped handle up in the object pool, so no player was ever on the radar / map (and a stale object could be read)
            r.blip = SetEntityBlip(2 /*BLIP_CHAR*/, r.pedRef, col, 3 /*BLIP_DISPLAY_BOTH*/);
            r.blipRef = r.pedRef;
        }
        else if(SetCoordBlip)
        {
            ClearRemoteBlip(r);
            if((r.flags & (SYNC_MISSION | SYNC_CUTSCENE)) || (r.status & STATUS_MISSION)) continue;
            CVector at = { r.cur[0], r.cur[1], r.cur[2] };
            r.blip = SetCoordBlip(4 /*BLIP_COORD*/, at, col, 3 /*BLIP_DISPLAY_BOTH*/);
        }
        if(r.blip >= 0 && ChangeBlipScale) ChangeBlipScale(r.blip, 2);
        // 5.00.04: VC's SetEntityBlip / SetCoordBlip set yellow / magenta and dim whatever colour is passed;
        // CRadar::GetRadarTraceColour takes any value > 6 as 0xRRGGBBAA, so give the player's colour after making it
        if(r.blip >= 0 && ChangeBlipColour) { unsigned c = col | 0xFF; if(c <= 6) c = 0xFFFFFFFF; ChangeBlipColour(r.blip, c); }
        if(r.blip >= 0 && ChangeBlipBrightness) ChangeBlipBrightness(r.blip, 1);
    }
}

// ---- my state -> the server ---------------------------------------------------------------------------------------
static void SendVehState(uint64_t now, void* car, int carRef, int model)
{
    PktVehState v; memset(&v, 0, sizeof(v));
    v.type = PKT_VEH_STATE; v.id = (uint8_t)s_nMyId; v.model = (uint16_t)model; v.paintjob = -1; v.isAuto = 1;
    uint32_t c1 = 0, c2 = 0, h = 1000;
    Cmd(OP_GET_CAR_COLOURS, "ivv", carRef, &c1, &c2);
    Cmd(OP_GET_CAR_HEALTH, "iv", carRef, &h);
    v.col[0] = (uint8_t)c1; v.col[1] = (uint8_t)c2; v.health = (uint16_t)(h > 1000 ? 1000 : h);
    memcpy(v.pos, MatPos(car), 12);
    const bool changed = !s_bHaveVs || s_LastVs.model != v.model || s_LastVs.col[0] != v.col[0] || s_LastVs.col[1] != v.col[1]
                         || abs((int)s_LastVs.health - (int)v.health) > 25;
    if(!changed && now < s_nNextVehState) return;
    s_Client.Send(&v, sizeof(v));
    memcpy(&s_LastVs, &v, sizeof(v)); s_bHaveVs = true; s_nNextVehState = now + 2000;
}
static void SendMySync(uint64_t now)
{
    void* ped = FindPlayerPed ? FindPlayerPed() : nullptr;
    if(!ped) return;
    PktSync p; memset(&p, 0, sizeof(p));
    SyncExt e; memset(&e, 0, sizeof(e));
    p.type = PKT_SYNC; p.id = (uint8_t)(s_nMyId < 0 ? 0 : s_nMyId); p.seq = ++s_nSeq;
    const float* pos = MatPos(ped); const float* fw = MatFwd(ped);
    memcpy(p.d.pos, pos, sizeof(p.d.pos));
    p.d.heading = atan2f(-fw[0], fw[1]) * 180.0f / 3.14159265f;
    if(p.d.heading < 0) p.d.heading += 360.0f;
    uint32_t hp = 100, wp = 0, ar = 0;
    Cmd(OP_GET_PLAYER_HEALTH, "iv", 0, &hp); Cmd(OP_GET_CURRENT_PLAYER_WEAPON, "iv", 0, &wp);
    if(s_nMyChar >= 0) Cmd(OP_GET_CHAR_ARMOUR, "iv", s_nMyChar, &ar);
    s_nMyWeapon = ValidVcWeapon((int)wp) ? (int)wp : 0;
    p.d.health = (uint8_t)(hp > 255 ? 255 : hp); p.d.armour = (uint8_t)(ar > 255 ? 255 : ar); p.d.weapon = (uint8_t)s_nMyWeapon;
    s_nMyHp = p.d.health; s_nMyArmour = p.d.armour;
    const int skin = *(int16_t*)((uint8_t*)ped + ENT_MODEL);   // CEntity::m_modelIndex
    p.d.skin = (uint16_t)(skin >= 0 && skin < 200 ? skin : 0);
    memcpy(p.d.aim, s_LastAim, 12);
    // death -> PKT_DEATH once (with the last player who hurt me), my weapon drops for everybody
    if(hp == 0 && !s_bDead)
    {
        s_bDead = true;
        PktDeath d; d.type = PKT_DEATH; d.victim = (uint8_t)s_nMyId; d.killer = MP_INVALID_ID; d.weapon = 255;
        if(s_nLastHitBy >= 0 && now - s_nLastHitAt < 10000) { d.killer = (uint8_t)s_nLastHitBy; d.weapon = (uint8_t)s_nLastHitWeapon; }
        s_Client.Send(&d, sizeof(d));
        if(s_nMyWeapon > 0 && s_nSafeZone < 0)
        {
            uint32_t ammo = 0; Cmd(OP_GET_AMMO_IN_PLAYER_WEAPON, "iiv", 0, s_nMyWeapon, &ammo);
            if(ammo > 0 && ammo < 100000)
            {
                PktPickupDrop pd; pd.type = PKT_PICKUP_DROP; pd.weapon = (uint8_t)s_nMyWeapon; pd.ammo = (uint16_t)(ammo > 9999 ? 9999 : ammo);
                memcpy(pd.pos, pos, 12);
                s_Client.Send(&pd, sizeof(pd));
            }
        }
        s_nLastHitBy = -1;
    }
    else if(hp > 0) { if(s_bDead && s_nMyClass >= 0) s_nRespawnAt = now + 1500; s_bDead = false; }   // 4.13.40: back at the class spawn
    if(s_bDead) p.d.flags |= SYNC_DEAD;
    {   // 5.02.95: missions, cutscenes and scripted scenes go IN the sync itself. Before, only PKT_STATUS said so (a
        // separate packet, sent after the sync): the cutscene's jump of the player reached the server first and the
        // anti-cheat read it as a teleport -> kicked (3 kicks = banned -> "Join refused"). The jump back at the end
        // of a cutscene / mission and the script moves of semi cutscenes get 6 s of SYNC_SCENE too.
        static float s_lastPos[3] = {0, 0, 0}; static bool s_hasLast = false;
        static uint64_t s_sceneUntil = 0, s_lastFreeJump = 0; static uint8_t s_lastSt = 0;
        uint8_t st = 0;
        if(pOnMissionFlag && pScriptSpace && *pOnMissionFlag > 0 && *pOnMissionFlag < 0x100000 && *(int*)(pScriptSpace + *pOnMissionFlag)) st |= STATUS_MISSION;
        if(pCutsceneRunning && *pCutsceneRunning) st |= STATUS_CUTSCENE;
        if(st != s_lastSt) { s_sceneUntil = now + 6000; s_lastSt = st; }
        const float dx = pos[0] - s_lastPos[0], dy = pos[1] - s_lastPos[1];
        if(s_hasLast && dx * dx + dy * dy > 40.f * 40.f)
        {   // the game moved us far in one step: on a mission / cutscene always a scene; outside one only now and
            // then (busted, a script warp) so it is no free teleport
            if(st || now < s_sceneUntil || now - s_lastFreeJump > 45000) { if(!st) s_lastFreeJump = now; s_sceneUntil = now + 6000; }
        }
        memcpy(s_lastPos, pos, sizeof(s_lastPos)); s_hasLast = true;
        if(st & STATUS_MISSION) p.d.flags |= SYNC_MISSION;
        if(st & STATUS_CUTSCENE) p.d.flags |= SYNC_CUTSCENE;
        if(!st && now < s_sceneUntil) p.d.flags |= SYNC_SCENE;
    }
    if(s_nMyChar >= 0 && Cmd(OP_IS_CHAR_DUCKING, "i", s_nMyChar)) p.d.flags |= SYNC_DUCKING;
    if(s_nMyChar >= 0 && Cmd(OP_IS_CHAR_SHOOTING, "i", s_nMyChar)) p.d.flags |= SYNC_SHOOTING;
    void* car = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
    const float* at = car ? MatPos(car) : pos;
    // velocity from the position change (m/s)
    if(s_nLastPosAt && now > s_nLastPosAt && now - s_nLastPosAt < 1000)
    {
        const float s = 1000.f / (float)(now - s_nLastPosAt);
        for(int i = 0; i < 3; ++i) e.vel[i] = (at[i] - s_LastPos[i]) * s;
        if(sqrtf(e.vel[0] * e.vel[0] + e.vel[1] * e.vel[1]) > 120.f) memset(e.vel, 0, sizeof(e.vel));   // a teleport, not speed
    }
    memcpy(s_LastPos, at, 12); s_nLastPosAt = now;
    p.d.speed = sqrtf(e.vel[0] * e.vel[0] + e.vel[1] * e.vel[1] + e.vel[2] * e.vel[2]);
    // 5.01.03 moonwalk fix: on foot and not shooting, the heading of the way the body goes (running back to the camera)
    if(!car) p.d.heading = MP_SendHeading(p.d.heading, e.vel[0], e.vel[1], -1.0f, (p.d.flags & SYNC_SHOOTING) != 0);
    if(car)
    {
        const float* cf = MatFwd(car);
        memcpy(p.d.carPos, at, sizeof(p.d.carPos));
        p.d.carHeading = atan2f(-cf[0], cf[1]) * 180.0f / 3.14159265f;
        if(p.d.carHeading < 0) p.d.carHeading += 360.0f;
        const int carRef = GetVehicleRef ? GetVehicleRef(car) : -1;
        uint32_t cm = 0, drv = 0;
        if(carRef >= 0) { Cmd(OP_GET_CAR_MODEL, "iv", carRef, &cm); Cmd(OP_GET_DRIVER_OF_CAR, "iv", carRef, &drv); }
        p.d.carModel = (uint16_t)(IsVcCarModel((int)cm) ? cm : 0);
        p.d.flags |= SYNC_IN_CAR;
        memcpy(e.carFwd, cf, 12); memcpy(e.carUp, MatUp(car), 12);
        if((int)drv == s_nMyChar || carRef < 0)
        {
            p.d.flags |= SYNC_DRIVER;
            if(carRef >= 0 && p.d.carModel) SendVehState(now, car, carRef, p.d.carModel);
        }
        else
        {   // passenger: in another player's car?
            for(int i = 0; i < 256; ++i)
                if(s_Players[i].used && s_Players[i].carRef == carRef) { e.hasVeh = 1; e.vehOwner = (uint8_t)i; e.vehSeat = 0; break; }
        }
    }
    e.ver = MP_SYNC_EXT_VER; e.time = (uint32_t)now;
    e.hasX2 = 1; e.x2flags = X2_SHOTSYNC; e.interior = (uint8_t)(pCurrArea ? *pCurrArea : 0);
    if(!car && PadGetPad)
    {   // 5.02.96: the joystick (the others walk / run like you push it) and the aim button (gun up, facing the aim)
        void* pad = PadGetPad(0);
        if(pad && PadWalkLR && PadWalkUD)
        {
            int sx = PadWalkLR(pad), sy = PadWalkUD(pad);
            if(sx < -127) sx = -127; if(sx > 127) sx = 127; if(sy < -127) sy = -127; if(sy > 127) sy = 127;
            if(sx > 6 || sx < -6 || sy > 6 || sy < -6) { e.x2flags |= X2_STICK; e.stickX = (int8_t)sx; e.stickY = (int8_t)sy; }
        }
        if(pad && PadTarget && s_nMyWeapon > 0 && PadTarget(pad))
        {
            e.x2flags |= X2_AIMING;
            if(!(p.d.flags & SYNC_SHOOTING)) { p.d.aim[0] = pos[0] + fw[0] * 25.f; p.d.aim[1] = pos[1] + fw[1] * 25.f; p.d.aim[2] = pos[2] + 0.5f; }
        }
    }
    uint8_t buf[MP_SYNC_MAX_LEN];
    memcpy(buf, &p, sizeof(p));
    const int n = MP_EncodeSyncExt(e, buf + sizeof(PktSync));
    s_Client.SendSync(buf, (int)sizeof(PktSync) + n);

    // safe zones (the server drops every hit in or into them)
    int z = MP_SafeZoneAt(at[0], at[1], at[2], MP_GAME_ID);
    if(z != s_nSafeZone)
    {
        if(z >= 0) { char t[128]; snprintf(t, sizeof(t), "Safe zone: %s - nobody can hurt you here", g_MPSafeZonesVC[z].name); Help(t); }
        else if(s_nSafeZone >= 0) Help("You left the safe zone");
        s_nSafeZone = z;
    }

    // mission / cutscene status (main.scm OnAMissionFlag, CCutsceneMgr::ms_running)
    uint8_t st = 0;
    if(pOnMissionFlag && pScriptSpace && *pOnMissionFlag > 0 && *pOnMissionFlag < 0x100000 && *(int*)(pScriptSpace + *pOnMissionFlag)) st |= STATUS_MISSION;
    if(pCutsceneRunning && *pCutsceneRunning) st |= STATUS_CUTSCENE;
    if(st != s_nMyStatus || now >= s_nNextStatus)
    {
        PktStatus ps; memset(&ps, 0, sizeof(ps)); ps.type = PKT_STATUS; ps.id = p.id; ps.state = st;
        s_Client.Send(&ps, sizeof(ps));
        s_nMyStatus = st; s_nNextStatus = now + 5000;
    }
    // scoreboard: my ping + kills
    if(now >= s_nNextInfo)
    {
        PktPlayerInfo pi; pi.type = PKT_PLAYER_INFO; pi.id = p.id; pi.ping = (uint16_t)s_Client.GetPing(); pi.score = (int16_t)s_nKills;
        s_Client.Send(&pi, sizeof(pi));
        s_nNextInfo = now + 3000;
    }
}
static void UpdatePickupsAndFires(uint64_t now)
{
    for(size_t i = 0; i < s_Pickups.size();)
    {
        if(Cmd(OP_HAS_PICKUP_BEEN_COLLECTED, "i", s_Pickups[i].handle))
        {
            PktPickupTake t; t.type = PKT_PICKUP_TAKE; t.uid = s_Pickups[i].uid;
            s_Client.Send(&t, sizeof(t));
            Cmd(OP_REMOVE_PICKUP, "i", s_Pickups[i].handle);
            s_Pickups.erase(s_Pickups.begin() + i);
        }
        else ++i;
    }
    for(size_t i = 0; i < s_Fires.size();)
    {
        if(now >= s_Fires[i].until) { Cmd(OP_REMOVE_SCRIPT_FIRE, "i", s_Fires[i].handle); s_Fires.erase(s_Fires.begin() + i); }
        else ++i;
    }
}

#include "vc_overlay.inc"   // 4.13.63: VICE Loader overlay bridge + VICE City LAN server

// ---- chat typing, dialog answers, the MP menu (phone keyboard) ----------------------------------------------------
static void SendChatText(const char* text)
{
    if(!text[0]) return;
    PktChat c; memset(&c, 0, sizeof(c));
    c.type = PKT_CHAT; c.id = (uint8_t)s_nMyId;
    MP_CopyStr(c.text, text, MP_CHAT_LEN);
    s_Client.Send(&c, sizeof(c));
    // 5.02.94: no local copy any more - the server sends every chat line to everybody, the sender too (OnChat),
    // so "hi" showed twice ("hi" + "hi")
}
static void Ask(int what, const char* title, const char* init, int maxLen, bool numeric)
{
    if(s_bTyping) return;
    if(FilePick::AskText(title, init, maxLen, numeric)) { s_bTyping = true; s_nAsk = what; }
}
static void Reconnect()
{
    if(s_Client.GetState() != NET_DISCONNECTED) s_Client.Disconnect(true);
    DropAll();
    s_bManualOff = false; s_bJoinTried = false; s_nNextJoin = 0;
}
static void ShowMenu()
{
    if(s_bGuiOk) { s_bGuiMenu = !s_bGuiMenu; return; }   // 4.13.54: the ImGui MP window
    Chat(0xFFFFE080, "[MP " MP_GNAME "] %s:%d %s", cfg.host[0] ? cfg.host : "(no server)", cfg.port, Online() ? "online" : "offline");
    Chat(0xFFFFFFFF, "1. Players   2. Server   3. Name (%s)   4. Reconnect", cfg.name);
    Chat(0xFFFFFFFF, "5. Map markers %s   6. Name tags %s   7. Disconnect%s", cfg.blips ? "on" : "off", cfg.nameTags ? "on" : "off", s_VcClasses.empty() ? "" : "   8. Class");
    Chat(0xFFFFFFFF, "9. " VC_LAN_DEFAULT_NAME " %s", s_VcLan.IsRunning() ? "(stop)" : "(host on this phone)");   // 4.13.63
    Ask(ASK_MENU, "MP menu - type the number", "", 2, true);
}
static void MenuPick(int n)
{
    switch(n)
    {
    case 1: s_bScoreboard = !s_bScoreboard; break;
    case 2: { char init[160]; snprintf(init, sizeof(init), "%s:%d", cfg.host, cfg.port); Ask(ASK_HOST, "Server - host:port", init, 120, false); break; }
    case 3: Ask(ASK_NAME, "Your name", cfg.name, MP_NAME_LEN - 1, false); break;
    case 4: Chat(0xFF80FF80, "Joining %s:%d again", cfg.host, cfg.port); Reconnect(); break;
    case 5: cfg.blips = !cfg.blips; SaveSettings(); Chat(0xFF80FF80, "Map markers %s", cfg.blips ? "on" : "off"); break;
    case 6: cfg.nameTags = !cfg.nameTags; SaveSettings(); Chat(0xFF80FF80, "Name tags %s", cfg.nameTags ? "on" : "off"); break;
    case 8: ShowClasses(); break;   // 4.13.40
    case 9: if(s_VcLan.IsRunning()) StopVcLan(); else StartVcLan(VC_LAN_DEFAULT_NAME, VC_LAN_DEFAULT_PORT, 100); break;   // 4.13.63
    case 7: if(s_Client.GetState() != NET_DISCONNECTED) s_Client.Disconnect(true); DropAll(); s_bManualOff = true; Chat(0xFFC0C0C0, "Disconnected (MP menu, 4 joins again)"); break;
    default: break;
    }
}
static void PollTyping()
{
    if(!s_bTyping) return;
    const int st = FilePick::TextState();
    if(st == 1 || st == 0) return;
    std::string t = st == 3 ? FilePick::Text() : std::string();
    FilePick::TextReset();
    s_bTyping = false;
    const int what = s_nAsk; s_nAsk = ASK_CHAT;
    if(s_Dialog.open && !s_Dialog.gui)
    {
        PktDialogResp r; memset(&r, 0, sizeof(r));
        r.type = PKT_DIALOG_RESPONSE; r.dialogId = s_Dialog.id; r.listItem = -1;
        if(st == 3)
        {
            r.response = 1;
            if(s_Dialog.items > 0) { int n = atoi(t.c_str()); if(n < 1 || n > s_Dialog.items) r.response = 0; else r.listItem = (int16_t)(n - 1); }
            else MP_CopyStr(r.input, t.c_str(), sizeof(r.input));
        }
        s_Client.Send(&r, sizeof(r));
        s_Dialog = PendingDialog();
        return;
    }
    if(st != 3) return;
    switch(what)
    {
    case ASK_MENU: MenuPick(atoi(t.c_str())); break;
    case ASK_CLASS: { const int n = atoi(t.c_str()); if(n >= 1 && n <= (int)s_VcClasses.size()) SpawnClass(n - 1); break; }   // 4.13.40
    case ASK_HOST:
    {
        std::string h = t; int port = cfg.port;
        size_t c = h.rfind(':');
        if(c != std::string::npos) { port = atoi(h.c_str() + c + 1); h = h.substr(0, c); }
        char hb[128]; MP_CopyStr(hb, h.c_str(), sizeof(hb)); Trim(hb);
        if(hb[0]) { MP_CopyStr(cfg.host, hb, sizeof(cfg.host)); cfg.port = port > 0 && port < 65536 ? port : 7777; SaveSettings(); Reconnect(); }
        break;
    }
    case ASK_LHOST: case ASK_LPORT: case ASK_LNAME: case ASK_LPASS: VcLauncherText(what, t); break;   // 4.13.54
    case ASK_NAME:
    {
        char nb[MP_NAME_LEN]; MP_CopyStr(nb, t.c_str(), sizeof(nb)); Trim(nb);
        if(nb[0]) { MP_CopyStr(cfg.name, nb, sizeof(cfg.name)); SaveSettings(); if(Online()) Reconnect(); }
        break;
    }
    default: if(Online()) SendChatText(t.c_str()); break;
    }
}
static bool s_bWasDown = false;
static void PollButtons()
{
    if(!PointerGetButton || !PointerGetCoords) return;
    int st = PointerGetButton(0, 0);
    bool down = st == 2 || st == 3;
    if(down && !s_bWasDown && !s_bTyping)
    {
        int x = 0, y = 0; float pr = 0; PointerGetCoords(0, &x, &y, &pr);
        for(int i = 0; i < BTN_COUNT; ++i)
        {
            const int* b = s_Btn[i];
            if(b[2] <= 0 || x < b[0] || x > b[0] + b[2] || y < b[1] || y > b[1] + b[3]) continue;
            if(i == BTN_CHAT) Ask(ASK_CHAT, "Chat - or a /command", "", MP_CHAT_LEN - 1, false);
            else if(i == BTN_PLAYERS) s_bScoreboard = !s_bScoreboard;
            else if(i == BTN_CLASS) ShowClasses();   // 4.13.40
            else ShowMenu();
            break;
        }
    }
    s_bWasDown = down;
}

// ---- 4.13.40: VC:MP-style gamemode -----------------------------------------------------------------------------
// Ported from VC:MP 0.1c (https://github.com/JebetrexxMC/vc-mp, GPL v2, kyeman / SA:MP team): class selection
// (vcmp/game: spawn at the class point in its skin with its 3 weapons), teams + team colours, server cars that the
// first driver takes and the server respawns (server/vehiclepool.cpp), the kill feed (vcmp/deathwindow.cpp).
static void VcmpDrop()
{
    void* mine = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
    const int mineRef = (mine && GetVehicleRef) ? GetVehicleRef(mine) : -1;
    for(auto& c : s_VcCars) if(c.handle >= 0 && c.handle != mineRef && GetVehicle && GetVehicle(c.handle)) Cmd(OP_DELETE_CAR, "i", c.handle);
    s_VcCars.clear(); s_VcClasses.clear(); s_bVcmp = false; memset(&s_VcInfo, 0, sizeof(s_VcInfo));
    s_nMyClass = -1; s_nMyTeam = VCMP_TEAM_NONE; s_bClassAsked = false; s_nRespawnAt = 0; s_Spawn = SpawnJob();
    memset(s_PlayerTeam, VCMP_TEAM_NONE, sizeof(s_PlayerTeam)); s_KillFeed.clear();
}
static const char* VcTeamName(int t)
{
    static char buf[24];
    if(t >= VCMP_MAX_TEAMS) return "no team";
    if(s_VcInfo.teamName[t][0]) return s_VcInfo.teamName[t];
    snprintf(buf, sizeof(buf), "Team %d", t + 1); return buf;
}
static void ShowClasses()
{
    if(s_VcClasses.empty()) { Chat(0xFFC0C0C0, "This server has no classes (free roam)"); return; }
    if(s_bGuiOk) { s_bGuiClass = true; return; }   // 4.13.54: the ImGui class window
    Chat(0xFFFFE080, "[%s] pick a class:", s_VcInfo.gameName);
    for(auto& k : s_VcClasses)
    {
        char w[96] = ""; int n = 0;
        for(int i = 0; i < 3; ++i) if(k.weapon[i] && k.weapon[i] < 34) n += snprintf(w + n, sizeof(w) - n, "%s%s", n ? ", " : "", g_VcWeaponName[k.weapon[i]]);
        Chat(k.team < VCMP_MAX_TEAMS ? RgbaToAbgr(g_VcmpTeamColor[k.team]) : 0xFFFFFFFF, "%d. %s - skin %d - %s", k.idx + 1, VcTeamName(k.team), k.skin, n ? w : "no weapons");
    }
    char init[8]; snprintf(init, sizeof(init), "%d", s_nMyClass >= 0 ? s_nMyClass + 1 : 1);
    Ask(ASK_CLASS, "Class - type the number", init, 3, true);
}
// 5.01.07: the class spawn runs in steps on the game thread (VcmpProcess, after CGame::Process) instead of all at once.
// The old one swapped the player's skin (CPed::SetModelIndex = a new clump) while the weapon model was still attached
// to the old clump's hand, then removed the weapons (RemoveWeaponModel on a freed frame), and could do it while still in
// a car: picking any class / team crashed. Now: 1) out of the car + every weapon off, 2) skin model + its anims loaded,
// then the skin is changed with nothing attached, 3) the class weapons (only the ones whose model + anims loaded).
static void SpawnClass(int idx)
{
    if(idx < 0 || idx >= (int)s_VcClasses.size()) return;
    s_Spawn = SpawnJob(); s_Spawn.idx = idx; s_Spawn.stage = 1;
}
static bool SkinUsable(int skin)
{
    if(!PedSetModelIndex || skin < 1 || skin > MP_LAST_SKIN || skin == 8) return false;
    if(s_pModelInfoPtrs && !s_pModelInfoPtrs[skin]) return false;   // 5.02.83: an id this game's peds.ide doesn't have
    return true;
}
// 5.02.83: the faction / class pick still crashed: CPed::SetModelIndex alone gives the player a new body with no
// animation on it at all (no idle), and the next CPlayerPed::ProcessControl reads the missing association. The game's
// own skin change (CPed::Undress + CPed::Dress, the UNDRESS_CHAR / DRESS_CHAR path) deletes the old body with the old
// model's refs, sets the index, makes the new body, adds the idle anim and resets the ped state. Do the same here.
static void ChangePlayerSkin(void* ped, int skin)
{
    int16_t* mi = (int16_t*)((uint8_t*)ped + ENT_MODEL);
    if(PedDress && PedDeleteRwObject)
    {
        PedDeleteRwObject(ped);    // old body + old model ref
        *mi = (int16_t)skin;
        PedDress(ped);             // SetModelIndex(skin) + idle anim + PED_IDLE
        logger->Info(MP_LN ": class skin %d set (Dress)", skin);
        return;
    }
#ifdef MP_G3
    if(PedDeleteRwObject) PedDeleteRwObject(ped);   // 5.02.86: GTA III CPed::SetModelIndex builds the body + idle anim itself
#endif
    PedSetModelIndex(ped, (unsigned)skin);
    logger->Info(MP_LN ": class skin %d set (SetModelIndex only - CPed::Dress not found)", skin);
}
static void SpawnStep(uint64_t now)
{
    if(!s_Spawn.stage || now < s_Spawn.at) return;
    if(s_Spawn.idx < 0 || s_Spawn.idx >= (int)s_VcClasses.size()) { s_Spawn = SpawnJob(); return; }
    void* ped = FindPlayerPed ? FindPlayerPed() : nullptr;
    if(!ped || s_nMyChar < 0 || s_bDead) { s_Spawn.at = now + 250; return; }   // wait until the player is there
    const PktVcmpClass k = s_VcClasses[s_Spawn.idx];
    void* car = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
    if(s_Spawn.stage == 1)
    {
        if(car) Cmd(OP_WARP_CHAR_FROM_CAR_TO_COORD, "ifff", s_nMyChar, k.pos[0], k.pos[1], k.pos[2]);
        else Cmd(OP_SET_PLAYER_COORDINATES, "ifff", 0, k.pos[0], k.pos[1], k.pos[2]);
        Cmd(OP_SET_PLAYER_HEADING, "if", 0, k.angle);
        if(OP_REMOVE_ALL_CHAR_WEAPONS) Cmd(OP_REMOVE_ALL_CHAR_WEAPONS, "i", s_nMyChar);   // the weapon model leaves the hand before the body changes
        if(SkinUsable(k.skin)) Cmd(OP_REQUEST_MODEL, "i", k.skin);
        for(int i = 0; i < 3; ++i) { const int m = WeaponModel(k.weapon[i]); if(k.weapon[i] > 0 && k.weapon[i] <= 33 && m > 0) Cmd(OP_REQUEST_MODEL, "i", m); }
        s_Spawn.stage = 2; s_Spawn.at = now + 100; s_Spawn.until = now + 4000;
        return;
    }
    if(s_Spawn.stage == 2)
    {
        if(car) { if(now < s_Spawn.until) { s_Spawn.at = now + 100; return; } }   // still getting out of the car
        const int cur = *(int16_t*)((uint8_t*)ped + ENT_MODEL);
        if(!car && SkinUsable(k.skin) && k.skin != cur)
        {
            bool ok = Cmd(OP_HAS_MODEL_LOADED, "i", k.skin);
            if(!ok && !s_Spawn.forced && now >= s_Spawn.until - 2000) { s_Spawn.forced = true; ok = LoadModel(k.skin); }
            if(!ok && now < s_Spawn.until) { s_Spawn.at = now + 100; return; }
            if(ok && LoadAnimBlock(VcSkinAnimBlock(k.skin))) ChangePlayerSkin(ped, k.skin);
            else logger->Info(MP_LN ": class skin %d did not load - the spawn keeps the current skin", k.skin);
        }
        s_Spawn.stage = 3; s_Spawn.at = now + 100;   // weapons on the next frame, on the new body
        return;
    }
    int first = 0;
    for(int i = 0; i < 3; ++i)
    {
        const int w = k.weapon[i];
        if(w <= 0 || w > 33) continue;
        const int m = WeaponModel(w);
        if(m > 0 && !LoadModel(m)) continue;
        if(!LoadAnimBlock(VcWeaponAnimBlock(w))) continue;   // 5.00.04: class M4 / Ruger etc. need their anims first
        Cmd(OP_GIVE_WEAPON_TO_CHAR, "iii", s_nMyChar, w, k.ammo[i] ? k.ammo[i] : 1);
        if(!first) first = w;
    }
    if(first) Cmd(OP_SET_CURRENT_CHAR_WEAPON, "ii", s_nMyChar, first);
    if(s_nMyClass != s_Spawn.idx || s_nMyTeam != k.team)
    {
        PktVcmpCmd c = { PKT_VCMP, VCMP_PICK, (uint8_t)s_Spawn.idx, k.team };
        s_Client.Send(&c, sizeof(c));
    }
    s_nMyClass = s_Spawn.idx; s_nMyTeam = k.team;
    s_Spawn = SpawnJob();
}
// server cars: every phone streams the parked ones within 160 m as its own script cars
static void VcmpCars(uint64_t now)
{
    if(!s_bVcmp || s_VcCars.empty() || now < s_nNextCars) return;
    s_nNextCars = now + 500;
    void* ped = FindPlayerPed ? FindPlayerPed() : nullptr;
    if(!ped) return;
    const float* me = MatPos(ped);
    void* mine = FindPlayerVehicle ? FindPlayerVehicle() : nullptr;
    const int mineRef = (mine && GetVehicleRef) ? GetVehicleRef(mine) : -1;
    int made = 0;
    for(auto& c : s_VcCars)
    {
        void* veh = c.handle >= 0 && GetVehicle ? GetVehicle(c.handle) : nullptr;
        if(c.handle >= 0 && !veh) c.handle = -1;   // gone from the pool
        const bool heldByMe = c.v.state == VCMP_TAKEN && c.v.holder == s_nMyId;
        const bool inIt = c.handle >= 0 && c.handle == mineRef;
        if(c.v.state == VCMP_TAKEN && !heldByMe)
        {   // somebody else drives it: I see their car through the vehicle sync
            if(c.handle >= 0 && !inIt) { Cmd(OP_DELETE_CAR, "i", c.handle); c.handle = -1; }
            continue;
        }
        if(inIt && !heldByMe && now - c.sentAt > 2000)
        {   // I got into a parked server car
            PktVcmpCmd t = { PKT_VCMP, VCMP_TAKE, c.v.idx, 0 }; s_Client.Send(&t, sizeof(t)); c.sentAt = now; c.freeSent = false;
        }
        if(heldByMe && !c.freeSent && (!inIt || (c.handle >= 0 && Cmd(OP_IS_CAR_DEAD, "i", c.handle))))
        {   // out of it (or it blew up): the server respawns it later
            PktVcmpCmd t = { PKT_VCMP, VCMP_FREE, c.v.idx, 0 }; s_Client.Send(&t, sizeof(t)); c.freeSent = true;
        }
        if(c.v.state != VCMP_PARKED) continue;
        if(c.handle >= 0 && !inIt)
        {
            const bool dead = Cmd(OP_IS_CAR_DEAD, "i", c.handle);
            if(dead && !c.wreckUntil) c.wreckUntil = now + 30000;   // a parked car blown up: back in 30 s
            if((dead && now >= c.wreckUntil) || Dist2D(MatPos(veh), me) > 220.f) { Cmd(OP_DELETE_CAR, "i", c.handle); c.handle = -1; }
            continue;
        }
        if(c.handle >= 0 || made >= 3 || (c.wreckUntil && now < c.wreckUntil) || Dist2D(c.v.pos, me) > 160.f) continue;
        if(!LoadModel(c.v.model)) continue;
        uint32_t ref = 0;
        Cmd(OP_CREATE_CAR, "ifffv", c.v.model, c.v.pos[0], c.v.pos[1], c.v.pos[2], &ref);
        if(!GetVehicle || !GetVehicle((int)ref)) continue;
        c.handle = (int)ref; c.wreckUntil = 0; ++made;
        Cmd(OP_SET_CAR_HEADING, "if", c.handle, c.v.angle);
        Cmd(OP_CHANGE_CAR_COLOUR, "iii", c.handle, c.v.col1, c.v.col2);
    }
}
static void VcmpProcess(uint64_t now)
{
    if(!s_bVcmp) return;
    if(!s_bClassAsked && !s_VcClasses.empty() && s_VcClasses.size() >= s_VcInfo.classes && !s_bTyping && !s_Dialog.open)
    {   // VC:MP: class selection right after the join
        s_bClassAsked = true; ShowClasses();
    }
    if(s_nRespawnAt && now >= s_nRespawnAt && !s_bDead) { s_nRespawnAt = 0; SpawnClass(s_nMyClass); }
    SpawnStep(now);   // 5.01.07
    VcmpCars(now);
}

#ifdef MP_G3
// ---- 5.02.88: GTA III internet lobby (same lobby as San Andreas / Vice City, GTA III servers only) ----------------
// Host= empty     -> auto-join the 24/7 "MP LAN Server - GTA III" from the internet lobby (like SA's default server)
// Host=@<name>    -> join that internet lobby server by name (relay IPs change every session)
// Host=<ip>       -> join that address straight (LAN / own server)
static std::vector<LanServer> s_G3Lobby;
static uint64_t s_nG3LobbyAt = 0;
static bool s_bG3LobbyMsg = false;
// 5.02.93: the tags field in d/<token> ends with '|' ("v1||0||iii||") - it was not accepted, so the list stayed empty
static bool G3TagIsIII(const char* t) { return t && !strncasecmp(t, MP_GAME_III_TAG, 3) && (t[3] == 0 || t[3] == ',' || t[3] == '|'); }
static bool G3IsIIIServer(const LanServer& s)
{
    if(s.tags[0]) return G3TagIsIII(s.tags);
    std::string d;
    if(s.token && Online::Details(s.token, d) && !d.compare(0, 3, "v1|"))
    {
        size_t at = 3;   // v1|cc|modeCol|mode|tags|desc|players
        for(int i = 0; i < 3 && at != std::string::npos; ++i) { at = d.find('|', at); if(at != std::string::npos) ++at; }
        if(at != std::string::npos) return G3TagIsIII(d.c_str() + at);
    }
    return !strcasecmp(s.name, MP_G3_LAN_NAME) || !strcasecmp(s.name, "Liberty City LAN server");
}
#include "../gta3/g3_broker.inc"
#include "../gta3/g3_title.inc"
static void G3WriteIfMissing(const char* path, const char* body, const char* must)
{   // 5.02.90: write the bundled file when it is missing or has no region blocks (an old / empty copy)
    bool ok = false;
    if(FILE* f = fopen(path, "r"))
    {
        char b[4096]; size_t n = fread(b, 1, sizeof(b) - 1, f); b[n] = 0; fclose(f);
        ok = strstr(b, must) != nullptr;
    }
    if(ok) return;
    if(FILE* f = fopen(path, "w")) { fputs(body[0] == '\n' ? body + 1 : body, f); fclose(f); logger->Info(MP_LN ": wrote %s", path); }
}
static int s_nG3Seen = 0;
// 5.02.93: is the phone on Wi-Fi or mobile data? (SIOCGIFCONF: a non-loopback IPv4 address; works on every API level)
static bool G3NetUp()
{
    static uint64_t at = 0; static bool up = true;
    const uint64_t now = MP_NowMs();
    if(at && now - at < 2000) return up;
    at = now; up = false;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if(fd >= 0)
    {
        char buf[2048]; ifconf ifc; ifc.ifc_len = sizeof(buf); ifc.ifc_buf = buf;
        if(ioctl(fd, SIOCGIFCONF, &ifc) == 0)
        {
            const int n = ifc.ifc_len / (int)sizeof(ifreq); ifreq* r = (ifreq*)buf;
            for(int i = 0; i < n && !up; ++i)
            {
                const sockaddr_in* a = (const sockaddr_in*)&r[i].ifr_addr;
                if(a->sin_family == AF_INET && (ntohl(a->sin_addr.s_addr) >> 24) != 127 && a->sin_addr.s_addr) up = true;
            }
        }
        close(fd);
    }
    return up;
}
static const char* G3NetLine()
{
    if(!G3NetUp()) return "Offline - turn on Wi-Fi or mobile data";
    return Online::IsConnected() ? "Online" : "Online - connecting to the internet lobby...";
}
static uint64_t s_nG3LookSince = 0;   // 5.02.90: every server in the lobby (any game)
static const std::vector<LanServer>& G3Lobby()
{
    const uint64_t now = MP_NowMs();
    if(!s_nG3LobbyAt || now - s_nG3LobbyAt >= 1000)
    {
        s_nG3LobbyAt = now;
        s_G3Lobby.clear();
        const std::vector<LanServer> all = Online::Snapshot(); s_nG3Seen = (int)all.size();
        for(const LanServer& s : all) if(s.token && G3IsIIIServer(s)) s_G3Lobby.push_back(s);
        // the 24/7 server first, then by players
        std::stable_sort(s_G3Lobby.begin(), s_G3Lobby.end(), [](const LanServer& a, const LanServer& b) {
            const bool da = !strcasecmp(a.name, MP_G3_LAN_NAME) && a.dedicated, db = !strcasecmp(b.name, MP_G3_LAN_NAME) && b.dedicated;
            if(da != db) return da;
            if(a.dedicated != b.dedicated) return a.dedicated > b.dedicated;
            return a.players > b.players; });
    }
    return s_G3Lobby;
}
static bool G3FindLobby(const char* name, LanServer* out)
{
    const LanServer* best = nullptr;
    for(const LanServer& s : G3Lobby()) if(!strcasecmp(s.name, name) && (!best || (s.dedicated && !best->dedicated))) best = &s;
    if(best && out) *out = *best;
    return best != nullptr;
}
static void G3Join(uint64_t now)
{
    char host[128]; int port = cfg.port; uint16_t via = 0;
    const char* want = cfg.host[0] == '@' ? cfg.host + 1 : (!cfg.host[0] ? MP_G3_LAN_NAME : nullptr);
    char label[96];
    if(want)
    {
        LanServer sv;
        if(!G3FindLobby(want, &sv))
        {
            if(!s_nG3LookSince) s_nG3LookSince = now;
            if(now - s_nG3LookSince > 45000)
            {   // 5.02.93: stop instead of "Connecting..." forever
                Chat(0xFF6060FF, "MP " MP_GNAME ": %s is not in the internet lobby (%s)", want, G3NetLine());
                s_bManualOff = true; s_bG3LobbyMsg = false; s_nG3LookSince = 0;
                return;
            }
            if(!s_bG3LobbyMsg) { Chat(0xFFC0C0C0, "MP " MP_GNAME ": looking for %s in the internet lobby...", want); s_bG3LobbyMsg = true; }
            s_nNextJoin = now + 2000;
            return;
        }
        s_bG3LobbyMsg = false; s_nG3LookSince = 0;
        MP_CopyStr(host, sv.ip, sizeof(host)); port = sv.port;
        MP_CopyStr(label, sv.name, sizeof(label));
    }
    else { MP_CopyStr(host, cfg.host, sizeof(host)); snprintf(label, sizeof(label), "%s:%d", cfg.host, cfg.port); }
    if(Online::IsRelayIp(host))
    {
        if(!Online::OpenProxy(host, (uint16_t)port, &via)) { s_nG3LobbyAt = 0; s_nNextJoin = now + 3000; return; }
        uint32_t dip = 0; int drtt = -1;
        if(Online::DirectAddr(host, (uint16_t)port, &dip, &drtt)) { s_Client.SetDirect(dip, via); logger->Info(MP_LN ": direct UDP to %s (%d ms)", label, drtt); }
        else s_Client.SetDirect(0, 0);
    }
    else s_Client.SetDirect(0, 0);
    if(!s_bJoinTried) Chat(0xFFFFFFFF, "MP " MP_GNAME ": joining %s as %s", label, cfg.name);
    s_bJoinTried = true;
    s_Client.SetGame(MP_GAME_ID); EnsureUid(); s_Client.SetUid(cfg.uid);
    s_Client.SetJoinPassword(cfg.password);
    s_Client.Connect(host, (uint16_t)port, cfg.name, 0, 0, via);
    s_nNextJoin = now + 20000;
}
#endif

static void Process()
{
    const uint64_t now = MP_NowMs();
    const float dt = s_nLastFrame ? (float)(now - s_nLastFrame) / 1000.0f : 0.0f;
    s_nLastFrame = now;
    OverlayProcess();   // 4.13.63: VICE Loader (also in the menus, so the overlay can host / pick a server early)
    if(!FindPlayerPed || !FindPlayerPed()) return;   // menu / loading
    s_nMyChar = MyChar();
    VoiceProcess();   // 4.13.54

#ifdef MP_G3
    if(!s_bManualOff && s_Client.GetState() == NET_DISCONNECTED && now >= s_nNextJoin) G3Join(now);
    else
#endif
    if(cfg.host[0] && !s_bManualOff && s_Client.GetState() == NET_DISCONNECTED && now >= s_nNextJoin)
    {
        if(!s_bJoinTried) Chat(0xFFFFFFFF, "MP " MP_GNAME ": joining %s:%d as %s", cfg.host, cfg.port, cfg.name);
        s_bJoinTried = true;
        s_Client.SetGame(MP_GAME_ID); EnsureUid(); s_Client.SetUid(cfg.uid);
        s_Client.SetJoinPassword(cfg.password);
        s_Client.Connect(cfg.host, (uint16_t)cfg.port, cfg.name, 0);
        s_nNextJoin = now + 20000;
    }
    s_Client.Poll(&s_Events);
    PollTyping();
    PollButtons();
    if(!Online()) { s_Shot.count = 0; return; }
    if(now >= s_nNextSync) { s_nNextSync = now + 100; SendMySync(now); }
    FlushShots();
    UpdateRemotes(now, dt > 0.25f ? 0.25f : dt);
    UpdatePickupsAndFires(now);
    VcmpProcess(now);   // 4.13.40
    if(now >= s_nNextBlips) { s_nNextBlips = now + 500; UpdateBlips(); }
}

// ---- drawing ------------------------------------------------------------------------------------------------------
static void Text(float x, float y, const char* s, uint32_t abgr)
{
    if(!FontPrint) return;
    static uint16_t w[256]; int i = 0;
    for(; s[i] && i < 255; ++i) w[i] = (uint8_t)s[i];
    w[i] = 0;
    CRGBA c = { (uint8_t)(abgr), (uint8_t)(abgr >> 8), (uint8_t)(abgr >> 16), (uint8_t)(abgr >> 24) };
    if(FontSetAlphaFade) FontSetAlphaFade(255.0f);
    if(FontSetColor) FontSetColor(&c);
    FontPrint(x, y, w);
}
static void Box(float l, float t, float r, float b, CRGBA c)
{
    if(!DrawRect) return;
    CRect rc = { l, b, r, t };
    DrawRect(rc, c);
}
// 4.13.64: width of a CFont line in pixels at the current scale (the game's GetStringWidth, else an estimate)
static float TextW(const char* s, float sc)
{
    const size_t n = strlen(s);
    float est = n * 11.0f * sc;
    if(FontGetStringWidth)
    {
        static uint16_t w[256]; size_t i = 0;
        for(; s[i] && i < 255; ++i) w[i] = (uint8_t)s[i];
        w[i] = 0;
        const float g = FontGetStringWidth(w, true, false);
        if(g > 0 && g < est * 3.0f + 50.0f) return g;
    }
    return est;
}
static void DrawTextDraws(float sw, float sh)
{   // SA-MP textdraws from the server's gamemodes (640 x 448 canvas)
    const float kx = sw / 640.f, ky = sh / 448.f;
    for(auto& t : s_TextDraws)
    {
        const float x = t.x * kx, y = t.y * ky;
        const float lx = t.letterX > 0.05f ? t.letterX : 0.48f, ly = t.letterY > 0.05f ? t.letterY : 1.12f;
        if(t.useBox && DrawRect)
        {
            const uint32_t bc = t.boxColor;
            CRGBA c = { (uint8_t)(bc >> 24), (uint8_t)(bc >> 16), (uint8_t)(bc >> 8), (uint8_t)bc };
            int lines = 1; for(const char* p = t.text; *p; ++p) if(!strncmp(p, "~n~", 3)) ++lines;
            float l = t.align == 2 ? x - t.boxX * kx * 0.5f : x;
            float r = t.align == 2 ? x + t.boxX * kx * 0.5f : t.boxX * kx;
            if(r <= l) r = l + 120.f * kx;
            Box(l - 2, y - 2, r + 2, y + ly * 9.f * ky * lines + 2, c);
        }
        if(FontSetStyle) FontSetStyle(t.font == 2 ? 2 : (t.font == 3 ? 0 : 1));
        if(FontSetScale) FontSetScale(lx * kx, ly * ky * 0.5f);
        if(FontSetDropShadow) FontSetDropShadow((short)(t.outline ? t.outline : t.shadow));
        if(t.align == 2) { if(FontSetCentreOn) FontSetCentreOn(); if(FontSetCentreSize) FontSetCentreSize(sw); }
        else if(t.align == 3 && FontSetRightOn) FontSetRightOn();
        else if(FontSetJustifyOn) FontSetJustifyOn();
        const uint32_t c = t.color ? t.color : 0xFFFFFFFF;
        Text(x, y, t.text, ((uint32_t)(c & 0xFF) << 24) | ((c >> 24) & 0xFF) | (((c >> 16) & 0xFF) << 8) | (((c >> 8) & 0xFF) << 16));
        if(FontSetCentreOff) FontSetCentreOff();
        if(FontSetRightOff) FontSetRightOff();
    }
}
static void DrawScoreboard(float sw, float sh, float sc)
{
    int n = 1; for(auto& r : s_Players) if(r.used) ++n;
    const float lh = 26.f * sc, w = 560.f * sc;
    const float l = sw * 0.5f - w * 0.5f, t = sh * 0.18f;
    const float rows = n + 1.5f > 20.f ? 20.f : n + 1.5f;
    Box(l, t, l + w, t + lh * rows, CRGBA{ 0, 0, 0, 170 });
    char line[160];
    snprintf(line, sizeof(line), "Players: %d       id  name                kills  ping", n);
    Text(l + 10 * sc, t + 6 * sc, line, 0xFF80E0FF);
    float y = t + 6 * sc + lh;
    snprintf(line, sizeof(line), "%3d  %-20s %5d %5d  (you)", s_nMyId, cfg.name, s_nKills, s_Client.GetPing());
    Text(l + 10 * sc, y, line, 0xFFFFFFFF); y += lh;
    for(int id = 0; id < 256 && y < t + lh * (rows - 0.5f); ++id)
    {
        const Remote& r = s_Players[id];
        if(!r.used) continue;
        snprintf(line, sizeof(line), "%3d  %-20s %5d %5d%s%s%s", id, r.name, r.score, r.ping, r.paused ? "  (paused)" : "",
                 s_PlayerTeam[id] < VCMP_MAX_TEAMS ? "  " : "", s_PlayerTeam[id] < VCMP_MAX_TEAMS ? VcTeamName(s_PlayerTeam[id]) : "");
        Text(l + 10 * sc, y, line, r.color ? r.color : 0xFFFFFFFF); y += lh;
    }
}
// ---- 4.13.38: Vice City title images (files/TYFMC/MP in the gtavc folder) ----------------------------------------
// title2.png while MP joins a server, title_logo_connected2.png for 7 s after joining (San Andreas: title.png and
// title_logo_connected.png). The PNG is stretched to a 1024 x 512 texture (GL wants power-of-two sizes) and drawn
// in its own shape with CSprite2d::Draw.
struct VcImage { CSprite2d spr = { nullptr }; int w = 0, h = 0; bool tried = false; };
static VcImage s_ImgTitle, s_ImgConnected;
static bool LoadImage(VcImage& im, const char* file)
{
    if(im.tried) return im.spr.tex != nullptr;
    im.tried = true;
    if(!RwImageCreate || !RwImageAllocatePixels || !RwImageDestroy || !RwImageFindRasterFormat || !RwRasterCreate ||
       !RwRasterSetFromImage || !RwTextureCreate || !SpriteDraw) { logger->Info(MP_LN ": no RenderWare image functions - %s not shown", file); return false; }
    char path[640]; snprintf(path, sizeof(path), "%s/%s", s_szDataDir, file);
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load(path, &w, &h, &n, 4);
    if(!px) { logger->Info(MP_LN ": %s not found - copy it into files/TYFMC/MP of " MP_GNAME_FULL "", path); return false; }
    const int TW = 1024, TH = 512;
    RwImage* img = RwImageCreate(TW, TH, 32);
    if(img) RwImageAllocatePixels(img);
    if(!img || !img->cpPixels || img->stride < TW * 4) { if(img) RwImageDestroy(img); stbi_image_free(px); return false; }
    for(int y = 0; y < TH; ++y)
    {   // bilinear stretch into the texture
        const float fy = (y + 0.5f) * h / TH - 0.5f; int y0 = (int)floorf(fy); const float ty = fy - y0;
        const int ya = y0 < 0 ? 0 : (y0 >= h ? h - 1 : y0), yb = y0 + 1 >= h ? h - 1 : (y0 + 1 < 0 ? 0 : y0 + 1);
        uint8_t* row = img->cpPixels + (size_t)y * img->stride;
        for(int x = 0; x < TW; ++x)
        {
            const float fx = (x + 0.5f) * w / TW - 0.5f; int x0 = (int)floorf(fx); const float tx = fx - x0;
            const int xa = x0 < 0 ? 0 : (x0 >= w ? w - 1 : x0), xb = x0 + 1 >= w ? w - 1 : (x0 + 1 < 0 ? 0 : x0 + 1);
            const uint8_t *p00 = px + ((size_t)ya * w + xa) * 4, *p01 = px + ((size_t)ya * w + xb) * 4,
                          *p10 = px + ((size_t)yb * w + xa) * 4, *p11 = px + ((size_t)yb * w + xb) * 4;
            for(int c = 0; c < 4; ++c)
                row[x * 4 + c] = (uint8_t)((p00[c] * (1 - tx) + p01[c] * tx) * (1 - ty) + (p10[c] * (1 - tx) + p11[c] * tx) * ty + 0.5f);
        }
    }
    stbi_image_free(px);
    int rw = 0, rh = 0, rd = 0, rf = 0;
    RwImageFindRasterFormat(img, 4 /* rwRASTERTYPETEXTURE */, &rw, &rh, &rd, &rf);
    void* ras = (rw == TW && rh == TH) ? RwRasterCreate(rw, rh, rd, rf) : nullptr;
    if(ras) ras = RwRasterSetFromImage(ras, img);
    RwImageDestroy(img);
    if(!ras) { logger->Error(MP_LN ": %s: no %dx%d texture (format %dx%d)", file, TW, TH, rw, rh); return false; }
    void* tex = RwTextureCreate(ras);
    if(!tex) return false;
    // RwTexture::filterAddressing (after raster, dict, link, name[32], mask[32]): linear filter, clamped edges
    *(uint32_t*)((uint8_t*)tex + 4 * sizeof(void*) + 64) = 0x3302;
    im.spr.tex = tex; im.w = w; im.h = h;
    logger->Info(MP_LN ": loaded %s (%dx%d)", path, w, h);
    return true;
}
static void DrawImage(VcImage& im, const char* file, float cx, float cy, float maxW, float maxH, float alpha)
{
    if(alpha <= 0.0f || !LoadImage(im, file)) return;
    const float k = fminf(maxW / im.w, maxH / im.h), w = im.w * k, h = im.h * k;
    if(RwRenderStateSet)
    {
        RwRenderStateSet(12 /* VERTEXALPHAENABLE */, (void*)(intptr_t)1);
        RwRenderStateSet(10 /* SRCBLEND */, (void*)(intptr_t)5 /* SRCALPHA */);
        RwRenderStateSet(11 /* DESTBLEND */, (void*)(intptr_t)6 /* INVSRCALPHA */);
    }
    CRect rc = { cx - w * 0.5f, cy + h * 0.5f, cx + w * 0.5f, cy - h * 0.5f };
    CRGBA c = { 255, 255, 255, (uint8_t)(255.0f * (alpha > 1.0f ? 1.0f : alpha)) };
    SpriteDraw(&im.spr, rc, c);
    if(RwRenderStateSet) RwRenderStateSet(1 /* TEXTURERASTER */, nullptr);
}
static void DrawTitles(float sw, float sh, bool online, uint64_t now)
{
    if(!s_nFirstFrame) s_nFirstFrame = now;
    if(s_nLogoAt)
    {   // like San Andreas: 7 s, the last second fades out
        const uint64_t t = now - s_nLogoAt;
        if(t >= 7000) s_nLogoAt = 0;
        else DrawImage(s_ImgConnected, VC_TITLE_CONNECTED, sw * 0.5f, sh * 0.5f, sw * 0.60f, sh * 0.40f, t > 6000 ? (7000 - t) / 1000.0f : 1.0f);
        return;
    }
    // joining (or the first 6 s in the game): title2.png at the top
#ifdef MP_G3
    const bool joining = !online && !s_bManualOff;   // 5.02.88: empty Host = the 24/7 GTA III server from the lobby
#else
    const bool joining = !online && cfg.host[0] && !s_bManualOff;
#endif
    if(joining || now - s_nFirstFrame < 6000)
        DrawImage(s_ImgTitle, VC_TITLE_IMAGE, sw * 0.5f, sh * 0.13f, sw * 0.36f, sh * 0.20f, 1.0f);
}

#include "vc_gui.inc"   // 4.13.54: the San Andreas MP interface (top bar, launcher, pages, voice, dialogs); leaves namespace VC open
#ifdef MP_G3
#include "../gta3/g3_ui.inc"   // 5.02.86: GTA III top bar + MODS page, drawn with CSprite2d / CFont
#endif

// ---- 4.13.64: chat + name tags exactly like San Andreas MP (src/ui/hud.cpp DrawChat / DrawNameTag) ------------------
// Same place, sizes (UI::S = px * screen height / 1080), colours, fade, outline (UI::OutlinedText: black 4-way copy,
// 6 % of the size), wrapping and {RRGGBB} colour codes. The letters are Vice City's CFont (in-game ImGui is off on VC).
static float SaS(float px, float sh) { return px * sh / 1080.0f; }
static float s_fFontY = 1.0f;   // the CFont y scale of FontPx()
static void FontPx(float px)
{   // CFont line ~22 px at y scale 1 (the HUD calibration of the old tags / chat): px tall letters
#ifdef MP_G3
    s_fFontY = px / 15.0f;   // 5.02.90: GTA III's font is smaller per scale unit: same size as the game's own white text
#else
    s_fFontY = px / 22.0f;
#endif
    if(FontSetScale) FontSetScale(0.8f * s_fFontY, 1.0f * s_fFontY);
}
static uint32_t WithAlpha(uint32_t abgr, float a) { const unsigned A = (unsigned)((abgr >> 24) * (a < 0 ? 0 : a > 1 ? 1 : a)); return (abgr & 0x00FFFFFF) | (A << 24); }
static void OutlinedText(float x, float y, const char* t, uint32_t abgr, float px, float alpha = 1.0f)
{
#ifdef MP_G3
    // 5.02.90: one print with the game's own drop shadow (like GTA III's white subtitles). The 4 black copies
    // covered the coloured one in GTA III's font batch, so chat and name tags looked black.
    if(FontSetDropShadow && FontSetDropColor)
    {
        const uint32_t sa = WithAlpha(0xFF000000, alpha);
        CRGBA k = { 0, 0, 0, (uint8_t)(sa >> 24) };
        FontSetDropColor(&k);
        FontSetDropShadow((short)fmaxf(1.0f, px * 0.07f));
        Text(x, y, t, WithAlpha(abgr, alpha));
        FontSetDropShadow(0);
        return;
    }
#endif
    if(FontSetDropShadow) FontSetDropShadow(0);
    const float o = fmaxf(1.0f, px * 0.06f);
    const uint32_t k = WithAlpha(0xFF000000, alpha);
    Text(x - o, y, t, k); Text(x + o, y, t, k); Text(x, y - o, t, k); Text(x, y + o, t, k);
    Text(x, y, t, WithAlpha(abgr, alpha));
}
static bool ColCode(const char* p, const char* e, uint32_t& abgr)
{   // SA-MP "{RRGGBB}"
    if(e - p < 8 || p[0] != '{' || p[7] != '}') return false;
    unsigned v = 0;
    for(int i = 1; i <= 6; ++i) { char c = p[i]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if(d < 0) return false; v = v * 16 + d; }
    abgr = 0xFF000000 | ((v & 255) << 16) | (v & 0xFF00) | ((v >> 16) & 255);
    return true;
}
static std::string StripCodes(const std::string& t)
{
    std::string o; uint32_t c; const char* p = t.c_str(); const char* e = p + t.size();
    while(p < e) { if(*p == '{' && ColCode(p, e, c)) { p += 8; continue; } o += *p++; }
    return o;
}
static void ColText(float x, float y, const std::string& t, uint32_t col, float px, float alpha)
{   // a row with colour codes: each part in its colour
    const char* p = t.c_str(); const char* e = p + t.size(); const char* seg = p; uint32_t c = col, nc;
    while(p < e)
    {
        if(*p == '{' && ColCode(p, e, nc))
        {
            if(p > seg) { std::string part(seg, p); OutlinedText(x, y, part.c_str(), c, px, alpha); x += TextW(part.c_str(), s_fFontY); }
            c = nc; p += 8; seg = p; continue;
        }
        ++p;
    }
    if(p > seg) { std::string part(seg, p); OutlinedText(x, y, part.c_str(), c, px, alpha); }
}
static float CodeTextW(const std::string& t) { return TextW(StripCodes(t).c_str(), s_fFontY); }
static void DrawChatSA(float sw, float sh, uint64_t now)
{
    const float ts = cfg.textScale > 0.3f ? cfg.textScale : 1.0f;   // Settings > Chat text size (SA chat scale)
    const float fs = SaS(27.0f, sh) * 0.80f * ts, rowH = fs + SaS(3.0f, sh) * 0.80f * ts;
    const float x = sw * 0.22f, y0 = sh * 0.02f;
    const float W = fmaxf(SaS(120, sh), fminf(sw * 0.42f, sw - x - SaS(8, sh)));
    const bool open = s_bTyping;
    const int maxRows = open ? 10 : 6;   // SA: 6 lines (/pagesize), 10 while the chat box is open
    FontPx(fs);
    struct Row { const ChatLine* l; bool first; std::string text; float alpha; uint32_t col; };
    std::vector<Row> rows;
    for(int i = (int)s_Chat.size() - 1; i >= 0 && (int)rows.size() < maxRows; --i)
    {
        const ChatLine& l = s_Chat[i];
        float alpha = 1.0f;
        if(!open)
        {   // 25 s, the last 1.5 s fade out
            const float age = (float)(now - l.at) / 1000.0f, life = 25.0f;
            if(age >= life) break;
            if(age > life - 1.5f) alpha = (life - age) / 1.5f;
        }
        const std::string pre = l.prefix.empty() ? "" : l.prefix + ": ";
        const std::string t = l.prefix.empty() ? l.text : l.body;
        const float preW = pre.empty() ? 0 : TextW(pre.c_str(), s_fFontY);
        std::vector<Row> mine;
        size_t s = 0; bool first = true;
        do
        {   // word wrap at the chat width
            const float avail = first ? fmaxf(W - preW, SaS(40, sh)) : W - SaS(14, sh) * 0.8f * ts;
            size_t cut = t.size(), lastSp = std::string::npos;
            for(size_t j = s; j < t.size(); ++j)
            {
                if(t[j] == ' ') lastSp = j;
                if(CodeTextW(t.substr(s, j + 1 - s)) > avail) { cut = (lastSp != std::string::npos && lastSp > s) ? lastSp : (j > s ? j : s + 1); break; }
            }
            uint32_t rc = l.color, nc;   // the colour in effect where this row starts
            for(size_t q = 0; q < s; ++q) if(t[q] == '{' && ColCode(t.c_str() + q, t.c_str() + t.size(), nc)) { rc = nc; q += 7; }
            mine.push_back({ &l, first, t.substr(s, cut - s), alpha, rc });
            s = cut; while(s < t.size() && t[s] == ' ') ++s;
            first = false;
        } while(s < t.size() && mine.size() < 6);
        for(int k = (int)mine.size() - 1; k >= 0 && (int)rows.size() < maxRows; --k) rows.push_back(mine[k]);
    }
    if(rows.empty()) return;
    const float h = rows.size() * rowH;
    float bgA = 0; for(auto& r : rows) bgA = fmaxf(bgA, r.alpha);
    Box(x - SaS(6, sh), y0 - SaS(4, sh), x + W + SaS(6, sh), y0 + h + SaS(4, sh), CRGBA{ 0, 0, 0, (uint8_t)(85 * bgA) });   // SA chatBg strip
    float y = y0 + h;
    for(auto& r : rows)   // newest at the bottom
    {
        y -= rowH;
        float cx = x;
        if(r.first && !r.l->prefix.empty())
        {
            const std::string pre = r.l->prefix + ": ";
            OutlinedText(cx, y, pre.c_str(), r.l->prefixColor, fs, r.alpha);
            cx += TextW(pre.c_str(), s_fFontY);
        }
        else if(!r.first) cx += SaS(14, sh) * 0.8f * ts;   // wrapped rest: small indent
        ColText(cx, y, r.text, r.col, fs, r.alpha);
    }
}
static void DrawSpeakerBoxes(float cx, float cy, float r, CRGBA c)
{   // UI::DrawSpeaker from boxes: the magnet, the cone, two sound waves
    Box(cx - r * 0.85f, cy - r * 0.30f, cx - r * 0.45f, cy + r * 0.30f, c);
    for(int i = 0; i < 4; ++i) { const float a = cx - r * 0.45f + i * r * 0.15f, hh = r * (0.32f + i * 0.13f); Box(a, cy - hh, a + r * 0.16f, cy + hh, c); }
    Box(cx + r * 0.35f, cy - r * 0.35f, cx + r * 0.47f, cy + r * 0.35f, c);
    Box(cx + r * 0.65f, cy - r * 0.62f, cx + r * 0.77f, cy + r * 0.62f, c);
}
static void DrawNameTagSA(float sh, const float* pedPos, const float* camRef, const char* name, uint32_t abgr, int health, int armour, int paused, bool talking)
{
    const float dx = pedPos[0] - camRef[0], dy = pedPos[1] - camRef[1], dz = pedPos[2] - camRef[2];
    if(sqrtf(dx * dx + dy * dy + dz * dz) > 60.0f) return;   // SA nametagDistance
    RwV3d in = { pedPos[0], pedPos[1], pedPos[2] + 1.0f + 0.30f }, out; float w, h;   // drawPos (+1 m) + 0.30, like SA
    if(!CalcScreenCoors(in, &out, &w, &h, true) || out.z <= 0.5f) return;
    const float sx = out.x, sy = out.y;
    const float fs = SaS(26.0f, sh);
    FontPx(fs);
    float y = sy - fs - SaS(4, sh);
    const float nameY = y;
    if(paused)
    {
        const float pfs = fs * 0.8f; FontPx(pfs);
        const char* pl = paused == 2 ? "AFK" : "PAUSED";
        OutlinedText(sx - TextW(pl, s_fFontY) * 0.5f, y - pfs - SaS(2, sh), pl, paused == 2 ? 0xFF3C96FF : 0xFF3CD2FF, pfs);   // (255,150,60) / (255,210,60)
        FontPx(fs);
    }
    if(talking)
    {   // white speaker over the head (voice chat), black shadow
        const float r = SaS(15, sh);
        const float cy = y - (paused ? fs * 0.8f + SaS(4, sh) : 0) - r - SaS(4, sh);
        DrawSpeakerBoxes(sx + SaS(1.5f, sh), cy + SaS(1.5f, sh), r, CRGBA{ 0, 0, 0, 200 });
        DrawSpeakerBoxes(sx, cy, r, CRGBA{ 255, 255, 255, 255 });
    }
    OutlinedText(sx - TextW(name, s_fFontY) * 0.5f, nameY, name, abgr ? (abgr | 0xFF000000) : 0xFFFFFFFF, fs);
    y = nameY + fs + SaS(3, sh);
    const float bw = SaS(68, sh), bh = SaS(9, sh), b = fmaxf(1.0f, SaS(2, sh));
    auto Bar = [&](float frac, CRGBA bg, CRGBA fg)
    {
        if(frac < 0) frac = 0;
        if(frac > 1) frac = 1;
        const float l = sx - bw * 0.5f;
        Box(l - b, y - b, l + bw + b, y + bh + b, CRGBA{ 0, 0, 0, 255 });
        Box(l, y, l + bw, y + bh, bg);
        Box(l, y, l + bw * frac, y + bh, fg);
        y += bh + b * 2 + SaS(2, sh);
    };
    if(armour > 0) Bar(armour / 100.0f, CRGBA{ 40, 40, 40, 255 }, CRGBA{ 200, 200, 200, 255 });
    Bar(health / 100.0f, CRGBA{ 75, 11, 20, 255 }, CRGBA{ 185, 34, 30, 255 });
}
static void Draw()
{
    if(!FontPrint || !ScreenH || !FindPlayerPed || !FindPlayerPed()) return;
    const float sh = (float)ScreenH(), sw = ScreenW ? (float)ScreenW() : sh * 16.f / 9.f;
    const float sc = cfg.textScale * sh / 720.0f;
    const bool online = Online();
    DrawTitles(sw, sh, online, MP_NowMs());
    if(FontSetBgOff) FontSetBgOff();
    if(FontSetAlphaFade) FontSetAlphaFade(255.0f);
    if(FontSetDropColor) { static const CRGBA kDrop = { 0, 0, 0, 255 }; FontSetDropColor(&kDrop); }
    if(online) DrawTextDraws(sw, sh);
    if(FontSetStyle) FontSetStyle(1);
    if(FontSetScale) FontSetScale(0.8f * sc, 1.0f * sc);
    if(FontSetJustifyOn) FontSetJustifyOn();
    if(FontSetDropShadow) FontSetDropShadow(1);

    const uint64_t now = MP_NowMs();
#ifdef MP_G3
    const bool gui = true;   // 5.02.86: the native top bar (g3_ui.inc) replaces the CFont buttons
#else
    const bool gui = s_bGuiOk;
#endif
    if(gui) for(auto& b : s_Btn) b[2] = 0;   // 4.13.54: the top bar replaces the CFont buttons
    else
    {   // buttons: Chat / Players (online), MP (always: server, name, reconnect...)
        // 4.13.64: no [ MP ] text button any more - the VICE Loader app (floating bar + launcher overlay) is the MP
        // menu in Vice City. While VICE Loader is attached its bar also has Chat / Players, so only [ Class ] stays.
        const char* label[BTN_COUNT] = { s_bTyping ? "[ typing... ]" : "[ Chat ]", "[ Players ]", "", "[ Class ]" };
        const float bw[BTN_COUNT] = { 120.f, 140.f, 80.f, 120.f };
        float x = sh * 0.03f; const float y = sh * 0.22f;
        for(int i = 0; i < BTN_COUNT; ++i)
        {
            const bool loader = s_bOvPeer && MP_NowMs() - s_nOvLastHello < 15000;
            const bool show = i != BTN_MP && online && (i != BTN_CLASS || !s_VcClasses.empty()) && !(loader && (i == BTN_CHAT || i == BTN_PLAYERS));
            s_Btn[i][0] = (int)x; s_Btn[i][1] = (int)y; s_Btn[i][2] = show ? (int)(bw[i] * sc) : 0; s_Btn[i][3] = (int)(40 * sc);
            if(!show) continue;
            Text(x, y + 8 * sc, label[i], 0xFF80E0FF);
            x += (bw[i] + 14.f) * sc;
        }
    }
    // 4.13.64: chat + name tags exactly like San Andreas MP
    if(DrawRect || FontPrint) DrawChatSA(sw, sh, now);
    if(online && CalcScreenCoors && cfg.nameTags)
    {
        void* meP = FindPlayerPed();
        const float* ref = MatPos(meP);
        for(int i = 0; i < 256; ++i)
        {
            Remote& r = s_Players[i];
            if(!r.used || !r.hasSync || r.pedRef < 0 || (r.flags & SYNC_DEAD)) continue;
            void* ped = RemotePed(r);
            if(!ped) continue;
            char tag[MP_NAME_LEN + 16]; snprintf(tag, sizeof(tag), "%s (%d)", r.name, i);
            DrawNameTagSA(sh, MatPos(ped), ref, tag, r.color, r.health, r.armour, r.paused ? 1 : 0, s_bVoiceInit && Voice::IsSpeaking(i));
        }
        if(s_nMyId >= 0 && !s_bDead)
        {   // SA shows your own tag too (Settings > own tag)
            char tag[MP_NAME_LEN + 16]; snprintf(tag, sizeof(tag), "%s (%d)", cfg.name, s_nMyId);
            DrawNameTagSA(sh, ref, ref, tag, s_nMyColor, s_nMyHp, s_nMyArmour, 0, s_bVoiceInit && Voice::MicTalking());
        }
    }
    if(FontSetScale) FontSetScale(0.8f * sc, 1.0f * sc);
    if(FontSetDropShadow) FontSetDropShadow(1);
    if(online && s_bScoreboard && !gui) DrawScoreboard(sw, sh, sc);
    if(online && !s_KillFeed.empty() && FontSetRightOn)
    {   // 4.13.40: kill feed, top right (VC:MP death window)
        FontSetRightOn();
        float ky = sh * 0.24f; const float kx = sw - sh * 0.03f;
        for(auto& k : s_KillFeed)
        {
            if(now - k.at > 10000) continue;
            char line[128];
            if(k.killer.empty()) { snprintf(line, sizeof(line), "%s %s", k.victim.c_str(), k.weapon.c_str()); Text(kx, ky, line, k.vc); }
            else
            {   // "killer [weapon] victim": three pieces in their colours, right to left
                const float cw = 13.0f * sc;
                Text(kx, ky, k.victim.c_str(), k.vc);
                const float vx = kx - k.victim.size() * cw - cw;
                snprintf(line, sizeof(line), "[%s]", k.weapon.c_str()); Text(vx, ky, line, 0xFFC0C0C0);
                Text(vx - strlen(line) * cw - cw, ky, k.killer.c_str(), k.kc);
            }
            ky += 26.0f * sc;
        }
        if(FontSetRightOff) FontSetRightOff();
    }
    if(online && s_bVcmp && s_nMyClass >= 0)
    {   // my team under the buttons
        char t[64]; snprintf(t, sizeof(t), "%s - %s", s_VcInfo.gameName, VcTeamName(s_nMyTeam));
        Text(sh * 0.03f, sh * 0.27f, t, s_nMyTeam < VCMP_MAX_TEAMS ? RgbaToAbgr(g_VcmpTeamColor[s_nMyTeam]) : 0xFFFFFFFF);
    }
#ifdef MP_G3
    // 5.02.87: the San Andreas ImGui interface (icon bar, drag, launcher, pages) through g3_rw.inc; the native icon
    // bar (g3_ui.inc) only if ImGui can't start or files/TYFMC/MP/g3_native_ui exists
    s_nG3GameFrameAt = MP_NowMs();
    G3DrawJoinScreen(sw, sh);   // 5.02.88: SA-style black join screen + Lua loading stage
    if(!GuiFrame(sw, sh, online)) G3DrawGame(sw, sh);
#else
    GuiFrame(sw, sh, online);   // 4.13.54: ImGui on top of the game's HUD
#endif
}

// ---- 5.00.02: save guard -----------------------------------------------------------------------------------------
// CheckDataNotCorrupt(slot) reads GTA3sf<slot+1>.b block by block into one fixed buffer with the sizes written in the
// file: a damaged save (or one from another version / PC) overflows it and the game aborts in OS_FileClose (Scudo
// "invalid chunk state"). MP checks the file first (vc_save.h) and reports a broken slot as corrupt instead.
static bool ReadWhole(const char* path, std::vector<uint8_t>& out)
{
    FILE* f = fopen(path, "rb");
    if(!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if(n < 0 || n > 16 * 1024 * 1024) { fclose(f); out.clear(); return true; }   // not a save (empty vector = damaged)
    out.resize((size_t)n);
    const size_t got = n ? fread(out.data(), 1, (size_t)n, f) : 0;
    fclose(f);
    out.resize(got);
    return true;
}
// The real crash (realme RE6054, Android 16): when a read fails inside CheckDataNotCorrupt (a save that is shorter than
// this game version expects), ReadDataFromFile already closes the file and CheckDataNotCorrupt closes it AGAIN. Old
// Android ignored that double free, Android 15/16 (Scudo) aborts: "invalid chunk state when deallocating" in
// OS_FileClose. While the save check runs, MP lets each file handle close only once.
static bool  s_bInSaveCheck = false;
static void* s_aClosed[8]; static int s_nClosed = 0;
static int   s_nDoubleClose = 0;
DECL_HOOK(int, VC_OS_FileClose, void* h)
{
    if(s_bInSaveCheck && h)
    {
        for(int i = 0; i < s_nClosed; ++i) if(s_aClosed[i] == h) { ++s_nDoubleClose; return 0; }   // already closed: skip
        if(s_nClosed < 8) s_aClosed[s_nClosed++] = h;
    }
    return VC_OS_FileClose(h);
}
static bool s_bCloseGuard = false;   // OS_FileClose hooked
static bool CheckSaveOriginal(bool (*orig)(int, char*), int slot, char* buf)
{
    s_bInSaveCheck = s_bCloseGuard; s_nClosed = 0; s_nDoubleClose = 0;
    const bool ok = orig(slot, buf);
    s_bInSaveCheck = false; s_nClosed = 0;
    if(s_nDoubleClose)
    {
        static uint32_t s_nTold = 0;
        if(!(s_nTold & (1u << (slot & 31)))) { s_nTold |= 1u << (slot & 31);
            logger->Error(MP_LN ": save slot %d (GTA3sf%d.b) is incomplete or from another game version - the game closed it twice, "
                          "MP blocked the second close so the game does not crash. The slot shows as corrupt.", slot + 1, slot + 1); }
        return false;
    }
    return ok;
}
DECL_HOOK(bool, VC_CheckDataNotCorrupt, int slot, char* buf)
{
    static const char* const kDirs[] = { nullptr, "/storage/emulated/0/Android_unprotected/data/" MP_PKG "/files",
                                         "/storage/emulated/0/Android/data/" MP_PKG "/files" };
    std::vector<uint8_t> d; char path[700]; bool found = false;
    for(const char* dir : kDirs)
    {
        if(!dir) dir = aml->GetAndroidDataPath();
        if(!dir || !dir[0]) continue;
        snprintf(path, sizeof(path), "%s/GTA3sf%d.b", dir, slot + 1);
        if(ReadWhole(path, d)) { found = true; break; }
    }
#ifdef MP_G3
    found = false;   // 5.02.86: the block scan knows the Vice City save layout only (GTA III keeps the double close guard)
#endif
    if(found && !VcSaveScan(d.data(), d.size()))
    {
        static uint32_t s_nWarned = 0;
        if(!(s_nWarned & (1u << (slot & 31)))) { s_nWarned |= 1u << (slot & 31);
            logger->Error(MP_LN ": save %s is damaged (a block runs past the end of the file) - shown as corrupt so the game does not crash. "
                          "Delete or replace that file.", path); }
        return false;
    }
    return CheckSaveOriginal(VC_CheckDataNotCorrupt, slot, buf);
}

// ---- hooks --------------------------------------------------------------------------------------------------------
DECL_HOOKv(VC_CGame_Process)
{
    VC_CGame_Process();
    Process();
}
DECL_HOOKv(VC_CHud_Draw)
{
    VC_CHud_Draw();
    Draw();
}

bool Start()
{
    s_hGame = aml->GetLibHandle(MP_LIB);
    if(!s_hGame) { logger->Error(MP_LN ": " MP_LIB " handle not found - MP stays off"); return false; }
    if(aml->GetSym(s_hGame, "_Z19CheckDataNotCorruptiPc"))   // 5.00.02: first, so it is on even when MP itself stays off
    {
        if(aml->GetSym(s_hGame, "_Z12OS_FileClosePv")) { HOOKSYM(VC_OS_FileClose, s_hGame, "_Z12OS_FileClosePv"); s_bCloseGuard = true; }
        HOOKSYM(VC_CheckDataNotCorrupt, s_hGame, "_Z19CheckDataNotCorruptiPc");
        logger->Info(MP_LN ": save guard on (CheckDataNotCorrupt, double close guard %s)", s_bCloseGuard ? "on" : "OFF - OS_FileClose not found");
    }
    else logger->Info(MP_LN ": CheckDataNotCorrupt not found - save guard off");
    int missing = 0;
    if(!Sym(FindPlayerPed, "_Z13FindPlayerPedv", missing)) { logger->Error(MP_LN ": FindPlayerPed not found - this " MP_LIB " is not supported, MP stays off"); return false; }
    Sym(FindPlayerVehicle, "_Z17FindPlayerVehiclev", missing);
    Sym(PadGetPad, "_ZN4CPad6GetPadEi", missing);   // 5.02.96: joystick + aim sync
    Sym(PadWalkLR, "_ZN4CPad19GetPedWalkLeftRightEv", missing);
    Sym(PadWalkUD, "_ZN4CPad16GetPedWalkUpDownEv", missing);
    Sym(PadTarget, "_ZN4CPad9GetTargetEv", missing);
    Sym(GetPedRef, "_ZN6CPools9GetPedRefEP4CPed", missing);
    Sym(GetPed, "_ZN6CPools6GetPedEi", missing);
    Sym(PedTeleport, "_ZN4CPed8TeleportE7CVector", missing);
    Sym(PedSetModelIndex, "_ZN4CPed13SetModelIndexEj", missing);   // 4.13.40
#ifndef MP_G3
    Sym(PedDress, "_ZN4CPed5DressEv", missing);                     // 5.02.83: safe class skin change
#endif
    PedDeleteRwObject = (decltype(PedDeleteRwObject))aml->GetSym(s_hGame, "_ZN4CPed14DeleteRwObjectEv");
    if(!PedDeleteRwObject) Sym(PedDeleteRwObject, "_ZN7CEntity14DeleteRwObjectEv", missing);
    s_pModelInfoPtrs = (void**)aml->GetSym(s_hGame, "_ZN10CModelInfo16ms_modelInfoPtrsE");
    memset(s_PlayerTeam, VCMP_TEAM_NONE, sizeof(s_PlayerTeam));
    Sym(SetHeading, "_ZN10CPlaceable10SetHeadingEf", missing);
#ifdef MP_G3
    Sym(SetHelpMessage, "_ZN4CHud14SetHelpMessageEPtb", missing);   // 5.02.86: (text, quick) in GTA III
#else
    Sym(SetHelpMessage, "_ZN4CHud14SetHelpMessageEPtbbb", missing);
#endif
    Sym(FontSetScale, "_ZN5CFont8SetScaleEff", missing);
    Sym(FontSetColor, "_ZN5CFont8SetColorE5CRGBA", missing);
    Sym(FontSetDropColor, "_ZN5CFont12SetDropColorE5CRGBA", missing);
    Sym(FontSetDropShadow, "_ZN5CFont21SetDropShadowPositionEs", missing);
    FontSetAlphaFade = (decltype(FontSetAlphaFade))aml->GetSym(s_hGame, "_ZN5CFont12SetAlphaFadeEf");   // optional
    Sym(FontSetStyle, "_ZN5CFont12SetFontStyleEs", missing);
    Sym(FontSetJustifyOn, "_ZN5CFont12SetJustifyOnEv", missing);
    Sym(FontSetCentreOn, "_ZN5CFont11SetCentreOnEv", missing);
    Sym(FontSetCentreOff, "_ZN5CFont12SetCentreOffEv", missing);
    Sym(FontSetRightOn, "_ZN5CFont17SetRightJustifyOnEv", missing);
    Sym(FontSetRightOff, "_ZN5CFont18SetRightJustifyOffEv", missing);
    Sym(FontSetCentreSize, "_ZN5CFont13SetCentreSizeEf", missing);
    FontSetBgOff = (decltype(FontSetBgOff))aml->GetSym(s_hGame, "_ZN5CFont16SetBackgroundOffEv");   // 5.02.86: the real name
    if(!FontSetBgOff) Sym(FontSetBgOff, "_ZN5CFont15SetBackgroundOffEv", missing);
    Sym(FontPrint, "_ZN5CFont11PrintStringEffPt", missing);
    {   // 4.13.64: optional (chat / name tag box widths) - not counted as missing
        static const char* const kW[] = { "_ZN5CFont14GetStringWidthEPtbb", "_ZN5CFont14GetStringWidthEPtb", "_ZN5CFont14GetStringWidthEPth", "_ZN5CFont14GetStringWidthEPt" };
        for(const char* n : kW) if(!FontGetStringWidth) FontGetStringWidth = (float (*)(uint16_t*, bool, bool))aml->GetSym(s_hGame, n);
    }
    Sym(CalcScreenCoors, "_ZN7CSprite15CalcScreenCoorsERK5RwV3dPS0_PfS4_b", missing);
    Sym(ScreenW, "_Z17OS_ScreenGetWidthv", missing);
    Sym(ScreenH, "_Z18OS_ScreenGetHeightv", missing);
    Sym(SetCoordBlip, "_ZN6CRadar12SetCoordBlipE9eBlipType7CVectorj12eBlipDisplay", missing);
    Sym(SetEntityBlip, "_ZN6CRadar13SetEntityBlipE9eBlipTypeij12eBlipDisplay", missing);
    Sym(ChangeBlipScale, "_ZN6CRadar15ChangeBlipScaleEii", missing);
    Sym(ClearBlip, "_ZN6CRadar9ClearBlipEi", missing);
    { int opt = 0; Sym(ChangeBlipColour, "_ZN6CRadar16ChangeBlipColourEij", opt); Sym(ChangeBlipBrightness, "_ZN6CRadar20ChangeBlipBrightnessEii", opt); }   // 5.00.04 (optional)
    Sym(DrawRect, "_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA", missing);
    Sym(SpriteDraw, "_ZN9CSprite2d4DrawERK5CRectRK5CRGBA", missing);
    Sym(RwImageCreate, "_Z13RwImageCreateiii", missing);
    Sym(RwImageAllocatePixels, "_Z21RwImageAllocatePixelsP7RwImage", missing);
    Sym(RwImageDestroy, "_Z14RwImageDestroyP7RwImage", missing);
    Sym(RwImageFindRasterFormat, "_Z23RwImageFindRasterFormatP7RwImageiPiS1_S1_S1_", missing);
    Sym(RwRasterCreate, "_Z14RwRasterCreateiiii", missing);
    Sym(RwRasterSetFromImage, "_Z20RwRasterSetFromImageP8RwRasterP7RwImage", missing);
    Sym(RwTextureCreate, "_Z15RwTextureCreateP8RwRaster", missing);
    Sym(RwRenderStateSet, "_Z16RwRenderStateSet13RwRenderStatePv", missing);
    Sym(AddLight, "_ZN12CPointLights8AddLightEh7CVectorS0_ffffhb", missing);
    Sym(GetWeaponInfo, "_ZN11CWeaponInfo13GetWeaponInfoE11eWeaponType", missing);
#ifdef MP_G3
    Sym(AddTrace, "_ZN13CBulletTraces8AddTraceEP7CVectorS1_", missing);   // 5.02.86: (start, end) in GTA III
    // GTA III has no interiors (no CGame::currArea): area 0 everywhere; no CPed::Dress (SetModelIndex adds the idle anim)
#else
    Sym(AddTrace, "_ZN13CBulletTraces8AddTraceEP7CVectorS1_iP7CEntity", missing);
    Sym(pCurrArea, "_ZN5CGame8currAreaE", missing);
#endif
    Sym(pOnMissionFlag, "_ZN11CTheScripts14OnAMissionFlagE", missing);
    Sym(pScriptSpace, "_ZN11CTheScripts11ScriptSpaceE", missing);
    Sym(pCutsceneRunning, "_ZN12CCutsceneMgr10ms_runningE", missing);
    Sym(ProcessOneCommand, "_ZN14CRunningScript17ProcessOneCommandEv", missing);
    Sym(GetVehicleRef, "_ZN6CPools13GetVehicleRefEP8CVehicle", missing);
    Sym(GetVehicle, "_ZN6CPools10GetVehicleEi", missing);
    Sym(PointerGetButton, "_Z20LIB_PointerGetButtonii", missing);
    Sym(PointerGetCoords, "_Z25LIB_PointerGetCoordinatesiPiS_Pf", missing);
    {   // CEntity::Teleport is virtual (CAutomobile / CBike / CBoat each have their own): find its vtable slot
        void** vt = (void**)aml->GetSym(s_hGame, "_ZTV11CAutomobile");
        uintptr_t fn = (uintptr_t)aml->GetSym(s_hGame, "_ZN11CAutomobile8TeleportE7CVector");
        if(vt && fn) for(int i = 2; i < 80; ++i) if(((uintptr_t)vt[i] & ~(uintptr_t)1) == (fn & ~(uintptr_t)1)) { s_nTeleportSlot = i - 2; break; }
        logger->Info(MP_LN ": vehicle Teleport vtable slot %d", s_nTeleportSlot);
    }
    if(!aml->GetSym(s_hGame, "_ZN5CGame7ProcessEv")) { logger->Error(MP_LN ": CGame::Process not found - MP stays off"); return false; }
    if(!GetPed || !GetVehicle) { logger->Error(MP_LN ": CPools::GetPed / GetVehicle not found - MP stays off"); return false; }

    LoadSettings();
    const bool scripts = InitScripts();
    logger->Info(MP_LN ": script commands %s", scripts ? "on" : "OFF - MP " MP_GNAME " needs them, multiplayer stays off");
    if(!scripts) return false;
    memset(&s_Shot, 0, sizeof(s_Shot));
    HOOKSYM(VC_CGame_Process, s_hGame, "_ZN5CGame7ProcessEv");
    if(aml->GetSym(s_hGame, "_ZN4CHud4DrawEv")) HOOKSYM(VC_CHud_Draw, s_hGame, "_ZN4CHud4DrawEv");
#ifdef MP_G3
    G3UiStart();   // 5.02.86
    {   // 5.02.88: internet lobby + relay, so GTA III sees and joins the 24/7 GTA III server by itself
        char bf[640]; snprintf(bf, sizeof(bf), "%s/broker3.txt", s_szDataDir);   // 5.02.91: broker.txt = SA, broker2.txt = VC, broker3.txt = GTA III
        G3WriteIfMissing(bf, kG3BrokerTxt, "[Asia]");   // GTA III's own file (3asia.duckdns.org + public=1)
        { char rf[640]; snprintf(rf, sizeof(rf), "%s/regions.txt", s_szDataDir); G3WriteIfMissing(rf, kG3RegionsTxt, "[Asia]"); }
        for(const char* tn : { "title3.png", "title_logo_connected3.png" })   // 5.02.92: GTA III's gold titles
        {
            char tp[640]; snprintf(tp, sizeof(tp), "%s/%s", s_szDataDir, tn);
            struct stat st; if(stat(tp, &st) == 0 && st.st_size > 0) continue;
            if(FILE* f = fopen(tp, "wb")) { fwrite(kG3TitlePng, 1, sizeof(kG3TitlePng), f); fclose(f); }
        }
        Online::SetRegionPrefs(REGION_ASIA, true);
        Online::SetWatchPublic(true);   // 5.02.90: the 24/7 GTA III server is on the public lobby: always read it
        Online::Start(bf);
    }
#endif
    // 4.13.37: bullet / projectile / explosion / fire sync (each one only when the game has the function)
    int hooks = 0;
    auto H = [&](const char* sym) { bool ok = aml->GetSym(s_hGame, sym) != 0; if(!ok) logger->Info(MP_LN ": %s not found (that sync is off)", sym); else ++hooks; return ok; };
    if(H("_ZN7CWeapon14DoBulletImpactEP7CEntityS1_P7CVectorS3_P9CColPoint9CVector2D")) HOOKSYM(VC_DoBulletImpact, s_hGame, "_ZN7CWeapon14DoBulletImpactEP7CEntityS1_P7CVectorS3_P9CColPoint9CVector2D");
    if(H("_ZN15CProjectileInfo13AddProjectileEP7CEntity11eWeaponType7CVectorf")) HOOKSYM(VC_AddProjectile, s_hGame, "_ZN15CProjectileInfo13AddProjectileEP7CEntity11eWeaponType7CVectorf");
    if(H(MP_EXP_SYM)) HOOKSYM(VC_AddExplosion, s_hGame, MP_EXP_SYM);
    if(H("_ZN12CFireManager9StartFireE7CVectorfh")) HOOKSYM(VC_StartFirePos, s_hGame, "_ZN12CFireManager9StartFireE7CVectorfh");
    if(H("_ZN12CFireManager9StartFireEP7CEntityS1_fh")) HOOKSYM(VC_StartFireEnt, s_hGame, "_ZN12CFireManager9StartFireEP7CEntityS1_fh");
    logger->Info(MP_LN ": MP " MP_GNAME " layer on (%d game functions missing, %d/5 sync hooks), %d missions / %d cutscenes known, %d hospital safe zones",
                 missing, hooks, g_VCMissionCount, g_VCCutsceneCount, MP_ZONE_COUNT);
    return true;
}
} // namespace VC
