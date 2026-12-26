// MP 4.13.4: [Multiplayer] on the game's main menu (next to Resume / Start Game / Settings).
//
//  tap Multiplayer -> the newest save loads (no save = a new game) behind an MP loading screen that
//  looks like the MP launcher panel (not the game's loading splashes) -> a black screen ("the hologram"):
//  the player waits invisible + frozen at Grove Street, no game sound -> after 5 s + 20 ticks (6 s) the
//  MP launcher (server UI) opens on top of the black -> pick a server and join. Leaving / losing the
//  server = the black screen again and the launcher comes back after 6 s.
//
// The tile is added through SAUtils when it is installed; without SAUtils MP draws its own tile on the
// main menu (bottom left, where the menu has no buttons).

static std::atomic<bool> s_bMenuMp{false};       // Multiplayer mode (the tile was tapped)
static std::atomic<bool> s_bMenuMpBlack{false};  // the black hologram screen is up (game thread -> HUD)
static std::atomic<int>  s_nMenuMpPct{-1};       // black-screen countdown 0..100 (-1 = no loading panel)
static std::atomic<bool> s_bMenuMpCard{false};   // launcher closed on the black screen: [Servers] / [Single player]
static bool     s_bMenuMpTile = false;           // SAUtils has our tile
static bool     s_bMenuMpOn = true;              // MainMenuMultiplayer (MP.ini)
static bool     s_bMenuMpCfg = true;             // 4.13.49: MainMenuMultiplayer itself (1 = the [MultiPlayer] button with ServerBrowserMode = default too)
static uint64_t s_nMenuMpTapAt = 0;
static uint64_t s_nMenuMpBlackAt = 0;
static bool     s_bMenuMpHeld = false;           // player frozen + invisible by us
static bool     s_bMenuMpMuted = false;
static bool     s_bMenuMpLaunched = false;       // the launcher was opened for this black screen
static std::atomic<bool> s_bMenuMpExit{false};
static std::atomic<bool> s_bMenuMpRelease{false};   // 5.02.98: server lost -> release the hold on the game thread
static std::atomic<bool> s_bMenuMpLoaded{false};  // the Multiplayer load is done (no more MP loading screen)   // [Single player] tapped (HUD -> game thread)
static const uint64_t kMenuMpDelayMs = 5000 + 20 * 50;   // 5 s + 20 game ticks (50 ms) = 6 s
// 4.13.9: one percent for the whole Multiplayer load (it went 0..99 for the game's load, then 0..100 again
// for the black-screen countdown): game load = 0..90, countdown = 90..100, never goes back, 100 is held
// 0.5 s before the server select opens. After the load the game's menu (pause menu) is closed for you.
static const uint64_t kMenuMpHold100Ms = 500;
static std::atomic<float>    s_fMenuMpShown{0.0f};    // the percent on screen (only goes up)
static std::atomic<bool>     s_bMenuMpViaLoad{false}; // this countdown follows a save load (90..100)
static std::atomic<uint64_t> s_nMenuMpSplashMs{0};    // last frame of the game's loading screen
static std::atomic<bool>     s_bMenuMpCloseMenu{false};   // close the game's menu once the load is done
// 4.13.10: after a save load the 6 s countdown is skipped (the custom screen stayed up for seconds after the game had
// loaded): 100 % is held 0.4 s, the screen fades to black in 0.5 s, then the server select opens. Coming back from a
// server keeps the countdown.
static const uint64_t kMenuMpQuickHoldMs = 400, kMenuMpFadeMs = 500;
static bool              s_bMenuMpQuick = false;      // this black screen follows a save load
static std::atomic<int>  s_nMenuMpFade{0};            // 0..255 black over the loading screen
// 5.02.32: the rescue card on a black screen with nothing on it (MenuMpRescueCard)
static std::atomic<uint64_t> s_nMenuMpUiMs{0};    // last HUD frame something of MP was drawn over the black
static std::atomic<int>      s_nMenuMpRescue{0};  // 1 = Servers, 2 = Single player (HUD -> game thread)
// 5.02.64: one loading screen for the whole Multiplayer load. A join from the neon Browse servers page showed the neon
// "CONNECTING TO MULTIPLAYER" cover (native, mp_neon.inc) on the game's menus and MP's Multiplayer loading screen
// (ImGui, DrawMenuLoading) on the game's loading screen, back and forth. Now MP's loading screen also covers the game's
// menus before and after the load (DrawMenuMpFront); the neon cover only eats taps then (and is the fallback).
static std::atomic<uint64_t> s_nMenuMpCoverMs{0};  // last HUD frame the loading screen covered the game's menus
static bool s_bMenuMpCoverPass = false;             // DrawMenuLoading is drawing that cover (no splash time, no jump)

static bool s_bMenuMpViaApi = false;   // 4.13.11: started by another mod (PCMenu), works even with MainMenuMultiplayer = 0
// 4.13.22: ServerBrowserMode = neon / mp / default (mp_neon.inc)
enum { NEON_MODE_DEFAULT = 0, NEON_MODE_MP = 1, NEON_MODE_NEON = 2 };
static int  s_nNeonMode = NEON_MODE_DEFAULT;   // 4.13.30: default until InitMainMenu reads the ini
static bool s_bNeonPendingJoin = false;   // a server picked on the neon title menu: joined after the Multiplayer load
static bool NeonOn() { return s_nNeonMode == NEON_MODE_NEON; }   // 4.13.23: ServerBrowserMode alone (an old MainMenuMultiplayer = 0 no longer hides it)
static bool NeonDraw();          // mp_neon.inc
static bool NeonPendingJoin();   // mp_neon.inc
// 4.13.52: the native title tile is added when the game builds its title menu: not with the neon title (it paints its
// own menu) unless the neon title failed
static bool NativeTileWanted()
{
    if(s_bMenuMp.load()) return false;
    if(Game::LocalPed() > 0) return false;   // 5.02.88: a game is loaded = the pause menu (Resume): no tile there
    if(NeonOn()) return HUD::TitleMenuBroken() || NeonPaint::Failed();
    // 5.02.88: ServerBrowserMode = default (no neon_mode.txt) = the game's own menu only, no [MultiPlayer] tile
    if(s_nNeonMode == NEON_MODE_DEFAULT) return s_bMenuMpViaApi;
    return true;
}
static void MenuMpTap(void*)
{
    if(!s_bMenuMpOn && !s_bMenuMpViaApi) return;
    const bool again = s_bMenuMp.load();
    s_bMenuMp = true; s_bMenuMpExit = false;
    s_nMenuMpTapAt = MP_NowMs();
    if(again && Game::LocalPed() > 0) { logger->Info("Main menu: Multiplayer (already on)"); return; }
    s_bMenuMpLoaded = false;
    s_fMenuMpShown = 0.0f; s_bMenuMpViaLoad = true; s_nMenuMpSplashMs = 0; s_bMenuMpCloseMenu = true;
    int slot = Game::NewestSaveSlot();
    bool ok = slot >= 0 ? Game::RequestLoadSlot(slot) : Game::RequestNewGame();
    logger->Info("Main menu: Multiplayer -> %s %d (%s)", slot >= 0 ? "load slot" : "new game", slot + 1, ok ? "ok" : "failed");
    if(!ok) s_bMenuMp = false;
}

// 4.13.10: the "MPMultiplayer" AML interface: other mods (PCMenu's MULTIPLAYER button) start the same Multiplayer flow
// as the main menu tile.  struct { int version; void (*Multiplayer)(); int (*Available)(); }  (version 1)
// 4.13.11: ready as soon as MP's OnModLoad got through (MP::SetMenuApiReady). 4.13.10 waited for OnAllModsLoaded and
// MainMenuMultiplayer = 1, so PCMenu said "MULTIPLAYER NOT AVAILABLE" with MP installed when that call never came
// (older AML) or the tile was switched off.
static std::atomic<bool> s_bMenuMpReady{false};
static void LookUpPCMenuLoading();   // 4.13.12 (below)
static void MpApiMultiplayer()
{
    if(!s_bMenuMpReady.load()) { logger->Info("MPMultiplayer: called before MP finished loading - ignored"); return; }
    logger->Info("MPMultiplayer: Multiplayer requested by another mod (PCMenu)");
    s_bMenuMpViaApi = true; LookUpPCMenuLoading(); MenuMpTap(nullptr);
}
static int  MpApiAvailable() { return s_bMenuMpReady.load() ? 1 : 0; }
static int  MpApiLoading() { return MP::MenuMpLoading() ? 1 : 0; }   // 4.13.12: PCMenu shows "CONNECTING TO MULTIPLAYER"
static std::atomic<uint64_t> s_nNeonUpMs{0};   // 4.13.25: the last game-thread frame the neon title menu was up
static int  MpApiNeonMenu() { const uint64_t t = s_nNeonUpMs.load(); return t && MP_NowMs() - t < 500 ? 1 : 0; }   // PCMenu 1.2.9 stands aside
static MP::MultiplayerApi s_MpApi = { 3, MpApiMultiplayer, MpApiAvailable, MpApiLoading, MpApiNeonMenu };
// 4.13.12: PCMenu 1.2.6+ registers "PCMenuLoading". While its PC loading screen is on, MP leaves the loading screen to
// it (before, MP's panel covered it whenever MULTIPLAYER loaded the game). Looked up on the main thread only.
struct PCMenuLoadingApi { int version; int (*Active)(); };
static std::atomic<PCMenuLoadingApi*> s_pPcLoading{nullptr};
static void LookUpPCMenuLoading()
{
    if(s_pPcLoading.load()) return;
    PCMenuLoadingApi* a = (PCMenuLoadingApi*)GetInterface("PCMenuLoading");
    if(a && a->version >= 1 && a->Active) { s_pPcLoading = a; logger->Info("PCMenu loading screen found: MP uses it for Multiplayer loads"); }
}
bool MP::PCMenuLoadingActive() { PCMenuLoadingApi* a = s_pPcLoading.load(); return a && a->Active() != 0; }
MP::MultiplayerApi* MP::GetMultiplayerApi() { return &s_MpApi; }
void MP::SetMenuApiReady() { s_bMenuMpReady = true; }
// the same API as a plain export, for mods that look MP up with dlsym (no AML interface list needed)
extern "C" __attribute__((visibility("default"))) void* MP_GetMultiplayerApi() { return &s_MpApi; }

bool MP::TitleMenuHookWanted() { return s_nNeonMode == NEON_MODE_NEON; }   // 4.13.30 / 4.13.35: mp needs no menu hook (ImGui button)
// 4.13.33: ServerBrowserMode straight from files/TYFMC/TYFMC.MP.ini on the disk. AML keeps the ini in memory and
// rewrites the whole file on every save, so a value typed in by hand while the game ran was put back to the old
// one at the next save (the mode "stayed default"). The file is read before every save now and the hand-edited
// value wins.
static char s_szModeKnown[24] = "";
static bool ReadIniKey(const char* section, const char* key, char* out, size_t n)
{
    const std::string path = TYFMC::IniPath("MP");
    FILE* f = fopen(path.c_str(), "rb");
    if(!f) return false;
    char line[512]; bool inSec = false, found = false;
    while(fgets(line, sizeof(line), f))
    {
        char* p = line; while(*p == ' ' || *p == '\t') ++p;
        if(*p == '[') { char* e = strchr(p, ']'); inSec = e && (size_t)(e - p - 1) == strlen(section) && !strncasecmp(p + 1, section, strlen(section)); continue; }
        if(!inSec || *p == ';' || *p == '#') continue;
        char* eq = strchr(p, '='); if(!eq) continue;
        char* ke = eq; while(ke > p && (ke[-1] == ' ' || ke[-1] == '\t')) --ke;
        if((size_t)(ke - p) != strlen(key) || strncasecmp(p, key, ke - p)) continue;
        char* v = eq + 1; while(*v == ' ' || *v == '\t' || *v == '"') ++v;
        size_t l = strlen(v); while(l && (v[l - 1] == '\r' || v[l - 1] == '\n' || v[l - 1] == ' ' || v[l - 1] == '\t' || v[l - 1] == '"' || v[l - 1] == ';')) v[--l] = 0;
        snprintf(out, n, "%s", v); found = true; break;
    }
    fclose(f);
    return found;
}
static int ModeFromString(char* m)
{
    for(char* c = m; *c; ++c) *c = (char)tolower((unsigned char)*c);
    if(!strcmp(m, "mp") || !strcmp(m, "launcher") || !strcmp(m, "1") || !strcmp(m, "multiplayer")) { MP_CopyStr(m, "mp", 24); return NEON_MODE_MP; }
    if(!strcmp(m, "neon") || !strcmp(m, "2") || !strcmp(m, "new")) { MP_CopyStr(m, "neon", 24); return NEON_MODE_NEON; }
    MP_CopyStr(m, "default", 24); return NEON_MODE_DEFAULT;
}
static bool s_bTitleHookOn = false;
extern "C" void MP_InstallTitleHook();   // main.cpp
static void ApplyMode(int mode)
{
    s_nNeonMode = mode;
    // 4.13.49: default + MainMenuMultiplayer = 1 = the game's own menu with the [MultiPlayer] button (0 = no button).
    // mp / neon always show their menu.
    // 4.13.51: the [MultiPlayer] button is always on (TYFMC.MP.ini kept going back to its defaults, so a 0 there
    // hid the button for good)
    s_bMenuMpCfg = true; s_bMenuMpOn = true;
}
// 5.01.07: files/TYFMC/MP/neon_mode.txt = the neon title menu (no [MultiPlayer] button) for as long as the file is
// there; remove it and the menu goes back to TYFMC.MP.ini's ServerBrowserMode (default = the game's menu + the
// [MultiPlayer] button). The ini is never changed by the file, it is checked every 2 s, so no restart is needed.
static int  s_nIniMode = NEON_MODE_DEFAULT;   // the mode TYFMC.MP.ini / MP Settings asked for
static bool s_bNeonFile = false;
static std::string s_szNeonFileAt;   // 5.01.08: where neon_mode.txt was found
// 5.01.08: neon_mode.txt in files/TYFMC/MP/ under any spelling a file manager makes (Neon_Mode.TXT, neon_mode (1).txt,
// neon_mode.txt.txt, neon-mode.txt, "neon mode.txt", neon_mode), also in MP/neon/, files/TYFMC/, files/ and files/MP/
static bool NeonNameOk(const char* n)
{
    char l[96]; size_t k = 0;
    for(; n[k] && k + 1 < sizeof(l); ++k) l[k] = (char)tolower((unsigned char)n[k]);
    l[k] = 0;
    for(char* c = l; *c; ++c) if(*c == '-' || *c == ' ') *c = '_';
    return !strncmp(l, "neon_mode", 9) || !strncmp(l, "neonmode", 8);
}
static bool NeonFileIn(const std::string& dir)
{
    DIR* d = opendir(dir.c_str());
    if(!d) return false;
    bool hit = false;
    while(dirent* e = readdir(d))
    {
        if(e->d_name[0] == '.' || !NeonNameOk(e->d_name)) continue;
        if(strstr(e->d_name, "status")) continue;   // neon_mode_status.txt is MP's own report
        const std::string p = dir + "/" + e->d_name;
        struct stat st;
        if(stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode)) { hit = true; s_szNeonFileAt = p; break; }
    }
    closedir(d);
    return hit;
}
static bool NeonFileThere()
{
    const char* dd = MP::DataDir();
    if(!dd || !dd[0]) return false;
    const std::string mp = dd;
    if(NeonFileIn(mp) || NeonFileIn(mp + "/neon")) return true;
    std::string up = mp; size_t sl = up.rfind('/');
    if(sl != std::string::npos)
    {
        up.resize(sl);                                   // files/TYFMC
        if(NeonFileIn(up)) return true;
        size_t s2 = up.rfind('/');
        if(s2 != std::string::npos)
        {
            const std::string files = up.substr(0, s2);  // files
            if(NeonFileIn(files) || NeonFileIn(files + "/MP")) return true;
        }
    }
    s_szNeonFileAt.clear();
    return false;
}
static void NeonStatusWrite(bool force);   // mp_neon.inc
static void NeonUnhide();                  // mp_neon.inc
static void SetMode(int iniMode)   // what the ini / Settings want, neon_mode.txt on top
{
    s_nIniMode = iniMode;
    ApplyMode(s_bNeonFile ? NEON_MODE_NEON : iniMode);
}
static void NeonFileTick(uint64_t now)
{
    static uint64_t s_at = 0;
    if(now - s_at < 2000) return;
    s_at = now;
    const bool there = NeonFileThere();
    if(there == s_bNeonFile) { NeonStatusWrite(false); return; }
    s_bNeonFile = there;
    SetMode(s_nIniMode);
    if(there)
    {
        // 5.01.08: an earlier failed texture load / caught title crash no longer keeps the neon menu off for the run
        NeonPaint::Retry();
        HUD::TitleMenuRetry();
        NeonUnhide();
        if(!s_bTitleHookOn) MP_InstallTitleHook();
    }
    logger->Info("Main menu: neon_mode.txt %s%s%s - %s", there ? "found" : "removed", there ? " at " : "", there ? s_szNeonFileAt.c_str() : "",
        there ? "the neon title menu, no [MultiPlayer] button" : "back to ServerBrowserMode from TYFMC.MP.ini");
    NeonStatusWrite(true);
}
// 4.13.49: MainMenuMultiplayer = 1 / 0 (also on / off / true / false, a "// comment" after the value is fine)
static bool ParseOnOff(const char* v, bool def)
{
    while(*v == ' ' || *v == '\t') ++v;
    if(!*v || *v == '/' || *v == ';' || *v == '#') return def;
    if(!strncasecmp(v, "on", 2) || !strncasecmp(v, "true", 4) || !strncasecmp(v, "yes", 3)) return true;
    if(!strncasecmp(v, "off", 3) || !strncasecmp(v, "false", 5) || !strncasecmp(v, "no", 2)) return false;
    return atoi(v) != 0;
}
static bool s_bModeSelfWrite = false;   // 4.13.35: MP Settings writes the mode itself (not a hand edit)
static void CfgBeforeSave(Config* c)
{
    if(c != ::cfg || s_bModeSelfWrite) return;
    {   // 4.13.49: MainMenuMultiplayer typed in by hand while the game runs
        char v[64];
        if(ReadIniKey("MP", "MainMenuMultiplayer", v, sizeof(v)))
        {
            const bool on = true;   // 4.13.51: always on
            (void)ParseOnOff;
            if(on != s_bMenuMpCfg)
            {
                s_bMenuMpCfg = on; ApplyMode(s_nNeonMode);
                ConfigEntry* e = ::cfg->Bind("MainMenuMultiplayer", on, "MP"); if(e) { e->SetBool(on); delete e; }
                logger->Info("Main menu: MainMenuMultiplayer = %d (changed in TYFMC.MP.ini by hand)", on ? 1 : 0);
            }
        }
    }
    char m[24];
    if(!ReadIniKey("MP", "ServerBrowserMode", m, sizeof(m))) return;
    char low[24]; MP_CopyStr(low, m, sizeof(low));
    const int mode = ModeFromString(low);
    if(!strcmp(low, s_szModeKnown)) return;
    logger->Info("Main menu: ServerBrowserMode changed in TYFMC.MP.ini by hand: %s -> %s%s", s_szModeKnown, low,
        (mode == NEON_MODE_NEON && !s_bTitleHookOn) ? " (restart the game to see it)" : "");
    MP_CopyStr(s_szModeKnown, low, sizeof(s_szModeKnown));
    ConfigEntry* e = ::cfg->Bind("ServerBrowserMode", low, "MP"); e->SetString(low); delete e;
    if(mode != NEON_MODE_NEON || s_bTitleHookOn) SetMode(mode);
}
void MP::SetTitleHookInstalled(bool on) { s_bTitleHookOn = on; }
// 4.13.34: MP Settings > Display > Main menu
extern "C" void MP_InstallTitleHook();   // main.cpp
int MP::MainMenuMode() { return s_nNeonMode; }
void MP::SetMainMenuMode(int mode)
{
    static const char* const kN[] = { "default", "mp", "neon" };
    const char* n = mode == NEON_MODE_NEON ? kN[2] : mode == NEON_MODE_MP ? kN[1] : kN[0];
    SetMode(mode == NEON_MODE_NEON ? NEON_MODE_NEON : mode == NEON_MODE_MP ? NEON_MODE_MP : NEON_MODE_DEFAULT);
    if(s_bNeonFile && mode != NEON_MODE_NEON) MP::AddSystemMessage(0xFFDD33FF, "neon_mode.txt is in the MP folder: the neon menu stays until you delete it.");
    MP_CopyStr(s_szModeKnown, n, sizeof(s_szModeKnown));
    {   // 4.13.35: 4.13.34's save read the old value back from the disk and put it back (the switch "did nothing")
        s_bModeSelfWrite = true;
        ConfigEntry* e = ::cfg->Bind("ServerBrowserMode", n, "MP"); if(e) { e->SetString(n); delete e; } ::cfg->Save();
        s_bModeSelfWrite = false;
    }
    if(s_nNeonMode == NEON_MODE_NEON && !s_bTitleHookOn) MP_InstallTitleHook();
    logger->Info("Main menu: ServerBrowserMode = %s (MP Settings, title hook %s)", n, s_bTitleHookOn ? "on" : "off");
}
bool MP::MainMenuHookOn() { return s_bTitleHookOn; }
bool MP::MainMenuMpButton() { return s_bMenuMpCfg; }
// 4.13.51: the game does not run its 2D pass (Render2dStuff -> HUD::Render) on the title menu, so the button was never
// drawn there (Screenshot_20261115-063446.png: nothing of MP on the title). main.cpp draws MP's ImGui frame from
// MobileMenu::Render when this is true and no 2D pass ran.
bool MP::TitleButtonWanted()
{
    if(s_bMenuMpTile) return false;   // 4.13.52: the game's own tile, nothing of MP drawn on the title menu
    if(s_bMenuMp.load() || MenuMpBlack()) return false;
    if(NeonOn() && !(HUD::TitleMenuBroken() || NeonPaint::Failed())) return false;   // the neon title paints itself
    return Game::IsMainMenuShown() && Game::LocalPed() <= 0;
}
void MP::SetMainMenuMpButton(bool on)
{
    on = true;   // 4.13.51: always on
    s_bMenuMpCfg = on; ApplyMode(s_nNeonMode);
    s_bModeSelfWrite = true;
    ConfigEntry* e = ::cfg->Bind("MainMenuMultiplayer", on, "MP"); if(e) { e->SetBool(on); delete e; } ::cfg->Save();
    s_bModeSelfWrite = false;
    logger->Info("Main menu: MainMenuMultiplayer = %d (MP Settings)", on ? 1 : 0);
}

void MP::InitMainMenu()
{
    // 4.13.51: MainMenuMultiplayer is always 1 now (written back as 1, a 0 is ignored)
    s_bMenuMpCfg = true;
    {
        char v[64];
        if(ReadIniKey("MP", "MainMenuMultiplayer", v, sizeof(v)) && !ParseOnOff(v, true)) logger->Info("Main menu: MainMenuMultiplayer = 0 ignored - the [MultiPlayer] button is always on (4.13.51)");
        ConfigEntry* e = ::cfg->Bind("MainMenuMultiplayer", s_bMenuMpCfg, "MP"); if(e) { e->SetBool(s_bMenuMpCfg); delete e; }
    }
    s_bMenuMpOn = s_bMenuMpCfg;
    {   // 4.13.22: ServerBrowserMode = neon (the neon title menu + server browser) / mp (the [Multiplayer] tile + the
        // launcher panel) / default (the game's own menu only)
        // 4.13.33: the value on the disk wins (see CfgBeforeSave); no more "set back to default" on start.
        char m[24] = "default";
        ::cfg->GetString(m, sizeof(m), "ServerBrowserMode", "default", "MP");
        char disk[24];
        const std::string ini = TYFMC::IniPath("MP");
        if(ReadIniKey("MP", "ServerBrowserMode", disk, sizeof(disk))) { if(strcasecmp(disk, m)) logger->Info("Main menu: ServerBrowserMode %s in %s (AML had %s)", disk, ini.c_str(), m); MP_CopyStr(m, disk, sizeof(m)); }
        else logger->Info("Main menu: no ServerBrowserMode in %s yet - written as %s", ini.c_str(), m);
        if(::cfg->GetInt("ServerBrowserModeReset", 0, "MP") < 41330) { ConfigEntry* r = ::cfg->Bind("ServerBrowserModeReset", 0, "MP"); r->SetInt(41330); delete r; }
        if(!m[0]) MP_CopyStr(m, "default", sizeof(m));
        s_bNeonFile = NeonFileThere();   // 5.01.07
        SetMode(ModeFromString(m));
        if(s_bNeonFile) logger->Info("Main menu: neon_mode.txt in the MP folder - the neon title menu (no [MultiPlayer] button) until it is deleted");
        MP_CopyStr(s_szModeKnown, m, sizeof(s_szModeKnown));
        { ConfigEntry* e = ::cfg->Bind("ServerBrowserMode", m, "MP"); e->SetString(m); delete e; ::cfg->Save(); }   // written to TYFMC.MP.ini
        Config::s_fnBeforeSave = CfgBeforeSave;
        logger->Info("Main menu: ServerBrowserMode = %s (neon = new main menu, mp = [Multiplayer] button on the game's menu, default = nothing) - %s", m, ini.c_str());
    }
    LookUpPCMenuLoading();
    if(!s_bMenuMpOn) { logger->Info("Main menu: Multiplayer tile off (MainMenuMultiplayer = 0 and ServerBrowserMode = default)"); return; }
    // 4.13.13: no SAUtils tile any more - SAUtils puts it on the pause menu too.
    // 4.13.52: [MultiPlayer] is a real tile of the game's title menu (Game::InstallMainMenuTile, menutile.cpp):
    // the game draws and touches it like Resume / Start Game / Settings, never on the pause menu. MP's own drawn
    // tile (DrawMenuMpFront) is only the fallback for game builds the native tile does not support.
    s_bMenuMpTile = Game::InstallMainMenuTile(MenuMpTap, &NativeTileWanted);
    logger->Info("Main menu: Multiplayer tile on the title menu only (%s)", s_bMenuMpTile ? "the game's own tile" : "MP's fallback tile");
}

static void MenuMpRelease(int ped)
{
    if(s_bMenuMpMuted) { Game::SetGameSoundFader(1.0f); s_bMenuMpMuted = false; }
    if(s_bMenuMpHeld)
    {
        s_bMenuMpHeld = false;
        if(ped > 0) { Game::FreezeChar(ped, false); Game::SetCharVisible(ped, true); }
        if(!FloatMenu::IsModal()) { Game::ShowGameHud(true); Game::SetPlayerControl(true); }
    }
    s_bMenuMpBlack = false; s_nMenuMpPct = -1; s_bMenuMpCard = false;
}

// 5.02.71: a network to join over (checked at most once a second - LAN::HasNetwork reads the interfaces)
static bool MenuMpOnline()
{
    static uint64_t s_nAt = 0; static bool s_bOn = true;
    const uint64_t now = MP_NowMs();
    if(!s_nAt || now - s_nAt > 1000) { s_nAt = now; s_bOn = LAN::HasNetwork() || s_bLocalhostMode || MP::IsHosting() || Online::IsConnected(); }
    return s_bOn;
}

// game thread, every frame (before the join flow, so the join screen's own HUD / camera calls win)
static void MenuMpProcess(int ped, uint64_t now)
{
    if(s_bMenuMpRelease.exchange(false) && ped > 0) MenuMpRelease(ped);   // 5.02.98 (MenuMpServerLost)
    if(!s_bMenuMp.load()) return;
    if(s_bMenuMpExit.exchange(false))
    {   // [Single player]: the normal game, right where the save put you... at Grove Street
        if(FloatMenu::IsPageOpen(FloatMenu::PAGE_SERVER)) FloatMenu::ClosePage(FloatMenu::PAGE_SERVER);
        MenuMpRelease(ped);
        s_bMenuMp = false;
        logger->Info("Main menu: Multiplayer -> single player");
        return;
    }
    if(ped <= 0 || !Game::IsReady() || Game::IsFrontendMenu()) return;   // still loading / in the menu
    if(const int rq = s_nMenuMpRescue.exchange(0))
    {   // 5.02.32: the rescue card on a black screen with nothing on it
        logger->Info("Main menu: rescue card -> %s", rq == 2 ? "single player" : "servers");
        if(client.GetState() != NET_DISCONNECTED) LeaveServer(nullptr);
        s_bNeonPendingJoin = false;
        if(rq == 2)
        {
            if(FloatMenu::IsPageOpen(FloatMenu::PAGE_SERVER)) FloatMenu::ClosePage(FloatMenu::PAGE_SERVER);
            MenuMpRelease(ped); s_bMenuMp = false; s_nMenuMpUiMs = 0;
            return;
        }
        FloatMenu::OpenPage(FloatMenu::PAGE_SERVER);
    }
    const int st = client.GetState();
    const bool black = st != NET_CONNECTED && !JoinScreenUp();
    if(!black)
    {
        if(s_bMenuMpBlack.load() || s_bMenuMpHeld || s_bMenuMpMuted) { MenuMpRelease(ped); logger->Info("Main menu: Multiplayer -> on the server"); }
        s_bMenuMpLaunched = false;
        return;
    }
    if(!s_bMenuMpBlack.load())
    {   // the black hologram: Grove Street, invisible, frozen, no HUD, no sound
        s_bMenuMpBlack = true; s_bMenuMpLoaded = true;
        s_nMenuMpBlackAt = now; s_nMenuMpUiMs = 0;   // 5.02.32: the rescue card's 5 s start now
        s_bMenuMpQuick = s_bMenuMpViaLoad.load(); s_nMenuMpFade = 0;
        if(!s_bMenuMpViaLoad.load()) s_fMenuMpShown = 0.0f;   // back from a server: the countdown alone, 0..100
        s_bMenuMpLaunched = false; s_bMenuMpCard = false;
        if(st == NET_DISCONNECTED) SpawnLight(ped, kGroveStreet, kGroveHeading, false);
        Game::FreezeChar(ped, true); Game::SetCharVisible(ped, false);
        Game::ShowGameHud(false); Game::SetPlayerControl(false);
        s_bMenuMpHeld = true;
        logger->Info("Main menu: Multiplayer -> black screen (server select in %u ms)", (unsigned)kMenuMpDelayMs);
    }
    Game::SetGameSoundFader(0.0f); s_bMenuMpMuted = true;   // every frame: the game sets its faders back
    if(now % 1000 < 40)
    {   // scripts / the launcher switch these back: again every second
        Game::FreezeChar(ped, true); Game::SetCharVisible(ped, false);
        Game::ShowGameHud(false); Game::SetPlayerControl(false);
    }
    const uint64_t t = now - s_nMenuMpBlackAt;
    if(!s_bMenuMpLaunched)
    {
        const uint64_t delay = s_bMenuMpQuick ? 0 : kMenuMpDelayMs, hold = s_bMenuMpQuick ? kMenuMpQuickHoldMs : kMenuMpHold100Ms;
        const uint64_t fade = s_bMenuMpQuick ? kMenuMpFadeMs : 0;
        if(st == NET_DISCONNECTED && t < delay + hold + fade)
        {
            s_nMenuMpPct = t < delay ? (int)(t * 100 / delay) : 100;
            s_nMenuMpFade = t > delay + hold ? (int)((t - delay - hold) * 255 / (fade ? fade : 1)) : 0;
            s_bMenuMpCard = false; return;
        }
        s_nMenuMpPct = -1; s_nMenuMpFade = 0;
        s_bMenuMpViaLoad = false;
        s_bMenuMpLaunched = true;
        if(st == NET_DISCONNECTED)
        {   // 4.13.22: a server picked on the neon title menu is joined now; the neon menu is the server select
            if(!MenuMpOnline()) {}   // 5.02.71: no network: single player below (the join would only fail)
            else if(NeonPendingJoin()) {}
            else if(!NeonOn()) FloatMenu::OpenPage(FloatMenu::PAGE_SERVER);
        }
    }
    // 5.02.71: Wi-Fi and mobile data off: a Multiplayer load (neon Browse servers / a server picked on the title) stayed
    //  on the black screen / "SEARCHING FOR SERVERS..." forever - the join failed with a chat line nobody could see
    //  there. Now, with no network (and no localhost / own server), the game goes on as single player right where the
    //  save put you, with a notice; Multiplayer works again from the menu once a network is back.
    if(s_bMenuMpLaunched && st == NET_DISCONNECTED && !MenuMpOnline())
    {
        s_bNeonPendingJoin = false;
        if(FloatMenu::IsPageOpen(FloatMenu::PAGE_SERVER)) FloatMenu::ClosePage(FloatMenu::PAGE_SERVER);
        MenuMpRelease(ped); s_bMenuMp = false; s_nMenuMpUiMs = 0; s_bMenuMpLaunched = false;
        logger->Info("Main menu: Multiplayer -> no Wi-Fi / mobile data: single player (offline)");
        SysMsg(COL_YELLOW, "No Wi-Fi / mobile data - playing offline (single player). Turn a network on and open the MP menu to join a server.");
        return;
    }
    s_bMenuMpCard = !NeonOn() && st == NET_DISCONNECTED && !FloatMenu::IsPageOpen(FloatMenu::PAGE_SERVER);
}

// 5.02.98: a server joined from the main menu (Multiplayer load, neon or not) is lost - the host left, it closed or the
// connection dropped. Before, MP went back to its black Multiplayer screen (the neon loading screen) and then the old
// neon server menu. Now the Multiplayer load is over: you stay in the world where you are (like Resume + join) and play
// offline; a rejoin / another server runs from the MP menu as usual. Only a Leave you tap yourself keeps the old flow.
static void MenuMpServerLost()
{
    if(!s_bMenuMp.load()) return;
    s_bMenuMp = false; s_bNeonPendingJoin = false; s_bMenuMpLaunched = false;
    s_bMenuMpViaLoad = false; s_nMenuMpUiMs = 0; s_nMenuMpRescue = 0;
    s_bMenuMpBlack = false; s_nMenuMpPct = -1; s_nMenuMpFade = 0; s_bMenuMpCard = false;
    s_bMenuMpRelease = true;   // the game thread gives back control / HUD / sound if they were held
    logger->Info("Main menu: Multiplayer -> server lost: staying in the world (offline)");
}

static bool MenuMpActive() { return s_bMenuMp.load(); }
static bool MenuMpHolding() { return s_bMenuMpHeld; }   // 5.01.12

// 4.13.9: the game's menu, every frame it is up (MobileMenu::Update, after the game's own update): a
// Multiplayer load puts you back into the pause menu when it is done - it is closed like [Resume]
void MP::MenuMpMenuTick()
{
    if(!s_bMenuMp.load() || !s_bMenuMpCloseMenu.load()) return;
    const uint64_t sp = s_nMenuMpSplashMs.load(), nw = MP_NowMs();
    // 5.02.32: another mod can own the loading screen (Fullscreen Splashes, PCIntro, PCMenu ...): MP's splash hook then
    // never runs, sp stays 0 and the game's menu was never closed after the load. A loaded game (your ped is there)
    // on the menu for 1.5 s counts as done too.
    static uint64_t s_nLoadedSeen = 0;
    const bool loadedHere = !Game::IsLoadPending() && Game::IsFrontendMenu() && Game::HasPlayerPed() && Game::LocalPed() > 0;
    if(!loadedHere) s_nLoadedSeen = 0; else if(!s_nLoadedSeen) s_nLoadedSeen = nw;
    const bool viaPed = !sp && s_nLoadedSeen && nw - s_nLoadedSeen > 1500 && nw - s_nMenuMpTapAt > 3000;
    if(!viaPed)
    {
        if(!sp || Game::IsLoadPending() || !Game::IsFrontendMenu()) return;   // the load has not run yet
        if(nw - sp < 400) return;                                              // still on the loading screen
    }
    s_nLoadedSeen = 0;
    s_bMenuMpCloseMenu = false;
    const bool ok = Game::ExitFrontendMenu();
    logger->Info("Main menu: Multiplayer load done -> game menu closed (%s%s)", ok ? "ok" : "no MobileMenu::Exit", viaPed ? ", another mod drew the loading screen" : "");
}
// 5.02.64: a Multiplayer load runs and the game shows its menus (before the loading screen / the pause menu after it)
static bool MenuMpCoverWanted()
{
    if(!s_bMenuMp.load() || s_bMenuMpLoaded.load() || s_bMenuMpBlack.load() || !s_bMenuMpViaLoad.load()) return false;
    if(!s_nMenuMpTapAt || MP_NowMs() - s_nMenuMpTapAt > 30000) return false;
    if(MP::PCMenuLoadingActive()) return false;   // PCMenu draws its own loading screen
    if(NeonOn() && NeonPaint::Ready() && !HUD::TitleMenuBroken()) return false;   // neon mode: the neon loading screen (native)
    return Game::IsFrontendMenu();
}
// 5.02.64: neon mode keeps the neon "CONNECTING TO MULTIPLAYER" screen for the whole Multiplayer load: the game's menus,
// the game's loading screen (instead of MP's ImGui loading screen) and the black-screen countdown after it
bool MP::NeonLoadingWanted()
{
    if(!NeonOn() || !NeonPaint::Ready() || HUD::TitleMenuBroken() || !s_bMenuMp.load()) return false;
    if(!s_bMenuMpLoaded.load()) return s_nMenuMpTapAt && MP_NowMs() - s_nMenuMpTapAt < 120000;   // the load
    return s_bMenuMpBlack.load() && s_nMenuMpPct.load() >= 0;                                     // the countdown
}
int MP::NeonLoadingFade() { return s_bMenuMpBlack.load() ? s_nMenuMpFade.load() : 0; }
bool MP::MenuMpBlack() { return s_bMenuMp.load() && s_bMenuMpBlack.load(); }
bool MP::MenuMpLoading() { return (s_bMenuMpOn || s_bMenuMpViaApi) && s_bMenuMp.load() && !s_bMenuMpLoaded.load(); }

// ---- the launcher-styled loading panel ------------------------------------------------------
static const char* const kMenuMpTips[] = {
    "Tip: tap a server twice to join it",
    "Tip: featured servers are online 24/7",
    "Tip: hold the chat bubble to talk (voice chat)",
    "Tip: Settings > Servers keeps your favourite servers",
    "Tip: /help lists the commands of the server you are on",
};
// 4.13.7: the loading screen of a main menu [Multiplayer] tap: ui_bg.jpg (the launcher backdrop), title.png
// in the centre, the tip bottom left (blue heading + white text, the Rust / Facepunch style) and only the
// percent bottom right. Only the draw list is used (no ImGui windows): it never takes a touch.
static void MlBoldText(ImDrawList* dl, ImFont* f, float fs, ImVec2 p, ImU32 col, const char* t)
{
    dl->AddText(f, fs, ImVec2(p.x + UI::S(2), p.y + UI::S(3)), IM_COL32(0, 0, 0, 120), t);   // soft drop shadow
    dl->AddText(f, fs, p, col, t);
    dl->AddText(f, fs, ImVec2(p.x + UI::S(1.2f), p.y), col, t);                               // a little heavier
}
void MP::DrawMenuLoading(ImDrawList* dl, float pct, bool loadingScreen)
{
    (void)loadingScreen;
    if(!dl) return;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    if(pct < 0) pct = 0; else if(pct > 100) pct = 100;
    const uint64_t nowMs = MP_NowMs();
    {   // 4.13.9: one percent for the whole load, only going up
        float v = s_bMenuMpCoverPass ? s_fMenuMpShown.load() : loadingScreen ? pct * 0.9f : (s_bMenuMpViaLoad.load() ? 90.0f + pct * 0.1f : pct);
        if(loadingScreen && !s_bMenuMpCoverPass) s_nMenuMpSplashMs = nowMs;
        if(v < s_fMenuMpShown.load()) v = s_fMenuMpShown.load();
        s_fMenuMpShown = v;
        pct = v;
    }
    ImFont* f = UI::Font(); const float fs = ImGui::GetFontSize();
    const ImU32 kBlue = IM_COL32(72, 160, 255, 255);

    // ---- background: the launcher's blurred night city over the whole screen, darker at the edges
    dl->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(8, 11, 20, 255));
    ImVec2 uv(1, 1);
    if(void* t = HUD::Texture("ui_bg.jpg", &uv)) LImageCover(dl, t, uv, ImVec2(0, 0), ds, IM_COL32(255, 255, 255, 255));
    dl->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(6, 8, 12, 130));   // 4.13.10: darker, like the Rust screen
    {   // 4.13.9: a soft round vignette all around (clear in the middle, a see-through dark at the edges)
        const ImVec2 c(ds.x * 0.5f, ds.y * 0.5f), uvw = dl->_Data->TexUvWhitePixel;
        const int seg = 48;
        const float r0 = 0.30f, r1 = 0.72f;   // inner (clear) / outer (dark) ellipse, x half-size relative
        const ImU32 in = IM_COL32(0, 0, 0, 0), out = IM_COL32(0, 0, 0, 165);
        dl->PrimReserve(seg * 6, seg * 2);
        const ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
        for(int i = 0; i < seg; ++i)
        {
            const float a = 6.2831853f * i / seg, cx = cosf(a), sy = sinf(a);
            dl->PrimWriteVtx(ImVec2(c.x + cx * ds.x * r0, c.y + sy * ds.y * r0), uvw, in);
            dl->PrimWriteVtx(ImVec2(c.x + cx * ds.x * r1, c.y + sy * ds.y * r1), uvw, out);
        }
        for(int i = 0; i < seg; ++i)
        {
            const ImDrawIdx a0 = base + i * 2, a1 = a0 + 1, b0 = base + ((i + 1) % seg) * 2, b1 = b0 + 1;
            dl->PrimWriteIdx(a0); dl->PrimWriteIdx(a1); dl->PrimWriteIdx(b1);
            dl->PrimWriteIdx(a0); dl->PrimWriteIdx(b1); dl->PrimWriteIdx(b0);
        }
    }
    // a little darker at the bottom for the tip / percent
    dl->AddRectFilledMultiColor(ImVec2(0, ds.y * 0.70f), ds, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 120), IM_COL32(0, 0, 0, 120));

    // ---- centre: the title
    ImVec2 tuv(1, 1);
    if(void* t = HUD::Texture("title.png", &tuv))
    {
        const float w = ImMin(ds.x * 0.46f, ds.y * 1.25f), h = w * (601.0f / 1920.0f);
        const ImVec2 c(ds.x * 0.5f, ds.y * 0.46f);
        dl->AddImage((ImTextureID)t, ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f), ImVec2(0, 0), tuv);
    }

    // ---- 4.13.10: the Rust (Facepunch) loading screen: bottom left a red (!) + red caps heading with a small grey
    // text under it, bottom right the loading step in light grey caps with the percent
    const ImU32 kRed = IM_COL32(205, 65, 43, 255);
    const float m = UI::S(44), hfs = fs * 0.62f, bfs = fs * 0.50f;
    const int nt = (int)(sizeof(kMenuMpTips) / sizeof(kMenuMpTips[0]));
    const char* tip = kMenuMpTips[(nowMs / 3000) % nt];
    if(!strncmp(tip, "Tip: ", 5)) tip += 5;
    const float by = ds.y - m - bfs, hy = by - UI::S(8) - hfs;
    const float r = hfs * 0.62f; const ImVec2 ic(m + r, hy + hfs * 0.5f);
    dl->AddCircleFilled(ic, r, kRed, 24);
    dl->AddRectFilled(ImVec2(ic.x - r * 0.13f, ic.y - r * 0.60f), ImVec2(ic.x + r * 0.13f, ic.y + r * 0.18f), IM_COL32(255, 255, 255, 255));
    dl->AddCircleFilled(ImVec2(ic.x, ic.y + r * 0.45f), r * 0.15f, IM_COL32(255, 255, 255, 255), 10);
    MlBoldText(dl, f, hfs, ImVec2(m + r * 2 + UI::S(10), hy), kRed, "GAMEPLAY TIP");
    dl->AddText(f, bfs, ImVec2(m, by), IM_COL32(170, 170, 170, 235), tip);
    char ps[64];
    const char* step = loadingScreen ? "LOADING WORLD" : (pct >= 100 ? "READY" : "CONNECTING TO MULTIPLAYER");
    snprintf(ps, sizeof(ps), "%s  %d%%", step, (int)pct);
    const float pfs = fs * 0.62f;
    ImVec2 pz = f->CalcTextSizeA(pfs, FLT_MAX, 0, ps);
    MlBoldText(dl, f, pfs, ImVec2(ds.x - m - pz.x, ds.y - m - pz.y), IM_COL32(215, 215, 215, 240), ps);
}

// 5.02.32: the black screen after a Multiplayer load could stay black forever (Screenshot_20261121-203658: only the
// game's area name "Mulholland" on black, then the game was closed). The server select / the [Servers] card were only
// drawn while fully disconnected and with no MP window counted as open, so a join still connecting (or hanging), the
// join screen not drawing, or an open-but-invisible window left nothing to tap. Now, when nothing of MP has been drawn
// over the black for 5 s, a card always comes up: Servers / Single player (and Cancel while a join is connecting).
// The buttons only set a flag; the game thread does the work (MenuMpProcess).
static void MenuMpRescueCard(const ImVec2& ds)
{
    const uint64_t now = MP_NowMs();
    if(!s_nMenuMpUiMs.load()) { s_nMenuMpUiMs = now; return; }
    if(now - s_nMenuMpUiMs.load() < 5000) return;
    static uint64_t s_nSaid = 0;
    if(now - s_nSaid > 30000) { s_nSaid = now; logger->Info("Main menu: black screen with nothing on it for %llu s (net state %d) - rescue card shown", (unsigned long long)((now - s_nMenuMpUiMs.load()) / 1000), (int)client.GetState()); }
    const bool joining = client.GetState() != NET_DISCONNECTED;
    const ImVec2 sz(UI::S(520), UI::S(230));
    ImGui::SetNextWindowPos(ImVec2((ds.x - sz.x) * 0.5f, (ds.y - sz.y) * 0.5f));
    ImGui::SetNextWindowSize(sz);
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.10f, 0.11f, 0.13f, 0.97f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    if(ImGui::Begin("##MPMenuRescue", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
    {
        ImGui::TextUnformatted("Multiplayer");
        if(joining) ImGui::TextColored(ImVec4(0.6f, 0.62f, 0.66f, 1), "Still connecting to %s...", client.GetServerName()[0] ? client.GetServerName() : "the server");
        else        ImGui::TextColored(ImVec4(0.6f, 0.62f, 0.66f, 1), "The game is loaded. Pick a server, or play single player.");
        ImGui::Dummy(ImVec2(0, UI::S(12)));
        const float bw = (sz.x - ImGui::GetStyle().WindowPadding.x * 2 - UI::S(12)) * 0.5f;
        VPushWidgetStyle();
        if(ImGui::Button(joining ? "Cancel + servers" : "Servers", ImVec2(bw, UI::S(64)))) { s_nMenuMpRescue = 1; s_nMenuMpUiMs = now; }
        ImGui::SameLine(0, UI::S(12));
        if(ImGui::Button("Single player", ImVec2(bw, UI::S(64)))) { s_nMenuMpRescue = 2; s_nMenuMpUiMs = now; }
        VPopWidgetStyle();
    }
    ImGui::End();
    ImGui::PopStyleVar(); ImGui::PopStyleColor();
}

// HUD, after NewFrame (under everything): the black
void MP::DrawMenuMpBack(ImDrawList* bg)
{
    if(!bg || !MenuMpBlack()) return;
    bg->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 0, 255));
}

// HUD, after the launcher: the 6 s loading panel, the "launcher closed" card, the fallback tile
void MP::DrawMenuMpFront()
{
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    HudLayout::SetScreen(ds.x, ds.y);   // 4.13.22: the GTA HUD offsets are % of the screen
    if(MenuMpBlack())
    {
        int pct = s_nMenuMpPct.load();
        if(pct >= 0)
        {
            s_nMenuMpUiMs = MP_NowMs();
            if(MP::NeonLoadingWanted()) return;   // 5.02.64: neon mode: the neon loading screen stays (painted after the HUD)
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            DrawMenuLoading(fg, (float)pct, false);
            const int a = s_nMenuMpFade.load();   // 4.13.10: the fade to black after a save load
            if(a > 0) fg->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(0, 0, 0, a > 255 ? 255 : a));
            return;
        }
        if(NeonDraw()) { s_nMenuMpUiMs = MP_NowMs(); return; }   // 4.13.22: the neon menu on the black screen
        if(FloatMenu::IsModal()) s_nMenuMpUiMs = MP_NowMs();         // the launcher / a window is up
        if(s_bMenuMpCard.load() && !FloatMenu::IsModal())
        {
            s_nMenuMpUiMs = MP_NowMs();
            const ImVec2 sz(UI::S(460), UI::S(200));
            ImGui::SetNextWindowPos(ImVec2((ds.x - sz.x) * 0.5f, (ds.y - sz.y) * 0.5f));
            ImGui::SetNextWindowSize(sz);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.10f, 0.11f, 0.13f, 0.96f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
            if(ImGui::Begin("##MPMenuCard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
            {
                ImGui::TextUnformatted("Multiplayer");
                ImGui::TextColored(ImVec4(0.6f, 0.62f, 0.66f, 1), "Pick a server to play, or go back to single player.");
                ImGui::Dummy(ImVec2(0, UI::S(12)));
                const float bw = (sz.x - ImGui::GetStyle().WindowPadding.x * 2 - UI::S(12)) * 0.5f;
                VPushWidgetStyle();
                if(ImGui::Button("Servers", ImVec2(bw, UI::S(64)))) FloatMenu::OpenPage(FloatMenu::PAGE_SERVER);
                ImGui::SameLine(0, UI::S(12));
                if(ImGui::Button("Single player", ImVec2(bw, UI::S(64)))) s_bMenuMpExit = true;
                VPopWidgetStyle();
            }
            ImGui::End();
            ImGui::PopStyleVar(); ImGui::PopStyleColor();
        }
        MenuMpRescueCard(ds);   // 5.02.32: nothing on the black screen for 5 s = a way out
        return;
    }
    if(MenuMpCoverWanted())
    {   // 5.02.64: the game's menus before / after the Multiplayer load: MP's loading screen, not the menu, not the neon cover
        s_nMenuMpCoverMs = MP_NowMs();
        s_bMenuMpCoverPass = true;
        DrawMenuLoading(ImGui::GetForegroundDrawList(), s_fMenuMpShown.load(), false);
        s_bMenuMpCoverPass = false;
        return;
    }
    if(NeonDraw()) return;   // 4.13.22: the neon title menu (ServerBrowserMode = neon)
    // no SAUtils: our own tile on the game's main menu, bottom left (the menu's tiles are in the middle)
    // 4.13.35: mp = this button (like 4.13.20); neon falls back to it when its native title crashed (caught) or
    // its files could not be loaded
    const bool neonFallback = NeonOn() && (HUD::TitleMenuBroken() || NeonPaint::Failed());
    // 4.13.49 / 4.13.51: ServerBrowserMode = default shows it too (always)
    const bool defaultBtn = false;   // 5.02.88: default mode (no neon_mode.txt) shows no [MultiPlayer] tile
    if(s_nNeonMode != NEON_MODE_MP && !defaultBtn && !neonFallback && !s_bMenuMpViaApi) return;
    if(!s_bMenuMpOn || s_bMenuMpTile || s_bMenuMp.load() || !Game::IsMainMenuShown()) return;
    if(Game::LocalPed() > 0) return;   // 4.13.13: a game is loaded = the pause menu: no Multiplayer tile there
    // 4.13.49: the [MultiPlayer] button of the screenshot (Screenshots/T3El3XQQro8-HD.jpg): a dark rounded square
    // with a thin light frame, a white two-people icon and "MultiPlayer" in blackletter under it. Tap = the newest
    // save loads behind MP's own loading screen (DrawMenuLoading), then the server select.
    // MainMenuMultiplayerX / Y in TYFMC.MP.ini = the centre in % of the screen (default 18.5 / 78.5).
    static float s_fBtnX = -1, s_fBtnY = -1;
    if(s_fBtnX < 0)
    {
        char v[32];
        s_fBtnX = ReadIniKey("MP", "MainMenuMultiplayerX", v, sizeof(v)) ? (float)atof(v) : 18.5f;
        s_fBtnY = ReadIniKey("MP", "MainMenuMultiplayerY", v, sizeof(v)) ? (float)atof(v) : 78.5f;
        if(s_fBtnX < 5 || s_fBtnX > 95) s_fBtnX = 18.5f;
        if(s_fBtnY < 5 || s_fBtnY > 95) s_fBtnY = 78.5f;
    }
    const float bh = ds.y * 0.19f, bw = bh * 1.10f;
    const ImVec2 sz(bw, bh), at(ds.x * s_fBtnX * 0.01f - bw * 0.5f, ds.y * s_fBtnY * 0.01f - bh * 0.5f);
    ImGui::SetNextWindowPos(at); ImGui::SetNextWindowSize(sz);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    if(ImGui::Begin("##MPMenuTile", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground))
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool tap = ImGui::InvisibleButton("##mpTile", sz);
        const bool hot = ImGui::IsItemActive();
        const float rr = bh * 0.10f, fw = ImMax(1.5f, bh * 0.018f);
        const ImVec2 p1(p.x + sz.x, p.y + sz.y);
        dl->AddRectFilled(ImVec2(p.x + fw * 2, p.y + fw * 3), ImVec2(p1.x + fw * 2, p1.y + fw * 3), IM_COL32(0, 0, 0, 90), rr);   // soft shadow
        dl->AddRectFilled(p, p1, hot ? IM_COL32(58, 58, 60, 240) : IM_COL32(14, 14, 15, 232), rr);
        dl->AddRectFilledMultiColor(ImVec2(p.x + rr, p.y + fw), ImVec2(p1.x - rr, p.y + sz.y * 0.45f), IM_COL32(255, 255, 255, 16), IM_COL32(255, 255, 255, 16), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0));
        dl->AddRect(p, p1, hot ? IM_COL32(255, 255, 255, 255) : IM_COL32(205, 205, 205, 235), rr, 0, fw);
        // two people (outline): the back one up and to the right, the front one bigger
        const ImU32 w = IM_COL32(236, 236, 236, 255), bg = hot ? IM_COL32(58, 58, 60, 255) : IM_COL32(14, 14, 15, 255);
        const float r = bh * 0.085f, lw = ImMax(1.5f, bh * 0.026f);
        const ImVec2 c(p.x + sz.x * 0.47f, p.y + sz.y * 0.36f);
        auto person = [&](ImVec2 h, float hr, ImU32 col, bool gap) {   // solid figure; gap = a dark rim against the one behind
            const ImVec2 b(h.x, h.y + hr * 2.75f);   // shoulders' centre
            const float R = hr * 1.75f;
            if(gap)
            {
                dl->AddCircleFilled(h, hr + lw, bg, 24);
                dl->PathArcTo(b, R + lw, 3.14159f, 6.28318f, 24); dl->PathFillConvex(bg);
            }
            dl->AddCircleFilled(h, hr, col, 24);
            dl->PathArcTo(b, R, 3.14159f, 6.28318f, 24); dl->PathFillConvex(col);
        };
        person(ImVec2(c.x + r * 1.25f, c.y - r * 0.45f), r * 0.86f, IM_COL32(178, 178, 180, 255), false);
        person(ImVec2(c.x - r * 0.35f, c.y), r, w, true);
        // label: blackletter like the game's "San Andreas"
        ImFont* gf = UI::GothicFont();
        const char* lbl = "MultiPlayer";
        float lfs = bh * 0.17f; ImVec2 ts = gf->CalcTextSizeA(lfs, FLT_MAX, 0, lbl);
        if(ts.x > sz.x * 0.90f) { lfs *= sz.x * 0.90f / ts.x; ts = gf->CalcTextSizeA(lfs, FLT_MAX, 0, lbl); }
        const ImVec2 tp(p.x + (sz.x - ts.x) * 0.5f, p.y + sz.y * 0.80f - ts.y * 0.5f);
        dl->AddText(gf, lfs, ImVec2(tp.x + 1, tp.y + 2), IM_COL32(0, 0, 0, 200), lbl);
        dl->AddText(gf, lfs, tp, IM_COL32_WHITE, lbl);
        if(tap) MenuMpTap(nullptr);
    }
    ImGui::End();
    ImGui::PopStyleColor(); ImGui::PopStyleVar();
}
