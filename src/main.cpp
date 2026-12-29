// MP - multiplayer for GTA San Andreas Mobile (AML mod)
// Players meet and play together in the same game world: real-time movement, animations,
// combat, chat, name tags, kill feed and radar icons. Builds as libMP32.so / libMP64.so.
#include "../imgui/imgui_internal.h"   // 3.53: gamepad navigation (NavWindow / NavRectRel)
#include <dlfcn.h>
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <sys/stat.h>
#include <string.h>
#include <float.h>
#include <math.h>
#include <mutex>
#include <time.h>
#include <sys/uio.h>
#include <sys/syscall.h>
#include <errno.h>
#include <unistd.h>
#include <atomic>
#include <vector>
#include <exception>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include "mp.h"
#include "game/game.h"
#include "game/scriptguard.h"
#include "game/surfaceguard.h"
#include "game/modscan.h"
#include "game/screenguard.h"   // 4.12.2
#include "tyfmc.h"               // 4.12.7: files/TYFMC/MP + files/TYFMC/TYFMC.MP.ini
#include "ui/neonpaint.h"
#include "game/mobilesettings.h"   // 5.01.11
#include "ui/hud.h"
#include "ui/floatmenu.h"
#include "ui/vkeyboard.h"
#include "../imgui/rw_glue.h"
#include "net/server.h"

// 4.12.7: the config is files/TYFMC/TYFMC.MP.ini (the old configs/net.thirtyfox.mp.ini is moved there)
TYFMC_MODCFG(net.thirtyfox.mp, MP Multiplayer, 5.02.97, JebetrexxMC, MP, net.thirtyfox.mp)   // 5.02.33: the real version in crash logs (it said 5.01.00 since 5.01)
// 4.13.36: no NEEDGAME(com.rockstargames.gtasa) - AML would refuse libMP in GTA Vice City. OnModLoad starts the
// San Andreas code only when libGTASA.so is there, and the Vice City layer (src/vc/) when libGTAVC.so is.

// Globals used by the embedded RenderWare ImGui backend
uintptr_t pGameLib = 0;
void*     pGameHandle = nullptr;
RwReal*   nearScreenZ = nullptr;
RwReal*   recipNearClip = nullptr;
void    (*SetScissorRect)(float*) = nullptr;
void InitRenderWareFunctions();

static bool s_bRWReady = false;
static std::atomic<int> s_nClearMouse{0};
static std::atomic<bool> s_bPadCursor{false};   // 3.39.2: controller cursor on (the game gets no pad / touch)
static std::atomic<bool> s_bPadNav{false};      // 3.53: controller navigates MP's screens (focus highlight, A = press)
static void PadTick();
static int  s_nMouseFinger = -1;

// ---- 2.22: touch -> ImGui input goes through a queue ------------------------------------
// AND_TouchEvent runs on Android's Java/UI thread, the HUD renders on the game thread. Up to
// 2.21 the touch hook pushed ImGui input events and walked ImGui's window list straight from
// the touch thread while the game thread was inside NewFrame()/Render(). Both sides resize the
// same ImVector at the same time -> heap corruption -> random SIGSEGVs, often reported inside
// libart.so (the Java thread is the one that trips over the damage). It also dropped or
// reordered mouse-position events, so a tap could land at the OLD position (the chat box) -
// "anywhere I press opens the chat". Now: the touch thread only queues, the game thread applies.
enum { TQ_POS, TQ_DOWN, TQ_UP, TQ_CLEAR };
struct TouchQ { int kind; float x, y; };
static std::mutex          s_TouchQMx;
static std::vector<TouchQ> s_TouchQ;
static std::recursive_mutex s_DispatchMx;   // DispatchTouch: hook thread + polled fallback
static inline void QueueIO(int kind, float x = 0, float y = 0)
{
    std::lock_guard<std::mutex> lk(s_TouchQMx);
    if(s_TouchQ.size() > 512) s_TouchQ.erase(s_TouchQ.begin(), s_TouchQ.begin() + 256);
    s_TouchQ.push_back({ kind, x, y });
}
static void DrainIO()   // game thread, before ImGui::NewFrame()
{
    static std::vector<TouchQ> q;
    { std::lock_guard<std::mutex> lk(s_TouchQMx); q.swap(s_TouchQ); }
    if(q.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    for(const TouchQ& e : q)
    {
        switch(e.kind)
        {
            case TQ_POS:   io.AddMousePosEvent(e.x, e.y); break;
            case TQ_DOWN:  io.AddMouseButtonEvent(0, true); break;
            case TQ_UP:    io.AddMouseButtonEvent(0, false); break;
            case TQ_CLEAR: io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); break;
        }
    }
    q.clear();
}
static bool s_bIgnoredFinger[16] = { false };

#define TOUCH_RELEASE 1
#define TOUCH_PUSH    2
#define TOUCH_MOVE    3
#define TOUCH_POINTER_UP 4
static void PollTouches();
static int  (*LIB_PointerGetButton)(int, int) = nullptr;
static int  (*LIB_PointerGetCoordinates)(int, int*, int*, float*) = nullptr;
static void MapTouch(int& x, int& y);

// ---- Game logic tick ------------------------------------------------------------------
static void JPatchGuardSetup();
DECL_HOOKv(CGame_Process)
{
    JPatchGuardSetup();   // 4.13.8 (normally done in OnAllModsLoaded already)
    { static int n = 0; if(n < 120 && ++n == 120) ScriptGuard::InitKeyGuard(pGameHandle); }   // 5.02.15: 2 s in, every mod has hooked
    CGame_Process();
    ScriptGuard::Tick();   // 3.21.3
    SurfaceGuard::Tick();   // 5.02.66
    MP::Process();
}

// 4.13.7: JPatch's idle camera (hooked CCam::Process) reads touch widget #175 with no null check
DECL_HOOKv(CCamera_Process, void* self)
{
    Game::IdleCamGuard(true);
    CCamera_Process(self);
    Game::IdleCamGuard(false);
}

// 4.13.8: the 4.13.7 guard used the game's m_pWidgets symbol, the crash went on. Now MP looks at JPatch
// 1.10.2.1 itself (research/libJPatch.so): its CCam::Process hook (+0x1A558) reads the widget list pointer
// it keeps at +0x5EAA8 and calls a virtual on entry 175 (+0x2BC) without a null check (crash +0x1A5A4).
// JPatch's own "original CCam::Process" is at +0xFB330. MP hooks CCam::Process on top of JPatch (after
// all mods loaded); when JPatch's widget #175 (or its list) is empty - right after Resume / Start / Load
// game, behind the Multiplayer screens - that one frame goes straight to JPatch's original (the game's
// camera code, JPatch's idle camera skipped), every other frame runs through JPatch as before. Only used
// when JPatch's code matches 1.10.2.1 byte for byte; JPatch's file is not changed.
#ifdef AML32
static const uint8_t kJPatchIdleSig[] = {   // libJPatch.so 1.10.2.1 +0x1A558 .. +0x1A5B2
    0xF0, 0xB5, 0x03, 0xAF, 0x2D, 0xE9, 0x00, 0x0F, 0x89, 0xB0, 0x80, 0x46, 0xCC, 0x48, 0xCD, 0x49, 0x78, 0x44, 0x79, 0x44,
    0x05, 0x68, 0x08, 0x68, 0xCB, 0x4C, 0x29, 0x68, 0x08, 0x91, 0x7C, 0x44, 0xD0, 0xF8, 0x00, 0xB0, 0x47, 0xF2, 0x30, 0x50,
    0x21, 0x68, 0x58, 0x44, 0x81, 0x42, 0x84, 0xBF, 0x00, 0x21, 0x21, 0x60, 0xC5, 0x4E, 0x7E, 0x44, 0x31, 0x68, 0x81, 0x42,
    0x84, 0xBF, 0x00, 0x20, 0x30, 0x60, 0xC3, 0x48, 0x78, 0x44, 0x00, 0x68, 0xD0, 0xF8, 0xBC, 0x02, 0x01, 0x68, 0x0A, 0x6D,
    0x00, 0x21, 0xCD, 0xE9, 0x05, 0x11, 0x05, 0xA9, 0x90, 0x47 };
static uintptr_t s_pJPatchWidgets = 0;   // &JPatch's widget list pointer
static uintptr_t s_pJPatchOrig = 0;      // &JPatch's original CCam::Process
static int s_nJPatchSkips = 0;
static uint32_t ThumbPcRelTarget(uintptr_t lib, uint32_t ldrAt, uint32_t addPcAt)
{   // "ldr rX, [pc, #imm8*4]" (16-bit) ... "add rX, pc"
    const uint16_t ld = *(const uint16_t*)(lib + ldrAt);
    if((ld & 0xF800) != 0x4800) return 0;
    const uint32_t lit = *(const uint32_t*)(lib + ((ldrAt + 4) & ~3u) + (ld & 0xFF) * 4);
    return lit + addPcAt + 4;
}
DECL_HOOKv(CCam_Process, void* self)
{
    if(s_pJPatchWidgets && s_pJPatchOrig)
    {
        void** w = *(void***)s_pJPatchWidgets;
        auto orig = *(void(**)(void*))s_pJPatchOrig;
        if((!w || !w[0x2BC / 4]) && orig)
        {
            if(s_nJPatchSkips++ < 3) logger->Info("JPatch guard: touch widget #175 is empty - JPatch's idle camera skipped this frame (no crash)");
            orig(self);
            return;
        }
    }
    CCam_Process(self);
}
#endif

// ---- 2D render: our whole HUD + floating menu ------------------------------------------
static void NeonLoadingFn(void*) { MP::NeonPaintLoading(); }   // 5.02.64
static uint64_t s_nNeonMenuPassMs = 0;   // 4.13.23: the last MobileMenu::Render that drew MP's frame
// 4.13.25: the touch (Java) thread only reads this flag. 4.13.23 called MP::NeonCoversGameMenu() there, which reads the
// game's menu stack and the player ped from the wrong thread.
static std::atomic<uint64_t> s_nNeonCoverMs{0};
static inline bool NeonCoverRecent() { const uint64_t t = s_nNeonCoverMs.load(); return t && MP_NowMs() - t < 400; }
static uint64_t s_nR2dMs = 0;   // 4.13.51: the last frame the game's 2D pass drew MP's HUD
DECL_HOOKv(Render2dStuff)
{
    Render2dStuff();
    if(!s_bRWReady) { InitRenderWareFunctions(); s_bRWReady = true; }
    // 4.13.23: while the neon title menu replaces the game's menu, MP's frame is drawn from MobileMenu::Render
    // (the game's menu pass, after Render2dStuff), like PCMenu does: one frame, nothing of the game's menu on top
    if(MP_NowMs() - s_nNeonMenuPassMs < 250 && MP::NeonNativeTitle()) return;   // 4.13.28: no ImGui on the title
    s_nR2dMs = MP_NowMs();   // 4.13.51
    if(HUD::IsInitialised()) { PollTouches(); PadTick(); DrainIO(); }   // 3.39.2: + controller
    HUD::Render();
    if(MP::MenuMpBlack() && MP::NeonLoadingWanted()) HUD::GuardedNative("neon loading", NeonLoadingFn, nullptr);   // 5.02.64: the countdown
    int cm = s_nClearMouse.load();
    if(cm > 0 && s_nClearMouse.compare_exchange_strong(cm, cm - 1) && cm == 1) QueueIO(TQ_CLEAR);
}

// ---- 4.13.4: the loading screen of a main menu Multiplayer load = MP's launcher-styled panel ----------
static float* s_pPercentLoaded = nullptr;
static bool   s_bMpLoaded = false;   // OnModLoad got through (MP is on)
static bool   s_bMpSplashDrawn = false;
DECL_HOOKv(LS_RenderSplash)
{
    s_bMpSplashDrawn = false;
    if(MP::MenuMpLoading() && !MP::PCMenuLoadingActive())   // 4.13.12: PCMenu's PC loading screen wins when it is on
    {   // 4.13.5: tapping Multiplayer on the title menu = no in-game frame yet (Render2dStuff never ran),
        // so RenderWare + MP's UI are set up right here; before, the game's own splash showed instead
        if(!s_bRWReady) { InitRenderWareFunctions(); s_bRWReady = true; }
        float pct = s_pPercentLoaded ? *s_pPercentLoaded : 0.0f;
        if(!(pct >= 0.0f && pct <= 100.0f)) pct = 0.0f;
        // 5.02.64: a join from the neon menu keeps the neon loading screen (it was the neon cover, then MP's ImGui
        // loading screen here, then the neon cover again after the load)
        if(MP::NeonLoadingWanted() && HUD::GuardedNative("neon loading", NeonLoadingFn, nullptr)) { s_bMpSplashDrawn = true; return; }
        if(HUD::RenderLoading(pct)) { s_bMpSplashDrawn = true; return; }
    }
    LS_RenderSplash();
}
// 4.13.9: the game's menu update (runs while the menu is up, CGame::Process does not)
// 5.01.10: PCMenu's method. While the neon title menu covers the game's menu, the real finger is read from the game's
// `pointers` table BEFORE the stock MobileMenu::Update, the table is blinded for that call (no finger, coordinates far
// off the screen) and put back after it. So the game's hidden buttons under the neon menu can't be tapped any more and
// the neon buttons get the finger even when MP's HUD is not up yet on the title (the touch hook skipped every touch).
static uint8_t* s_pPointers = nullptr; static bool s_bPointersLooked = false;
// 5.02.99: all 4 finger slots are blinded (was 0 and 1): the neon menu reads slots 0..3 since 5.02.74, so a finger in
// slot 2 / 3 tapped BROWSE SERVERS / NEW GAME / LOAD GAME on the neon menu AND the game's hidden title button under it
// (Start / Resume) - the game loaded straight into play instead of opening the server list or the Game page
enum { kNeonMaskSlots = 4 };
static uint32_t s_SavedPtr[kNeonMaskSlots][3]; static int s_SavedPtrXY[kNeonMaskSlots][2]; static bool s_bPtrMasked[kNeonMaskSlots] = { false, false, false, false };
static bool s_bNeonPrevDown = false;
// 5.02.74: the neon title buttons could not be tapped on some phones (Red Magic 10S Pro ...). Only pointer slot 0 was read:
// the shoulder triggers / game-space overlays hold slot 0, the real finger lands in slot 1+ and was never seen. Every slot
// is read now (the finger that went down first is followed), and when the game's pointers table never sees a finger
// the touch hook sent (or the game has no LIB_Pointer* functions), the hook's touches drive the neon menu instead.
static int  s_nNeonPtrFinger = -1;
// 5.02.75: Red Magic 10S Pro (Game Space on or off): the neon buttons still could not be tapped. Two holes in 5.02.74:
//  - the touch hook returned before the neon branch while MP's HUD was not up yet (the title, before the first
//    in-game frame), so the hook never saw a finger there and its fallback could never turn on
//  - a pointer slot that stays "down" (a shoulder trigger / overlay / phantom pointer) kept the table looking alive
//    (the fallback never turned on) and was followed instead of the real finger
// Now the touch hook (Android's own per-finger events, upstream of the pointers table) drives the neon menu. The
// pointers table only takes over when the hook never reports a press the table saw (the hook is not reached on this
// game build), and its slots go by the newest press; a slot already held when the menu showed is ignored.
enum { NEON_SRC_UNKNOWN = 0, NEON_SRC_HOOK = 1, NEON_SRC_POINTERS = 2 };
static std::atomic<int> s_nNeonSrc{NEON_SRC_UNKNOWN};
static std::atomic<uint64_t> s_nNeonHookPushMs{0};
static uint64_t s_nNeonPtrPressMs = 0; static int s_nNeonPtrPressX = -1, s_nNeonPtrPressY = -1;
static int  s_nNeonSlotPrev[4] = { 0, 0, 0, 0 }; static bool s_bNeonSlotStale[4] = { false, false, false, false };
static inline bool NeonPtrsUsable() { return LIB_PointerGetButton && LIB_PointerGetCoordinates; }
static inline bool NeonHookFeeds() { return s_nNeonSrc.load() != NEON_SRC_POINTERS || !NeonPtrsUsable(); }
static int  s_nNeonPrevSt = 0, s_nNeonPrevX = -1, s_nNeonPrevY = -1; static bool s_bNeonPrevFrame = false;   // 5.02.47: quick taps between two frames
static const int kPtrStride = BYBIT(0x70, 0x78), kPtrX = 0x0C, kPtrOff = -30000;
static void NeonMaskPointers()
{
    for(int p = 0; p < kNeonMaskSlots; ++p)
    {
        s_bPtrMasked[p] = false;
        if(!s_pPointers) continue;
        volatile uint32_t* w = (volatile uint32_t*)(s_pPointers + (size_t)p * kPtrStride);
        volatile int* xy = (volatile int*)(s_pPointers + (size_t)p * kPtrStride + kPtrX);
        for(int b = 0; b < 3; ++b) { s_SavedPtr[p][b] = w[b]; w[b] = 0; }
        s_SavedPtrXY[p][0] = xy[0]; s_SavedPtrXY[p][1] = xy[1]; xy[0] = kPtrOff; xy[1] = kPtrOff;
        s_bPtrMasked[p] = true;
    }
}
static void NeonUnmaskPointers()
{
    for(int p = 0; p < kNeonMaskSlots; ++p)
    {
        if(!s_bPtrMasked[p]) continue;
        volatile uint32_t* w = (volatile uint32_t*)(s_pPointers + (size_t)p * kPtrStride);
        volatile int* xy = (volatile int*)(s_pPointers + (size_t)p * kPtrStride + kPtrX);
        for(int b = 0; b < 3; ++b) if(w[b] == 0) w[b] = s_SavedPtr[p][b];   // keep an event the input thread wrote meanwhile
        if(xy[0] == kPtrOff) xy[0] = s_SavedPtrXY[p][0];
        if(xy[1] == kPtrOff) xy[1] = s_SavedPtrXY[p][1];
        s_bPtrMasked[p] = false;
    }
}
static void NeonPadPoll();   // 5.01.11 (below, with the controller code)
DECL_HOOKv(MobileMenu_Update, void* self)
{
    const bool neon = NeonCoverRecent() && LIB_PointerGetButton && LIB_PointerGetCoordinates;
    bool down = false; int tx = 0, ty = 0, st = 0;
    if(neon)
    {
        if(!s_bPointersLooked)
        {
            s_bPointersLooked = true;
            s_pPointers = (uint8_t*)aml->GetSym(aml->GetLibHandle("libGTASA.so"), "pointers");
            logger->Info("5.01.10: neon menu touches like PCMenu (game pointers table %s)", s_pPointers ? "found - the game's menu under it is blinded" : "MISSING - the game's menu may still get taps");
        }
        // 5.02.74: every pointer slot (0..3), not only slot 0. 5.02.75: the newest press wins, stale slots are skipped
        int sts[4]; bool dn[4], edge[4]; int pick = -1, edgeAt = -1;
        for(int f = 0; f < 4; ++f)
        {
            sts[f] = LIB_PointerGetButton(f, 0);
            dn[f] = (sts[f] == 2 || sts[f] == 3);
            const bool was = (s_nNeonSlotPrev[f] == 2 || s_nNeonSlotPrev[f] == 3);
            if(!s_bNeonPrevFrame) s_bNeonSlotStale[f] = dn[f];   // held before the neon menu showed: not a tap
            else if(!dn[f]) s_bNeonSlotStale[f] = false;
            edge[f] = s_bNeonPrevFrame && dn[f] && !was;
            if(edge[f] && edgeAt < 0) edgeAt = f;
            s_nNeonSlotPrev[f] = sts[f];
        }
        if(edgeAt >= 0) { pick = edgeAt; if(s_bNeonPrevDown && edgeAt != s_nNeonPtrFinger) s_bNeonPrevDown = false; }   // a new finger = a new press
        else if(s_nNeonPtrFinger >= 0 && dn[s_nNeonPtrFinger]) pick = s_nNeonPtrFinger;
        else if(s_bNeonPrevDown && s_nNeonPtrFinger >= 0) pick = s_nNeonPtrFinger;   // its release
        else for(int f = 0; f < 4; ++f) if(dn[f] && !s_bNeonSlotStale[f]) { pick = f; break; }
        if(pick < 0) { pick = 0; for(int f = 0; f < 4; ++f) if(sts[f] == 1) { pick = f; break; } }
        st = sts[pick];
        down = dn[pick] && !s_bNeonSlotStale[pick];
        float pr = 0; LIB_PointerGetCoordinates(pick, &tx, &ty, &pr); MapTouch(tx, ty);
        if(down) s_nNeonPtrFinger = pick;
        NeonMaskPointers();
    }
    MobileMenu_Update(self);
    if(neon)
    {
        NeonUnmaskPointers();
        const bool ptrFeeds = (s_nNeonSrc.load() == NEON_SRC_POINTERS);
        bool press = false;
        if(down && !s_bNeonPrevDown) { press = true; if(ptrFeeds) MP::NeonTouch(1, 0, (float)tx, (float)ty); }
        else if(down) { if(ptrFeeds) MP::NeonTouch(2, 0, (float)tx, (float)ty); }
        else if(s_bNeonPrevDown) { if(ptrFeeds) MP::NeonTouch(3, 0, (float)tx, (float)ty); }
        else if(st == 1 && s_bNeonPrevFrame && (s_nNeonPrevSt != 1 || abs(tx - s_nNeonPrevX) > 2 || abs(ty - s_nNeonPrevY) > 2))
        {   // 5.02.47: a quick tap went down and up between two menu frames (slow frames while the menu music,
            // the backgrounds or the Lua scripts load): the finger was never seen down, so the tap was lost.
            // The pointer says "just released" at a new spot: it is a full tap there.
            press = true;
            if(ptrFeeds) { MP::NeonTouch(1, 0, (float)tx, (float)ty); MP::NeonTouch(3, 0, (float)tx, (float)ty); }
        }
        if(press && s_nNeonSrc.load() == NEON_SRC_UNKNOWN && !s_nNeonPtrPressMs) { s_nNeonPtrPressMs = MP_NowMs(); s_nNeonPtrPressX = tx; s_nNeonPtrPressY = ty; }
        if(!down && s_bNeonPrevDown) s_nNeonPtrFinger = -1;
        s_bNeonPrevDown = down; s_nNeonPrevSt = st; s_nNeonPrevX = tx; s_nNeonPrevY = ty;
    }
    else if(s_bNeonPrevDown) { s_bNeonPrevDown = false; if(s_nNeonSrc.load() == NEON_SRC_POINTERS) MP::NeonTouch(3, 0, -1, -1); }
    if(neon && s_nNeonPtrPressMs && s_nNeonSrc.load() == NEON_SRC_UNKNOWN && MP_NowMs() - s_nNeonPtrPressMs > 300)
    {   // 5.02.75: the pointers table saw a press 300 ms ago. A hook press around it = the hook works (it already
        // fed the menu); none = the touch hook is not reached on this game build: the table feeds the menu from now on
        const uint64_t hp = s_nNeonHookPushMs.load(), pp = s_nNeonPtrPressMs;
        if(hp && hp + 500 >= pp) s_nNeonSrc = NEON_SRC_HOOK;
        else
        {
            s_nNeonSrc = NEON_SRC_POINTERS;
            logger->Info("5.02.75: neon menu - the touch hook never saw the finger, touches now come from the game's pointers table");
            MP::NeonTouch(1, 98, (float)s_nNeonPtrPressX, (float)s_nNeonPtrPressY); MP::NeonTouch(3, 98, (float)s_nNeonPtrPressX, (float)s_nNeonPtrPressY);   // the tap that was lost
            if(s_bNeonPrevDown) MP::NeonTouch(1, 0, (float)s_nNeonPrevX, (float)s_nNeonPrevY);   // still held: keep following it
        }
        s_nNeonPtrPressMs = 0;
    }
    s_bNeonPrevFrame = neon;   // 5.02.47: a stale "released" from before the neon menu showed is not a tap
    if(neon) NeonPadPoll();   // 5.01.11: the controller drives the neon title menu
    MP::NeonMenuTick();   // 4.13.28: the tapped title menu action
    MP::MenuMpMenuTick();
}
// 4.13.23: the neon title menu replaces the game's title menu: the game's menu is not drawn under / over it
static int s_nMenuRenderSkips = 0;
// 4.13.35: MP's parts of this hook run under the title crash guard (HUD::GuardedNative). 4.13.34 closed the game on
// the first title frame for some players (mp_log.txt stopped right after "slot hook on"); now a crash there is caught
// and logged, the neon menu is turned off for the run and the [Multiplayer] button (ImGui, like 4.13.20) is shown.
static int s_nPaintWant = 0, s_nMenuRenderCalls = 0;
static void NeonWantFn(void*)  { s_nPaintWant = MP::NeonPaintWanted(); }
static void NeonPaintFn(void*) { MP::NeonPaintMenu(s_nPaintWant); }
DECL_HOOKv(MobileMenu_Render, void* self)
{
    int paint = 0;
    // 5.02.80: the neon Browse page paints server pictures (HUD::Texture -> RwImageCreate...): the RenderWare
    // pointers must be resolved first, the title has no Render2dStuff pass to do it (that crash turned the neon
    // menu off and showed the game's own menu when Browse servers was tapped)
    if(!s_bRWReady) { InitRenderWareFunctions(); s_bRWReady = true; }
    if(!HUD::TitleMenuBroken())
    {
        if(s_nMenuRenderCalls < 2) logger->Info("Neon menu: MobileMenu::Render frame %d (checking the title menu)", s_nMenuRenderCalls + 1);
        if(HUD::GuardedNative("neon check + textures", NeonWantFn, nullptr)) paint = s_nPaintWant;
        if(s_nMenuRenderCalls < 2) { logger->Info("Neon menu: frame %d check done (paint %d)", s_nMenuRenderCalls + 1, paint); ++s_nMenuRenderCalls; }
    }
    if(paint == 1 || paint == 4) s_nNeonCoverMs = MP_NowMs();   // 5.01.14: + the loading cover
    MobileMenu_Render(self);
    if(paint && !HUD::TitleMenuBroken())
    {
        if(s_nMenuRenderSkips++ == 0) logger->Info("Neon menu: painted natively after the game's menu pass (mode %d)", paint);
        s_nNeonMenuPassMs = MP_NowMs();
        HUD::GuardedNative("neon paint", NeonPaintFn, nullptr);
    }
    else if(!paint && !HUD::TitleMenuBroken() && MP_NowMs() - s_nR2dMs > 200 && MP::TitleButtonWanted())
    {   // 4.13.51: the title menu has no 2D pass (Render2dStuff), so MP's ImGui frame (the [MultiPlayer] button) is
        // drawn here, after the game's menu, crash-guarded (HUD::RenderTitleMenu)
        static int s_nBtnFrames = 0;
        if(!s_bRWReady) { InitRenderWareFunctions(); s_bRWReady = true; }
        if(HUD::IsInitialised()) { PollTouches(); PadTick(); DrainIO(); }
        const bool ok = HUD::RenderTitleMenu();
        if(s_nBtnFrames++ == 0) logger->Info("Main menu: [MultiPlayer] button drawn from MobileMenu::Render (%s)", ok ? "ok" : "failed");
        int cm = s_nClearMouse.load();
        if(cm > 0 && s_nClearMouse.compare_exchange_strong(cm, cm - 1) && cm == 1) QueueIO(TQ_CLEAR);
    }
}
DECL_HOOKv(LS_RenderLoadingBar)
{
    if(s_bMpSplashDrawn && MP::MenuMpLoading()) return;   // our panel has its own bar
    LS_RenderLoadingBar();
}

// ---- Touch routing ----------------------------------------------------------------------
// The game reports: 1 = release, 2 = push, 3 = move, 4 = pointer-up (a finger lifted while
// another one is still down, e.g. while holding the movement joystick). v1.0 ignored type 4,
// so ImGui never saw the finger lift and taps on the MP / Chat bubbles never completed.
static uint64_t s_nLastAnyTouchMs = 0;
static uint64_t s_nLastHookTouchMs = 0;
static int      s_nTouchLogs = 0;
static bool     s_bScaleTouch = false;
static float    s_fTouchSX = 1.0f, s_fTouchSY = 1.0f;

static void MapTouch(int& x, int& y)
{
    int rw = Game::ScreenWidth(), rh = Game::ScreenHeight();
    // If the game renders below native resolution, touches arrive in device pixels.
    if(!s_bScaleTouch && (x > rw + 2 || y > rh + 2))
    {
        int dw = 0, dh = 0;
        aml->GetDisplaySize(&dw, &dh);
        if(dw < dh) { int t = dw; dw = dh; dh = t; }  // landscape
        if(dw > rw && dh > rh)
        {
            s_bScaleTouch = true;
            s_fTouchSX = (float)rw / dw; s_fTouchSY = (float)rh / dh;
            logger->Info("Touch scaling enabled: device %dx%d -> game %dx%d", dw, dh, rw, rh);
        }
    }
    if(s_bScaleTouch) { x = (int)(x * s_fTouchSX); y = (int)(y * s_fTouchSY); }
}

// 4.05.8: MP screens that cover the game: every new finger is MP's while one is open
static bool s_bGameFinger[16] = { false };   // the game saw this finger's press (it must get the release)
static inline bool MPScreenOwnsTouches()
{
    return FloatMenu::IsModal() || VKeyboard::IsOpen() || MP::AuthScreenShown() || MP::DealerShown() || MP::MenuMpBlack() || NeonCoverRecent();
}
// Routes one touch to MP's UI. Returns true if MP used it (the game must not see it).
static bool DispatchTouch(int type, int finger, int x, int y)
{
    std::lock_guard<std::recursive_mutex> lk(s_DispatchMx);
    const bool isRelease = (type == TOUCH_RELEASE || type == TOUCH_POINTER_UP);
    if(!NeonCoverRecent()) MP::NeonTouch(type == TOUCH_PUSH ? 1 : (isRelease ? 3 : 2), finger, (float)x, (float)y);   // 4.13.28 (5.01.10: the neon title reads the game's pointers, MobileMenu_Update)
    uint64_t now = MP_NowMs();

    // a finger that "never lifted" (lost event) must not block ImGui forever.
    // 4.05.5: it blocked every tap that came less than 1.5 s after the last touch, so when a release got
    // lost the player kept tapping the region icon (or any launcher button) and nothing ever happened.
    // Now a new press also frees it when it is the same finger again (its release was lost for sure) or
    // while the launcher / keyboard is open (one finger is all they need - the newest one wins).
    if(type == TOUCH_PUSH && s_nMouseFinger >= 0 &&
       (now - s_nLastAnyTouchMs > 1500 || finger == s_nMouseFinger || FloatMenu::IsModal() || VKeyboard::IsOpen()))
    {
        static int s_nStuckLogs = 0;
        if(s_nStuckLogs < 6) { ++s_nStuckLogs; logger->Info("4.05.6: finger %d never lifted - freed by the press of finger %d", s_nMouseFinger, finger); }
        if(s_nMouseFinger != finger && s_nMouseFinger < 16) s_bIgnoredFinger[s_nMouseFinger] = false;   // else the game HUD stayed blocked
        QueueIO(TQ_UP);
        s_nMouseFinger = -1;
    }
    s_nLastAnyTouchMs = now;

    // 1) floating buttons (MP MENU / CHAT) get first pick, independent of ImGui
    if(FloatMenu::OnTouch(isRelease ? TOUCH_RELEASE : type, finger, (float)x, (float)y))
    {
        s_bIgnoredFinger[finger] = !isRelease;
        if(isRelease && finger == s_nMouseFinger) { QueueIO(TQ_UP); s_nMouseFinger = -1; s_nClearMouse = 3; }
        return true;
    }

    // 2) ImGui windows (menu, keyboard, chat box) - hit test on the last frame's snapshot
    if(type == TOUCH_PUSH && FloatMenu::IsModal()) MP::LauncherTouchDown((float)x, (float)y);   // 4.05.8: region icon fallback
    if(type == TOUCH_PUSH)
    {
        bool want = HUD::WantsTouch((float)x, (float)y);
        if(s_nMouseFinger < 0)
        {
            s_nClearMouse = 0;   // a new tap cancels the pending "mouse away"
            // 2.22: position + press always travel together, in order
            QueueIO(TQ_POS, (float)x, (float)y);
            QueueIO(TQ_DOWN);
            s_nMouseFinger = finger;
        }
        if(want) { s_bIgnoredFinger[finger] = true; return true; }
    }
    else if(isRelease)
    {
        if(finger == s_nMouseFinger)
        {
            QueueIO(TQ_POS, (float)x, (float)y);
            QueueIO(TQ_UP);
            s_nMouseFinger = -1;
            s_nClearMouse = 3;
        }
        if(s_bIgnoredFinger[finger]) { s_bIgnoredFinger[finger] = false; return true; }
    }
    else if(type == TOUCH_MOVE)
    {
        if(finger == s_nMouseFinger) QueueIO(TQ_POS, (float)x, (float)y);
        if(s_bIgnoredFinger[finger]) return true;
    }
    // 4.05.8: while an MP full screen is open (launcher, keyboard, login, dealer) the game gets NO new
    // finger at all. Before, a tap that MP's hit test missed (the launcher's toolbar sits right over GTA's
    // clock / money / weapon icon) still went to the game: the HUD - hidden or not - and CLEO touch zones
    // reacted behind the launcher, and the region icon looked dead. A finger that was already down for
    // the game before the screen opened (the joystick) still gets its moves and release, so it never sticks.
    if(MPScreenOwnsTouches())
    {
        if(type == TOUCH_PUSH) { s_bGameFinger[finger] = false; return true; }
        if(!s_bGameFinger[finger]) return true;
        if(isRelease) s_bGameFinger[finger] = false;
        return false;
    }
    if(type == TOUCH_PUSH) s_bGameFinger[finger] = true;
    else if(isRelease) s_bGameFinger[finger] = false;
    return false;
}

// ---- 4.13.38: touches for the Lua scripts (MonetLoader for MP 3.8.4+) ------------------------------
// MonetLoader's own AND_TouchEvent hook gave scripts raw device pixels (the game often renders below the screen's
// resolution) or nothing at all when the game calls the handler directly, so tvplayer.lua's [TV] button was drawn
// but never reacted. MP has every touch here already mapped to the game's resolution (getScreenResolution's space,
// the same one renderDraw* uses): touches MP's own UI did not take are queued and MonetLoader reads them with
// MP_PollScriptTouch on the game thread and runs the scripts' onTouch with them.
struct ScriptTouch { int type, finger, x, y; };
static ScriptTouch s_ScriptTouch[64];
static int s_nScriptTouchHead = 0, s_nScriptTouchCount = 0;
static std::mutex s_ScriptTouchMx;
static bool s_bScriptFingerMine[16] = { false };   // MP's UI took this finger's press: its moves / release are MP's too
static void FeedScriptTouch(int type, int finger, int x, int y, bool usedByMp)
{
    if(finger < 0 || finger >= 16) return;
    const bool isRelease = (type == TOUCH_RELEASE || type == TOUCH_POINTER_UP);
    if(type == TOUCH_PUSH) s_bScriptFingerMine[finger] = usedByMp;
    bool mine = s_bScriptFingerMine[finger];
    if(isRelease) s_bScriptFingerMine[finger] = false;
    if(mine) return;
    std::lock_guard<std::mutex> lk(s_ScriptTouchMx);
    if(s_nScriptTouchCount == 64) { s_nScriptTouchHead = (s_nScriptTouchHead + 1) % 64; --s_nScriptTouchCount; }   // drop the oldest
    ScriptTouch& t = s_ScriptTouch[(s_nScriptTouchHead + s_nScriptTouchCount++) % 64];
    t.type = isRelease ? 1 : type;   // MonetLoader's kinds: 1 = release, 2 = push, 3 = move
    t.finger = finger; t.x = x; t.y = y;
}
// 1 = one touch was taken from the queue
extern "C" __attribute__((visibility("default"))) int MP_PollScriptTouch(int* type, int* finger, int* x, int* y)
{
    std::lock_guard<std::mutex> lk(s_ScriptTouchMx);
    if(s_nScriptTouchCount == 0) return 0;
    const ScriptTouch& t = s_ScriptTouch[s_nScriptTouchHead];
    s_nScriptTouchHead = (s_nScriptTouchHead + 1) % 64; --s_nScriptTouchCount;
    if(type) *type = t.type;
    if(finger) *finger = t.finger;
    if(x) *x = t.x;
    if(y) *y = t.y;
    return 1;
}
// 5.01.08: a finger that went down on a MonetLoader mimgui window (HassleHUD's menu, tabs, toggles, close button)
// belongs to mimgui: MP's UI and the game don't get it, MonetLoader gets it in the game's resolution (MP_PollScriptTouch)
namespace MonetEmbed { void* Handle(); }
static bool s_bMimguiFinger[16] = { false };
static int MimguiHit(int x, int y)
{
    typedef int (*HitFn)(int, int);
    static HitFn s_fn = nullptr; static void* s_h = nullptr; static bool s_logged = false;
    void* h = MonetEmbed::Handle();
    if(!h) return 0;
    if(h != s_h) { s_h = h; s_fn = (HitFn)dlsym(h, "MonetMP_ImguiHit"); if(!s_logged) { s_logged = true; logger->Info("5.01.08: mimgui touches %s", s_fn ? "from MP (MonetMP_ImguiHit)" : "- this MonetLoader has no MonetMP_ImguiHit"); } }
    return s_fn ? s_fn(x, y) : 0;
}
// 5.02.47: taps on MP's own menus were lost. A Lua HUD's mimgui window (HassleHUD, MessaHUD, WeaponX ...) that
// covers the screen, or a mimgui finger that never lifted after a script reload, made MimguiHit say yes for the
// ⋮ / Chat bar, the ⋮ dropdown and its pages, the launcher (three dots > Server) and the menus, so MP never saw
// the press. MP's UI now gets the finger first wherever it is open or drawn under it; mimgui gets the rest.
static bool MpUiFirst(int x, int y)
{
    if(MPScreenOwnsTouches()) return true;   // launcher / keyboard / login / dealer / neon menu
    float x0, y0, x1, y1;
    if(FloatMenu::GetBarRect(&x0, &y0, &x1, &y1))
    {
        const float m = (y1 - y0) * 0.35f;   // a little slack around the ⋮ / Chat pills
        if(x >= x0 - m && x <= x1 + m && y >= y0 - m && y <= y1 + m) return true;
    }
    if(FloatMenu::IsOpen() && HUD::WantsTouch((float)x, (float)y)) return true;   // the ⋮ dropdown / an MP page under the finger
    return false;
}
static bool DispatchTouchFed(int type, int finger, int x, int y)
{
    if(finger < 0 || finger >= 16) return DispatchTouch(type, finger, x, y);
    const bool isRel = (type == TOUCH_RELEASE || type == TOUCH_POINTER_UP);
    if(type == TOUCH_PUSH) s_bMimguiFinger[finger] = !MpUiFirst(x, y) && MimguiHit(x, y) != 0;   // 5.02.47: MP's menus first
    if(s_bMimguiFinger[finger])
    {
        if(isRel) s_bMimguiFinger[finger] = false;
        FeedScriptTouch(type, finger, x, y, false);
        return true;
    }
    bool used = DispatchTouch(type, finger, x, y);
    FeedScriptTouch(type, finger, x, y, used);
    return used;
}

DECL_HOOKv(AND_TouchEvent, int type, int finger, int x, int y)
{
    ScreenGuard::OnUiThread();   // 4.12.5: FLAG_SECURE the normal way when this is Android's main thread
    if(finger < 0 || finger >= 16) { AND_TouchEvent(type, finger, x, y); return; }
    // 5.01.10: the game's own menu under the neon title menu is blinded (MobileMenu_Update); the touch still reaches
    // the game. 5.02.75: this runs before the HUD check (the HUD is not up yet on the title) and the hook's finger
    // drives the neon menu unless the pointers table had to take over (NeonHookFeeds)
    if(NeonCoverRecent())
    {
        s_nLastHookTouchMs = MP_NowMs();
        int mx = x, my = y; MapTouch(mx, my);
        const bool rel = (type == TOUCH_RELEASE || type == TOUCH_POINTER_UP);
        if(type == TOUCH_PUSH)
        {
            s_nNeonHookPushMs = MP_NowMs();
            static bool s_bLogged = false;
            if(!s_bLogged) { s_bLogged = true; logger->Info("5.02.75: neon menu touches from the touch hook (finger %d at %d,%d)", finger, mx, my); }
        }
        if(NeonHookFeeds()) MP::NeonTouch(type == TOUCH_PUSH ? 1 : (rel ? 3 : 2), finger, (float)mx, (float)my);
        AND_TouchEvent(type, finger, x, y); return;
    }
    if(!HUD::IsInitialised()) { AND_TouchEvent(type, finger, x, y); return; }
    s_nLastHookTouchMs = MP_NowMs();
    int ox = x, oy = y;
    MapTouch(x, y);
    if(s_nTouchLogs < 8) { ++s_nTouchLogs; logger->Info("hook touch type=%d finger=%d raw=%d,%d mapped=%d,%d", type, finger, ox, oy, x, y); }
    if(DispatchTouchFed(type, finger, x, y)) return;
    AND_TouchEvent(type, finger, ox, oy);
}

// ---- 2.19.5: keyboard open = the game's HUD gets no touches -----------------------------------
// The game's widgets (radar / map, weapon, enter car, camera swipes...) ask CTouchInterface
// whether they were touched; on some builds that reads the pointer state directly, so eating
// AND_TouchEvent wasn't enough and taps on the keyboard also hit the HUD behind it.
static uint64_t s_nKbOpenMs = 0;
// 2.28: a finger that is on an MP window (Player list, menu, chat...) is MP's. Some builds let the
// game's HUD - and CLEO touch-zone scripts that ask the same CTouchInterface - see it anyway, so a tap
// on a player's name could fire a CLEO "teleport / fly" touch shortcut behind the list. While such a
// finger is down (and briefly after it lifts) the game is told nothing was touched.
static inline bool UiOwnsAFinger()
{
    for(int i = 0; i < 16; ++i) if(s_bIgnoredFinger[i]) return true;
    return false;
}
static inline bool BlockGameTouch()
{
    if(VKeyboard::IsOpen() || FloatMenu::IsModal() || UiOwnsAFinger() || s_bPadCursor.load() || s_bPadNav.load()) { s_nKbOpenMs = MP_NowMs(); return true; }   // 2.26: + launcher, 2.28: + MP-owned finger
    return s_nKbOpenMs && MP_NowMs() - s_nKbOpenMs < 350;   // the release of the last key tap too
}
DECL_HOOK(bool, TI_IsTouched, int w, void* v, int i)        { return BlockGameTouch() ? false : TI_IsTouched(w, v, i); }
DECL_HOOK(bool, TI_IsReleased, int w, void* v, int i)       { return BlockGameTouch() ? false : TI_IsReleased(w, v, i); }
DECL_HOOK(bool, TI_IsDoubleTapped, int w, bool b, int i)    { return BlockGameTouch() ? false : TI_IsDoubleTapped(w, b, i); }
DECL_HOOK(bool, TI_IsHeldDown, int w, int i)                { return BlockGameTouch() ? false : TI_IsHeldDown(w, i); }
DECL_HOOK(bool, TI_IsSwipedLeft, int w, int i)              { return BlockGameTouch() ? false : TI_IsSwipedLeft(w, i); }
DECL_HOOK(bool, TI_IsSwipedRight, int w, int i)             { return BlockGameTouch() ? false : TI_IsSwipedRight(w, i); }
DECL_HOOK(bool, TI_IsSwipedUp, int w, int i)                { return BlockGameTouch() ? false : TI_IsSwipedUp(w, i); }
DECL_HOOK(bool, TI_IsSwipedDown, int w, int i)              { return BlockGameTouch() ? false : TI_IsSwipedDown(w, i); }
DECL_HOOK(bool, Widget_IsTouched, void* self, void* v)      { return BlockGameTouch() ? false : Widget_IsTouched(self, v); }
// 4.05.2: the launcher's toolbar (refresh, region, settings, add server) sits at the top right, right over
// the GTA weapon icon. On some builds the weapon widget still saw the finger (it reads the pointer state /
// CHID / CPad itself, not only CTouchInterface), so a tap on the region or gear icon switched the weapon
// and the launcher lost the tap. While the launcher / keyboard is open the game is now told: no finger is
// down, no weapon cycle, no HID button - MP keeps reading the real pointer through the original function.
static uint64_t s_nScreenBlockMs = 0;
static inline bool ScreenBlocksGame()
{
    if(VKeyboard::IsOpen() || FloatMenu::IsModal()) { s_nScreenBlockMs = MP_NowMs(); return true; }
    return s_nScreenBlockMs && MP_NowMs() - s_nScreenBlockMs < 350;   // the release of the last tap too
}
// 5.02.81: joystick edge = sprint, a fast joystick flick no longer sprints (Settings > Joystick edge = sprint)
// 5.02.83: sliding the joystick up no longer sprints (the joystick walks / runs, the sprint button sprints). 2.00 builds
//          export CPad::GetSprint(int) - it was not hooked there, so the fix never ran on 32-bit.
static inline bool SprintEdgeOn()  { return MP::settings.stickSprint && !ScreenBlocksGame(); }
static inline bool SprintBlockOn() { return MP::settings.noStickSprint && !ScreenBlocksGame(); }
DECL_HOOK(bool, Pad_GetSprint, void* self)                  { bool o = Pad_GetSprint(self); return Game::StickSprintFilter(o, false, SprintEdgeOn(), SprintBlockOn()); }
DECL_HOOK(bool, Pad_GetSprintI, void* self, int type)       { bool o = Pad_GetSprintI(self, type); return Game::StickSprintFilter(o, false, SprintEdgeOn(), SprintBlockOn()); }
DECL_HOOK(bool, Pad_SprintJustDown, void* self)             { bool o = Pad_SprintJustDown(self); return Game::StickSprintFilter(o, true, SprintEdgeOn(), SprintBlockOn()); }
DECL_HOOK(bool, Pad_CycleWeapL, void* self)                 { return ScreenBlocksGame() ? false : Pad_CycleWeapL(self); }
DECL_HOOK(bool, Pad_CycleWeapR, void* self)                 { return ScreenBlocksGame() ? false : Pad_CycleWeapR(self); }
DECL_HOOK(bool, Hid_JustPressed, int m)                     { return ScreenBlocksGame() ? false : Hid_JustPressed(m); }
DECL_HOOK(bool, Hid_Released, int m)                        { return ScreenBlocksGame() ? false : Hid_Released(m); }
DECL_HOOK(bool, Hid_DoubleTapped, int m)                    { return ScreenBlocksGame() ? false : Hid_DoubleTapped(m); }
DECL_HOOK(bool, Hid_Pressed, int m, float* v)               { if(ScreenBlocksGame()) { if(v) *v = 0.0f; return false; } return Hid_Pressed(m, v); }
DECL_HOOK(bool, Widget_IsReleased, void* self, void* v)     { return BlockGameTouch() ? false : Widget_IsReleased(self, v); }
DECL_HOOK(bool, Widget_IsDoubleTapped, void* self)          { return BlockGameTouch() ? false : Widget_IsDoubleTapped(self); }
DECL_HOOK(bool, Widget_IsHeldDown, void* self)              { return BlockGameTouch() ? false : Widget_IsHeldDown(self); }
DECL_HOOK(bool, Widget_IsSwipedLeft, void* self)            { return BlockGameTouch() ? false : Widget_IsSwipedLeft(self); }
DECL_HOOK(bool, Widget_IsSwipedRight, void* self)           { return BlockGameTouch() ? false : Widget_IsSwipedRight(self); }
DECL_HOOK(bool, Widget_IsSwipedUp, void* self)              { return BlockGameTouch() ? false : Widget_IsSwipedUp(self); }
DECL_HOOK(bool, Widget_IsSwipedDown, void* self)            { return BlockGameTouch() ? false : Widget_IsSwipedDown(self); }


// ---- 3.39.2: controller (gamepad) support for MP's screens ---------------------------------
// The game reads the pad through WarGamepad_GetGamepadButtons / _GetGamepadAxis (Java side). MP hooks
// both: it sees every button, and while the MP cursor is on, the game gets nothing (no walking or
// shooting behind a menu). Buttons (Xbox names): A 0x1, B 0x2, X 0x4, Y 0x8, Start 0x10, Back 0x20,
// LB 0x40, RB 0x80, D-pad up/down/left/right 0x100/0x200/0x400/0x800, L3 0x1000, R3 0x2000.
//   Back (Select)        : MP cursor on / off   (hold 0.6 s: the MP menu + cursor)
//   left stick / D-pad   : move the cursor       right stick: scroll
//   A                    : tap (hold A + move = drag)    B: cursor off
//   on the spawn picker  : D-pad left / right = the spot, A = spawn
// The cursor turns itself on when the launcher / login / keyboard opens after the pad was used.
// 3.53 full controller support: MP's screens open in NAVIGATION mode (every button, icon / symbol button,
// switch, slider, dropdown and keyboard key gets a highlight and is pressed with A):
//   D-pad / left stick : move the highlight     A: press / open / type     B: back (twice = close the screen)
//   Y                  : text input / keyboard  X: switch to the cursor (and back)
//   LB / RB            : previous / next page (launcher pages, tab bars)
//   LT / RT            : scroll a page up / down   right stick: scroll
//   Start              : close the MP screen
enum { PB_A = 0x1, PB_B = 0x2, PB_X = 0x4, PB_Y = 0x8, PB_START = 0x10, PB_BACK = 0x20, PB_LB = 0x40, PB_RB = 0x80,
       PB_UP = 0x100, PB_DOWN = 0x200, PB_LEFT = 0x400, PB_RIGHT = 0x800, PB_L3 = 0x1000, PB_R3 = 0x2000,
       PB_LT = 0x4000, PB_RT = 0x8000 };   // 3.53: LT / RT = the trigger axes (4 / 5) or these bits
static std::atomic<int> s_nPadMask{0};
static float s_fPadAxis[6] = { 0, 0, 0, 0, 0, 0 };
static std::atomic<uint64_t> s_nPadHookAt{0}, s_nPadUsedAt{0};
static bool  s_bPadAuto = false, s_bPadADown = false, s_bPadLogged = false;
static float s_fPadX = -1, s_fPadY = -1;
static int   s_nPadPrev = 0;
static uint64_t s_nPadBackAt = 0, s_nPadLastMs = 0;
static int   (*Pad_Buttons0)() = nullptr;
static float (*Pad_Axis1)(int) = nullptr;
static inline bool PadBlocksGame() { return s_bPadCursor.load() || s_bPadNav.load(); }
DECL_HOOK(int, WarPadButtons, void)
{
    int m = WarPadButtons();
    s_nPadMask = m; s_nPadHookAt = MP_NowMs();
    if(m) s_nPadUsedAt = MP_NowMs();
    if(PadBlocksGame() || NeonCoverRecent()) return 0;   // 5.01.11: the neon title menu has the pad (the hidden game menu gets nothing)
    return m & ~PB_BACK;   // Back is MP's cursor key
}
DECL_HOOK(float, WarPadAxis, int axis)
{
    float v = WarPadAxis(axis);
    if(axis >= 0 && axis < 6) s_fPadAxis[axis] = v;
    if(fabsf(v) > 0.3f) s_nPadUsedAt = MP_NowMs();
    return (PadBlocksGame() || NeonCoverRecent()) ? 0.0f : v;
}
// 5.01.11: the neon title menu's controller, PCMenu's ControllerNav: D-pad / left stick, A, B, X, Y, LB / RB, Start;
// the arrows repeat after 350 ms every 90 ms
static int s_nNeonPadPrev = 0; static uint64_t s_nNeonPadRepAt = 0; static bool s_bNeonPadLogged = false;
static void NeonPadPoll()
{
    if(!Pad_Buttons0) return;
    int m = WarPadButtons();
    if(Pad_Axis1)
    {
        const float ax = WarPadAxis(0), ay = WarPadAxis(1);
        if(ay < -0.55f) m |= PB_UP;
        if(ay > 0.55f) m |= PB_DOWN;
        if(ax < -0.55f) m |= PB_LEFT;
        if(ax > 0.55f) m |= PB_RIGHT;
    }
    const uint64_t now = MP_NowMs();
    const int arrows = PB_UP | PB_DOWN | PB_LEFT | PB_RIGHT;
    int pressed = m & ~s_nNeonPadPrev;
    if(pressed & arrows) s_nNeonPadRepAt = now + 350;
    else if((m & arrows) && now >= s_nNeonPadRepAt) { pressed |= m & arrows; s_nNeonPadRepAt = now + 90; }
    s_nNeonPadPrev = m;
    if(!pressed) return;
    int k = 0;
    if(pressed & PB_UP) k |= 1;
    if(pressed & PB_DOWN) k |= 2;
    if(pressed & PB_LEFT) k |= 4;
    if(pressed & PB_RIGHT) k |= 8;
    if(pressed & PB_A) k |= 16;
    if(pressed & (PB_B | PB_BACK)) k |= 32;
    if(pressed & (PB_LB | PB_LT)) k |= 64;
    if(pressed & (PB_RB | PB_RT)) k |= 128;
    if(pressed & PB_X) k |= 256;
    if(pressed & PB_Y) k |= 512;
    if(pressed & PB_START) k |= 1024;
    if(!s_bNeonPadLogged) { s_bNeonPadLogged = true; logger->Info("5.01.11: controller drives the neon title menu (buttons 0x%X)", m); }
    MP::NeonPad(k);
}
static void HookGamepad()
{
    void* b = (void*)aml->GetSym(pGameHandle, "_Z28WarGamepad_GetGamepadButtonsv");
    void* a = (void*)aml->GetSym(pGameHandle, "_Z25WarGamepad_GetGamepadAxisi");
    if(b) { HOOK(WarPadButtons, b); Pad_Buttons0 = WarPadButtons; }
    if(a) { HOOK(WarPadAxis, a); Pad_Axis1 = WarPadAxis; }
    logger->Info("Controller: buttons %s, axes %s", b ? "hooked" : "not found", a ? "hooked" : "not found");
}
static bool DispatchTouch(int type, int finger, int x, int y);
// ---- 3.53: ImGui gamepad navigation ----
static int s_nNavPrev = 0;
static uint64_t s_nNavScrollAt = 0;
static void PadNavKeys(int m, bool on)
{
    ImGuiIO& io = ImGui::GetIO();
    struct K { int bit; ImGuiKey key; };
    static const K ks[] = { { PB_A, ImGuiKey_GamepadFaceDown }, { PB_Y, ImGuiKey_GamepadFaceUp },
                            { PB_UP, ImGuiKey_GamepadDpadUp }, { PB_DOWN, ImGuiKey_GamepadDpadDown }, { PB_LEFT, ImGuiKey_GamepadDpadLeft }, { PB_RIGHT, ImGuiKey_GamepadDpadRight } };
    for(const K& k : ks)
    {
        const bool now = on && (m & k.bit), was = (s_nNavPrev & k.bit) != 0;
        if(now != was) io.AddKeyEvent(k.key, now);
    }
    // left stick = analog moves (dead zone)
    float lx = on ? s_fPadAxis[0] : 0, ly = on ? s_fPadAxis[1] : 0;
    auto an = [](float v) { v = fabsf(v); return v < 0.35f ? 0.0f : fminf(1.0f, (v - 0.35f) / 0.5f); };
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickLeft,  lx < 0 && an(lx) > 0, lx < 0 ? an(lx) : 0);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickRight, lx > 0 && an(lx) > 0, lx > 0 ? an(lx) : 0);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickUp,    ly < 0 && an(ly) > 0, ly < 0 ? an(ly) : 0);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickDown,  ly > 0 && an(ly) > 0, ly > 0 ? an(ly) : 0);
    s_nNavPrev = on ? (m & (PB_A | PB_Y | PB_UP | PB_DOWN | PB_LEFT | PB_RIGHT)) : 0;
}
static void PadNavScroll(float pages)
{
    ImGuiContext* g = ImGui::GetCurrentContext(); if(!g) return;
    ImGuiWindow* w = g->NavWindow ? g->NavWindow : g->HoveredWindow;
    // the innermost scrollable window: the nav window or a parent of it
    while(w && w->ScrollMax.y <= 0.0f && (w->Flags & ImGuiWindowFlags_ChildWindow) && w->ParentWindow) w = w->ParentWindow;
    if(!w) return;
    ImGui::SetScrollY(w, ImClamp(w->Scroll.y + pages * w->InnerRect.GetHeight() * 0.85f, 0.0f, w->ScrollMax.y));
}
static void PadCloseScreen()
{
    if(VKeyboard::IsOpen()) { VKeyboard::Close(); return; }
    if(MP::DealerBack()) return;   // 3.55
    if(FloatMenu::IsOpen()) { FloatMenu::Toggle(); return; }
    FloatMenu::CloseAll();
}
static void PadNavTick(int m, int pressed, int released, float dt, bool screen)
{
    ImGuiIO& io = ImGui::GetIO();
    const bool on = s_bPadNav.load() && screen;
    if(!on)
    {
        if(s_nNavPrev) PadNavKeys(0, false);
        if(io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) { io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad; io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad; }
        if(s_bPadNav.load() && !screen) s_bPadNav = false;
        return;
    }
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad; io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    if(s_bPadADown) { DispatchTouch(TOUCH_RELEASE, 15, (int)s_fPadX, (int)s_fPadY); s_bPadADown = false; }
    ImGuiContext* g = ImGui::GetCurrentContext();
    if(g)
    {   // the screen on top gets the controller (keyboard > login > launcher), so the highlight is never lost
        static const char* const kTop[] = { "##MPKeyboard", "##MPLogin", "##MPRegionPick", "##MPKicked", "##MPCheatGate", "##MPLauncher" };
        for(const char* nm : kTop)
        {
            ImGuiWindow* w = ImGui::FindWindowByName(nm);
            if(!w || !w->WasActive) continue;
            if(!g->NavWindow || g->NavWindow->RootWindow != w) ImGui::FocusWindow(w);
            break;
        }
    }
    // B: back - ImGui cancels first (popup / dropdown / active field / out of a list); nothing left = close
    if(pressed & PB_B)
    {
        const bool canCancel = g && (g->ActiveId != 0 || g->OpenPopupStack.Size > 0 || (g->NavWindow && (g->NavWindow->Flags & ImGuiWindowFlags_ChildWindow)));
        if(canCancel) { io.AddKeyEvent(ImGuiKey_GamepadFaceRight, true); }
        else PadCloseScreen();
    }
    if(released & PB_B) io.AddKeyEvent(ImGuiKey_GamepadFaceRight, false);
    if(pressed & PB_START) PadCloseScreen();
    // X: the cursor instead (for the map, drag & drop ...)
    if(pressed & PB_X) { s_bPadNav = false; s_bPadCursor = true; PadNavKeys(0, false); return; }
    // LB / RB: pages (launcher), else the tab bars
    if(pressed & (PB_LB | PB_RB))
    {
        const int dir = (pressed & PB_LB) ? -1 : 1;
        if(!(FloatMenu::IsModal() && MP::LauncherPadPage(dir))) { io.AddKeyEvent(dir < 0 ? ImGuiKey_GamepadL1 : ImGuiKey_GamepadR1, true); }
    }
    if(released & PB_LB) io.AddKeyEvent(ImGuiKey_GamepadL1, false);
    if(released & PB_RB) io.AddKeyEvent(ImGuiKey_GamepadR1, false);
    // LT / RT: a page up / down (again every 0.35 s while held)
    const uint64_t now = MP_NowMs();
    if(pressed & (PB_LT | PB_RT)) { PadNavScroll((pressed & PB_LT) ? -1.0f : 1.0f); s_nNavScrollAt = now + 450; }
    else if((m & (PB_LT | PB_RT)) && now > s_nNavScrollAt) { PadNavScroll((m & PB_LT) ? -1.0f : 1.0f); s_nNavScrollAt = now + 350; }
    // right stick: smooth scroll
    const float ry = s_fPadAxis[3];
    if(fabsf(ry) > 0.25f) PadNavScroll(ry * dt * 2.2f);
    PadNavKeys(m, true);
}
static void PadTick()   // game thread, every 2D frame (before ImGui's frame)
{
    if(!Pad_Buttons0) return;
    const uint64_t now = MP_NowMs();
    // the game stopped asking (paused / a menu of its own): read it ourselves
    if(now - s_nPadHookAt.load() > 300)
    {
        int m = WarPadButtons(); s_nPadMask = m; if(m) s_nPadUsedAt = now;
        if(Pad_Axis1) for(int i = 0; i < 4; ++i) { s_fPadAxis[i] = WarPadAxis(i); if(fabsf(s_fPadAxis[i]) > 0.3f) s_nPadUsedAt = now; }
    }
    int mm = s_nPadMask.load();
    if(Pad_Axis1 && (s_bPadNav.load() || s_bPadCursor.load()))
    {   // 3.53: LT / RT (the game may not ask for the trigger axes)
        for(int i = 4; i < 6; ++i) { float v = WarPadAxis(i); s_fPadAxis[i] = v; }
    }
    if(s_fPadAxis[4] > 0.5f) mm |= PB_LT;
    if(s_fPadAxis[5] > 0.5f) mm |= PB_RT;
    const int m = mm, pressed = m & ~s_nPadPrev, released = ~m & s_nPadPrev; s_nPadPrev = m;
    float dt = s_nPadLastMs ? (now - s_nPadLastMs) / 1000.0f : 0.016f; s_nPadLastMs = now; if(dt > 0.1f) dt = 0.1f;
    if(m && !s_bPadLogged) { s_bPadLogged = true; logger->Info("Controller: first input (mask 0x%X)", m); }
    const float W = (float)Game::ScreenWidth(), H = (float)Game::ScreenHeight();
    if(W < 10 || H < 10) return;
    // spawn picker
    if(MP::SpawnPickerShown() && !s_bPadCursor.load())
    {
        if(pressed & PB_LEFT) MP::SpawnStep(-1);
        if(pressed & PB_RIGHT) MP::SpawnStep(1);
        if(pressed & PB_A) MP::SpawnConfirm();
    }
    // Back: short = cursor on/off, long = MP menu
    if(pressed & PB_BACK) s_nPadBackAt = now;
    if((m & PB_BACK) && s_nPadBackAt && now - s_nPadBackAt > 600)
    {
        s_nPadBackAt = 0;
        if(!FloatMenu::IsOpen()) FloatMenu::Toggle();
        s_bPadCursor = false; s_bPadNav = true; s_bPadAuto = false;   // 3.53: the menu opens in navigation mode
    }
    if((released & PB_BACK) && s_nPadBackAt)
    {
        s_nPadBackAt = 0; s_bPadAuto = false;
        if(s_bPadNav.load()) { s_bPadNav = false; s_bPadCursor = true; }
        else s_bPadCursor = !s_bPadCursor.load();
    }
    // auto: an MP screen opened and the pad is being used -> navigation mode (3.53; before: the cursor)
    const bool screen = FloatMenu::IsModal() || VKeyboard::IsOpen() || MP::AuthScreenShown() || FloatMenu::IsOpen() || MP::DealerShown();
    const bool padRecent = s_nPadUsedAt.load() && now - s_nPadUsedAt.load() < 60000;
    if(screen && padRecent && !s_bPadCursor.load() && !s_bPadNav.load()) { s_bPadNav = true; s_bPadAuto = true; }
    if(!screen && s_bPadAuto && (s_bPadCursor.load() || s_bPadNav.load())) { s_bPadCursor = false; s_bPadNav = false; s_bPadAuto = false; }
    PadNavTick(m, pressed, released, dt, screen);
    if(s_bPadNav.load()) return;
    if(!s_bPadCursor.load())
    {
        if(s_bPadADown) { DispatchTouch(TOUCH_RELEASE, 15, (int)s_fPadX, (int)s_fPadY); s_bPadADown = false; }
        return;
    }
    if(pressed & PB_X) { s_bPadCursor = false; s_bPadNav = true; if(s_bPadADown) { DispatchTouch(TOUCH_RELEASE, 15, (int)s_fPadX, (int)s_fPadY); s_bPadADown = false; } return; }   // 3.53: X = navigation
    if(s_fPadX < 0) { s_fPadX = W * 0.5f; s_fPadY = H * 0.5f; }
    if(pressed & PB_B) { s_bPadCursor = false; s_bPadAuto = false; if(s_bPadADown) { DispatchTouch(TOUCH_RELEASE, 15, (int)s_fPadX, (int)s_fPadY); s_bPadADown = false; } return; }
    // move: left stick (curve: fine near the middle), D-pad steps
    float lx = s_fPadAxis[0], ly = s_fPadAxis[1];
    if(fabsf(lx) < 0.15f) lx = 0; if(fabsf(ly) < 0.15f) ly = 0;
    const float sp = H * 1.1f;
    const float ox = s_fPadX, oy = s_fPadY;
    s_fPadX += lx * fabsf(lx) * sp * dt; s_fPadY += ly * fabsf(ly) * sp * dt;
    const float step = H * 0.035f;
    if(pressed & PB_LEFT) s_fPadX -= step; if(pressed & PB_RIGHT) s_fPadX += step;
    if(pressed & PB_UP) s_fPadY -= step;   if(pressed & PB_DOWN) s_fPadY += step;
    s_fPadX = fmaxf(0, fminf(W - 1, s_fPadX)); s_fPadY = fmaxf(0, fminf(H - 1, s_fPadY));
    const bool moved = fabsf(s_fPadX - ox) > 0.5f || fabsf(s_fPadY - oy) > 0.5f;
    if(!s_bPadADown && moved) QueueIO(TQ_POS, s_fPadX, s_fPadY);   // hover
    // A = finger 15
    if(pressed & PB_A) { DispatchTouch(TOUCH_PUSH, 15, (int)s_fPadX, (int)s_fPadY); s_bPadADown = true; }
    else if(s_bPadADown && moved) DispatchTouch(TOUCH_MOVE, 15, (int)s_fPadX, (int)s_fPadY);
    if((released & PB_A) && s_bPadADown) { DispatchTouch(TOUCH_RELEASE, 15, (int)s_fPadX, (int)s_fPadY); s_bPadADown = false; }
    // right stick = scroll
    const float ry = s_fPadAxis[3];
    if(fabsf(ry) > 0.25f) { ImGui::GetIO().AddMouseWheelEvent(0.0f, -ry * dt * 8.0f); }
}
static void PadDrawHint(const char* hint)
{
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float H = ImGui::GetIO().DisplaySize.y, fs = H * 0.028f;
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, hint);
    ImVec2 hp(ImGui::GetIO().DisplaySize.x * 0.5f - ts.x * 0.5f, H - ts.y - H * 0.012f);
    dl->AddRectFilled(ImVec2(hp.x - fs * 0.5f, hp.y - fs * 0.2f), ImVec2(hp.x + ts.x + fs * 0.5f, hp.y + ts.y + fs * 0.2f), IM_COL32(0, 0, 0, 150), fs * 0.3f);
    dl->AddText(ImGui::GetFont(), fs, hp, IM_COL32(230, 230, 230, 255), hint);
}
void PadDrawCursor()   // inside the HUD's ImGui frame (hud.cpp)
{
    if(s_bPadNav.load())
    {   // 3.53: a bright frame around the highlighted item (icon buttons draw no highlight of their own)
        ImGuiContext* g = ImGui::GetCurrentContext();
        if(g && g->NavWindow && g->NavId && !g->NavDisableHighlight)
        {
            ImGuiWindow* w = g->NavWindow;
            const ImRect rel = w->NavRectRel[g->NavLayer];
            const ImVec2 off = w->DC.CursorStartPos;
            ImVec2 a(rel.Min.x + off.x, rel.Min.y + off.y), b(rel.Max.x + off.x, rel.Max.y + off.y);
            const float H = ImGui::GetIO().DisplaySize.y, t = fmaxf(2.0f, H * 0.004f);
            const float pulse = 0.65f + 0.35f * sinf((float)ImGui::GetTime() * 6.0f);
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            dl->AddRect(ImVec2(a.x - t, a.y - t), ImVec2(b.x + t, b.y + t), IM_COL32(56, 189, 248, (int)(255 * pulse)), H * 0.01f, 0, t);
        }
        PadDrawHint("A select   B back   X cursor   LB/RB page   LT/RT scroll   Start close");
        return;
    }
    if(!s_bPadCursor.load() || s_fPadX < 0) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float H = ImGui::GetIO().DisplaySize.y, r = H * 0.018f;
    ImVec2 p(s_fPadX, s_fPadY);
    ImVec2 t[3] = { p, ImVec2(p.x + r * 0.55f, p.y + r * 1.6f), ImVec2(p.x + r * 1.25f, p.y + r * 1.05f) };
    dl->AddTriangleFilled(t[0], t[1], t[2], s_bPadADown ? IM_COL32(56, 189, 248, 255) : IM_COL32(255, 255, 255, 255));
    dl->AddTriangle(t[0], t[1], t[2], IM_COL32(0, 0, 0, 255), fmaxf(1.0f, r * 0.12f));
    PadDrawHint("A tap   B close   X highlight mode   Back cursor");
}

// 3.58: Project DayZ real fog - the RenderWare camera far clip / fog distance are capped while a fog
// event is on (Game::SetFogRadius): the world past the radius is inside the game's own fog, not an overlay
DECL_HOOK(void*, RwCamFarClip, void* cam, float f)
{
    const float r = Game::FogRadius();
    if(r > 0.0f && f > r) f = r;
    return RwCamFarClip(cam, f);
}
DECL_HOOK(void*, RwCamFogDist, void* cam, float f)
{
    const float r = Game::FogRadius();
    if(r > 0.0f && f > r * 0.18f) f = r * 0.18f;
    return RwCamFogDist(cam, f);
}
// 4.04.2: crash on the game's loading screen (SIGSEGV libc memcpy <- libGTASA + 0x1E73DD RLEDecompress <-
// TextureDatabaseRuntime::LoadFullTexture <- RwTextureRead <- CSprite2d::SetTexture <- CTouchInterface::CreateAll).
// The texture databases (texdb/*/ *.dat) keep some textures RLE packed: [esc][count][unit bytes] = a run,
// anything else = one literal unit. The game never checks the end of the output buffer, so one bad /
// mismatched entry (a replaced or half-copied texdb file, another mod's texture pack) writes past the
// texture and the game dies (or hangs) while loading. Same decoder here, but it stops at the buffer end.
static std::atomic<int> s_nRleClamped{0}, s_nRleSrcCut{0};
// 4.13.26: the SOURCE end too. The game never knows how long the packed data is, and when a texture's data is
// shorter than its size says (a texdb from another version / texture pack, an incomplete mipmap chain) the
// decoder reads on past the end. Android 11+ (Scudo) puts a guard page (PROT_NONE) right there:
// SIGSEGV SEGV_ACCERR in libc memcpy <- this hook (realme RE6054, Android 16, on the title). Every new source page
// is checked readable first (process_vm_readv: fails with EFAULT on unmapped and PROT_NONE pages, no signal);
// at an unreadable page the decode stops and the rest of the texture is zero.
static bool RleReadable(const uint8_t* p, size_t len, uintptr_t& okEnd)
{
    static const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE) > 0 ? (uintptr_t)sysconf(_SC_PAGESIZE) : 4096;
    uintptr_t a = (uintptr_t)p, e = a + len;
    if(e <= okEnd) return true;
    uintptr_t q = okEnd > a ? okEnd : (a & ~(pg - 1));
    static const pid_t me = getpid();
    while(q < e)
    {
        uint8_t tmp; struct iovec lo = { &tmp, 1 }, re = { (void*)(q < a ? a : q), 1 };
        static std::atomic<bool> s_bNoProbe{false};
        if(s_bNoProbe.load(std::memory_order_relaxed)) return true;
        if(syscall(__NR_process_vm_readv, (long)me, &lo, 1L, &re, 1L, 0L) != 1)   // (API 21: no libc wrapper)
        {
            if(errno == EFAULT) return false;   // unreadable page
            s_bNoProbe = true;                  // the call itself is not allowed on this phone: no source check
            logger->Info("Texture database: source page check not available (errno %d)", errno);
            return true;
        }
        q = ((q < a ? a : q) & ~(pg - 1)) + pg;
        okEnd = q;
    }
    return true;
}
DECL_HOOKv(TexRLEDecompress, uint8_t* dst, unsigned int dstSize, const uint8_t* src, unsigned int unit, unsigned int esc)
{
    if(!dst || !src || !unit || unit > 64) { if(dst && src) TexRLEDecompress(dst, dstSize, src, unit, esc); return; }
    uint8_t* const end = dst + dstSize;
    uint8_t* d = dst;
    bool clamped = false, srcCut = false;
    uintptr_t okEnd = 0;
    while(d < end)
    {
        if(!RleReadable(src, 2, okEnd)) { srcCut = true; break; }
        if(src[0] == (uint8_t)esc)
        {
            unsigned n = src[1];
            const uint8_t* v = src + 2;
            if(!RleReadable(v, unit, okEnd)) { srcCut = true; break; }
            for(unsigned k = 0; k < n; ++k)
            {
                size_t left = (size_t)(end - d);
                if(left < unit) { if(left) memcpy(d, v, left); d = end; clamped = true; break; }
                memcpy(d, v, unit); d += unit;
            }
            src += unit + 2;
        }
        else
        {
            if(!RleReadable(src, unit, okEnd)) { srcCut = true; break; }
            size_t left = (size_t)(end - d);
            if(left < unit) { memcpy(d, src, left); d = end; clamped = true; break; }
            memcpy(d, src, unit); d += unit; src += unit;
        }
    }
    if(srcCut)
    {
        memset(d, 0, (size_t)(end - d));
        if(s_nRleSrcCut.fetch_add(1) < 20)
            logger->Error("Texture database: a packed texture ends before its size (%u bytes) - the rest is blank instead of a crash (a texdb file is from another game version / texture mod)", dstSize);
    }
    if(clamped && s_nRleClamped.fetch_add(1) < 20)
        logger->Error("Texture database: a packed texture is bigger than its buffer (%u bytes) - cut off instead of crashing. A texdb file (texdb/*.dat / .toc) is damaged or from another game version / texture mod.", dstSize);
}

#define HOOK_IF(_name, _sym) do { void* _a = (void*)aml->GetSym(pGameHandle, _sym); if(_a) { HOOK(_name, _a); ++hooked; } } while(0)
static void HookTouchInterface()
{
    int hooked = 0;
    HOOK_IF(TI_IsTouched,      "_ZN15CTouchInterface9IsTouchedENS_9WidgetIDsEP9CVector2Di");
    HOOK_IF(TI_IsReleased,     "_ZN15CTouchInterface10IsReleasedENS_9WidgetIDsEP9CVector2Di");
    HOOK_IF(TI_IsDoubleTapped, "_ZN15CTouchInterface14IsDoubleTappedENS_9WidgetIDsEbi");
    HOOK_IF(TI_IsHeldDown,     "_ZN15CTouchInterface10IsHeldDownENS_9WidgetIDsEi");
    HOOK_IF(TI_IsSwipedLeft,   "_ZN15CTouchInterface12IsSwipedLeftENS_9WidgetIDsEi");
    HOOK_IF(TI_IsSwipedRight,  "_ZN15CTouchInterface13IsSwipedRightENS_9WidgetIDsEi");
    HOOK_IF(TI_IsSwipedUp,     "_ZN15CTouchInterface10IsSwipedUpENS_9WidgetIDsEi");
    HOOK_IF(TI_IsSwipedDown,   "_ZN15CTouchInterface12IsSwipedDownENS_9WidgetIDsEi");
    HOOK_IF(Widget_IsTouched,  "_ZN7CWidget9IsTouchedEP9CVector2D");
    // 4.05.2: the weapon icon (and every other widget) behind the launcher / keyboard
    HOOK_IF(Widget_IsReleased,     "_ZN7CWidget10IsReleasedEP9CVector2D");
    HOOK_IF(Widget_IsDoubleTapped, "_ZN7CWidget14IsDoubleTappedEv");
    HOOK_IF(Widget_IsHeldDown,     "_ZN7CWidget10IsHeldDownEv");
    HOOK_IF(Widget_IsSwipedLeft,   "_ZN7CWidget12IsSwipedLeftEv");
    HOOK_IF(Widget_IsSwipedRight,  "_ZN7CWidget13IsSwipedRightEv");
    HOOK_IF(Widget_IsSwipedUp,     "_ZN7CWidget10IsSwipedUpEv");
    HOOK_IF(Widget_IsSwipedDown,   "_ZN7CWidget12IsSwipedDownEv");
    HOOK_IF(Pad_CycleWeapL,    "_ZN4CPad23CycleWeaponLeftJustDownEv");
    {   // 5.02.81: joystick edge sprint (const builds export the K variants)
        int before = hooked;
        HOOK_IF(Pad_GetSprint, "_ZN4CPad9GetSprintEv");
        if(hooked == before) HOOK_IF(Pad_GetSprint, "_ZNK4CPad9GetSprintEv");
        if(hooked == before) HOOK_IF(Pad_GetSprintI, "_ZN4CPad9GetSprintEi");     // 5.02.83: 2.00 (armeabi-v7a)
        if(hooked == before) HOOK_IF(Pad_GetSprintI, "_ZNK4CPad9GetSprintEi");
        HOOK_IF(Pad_SprintJustDown, "_ZN4CPad14SprintJustDownEv");
        if(hooked == before + 1) HOOK_IF(Pad_SprintJustDown, "_ZNK4CPad14SprintJustDownEv");
        logger->Info("5.02.83: joystick walk / run (sprint = button): %d of 2 sprint checks hooked", hooked - before);
    }
    HOOK_IF(Pad_CycleWeapR,    "_ZN4CPad24CycleWeaponRightJustDownEv");
    HOOK_IF(Hid_JustPressed,   "_ZN4CHID13IsJustPressedE10HIDMapping");
    HOOK_IF(Hid_Released,      "_ZN4CHID10IsReleasedE10HIDMapping");
    HOOK_IF(Hid_DoubleTapped,  "_ZN4CHID14IsDoubleTappedE10HIDMapping");
    HOOK_IF(Hid_Pressed,       "_ZN4CHID9IsPressedE10HIDMappingPf");
    // 4.12.9: LIB_PointerGetButton is no longer hooked. Crash log (TECNO KL5, Android 14, 33 mods): SIGSEGV in
    // LIB_PointerGetButton+40 <- MobileMenu::Update <- PCMenu64 HookOf_MobileMenu_Update at the game start.
    // PCMenu, TouchFixes and Unified Button Tweaks patch the same touch path; a 2nd inline patch on that tiny
    // function broke it for them. 3.04.6 never hooked it - the CPad / CHID / CTouchInterface / CWidget hooks
    // above already keep the taps on the launcher away from the game.
    logger->Info("Keyboard HUD block: %d touch checks hooked", hooked);
}

// ---- Fallback: read the touch state straight from the game every frame --------------------
// Works even if the AND_TouchEvent hook isn't reached on this game build.
// LIB_PointerGetButton(finger, 0): 0/1 = up, 2/3 = down (same test as the game's IsPointerDown).
struct PolledFinger { bool down; int x, y; };
static PolledFinger s_Poll[4] = {};
static bool s_bPollLogged = false;

static void PollTouches()
{
    if(!LIB_PointerGetButton || !LIB_PointerGetCoordinates) return;
    // the hook is alive -> it already feeds us; keep poll state in sync and skip
    bool hookAlive = s_nLastHookTouchMs && (MP_NowMs() - s_nLastHookTouchMs < 4000);
    for(int f = 0; f < 4; ++f)
    {
        int st = LIB_PointerGetButton(f, 0);
        bool down = (st == 2 || st == 3);
        int x = s_Poll[f].x, y = s_Poll[f].y;
        float pr = 0;
        if(down) { LIB_PointerGetCoordinates(f, &x, &y, &pr); MapTouch(x, y); }
        if(!hookAlive)
        {
            if(down && !s_Poll[f].down)
            {
                if(!s_bPollLogged) { s_bPollLogged = true; logger->Info("Using polled touch input (finger %d at %d,%d)", f, x, y); }
                DispatchTouchFed(TOUCH_PUSH, f, x, y);
            }
            else if(down && (x != s_Poll[f].x || y != s_Poll[f].y)) DispatchTouchFed(TOUCH_MOVE, f, x, y);
            else if(!down && s_Poll[f].down) DispatchTouchFed(TOUCH_RELEASE, f, x, y);
        }
        s_Poll[f].down = down; s_Poll[f].x = x; s_Poll[f].y = y;
    }
}

// 4.13.41: a finger's state for the Lua scripts, read straight from the game every call (no touch queue, no hook,
// no "MP's UI took it"). x / y are in getScreenResolution's pixels (the same as renderDraw*). tvplayer.lua 1.2 calls
// it through LuaJIT ffi every frame, so its [TV] button reacts even when onTouch never reaches the script.
// Returns 1 = the finger is down.
extern "C" __attribute__((visibility("default"))) int MP_GetPointer(int finger, int* x, int* y)
{
    if(finger < 0 || finger > 3 || !LIB_PointerGetButton || !LIB_PointerGetCoordinates) return 0;
    const int st = LIB_PointerGetButton(finger, 0);
    if(st != 2 && st != 3) return 0;
    int px = 0, py = 0; float pr = 0;
    LIB_PointerGetCoordinates(finger, &px, &py, &pr);
    MapTouch(px, py);
    if(x) *x = px;
    if(y) *y = py;
    return 1;
}

// ---- AML entry points ----------------------------------------------------------------------
// 4.13.25: MP's own log file, files/TYFMC/MP/mp_log.txt (the run before: mp_log_prev.txt). Every line is flushed, so
// when the game closes with no crash log the last lines still say what MP was doing.
static FILE* s_pLogFile = nullptr;
static std::mutex s_LogFileMx;
static void LogToFile(eLogPrio prio, const char* msg)
{
    std::lock_guard<std::mutex> lk(s_LogFileMx);
    if(!s_pLogFile) return;
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tmv; localtime_r(&ts.tv_sec, &tmv);
    fprintf(s_pLogFile, "%02d:%02d:%02d.%03d %s %s\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, (int)(ts.tv_nsec / 1000000),
            prio >= LogP_Error ? "E" : "I", msg);
    fflush(s_pLogFile);
}
static void OpenLogFile()
{
    const char* base = aml->GetAndroidDataPath();
    if(!base || !base[0]) return;
    char dir[512], f[600], prev[600];
    snprintf(dir, sizeof(dir), "%s/TYFMC", base); mkdir(dir, 0777);
    snprintf(dir, sizeof(dir), "%s/TYFMC/MP", base); mkdir(dir, 0777);
    snprintf(f, sizeof(f), "%s/mp_log.txt", dir); snprintf(prev, sizeof(prev), "%s/mp_log_prev.txt", dir);
    rename(f, prev);
    s_pLogFile = fopen(f, "w");
    if(s_pLogFile) { logger->SetMessageCB(LogToFile); logger->Info("MP %s log: %s", MP_VERSION_STR, f); }
}

extern "C" void OnModPreLoad()
{
    logger->SetTag(BYBIT("MP32", "MP64"));
    OpenLogFile();
    RegisterInterface("MPMenu", FloatMenu::GetInterface());
    RegisterInterface("MPMultiplayer", MP::GetMultiplayerApi());   // 4.13.10: PCMenu's MULTIPLAYER button
    logger->Info("MPMultiplayer interface registered (%s)", GetInterface("MPMultiplayer") ? "ok" : "AML refused it");
}

// 3.11.4: crash on closing the game. exit() destroys every library's global objects (mutexes, maps...)
// while background threads of the 60+ loaded mods (and ours: network, voice) are still running; a
// thread then locks a destroyed mutex and bionic aborts (SIGABRT on a background thread, "game
// closed by something?"). The process is ending anyway: end it right here, before any destructor.
static void MP_QuickExit()
{
    if(logger) logger->Info("MP: game closing - quick exit (no exit-time crash)");
    fflush(nullptr);
    _exit(0);
}
static void MP_Terminate()   // an uncaught C++ exception in MP: say so in the log before aborting
{
    // 5.02.58: name the exception (std::system_error "Resource temporarily unavailable" = no thread could be made:
    // the 32-bit game ran out of address space with many mods)
    const char* what = "unknown";
    try { if(auto e = std::current_exception()) std::rethrow_exception(e); else what = "none (std::terminate called directly)"; }
    catch(const std::exception& ex) { static char b[200]; snprintf(b, sizeof(b), "%s", ex.what()); what = b; }
    catch(...) {}
    if(logger) logger->Error("MP: std::terminate (uncaught exception: %s) - please send this log", what);
    fflush(nullptr);
    abort();
}

static void JPatchGuardSetup()
{
#ifdef AML32
    static bool done = false;
    if(done || !s_bMpLoaded) return;
    done = true;
    uintptr_t jp = aml->GetLib("libJPatch.so");
    if(!jp) { logger->Info("JPatch guard: JPatch not loaded"); return; }
    if(memcmp((const void*)(jp + 0x1A558), kJPatchIdleSig, sizeof(kJPatchIdleSig)) != 0)
    { logger->Info("JPatch guard: JPatch is not 1.10.2.1 (idle camera code differs) - off"); return; }
    const uint32_t wv = ThumbPcRelTarget(jp, 0x1A59A, 0x1A59C);
    const uint32_t ov = ThumbPcRelTarget(jp, 0x3843C, 0x38442);
    if(wv != 0x5EAA8 || ov != 0xFB330) { logger->Info("JPatch guard: JPatch layout differs (0x%X / 0x%X) - off", wv, ov); return; }
    s_pJPatchWidgets = jp + wv; s_pJPatchOrig = jp + ov;
    HOOKSYM(CCam_Process, pGameHandle, "_ZN4CCam7ProcessEv");
    logger->Info("JPatch guard: on (JPatch 1.10.2.1 idle camera, CCam::Process)");
#endif
}

namespace MonetEmbed { void Start(); bool SeparateMoved(); }   // 4.13.32 (src/mp_monet.cpp)
namespace VC { bool Start(); }           // 4.13.36 (src/vc/vc_layer.cpp)
namespace G3 { bool Start(); }           // 5.02.86 (src/gta3/g3_layer.cpp: the Vice City layer built for GTA III)
extern "C" void OnModLoad()
{
    atexit(MP_QuickExit);          // registered last = runs first, before the static destructors
    std::set_terminate(MP_Terminate);
    // 4.13.36: MP calls AML 1.4.0 functions (GetCurrentActivity, PushToJavaUIThread, GetDisplaySize). On an older
    // AML those vtable slots do not exist - the call jumped into garbage. Say so and stay off instead.
    if(!aml->HasModOfVersion("net.rusjj.aml", "1.4.0"))
    {
        logger->Error("AML (AndroidModLoader) is older than 1.4.0 - update AML to 1.4.1, MP disabled");
        return;
    }
    pGameLib = aml->GetLib("libGTASA.so");
    pGameHandle = aml->GetLibHandle("libGTASA.so");
    if(!pGameLib || !pGameHandle)
    {   // 4.13.35: the same libMP32.so in GTA Vice City's mods folder (vc-android-sdk / AML for VC): nothing of MP's
        // San Andreas code may run there (other addresses, other classes) - MP stays off and the game runs normally.
        // Vice City servers are separate (mp_server --game vc, REJECT_WRONG_GAME), so SA and VC players never mix.
        if(aml->GetLib("libR1.so"))
        {   // 5.02.86: GTA III 1.8 (official War Drum port + AML): the GTA III layer, GTA III servers only
            logger->Info("GTA III found (libR1.so): starting MP for GTA III (SA code stays off)");
            if(!G3::Start()) logger->Info("MP for GTA III did not start (see above) - the game runs normally");
            return;
        }
        if(aml->GetLib("libGTAVC.so"))
        {   // 4.13.36: the Vice City layer (src/vc/vc_layer.cpp) - its own game code, MP's network, Vice City servers only
            logger->Info("GTA Vice City found (libGTAVC.so): starting MP for Vice City (SA code stays off)");
            if(!VC::Start()) logger->Info("MP for Vice City did not start (see above) - the game runs normally");
            return;
        }
        logger->Error("libGTASA.so not found - MP disabled"); return;
    }

    NeonPaint::Init(pGameHandle);   // 4.13.28: the native (PCMenu-style) title menu
    GameSettings::Init(pGameHandle);   // 5.01.11: the neon Settings page (the game's settings table, PCMenu's way)
    SET_TO(nearScreenZ,    aml->GetSym(pGameHandle, "_ZN9CSprite2d11NearScreenZE"));
    SET_TO(recipNearClip,  aml->GetSym(pGameHandle, "_ZN9CSprite2d13RecipNearClipE"));
    SET_TO(SetScissorRect, aml->GetSym(pGameHandle, "_ZN7CWidget10SetScissorER5CRect"));

    SET_TO(LIB_PointerGetButton, aml->GetSym(pGameHandle, "_Z20LIB_PointerGetButtonii"));
    SET_TO(LIB_PointerGetCoordinates, aml->GetSym(pGameHandle, "_Z25LIB_PointerGetCoordinatesiPiS_"));
    if(!LIB_PointerGetCoordinates) SET_TO(LIB_PointerGetCoordinates, aml->GetSym(pGameHandle, "_Z25LIB_PointerGetCoordinatesiPiS_Pf"));
    logger->Info("Touch polling: %s", (LIB_PointerGetButton && LIB_PointerGetCoordinates) ? "available" : "not found");

    if(!Game::Init(pGameHandle)) { logger->Error("Script engine not found - MP disabled"); return; }

    // 4.12.7: data folder /sdcard/Android/data/com.rockstargames.gtasa/files/TYFMC/MP (the old files/MP
    // is moved in, and a zip unpacked into files/TYFMC/MP later is merged in on the next start)
    char dir[400];
    { static const char* olds[] = { "MP" }; snprintf(dir, sizeof(dir), "%s", TYFMC::DataDir("MP", olds, 1).c_str()); }
    ScreenGuard::Init(dir);   // 4.12.2: no screen recording without a valid MP/src_Access.txt
    MP::Init(dir);

    ScriptGuard::Init(pGameHandle);   // 2.16.2: a script using a dead car / object handle no longer crashes the game
    ScriptGuard::InitFaultGuard(pGameHandle);   // 3.21.3: any script opcode that crashes stops that script, not the game

    HOOKSYM(CGame_Process, pGameHandle, "_ZN5CGame7ProcessEv");
    HOOKSYM(CCamera_Process, pGameHandle, "_ZN7CCamera7ProcessEv");   // 4.13.7 (5.02.58: 64-bit too - libJPatch64.so + 0x2C654)
    HOOKSYM(Render2dStuff, pGameHandle, "_Z13Render2dStuffv");
    HookTouchInterface();   // 2.19.5
    // 4.05.8: back on. 4.05.5 switched it off, and phones that still have a texdb pack in the game
    // folder (the v4.02 GTA V pack, another mod's textures, a half-copied update) got the 4.04.2
    // loading-screen crash / hang back. The guard is the same decoder with an end-of-buffer check, so it
    // costs nothing on good files.
    if(void* rle = (void*)aml->GetSym(pGameHandle, "_Z13RLEDecompressPhjPKhjj")) { HOOK(TexRLEDecompress, rle); logger->Info("Texture database RLE guard on (4.05.8)"); }   // 4.04.2
    { int hooked = 0; HOOK_IF(RwCamFarClip, "_Z23RwCameraSetFarClipPlaneP8RwCameraf"); HOOK_IF(RwCamFogDist, "_Z22RwCameraSetFogDistanceP8RwCameraf"); logger->Info("Fog: %d camera hooks", hooked); }   // 3.58
    HookGamepad();          // 3.39.2: controller
    {   // 4.13.4: main menu Multiplayer
        Game::InitMenu(pGameHandle);
        SET_TO(s_pPercentLoaded, aml->GetSym(pGameHandle, "_ZN14CLoadingScreen15m_PercentLoadedE"));
        int hooked = 0;
        HOOK_IF(MobileMenu_Update, "_ZN10MobileMenu6UpdateEv");   // 4.13.9: menu closed after a Multiplayer load
        // 4.13.25: the loading screen + MobileMenu::Render hooks are installed in OnAllModsLoaded (InstallMenuHooks)
        logger->Info("Main menu: %d hooks, percent %s", hooked, s_pPercentLoaded ? "yes" : "no");
    }

#ifdef AML32
    // GTA SA 2.00 (32-bit): the touch handler must be hooked through its PLT slot
    if(*(uint32_t*)(pGameLib + 0x202020) == 0xE8BDB001) HOOKPLT(AND_TouchEvent, pGameLib + 0x675DE4);
    else HOOKSYM(AND_TouchEvent, pGameHandle, "_Z14AND_TouchEventiiii");
#else
    HOOKSYM(AND_TouchEvent, pGameHandle, "_Z14AND_TouchEventiiii");
#endif

    s_bMpLoaded = true;
    MP::SetMenuApiReady();   // 4.13.11: PCMenu's MULTIPLAYER works from here on (no need to wait for OnAllModsLoaded)
    logger->Info("MP %s loaded. Data folder: %s", BYBIT("32-bit", "64-bit"), dir);
    MonetEmbed::Start();   // 4.13.32: MonetLoader for MP, built in (src/mp_monet.cpp)
    if(MonetEmbed::SeparateMoved())   // 4.13.64: an old separate libmonetloader.so was moved away - no duplicate next start
        MP::AddSystemMessage(0xFFDD33FF, "An old separate libmonetloader.so was moved out of the mods folder: MonetLoader for MP 4.0.0-mp is built into MP. Restart the game once.");
}

// 2.37: every AML mod is loaded now, so aml->HasMod() sees all of them.
// A player with CheatMenu (libCheatMenu.so / libCheatMenu64.so) is refused when joining any server.
// 4.13.25: PCMenu 1.2.8 hooks CLoadingScreen::RenderSplash / RenderLoadingBar / Init inline, and 4.13.23 hooked
// MobileMenu::Render inline - two mods patching the code of the same game function is what closed the game with no
// crash log (with ServerBrowserMode = mp too). Now, like PCMenu:
//  - MobileMenu::Render through its .got.plt slot (the build is checked first; another mod's slot hook is chained)
//  - the loading screen hooks only when PCMenu is not installed (PCMenu draws the loading screen then, and MP already
//    leaves it to PCMenu since 4.13.12)
#ifdef AML32
static const uintptr_t kGotMenuRender = 0x674254, kFpMenuRender = 0x299B65;   // GTA SA 2.00 armeabi-v7a (from PCMenu)
#else
static const uintptr_t kGotMenuRender = 0x846FE8, kFpMenuRender = 0x355DFC;   // GTA SA 2.10 arm64-v8a (from PCMenu)
#endif
// 5.02.63: another mod already moved libGTASA's MobileMenu::Render slot (PCMenu under any name, other menu mods)
static bool MP_MenuSlotTaken()
{
    if(!pGameLib || !pGameHandle) return false;
    const uintptr_t sym = aml->GetSym(pGameHandle, "_ZN10MobileMenu6RenderEv");
    if(!sym || ((sym - pGameLib) | 1) != (kFpMenuRender | 1)) return false;
    const uintptr_t cur = *(volatile uintptr_t*)(pGameLib + kGotMenuRender);
    return cur && cur != sym;
}
static bool PCMenuLoaded()   // any loaded .so with "PCMenu" in its file name (PCMenu64.so, libPCMenuT32.so, ...)
{
    FILE* m = fopen("/proc/self/maps", "r");
    if(!m) return false;
    char line[1024]; bool r = false;
    while(!r && fgets(line, sizeof(line), m))
    {
        const char* b = strrchr(line, '/'); if(!b) continue;
        if(strstr(b, "PCMenu") && strstr(b, ".so")) r = true;
    }
    fclose(m);
    return r;
}
// 5.02.63: is this game function already inline-hooked by another mod? AML / Dobby / And64InlineHook / Substrate
// start a patched function with an absolute jump: arm64 LDR X16/X17, #8 ; BR X16/X17 (or ADRP+BR), thumb LDR.W PC, [PC, #x]
static bool MP_CodeIsHooked(void* fn)
{
    if(!fn) return false;
#if defined(__aarch64__)
    const uint32_t* p = (const uint32_t*)((uintptr_t)fn & ~(uintptr_t)3);
    auto isBrX16X17 = [](uint32_t i) { return (i & 0xFFFFFC1Fu) == 0xD61F0000u && (((i >> 5) & 0x1F) == 16 || ((i >> 5) & 0x1F) == 17); };
    if((p[0] & 0xFF00001Eu) == 0x58000010u && isBrX16X17(p[1])) return true;                  // LDR X16/X17, =target ; BR
    if((p[0] & 0x9F00001Eu) == 0x90000010u && (isBrX16X17(p[1]) || isBrX16X17(p[2]))) return true;   // ADRP X16/X17 [; ADD] ; BR
    return false;
#else
    const uintptr_t a = (uintptr_t)fn;
    if(a & 1)
    {   // thumb: LDR.W PC, [PC, #imm]  = F8DF F0xx
        const uint16_t* t = (const uint16_t*)(a & ~(uintptr_t)1);
        return t[0] == 0xF8DF && (t[1] & 0xF000) == 0xF000;
    }
    const uint32_t* p = (const uint32_t*)a;
    return p[0] == 0xE51FF004u;                                   // ARM: LDR PC, [PC, #-4]
#endif
}
static bool MP_MenuSlotTaken();
extern "C" void MP_InstallTitleHook();
static void InstallMenuHooks(bool titleMenu)
{
    static bool done = false;
    if(done || !pGameLib || !pGameHandle) return;
    done = true;
    // 5.02.63: the loading screen is hooked through libGTASA's .got.plt slots (chained) whenever another mod got there
    // first - not only when a file named *PCMenu*.so is loaded. A menu mod under another name (64-bit, MobileMenu slot
    // already changed: "after another mod, chained") made 5.02.46 patch CLoadingScreen::RenderSplash a second time
    // with an inline hook and the game closed before the first title frame (mp_log.txt ended right after
    // "MobileMenu::Render slot hook on (after another mod, chained)"), the 4.13.25 crash again.
    const bool pcmenu = PCMenuLoaded();
    void* lsSplash = (void*)aml->GetSym(pGameHandle, "_ZN14CLoadingScreen12RenderSplashEv");
    void* lsBar    = (void*)aml->GetSym(pGameHandle, "_ZN14CLoadingScreen16RenderLoadingBarEv");
    const bool patched = MP_CodeIsHooked(lsSplash) || MP_CodeIsHooked(lsBar);
    const bool menuMod = MP_MenuSlotTaken();
    int hooked = 0;
    if(!pcmenu && !patched && !menuMod)
    {
        if(lsSplash) { HOOK(LS_RenderSplash, lsSplash); ++hooked; }
        if(lsBar)    { HOOK(LS_RenderLoadingBar, lsBar); ++hooked; }
        logger->Info("Loading screen: %d hooks", hooked);
    }
    else
    {   // 4.13.50: through libGTASA's own .got.plt slots (chained with the other mod's hook, no second patch of the
        // same code). PCMenu's PC loading screen still wins while it is on (MP::PCMenuLoadingActive in LS_RenderSplash).
        void** s1 = lsSplash ? Game::FindPltSlot(lsSplash, "_ZN14CLoadingScreen12RenderSplashEv") : nullptr;
        void** s2 = lsSplash ? Game::FindPltSlot(lsSplash, "_ZN14CLoadingScreen16RenderLoadingBarEv") : nullptr;
        if(s1 && *s1 && aml->HookPLT((void*)s1, (void*)&HookOf_LS_RenderSplash, (void**)&LS_RenderSplash)) ++hooked;
        if(s2 && *s2 && aml->HookPLT((void*)s2, (void*)&HookOf_LS_RenderLoadingBar, (void**)&LS_RenderLoadingBar)) ++hooked;
        logger->Info("Loading screen: %s - %d slot hooks (RenderSplash %s, RenderLoadingBar %s), no second patch of the game's code",
            pcmenu ? "PCMenu is installed" : patched ? "another mod already hooked it" : "another menu mod is installed",
            hooked, s1 ? "slot" : "no slot", s2 ? "slot" : "no slot");
    }
    // 4.13.51: MobileMenu::Render is hooked in every mode now (slot hook, chained): the [MultiPlayer] button is drawn
    // from there on the title menu, where the game has no 2D pass
    if(!titleMenu) logger->Info("Title menu: ServerBrowserMode = default - the game's own menu + the [MultiPlayer] button (MobileMenu::Render hook)");
    MP_InstallTitleHook();
}
// 4.13.34: also from MP Settings > Display > Main menu (switching from default to neon / mp without a restart)
extern "C" void MP_InstallTitleHook()
{
    static bool done = false;
    if(done || !pGameLib || !pGameHandle) return;
    done = true;
    const bool pcmenu = PCMenuLoaded();
    const uintptr_t sym = aml->GetSym(pGameHandle, "_ZN10MobileMenu6RenderEv");
    const uintptr_t slot = pGameLib + kGotMenuRender;
    uintptr_t cur = 0;
    if(sym && ((sym - pGameLib) | 1) == (kFpMenuRender | 1))
    {
        cur = *(volatile uintptr_t*)slot;
        if(cur)
        {
            const bool ok = aml->HookPLT((void*)slot, (void*)&HookOf_MobileMenu_Render, (void**)&MobileMenu_Render);
            logger->Info("Neon menu: MobileMenu::Render slot hook %s (%s)", ok ? "on" : "FAILED", cur == sym ? "untouched" : "after another mod, chained");
            MP::SetTitleHookInstalled(ok);
            return;
        }
    }
    if(sym)
    {   // 5.01.08: another libGTASA.so build: look the .got.plt slot up (like the loading screen hooks), chained with
        // PCMenu / other mods - before this, PCMenu on such a build meant no hook at all and neon_mode.txt did nothing
        void** s = Game::FindPltSlot((void*)sym, "_ZN10MobileMenu6RenderEv");
        if(s && *s)
        {
            const bool ok = aml->HookPLT((void*)s, (void*)&HookOf_MobileMenu_Render, (void**)&MobileMenu_Render);
            logger->Info("Neon menu: MobileMenu::Render slot hook (found slot, other build) %s", ok ? "on" : "FAILED");
            if(ok) { MP::SetTitleHookInstalled(true); return; }
        }
    }
    if(sym && !pcmenu)
    {   // 4.13.33: another libGTASA.so build: a normal (inline) hook on MobileMenu::Render, so neon / mp still show
        HOOK(MobileMenu_Render, (void*)sym);
        MP::SetTitleHookInstalled(true);
        logger->Info("Neon menu: this libGTASA.so is not the known build - MobileMenu::Render inline hook on (%p)", (void*)sym);
        return;
    }
    logger->Info("Neon menu: this libGTASA.so is not the known build (MobileMenu::Render %p%s) - no title menu hook, ServerBrowserMode = neon works on the black screen only", (void*)sym, pcmenu ? ", PCMenu installed" : "");
}

ON_ALL_MODS_LOAD()
{
    ModScan::Scan();
    SurfaceGuard::Check("all mods loaded");   // 5.02.66: a mod's hook patch may have damaged a surface getter
    JPatchGuardSetup();   // 4.13.8: on top of JPatch's CCam::Process hook
    if(s_bMpLoaded) MP::InitMainMenu();   // 4.13.4: [Multiplayer] on the game's main menu (SAUtils tile)
    // 4.13.30: ServerBrowserMode = default: MP does not touch the game's title menu at all (no MobileMenu::Render hook)
    if(s_bMpLoaded) InstallMenuHooks(MP::TitleMenuHookWanted());   // 4.13.25
    if(ModScan::CheatMenu()) logger->Info("MP: %s found - you can't join or host servers while it is installed", ModScan::What());
}
