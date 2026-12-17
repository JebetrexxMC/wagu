// 5.02.86: the GTA III MP interface (included by src/vc/vc_layer.cpp after vc_gui.inc, MP_G3 builds only, inside
// namespace G3).
//
// 5.02.87: GTA III now runs the San Andreas ImGui interface (vc_gui.inc + src/ui/floatmenu.cpp): the floating icon bar
//   [ ⋮ ][ chat bubble ][ mic ][ MonetLoader moon ]   - icon-only pills, no text labels, dark see-through like SA / VC;
//   the active pill turns white with a black icon; drag any pill to move the whole bar (the place is kept in
//   files/TYFMC/MP/g3_bar.txt). ImGui is drawn by g3_rw.inc with GTA III's own RwOpenGLVertex layout (that was why
//   ImGui never showed on this engine before). The launcher, Player list, Help, Voice chat, dialogs and the class pick
//   are the same ImGui windows as in San Andreas, and they can be dragged.
//   The ML icon opens MonetLoader: its status and an ImGui AML mods page (switch mods on / off).
//
// The native bar below is only the fallback (ImGui can't start, or the file files/TYFMC/MP/g3_native_ui exists):
// the same four icons (no labels), drawn as shapes through the same RenderWare 2D path (g3_rw.inc G3DrawList), with
// the panels drawn by CSprite2d::DrawRect + CFont. It can be dragged too.
//
//   in the main menu / pause menu (CMenuManager::DrawFrontEnd): nothing (5.02.88: the bar is gameplay only)
//      the AML mods of Android/data/com.rockstar.gta3/mods/: tap one to switch it off (renamed to .so.off) or back on
//      (applies at the next start of the game)
//
// Touches: AND_TouchEvent (the game's touch entry), hooked once here. In the game with ImGui on, they go to
// GuiTouch() (vc_gui.inc). Otherwise a touch that starts on the native bar, or anywhere while a panel is open, is MP's.
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>

static void (*FontSetWrapx)(float) = nullptr;
static void (*FontSetPropOn)() = nullptr;

struct G3Rect { float l, t, r, b; bool In(float x, float y) const { return x >= l && x <= r && y >= t && y <= b; } };
enum { G3P_NONE = 0, G3P_MENU, G3P_SERVERS, G3P_PLAYERS, G3P_HELP, G3P_MONET, G3P_MODS, G3P_ADD };
static int  s_nG3Panel = G3P_NONE;
static int  s_nG3Scroll = 0;
static bool s_bG3InMenu = false;            // the panel was opened from the main menu (Mods only)
static uint64_t s_nG3GameFrameAt = 0;       // the last CHud::Draw (in the game)
static std::atomic<uint64_t> s_nG3MenuAt{ 0 };   // the last DrawFrontEnd (main / pause menu)

static std::mutex              s_G3Mx;
static std::vector<G3Rect>     s_G3Hit;      // this frame's buttons (the touch thread tests against them)
static std::vector<ImVec2>     s_G3Taps;     // taps for the game thread
static std::atomic<bool>       s_bG3Modal{ false };
static std::atomic<uint64_t>   s_nG3HitAt{ 0 };   // when s_G3Hit was last drawn (old rects don't take touches)
static bool                    s_bG3Swallow[16] = {};

// the native bar: centre-top position (0..1 of the screen), dragged on the touch thread
static std::atomic<float> s_fG3BarX{ 0.5f }, s_fG3BarY{ 0.0f };
static G3Rect s_G3BarAll = { 0, 0, 0, 0 };   // the whole bar (under s_G3Mx)
static int    s_nG3BarFinger = -1;
static bool   s_bG3BarDragged = false, s_bG3BarMoved = false;
static float  s_fG3PressX = 0, s_fG3PressY = 0, s_fG3GrabDX = 0, s_fG3GrabDY = 0;
static float  s_fG3BarW = 0, s_fG3BarH = 0;   // bar size (pixels) of the last frame
static int    s_nG3ScreenW = 1280, s_nG3ScreenH = 720;

static bool G3NativeForced()
{
    static int s = -1;
    // 5.02.89: the SA ImGui bar + launcher are the default again (same size and panels as San Andreas; 5.02.88's
    // native default looked different). files/TYFMC/MP/g3_native_ui = the native icon bar instead.
    if(s < 0) { char p[640]; snprintf(p, sizeof(p), "%s/g3_native_ui", s_szDataDir); struct stat st; s = stat(p, &st) == 0 ? 1 : 0;
                logger->Info(MP_LN ": %s - %s", p, s ? "exists: native icon bar" : "not there: SA ImGui bar + launcher"); }
    return s == 1;
}
static bool G3ReadPos(const char* file, float* x, float* y)
{
    char p[640]; snprintf(p, sizeof(p), "%s/%s", s_szDataDir, file);
    FILE* f = fopen(p, "r");
    if(!f) return false;
    const bool ok = fscanf(f, "%f %f", x, y) == 2 && *x >= 0 && *x <= 1 && *y >= 0 && *y <= 1;
    fclose(f);
    return ok;
}
static void G3WritePos(const char* file, float x, float y)
{
    char p[640]; snprintf(p, sizeof(p), "%s/%s", s_szDataDir, file);
    if(FILE* f = fopen(p, "w")) { fprintf(f, "%.4f %.4f\n", x, y); fclose(f); }
}
// g3_bar.txt = the ImGui bar (FloatMenu position), g3_bar_native.txt = the native bar (centre x, top y)
static void G3LoadBarPos()
{
    float x, y;
    if(G3ReadPos("g3_bar.txt", &x, &y)) FloatMenu::SetBarPos(x, y);
    if(G3ReadPos("g3_bar_native.txt", &x, &y)) { s_fG3BarX.store(x); s_fG3BarY.store(y); }
}
static void G3WriteBarPos(float x, float y) { G3WritePos("g3_bar_native.txt", x, y); }
static void G3SaveBarPos()
{   // the ImGui bar: saved after a drag
    float x, y;
    if(FloatMenu::GetBarPos(&x, &y)) G3WritePos("g3_bar.txt", x, y);
}

static void G3QueueTap(float x, float y) { if(s_G3Taps.size() < 16) s_G3Taps.push_back(ImVec2(x, y)); }
DECL_HOOKv(G3_AND_TouchEvent, int type, int finger, int x, int y)
{
    if(finger >= 0 && finger < 16)
    {
        int mx = x, my = y; MapTouch(mx, my);
        const uint64_t now = MP_NowMs();
        const bool inMenu = now - s_nG3MenuAt.load() < 400;
        // 5.02.87: ImGui in the game (the San Andreas bar + windows)
        if(!inMenu && s_bGuiReady.load() && GuiTouch(type, finger, mx, my)) return;
        bool used = false;
        {
            std::lock_guard<std::mutex> lk(s_G3Mx);
            const bool fresh = now - s_nG3HitAt.load() < 500;
            if(type == 2)
            {
                if(fresh && s_nG3BarFinger < 0 && s_G3BarAll.In((float)mx, (float)my) && !s_bG3Modal.load())
                {   // the native bar: a tap or a drag (tap on release, like San Andreas)
                    s_nG3BarFinger = finger; s_bG3BarDragged = false;
                    s_fG3PressX = (float)mx; s_fG3PressY = (float)my;
                    s_fG3GrabDX = s_fG3BarX.load() * s_nG3ScreenW - mx; s_fG3GrabDY = s_fG3BarY.load() * s_nG3ScreenH - my;
                    used = true;
                }
                else if(fresh)
                {
                    bool mine = s_bG3Modal.load();
                    for(const G3Rect& r : s_G3Hit) if(r.In((float)mx, (float)my)) { mine = true; break; }
                    if(mine) { G3QueueTap((float)mx, (float)my); used = true; }
                }
            }
            else if(finger == s_nG3BarFinger)
            {
                const float dx = mx - s_fG3PressX, dy = my - s_fG3PressY, lim = 22.0f * s_nG3ScreenH / 720.0f;
                if(type == 3)
                {
                    if(!s_bG3BarDragged && dx * dx + dy * dy > lim * lim) s_bG3BarDragged = true;
                    if(s_bG3BarDragged)
                    {
                        const float hw = s_fG3BarW * 0.5f / s_nG3ScreenW, hh = s_fG3BarH / s_nG3ScreenH;
                        s_fG3BarX.store(ImClamp((mx + s_fG3GrabDX) / s_nG3ScreenW, hw, 1.0f - hw));
                        s_fG3BarY.store(ImClamp((my + s_fG3GrabDY) / s_nG3ScreenH, 0.0f, 1.0f - hh));
                    }
                }
                else if(type == 1 || type == 4)
                {
                    if(!s_bG3BarDragged) G3QueueTap(s_fG3PressX, s_fG3PressY); else s_bG3BarMoved = true;
                    s_nG3BarFinger = -1;
                }
                used = true;
            }
        }
        if(used) { s_bG3Swallow[finger] = !(type == 1 || type == 4); return; }
        if(type != 2 && s_bG3Swallow[finger])
        {
            if(type == 1 || type == 4) s_bG3Swallow[finger] = false;
            return;
        }
    }
    G3_AND_TouchEvent(type, finger, x, y);
}

// ---- the mods folder ------------------------------------------------------------------------------------------------
struct G3Mod { std::string file; bool on; long size; };
static std::vector<G3Mod> s_G3Mods;
static std::string s_szG3ModsDir;
static std::string s_szG3ModsNote;
static void G3ScanMods()
{
    s_G3Mods.clear();
    const char* root = aml->GetAndroidDataRootPath();
    s_szG3ModsDir = std::string(root ? root : "") + "mods/";
    DIR* d = opendir(s_szG3ModsDir.c_str());
    if(!d) return;
    while(dirent* e = readdir(d))
    {
        std::string n = e->d_name;
        const bool on = n.size() > 3 && !strcasecmp(n.c_str() + n.size() - 3, ".so");
        const bool off = n.size() > 7 && !strcasecmp(n.c_str() + n.size() - 7, ".so.off");
        if(!on && !off) continue;
        struct stat st; long sz = 0;
        if(stat((s_szG3ModsDir + n).c_str(), &st) == 0) sz = (long)st.st_size;
        s_G3Mods.push_back({ n, on, sz });
    }
    closedir(d);
    std::sort(s_G3Mods.begin(), s_G3Mods.end(), [](const G3Mod& a, const G3Mod& b) { return strcasecmp(a.file.c_str(), b.file.c_str()) < 0; });
}
static void G3ToggleMod(int i)
{
    if(i < 0 || i >= (int)s_G3Mods.size()) return;
    const G3Mod& m = s_G3Mods[i];
    const std::string from = s_szG3ModsDir + m.file;
    const std::string to = m.on ? from + ".off" : from.substr(0, from.size() - 4);
    if(rename(from.c_str(), to.c_str()) == 0)
    {
        s_szG3ModsNote = std::string(m.on ? "Switched off: " : "Switched on: ") + (m.on ? m.file : m.file.substr(0, m.file.size() - 4)) + " - restart the game to apply";
        logger->Info(MP_LN ": mods: %s -> %s", from.c_str(), to.c_str());
    }
    else s_szG3ModsNote = "Could not rename " + m.file + " (" + strerror(errno) + ")";
    G3ScanMods();
}

// ---- drawing helpers --------------------------------------------------------------------------------------------
static float s_fG3U = 1.f;   // 1 = 720 p
static void G3Font(float scale, bool centre, float centreW)
{
    if(FontSetBgOff) FontSetBgOff();
    if(FontSetPropOn) FontSetPropOn();
    if(FontSetStyle) FontSetStyle(1);
    if(FontSetScale) FontSetScale(0.55f * scale * s_fG3U, 1.0f * scale * s_fG3U);
    if(FontSetDropShadow) FontSetDropShadow(0);
    if(FontSetRightOff) FontSetRightOff();
    if(FontSetWrapx) FontSetWrapx(100000.f);
    if(centre) { if(FontSetCentreOn) FontSetCentreOn(); if(FontSetCentreSize) FontSetCentreSize(centreW > 0 ? centreW : 100000.f); }
    else if(FontSetCentreOff) FontSetCentreOff();
}
static void G3Label(float x, float y, const char* s, uint32_t abgr, float scale = 1.f, bool centre = false, float cw = 0)
{
    G3Font(scale, centre, cw);
    Text(x, y, s, abgr);
    if(centre && FontSetCentreOff) FontSetCentreOff();
}
static void G3Hit(std::vector<G3Rect>& hit, const G3Rect& r) { hit.push_back(r); }
static void G3Pill(std::vector<G3Rect>& hit, const G3Rect& r, const char* label, CRGBA bg, uint32_t fg)
{
    Box(r.l, r.t, r.r, r.b, bg);
    Box(r.l, r.b - 3 * s_fG3U, r.r, r.b, CRGBA{ 255, 255, 255, 60 });
    G3Label((r.l + r.r) * 0.5f, r.t + (r.b - r.t) * 0.5f - 11 * s_fG3U, label, fg, 1.f, true, r.r - r.l);
    G3Hit(hit, r);
}

// the top bar rects (drawn and tapped)
enum { G3B_DOTS = 0, G3B_CHAT, G3B_MIC, G3B_MONET, G3B_COUNT };
static G3Rect s_G3Bar[G3B_COUNT];

// ---- panels -----------------------------------------------------------------------------------------------------
struct G3Row { std::string text; uint32_t color; int action; };
enum
{
    G3A_NONE = 0, G3A_SERVERS, G3A_PLAYERS, G3A_JOIN, G3A_NAME, G3A_RECONNECT, G3A_DISCONNECT, G3A_CLASS, G3A_LAN,
    G3A_BLIPS, G3A_TAGS, G3A_MODS, G3A_HELP, G3A_CLOSE, G3A_REFRESH, G3A_UP, G3A_DOWN,
    G3A_ADD, G3A_AHOST, G3A_APORT, G3A_ANAME, G3A_APASS, G3A_AADD, G3A_ACONN,   // 5.02.88: Add server (SA fields)
    G3A_SERVER0 = 1000, G3A_MOD0 = 2000, G3A_MUTE0 = 3000, G3A_LOBBY0 = 4000,
};
static std::vector<G3Row> s_G3Rows;
static std::string s_szG3Title;
static G3Rect s_G3Panel;
static std::vector<std::pair<G3Rect, int>> s_G3RowHit;

static void G3Open(int panel)
{
    s_nG3Panel = panel; s_nG3Scroll = 0;
    if(panel == G3P_SERVERS) { LoadVcServers(); ServerList::Refresh(); }
    if(panel == G3P_MODS) { G3ScanMods(); s_szG3ModsNote.clear(); }
}
static void G3BuildRows()
{
    s_G3Rows.clear();
    char t[200];
    switch(s_nG3Panel)
    {
    case G3P_MENU:
        s_szG3Title = "MP " MP_VERSION_STR " - GTA III";
        if(!cfg.host[0] || cfg.host[0] == '@') snprintf(t, sizeof(t), "%s  %s", Online() ? "Online" : "Joining", cfg.host[0] ? cfg.host + 1 : MP_G3_LAN_NAME);
        else snprintf(t, sizeof(t), "%s  %s:%d", Online() ? "Online" : "Offline", cfg.host, cfg.port);
        s_G3Rows.push_back({ t, Online() ? 0xFF80FF80u : 0xFFB0B0B0u, G3A_NONE });
        s_G3Rows.push_back({ "Servers", 0xFFFFFFFF, G3A_SERVERS });
        s_G3Rows.push_back({ "Players", 0xFFFFFFFF, G3A_PLAYERS });
        s_G3Rows.push_back({ "+ Add server", 0xFFFFFFFF, G3A_ADD });
        snprintf(t, sizeof(t), "Name: %s", cfg.name); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_NAME });
        s_G3Rows.push_back({ s_Client.GetState() != NET_DISCONNECTED ? "Disconnect" : "Reconnect", 0xFFFFFFFF, s_Client.GetState() != NET_DISCONNECTED ? G3A_DISCONNECT : G3A_RECONNECT });
        if(!s_VcClasses.empty()) s_G3Rows.push_back({ "Class", 0xFFFFFFFF, G3A_CLASS });
        if(s_VcLan.IsRunning()) { snprintf(t, sizeof(t), "Stop the " VC_LAN_DEFAULT_NAME); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_LAN }); }   // 5.02.90: no "Host a" Wi-Fi row
        snprintf(t, sizeof(t), "Map markers: %s", cfg.blips ? "on" : "off"); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_BLIPS });
        snprintf(t, sizeof(t), "Name tags: %s", cfg.nameTags ? "on" : "off"); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_TAGS });
        s_G3Rows.push_back({ "Mods", 0xFFFFFFFF, G3A_MODS });
        s_G3Rows.push_back({ "Help", 0xFFFFFFFF, G3A_HELP });
        break;
    case G3P_SERVERS:
    {
        s_szG3Title = "GTA III servers";
        ServerList::Poll();
        s_G3Rows.push_back({ "Refresh", 0xFF80E0FF, G3A_REFRESH });
        s_G3Rows.push_back({ "+ Add server", 0xFF80E0FF, G3A_ADD });
        {   // 5.02.88: internet lobby (24/7 GTA III server first)
            const std::vector<LanServer>& lob = G3Lobby();
            for(int i = 0; i < (int)lob.size(); ++i)
            {
                const LanServer& e = lob[i];
                snprintf(t, sizeof(t), "%s   %s   %d/%d%s", e.name, e.dedicated ? "24/7" : "Internet", e.players, e.maxPlayers, "");
                const bool cur = cfg.host[0] == '@' ? !strcasecmp(cfg.host + 1, e.name) : (!cfg.host[0] && !strcasecmp(e.name, MP_G3_LAN_NAME));
                s_G3Rows.push_back({ t, cur ? 0xFF80FF80u : 0xFF80C8FFu, G3A_LOBBY0 + i });
            }
            s_G3Rows.push_back({ G3NetLine(), G3NetUp() ? (Online::IsConnected() ? 0xFF60D060u : 0xFF40C0FFu) : 0xFF6060FFu, G3A_NONE });   // 5.02.93
            if(lob.empty() && G3NetUp()) s_G3Rows.push_back({ Online::IsConnected() ? "Looking for GTA III servers..." : "Connecting to the internet lobby...", 0xFFB0B0B0, G3A_NONE });
        }
        const int n = ServerList::Count();
        for(int i = 0; i < n; ++i)
        {
            ServerEntry* e = ServerList::Get(i);
            if(!e) continue;
            if(e->online) snprintf(t, sizeof(t), "%s   %s:%d   %d/%d   %d ms", e->name, e->host, e->port, e->players, e->maxPlayers, e->ping);
            else snprintf(t, sizeof(t), "%s   %s:%d   (no answer)", e->name, e->host, e->port);
            const bool cur = !strcasecmp(e->host, cfg.host) && e->port == cfg.port;
            s_G3Rows.push_back({ t, cur ? 0xFF80FF80u : e->online ? 0xFFFFFFFFu : 0xFFA0A0A0u, G3A_SERVER0 + i });
        }
        break;
    }
    case G3P_PLAYERS:
    {
        s_szG3Title = "Players";
        if(!Online()) { s_G3Rows.push_back({ "Not connected. ... > Servers > pick a server.", 0xFFB0B0B0, G3A_NONE }); break; }
        snprintf(t, sizeof(t), "%s (%d)  - you", cfg.name, s_nMyId); s_G3Rows.push_back({ t, s_nMyColor, G3A_NONE });
        for(int i = 0; i < 256; ++i)
        {
            const Remote& r = s_Players[i];
            if(!r.used) continue;
            snprintf(t, sizeof(t), "%s (%d)   HP %d   %d ms%s%s", r.name, i, r.health, r.ping, s_bVoiceInit && Voice::IsSpeaking(i) ? "   talking" : "",
                     s_bVoiceMuted[i] ? "   muted" : "");
            s_G3Rows.push_back({ t, r.color, G3A_MUTE0 + i });
        }
        s_G3Rows.push_back({ "Tap a player to mute / unmute their voice", 0xFFA0A0A0, G3A_NONE });
        break;
    }
    case G3P_ADD:   // 5.02.88: the same fields as San Andreas' Add server page
        s_szG3Title = "Add a GTA III server";
        snprintf(t, sizeof(t), "Address:  %s", s_szAddHost[0] ? s_szAddHost : "(tap to type)"); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_AHOST });
        snprintf(t, sizeof(t), "Port:  %d", s_nAddPort); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_APORT });
        snprintf(t, sizeof(t), "Name:  %s", s_szAddName[0] ? s_szAddName : "(optional)"); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_ANAME });
        snprintf(t, sizeof(t), "Password:  %s", s_szAddPass[0] ? "********" : "(none)"); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_APASS });
        s_G3Rows.push_back({ "ADD SERVER", s_szAddHost[0] ? 0xFF80E0FFu : 0xFF808080u, G3A_AADD });
        s_G3Rows.push_back({ "ADD AND CONNECT", s_szAddHost[0] ? 0xFF80FF80u : 0xFF808080u, G3A_ACONN });
        s_G3Rows.push_back({ "Your own phone server: Address 127.0.0.1. GTA III servers: mp_server <port> --game iii", 0xFFA0A0A0, G3A_NONE });
        break;
    case G3P_HELP:
        s_szG3Title = "Help";
        s_G3Rows.push_back({ "... = this menu.  Chat = type a message or a /command.", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Mic = voice chat (players near you hear you).", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "GTA III phones play on GTA III servers only.", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Server: mp_server <port> <name> --game iii", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Settings file: files/TYFMC/MP/gta3.ini", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Mods: the ML icon, or ... > Mods.", 0xFFFFFFFF, G3A_NONE });
        break;
    case G3P_MONET:
    {
        s_szG3Title = "MonetLoader";
        s_G3Rows.push_back({ "MonetLoader's Lua API (moonloader, sampfuncs) is built on", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "GTA San Andreas, so MP starts it in San Andreas only.", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "In GTA III use AML mods (.so) instead: the ML icon.", 0xFF80E0FF, G3A_NONE });
        s_G3Rows.push_back({ "Mods", 0xFF80E0FF, G3A_MODS });
        break;
    }
    case G3P_MODS:
    {
        s_szG3Title = "Mods (AML)";
        s_G3Rows.push_back({ s_szG3ModsDir.size() > 40 ? "Android/data/com.rockstar.gta3/mods/" : s_szG3ModsDir, 0xFFA0A0A0, G3A_NONE });
        if(!s_szG3ModsNote.empty()) s_G3Rows.push_back({ s_szG3ModsNote, 0xFF80E0FF, G3A_NONE });
        for(int i = 0; i < (int)s_G3Mods.size(); ++i)
        {
            const G3Mod& m = s_G3Mods[i];
            snprintf(t, sizeof(t), "[%s]  %s   %ld KB", m.on ? "ON " : "OFF", m.file.c_str(), (m.size + 1023) / 1024);
            s_G3Rows.push_back({ t, m.on ? 0xFF80FF80u : 0xFFA0A0A0u, G3A_MOD0 + i });
        }
        if(s_G3Mods.empty()) s_G3Rows.push_back({ "No mods: put .so files in the mods folder.", 0xFFB0B0B0, G3A_NONE });
        s_G3Rows.push_back({ "Tap a mod to switch it on / off (applies after a restart).", 0xFFA0A0A0, G3A_NONE });
        break;
    }
    default: break;
    }
}
static void G3DoAction(int a)
{
    if(a >= G3A_LOBBY0)   // 5.02.88: internet lobby server (joined by name through the relay)
    {
        const std::vector<LanServer>& lob = G3Lobby();
        const int i = a - G3A_LOBBY0;
        if(i < (int)lob.size()) { char h[40]; snprintf(h, sizeof(h), "@%s", lob[i].name); LauncherConnect(h, lob[i].port, ""); s_nG3Panel = G3P_NONE; }
        return;
    }
    if(a >= G3A_MUTE0) { VoiceMuteToggle(a - G3A_MUTE0); return; }
    if(a >= G3A_MOD0) { G3ToggleMod(a - G3A_MOD0); return; }
    if(a >= G3A_SERVER0)
    {
        ServerEntry* e = ServerList::Get(a - G3A_SERVER0);
        if(e) { LauncherConnect(e->host, e->port, e->password); s_nG3Panel = G3P_NONE; }
        return;
    }
    switch(a)
    {
    case G3A_SERVERS: G3Open(G3P_SERVERS); break;
    case G3A_PLAYERS: G3Open(G3P_PLAYERS); break;
    case G3A_JOIN: s_nG3Panel = G3P_NONE; MenuPick(2); break;
    case G3A_NAME: s_nG3Panel = G3P_NONE; MenuPick(3); break;
    case G3A_RECONNECT: s_nG3Panel = G3P_NONE; MenuPick(4); break;
    case G3A_DISCONNECT: s_nG3Panel = G3P_NONE; MenuPick(7); break;
    case G3A_CLASS: s_nG3Panel = G3P_NONE; MenuPick(8); break;
    case G3A_LAN: s_nG3Panel = G3P_NONE; MenuPick(9); break;
    case G3A_BLIPS: MenuPick(5); break;
    case G3A_TAGS: MenuPick(6); break;
    case G3A_MODS: G3Open(G3P_MODS); break;
    case G3A_HELP: G3Open(G3P_HELP); break;
    case G3A_REFRESH: ServerList::Refresh(); break;
    case G3A_ADD: G3Open(G3P_ADD); break;
    case G3A_AHOST: Ask(ASK_LHOST, "Server address (IP or host)", s_szAddHost, sizeof(s_szAddHost) - 1, false); break;
    case G3A_APORT: { char p[8]; snprintf(p, sizeof(p), "%d", s_nAddPort); Ask(ASK_LPORT, "Port", p, 5, true); break; }
    case G3A_ANAME: Ask(ASK_LNAME, "Server name", s_szAddName, sizeof(s_szAddName) - 1, false); break;
    case G3A_APASS: Ask(ASK_LPASS, "Join password (empty = none)", s_szAddPass, sizeof(s_szAddPass) - 1, false); break;
    case G3A_AADD:
        if(!s_szAddHost[0]) break;
        LoadVcServers();
        if(ServerList::Add(s_szAddName[0] ? s_szAddName : s_szAddHost, s_szAddHost, s_nAddPort, 0, s_szAddPass)) { ServerList::Save(); ServerList::Refresh(); Chat(0xFF80FF80, "Server added"); G3Open(G3P_SERVERS); }
        else Chat(0xFF6060FF, "Could not add the server (list full or bad address)");
        break;
    case G3A_ACONN:
        if(!s_szAddHost[0]) break;
        LoadVcServers();
        ServerList::Add(s_szAddName[0] ? s_szAddName : s_szAddHost, s_szAddHost, s_nAddPort, 0, s_szAddPass); ServerList::Save();
        LauncherConnect(s_szAddHost, s_nAddPort, s_szAddPass); s_nG3Panel = G3P_NONE;
        break;
    case G3A_UP: if(s_nG3Scroll > 0) --s_nG3Scroll; break;
    case G3A_DOWN: ++s_nG3Scroll; break;
    case G3A_CLOSE: s_nG3Panel = G3P_NONE; break;
    default: break;
    }
}
// one panel in the screen centre; rows are tap targets
static void G3DrawPanel(std::vector<G3Rect>& hit, float sw, float sh)
{
    if(s_nG3Panel == G3P_NONE) return;
    G3BuildRows();
    const float u = s_fG3U, rowH = 40 * u, pad = 14 * u, W = std::min(sw - 40 * u, 760 * u);
    const int fit = std::max(3, (int)((sh - 200 * u) / rowH));
    const int n = (int)s_G3Rows.size();
    if(s_nG3Scroll > std::max(0, n - fit)) s_nG3Scroll = std::max(0, n - fit);
    const int shown = std::min(n - s_nG3Scroll, fit);
    const float H = pad * 2 + 46 * u + shown * rowH + 50 * u;
    const float l = (sw - W) * 0.5f, t = std::max(60 * u, (sh - H) * 0.5f);
    s_G3Panel = { l, t, l + W, t + H };
    Box(l, t, l + W, t + H, CRGBA{ 10, 12, 18, 225 });
    Box(l, t, l + W, t + 46 * u, CRGBA{ 40, 110, 200, 235 });
    G3Label(l + pad, t + 10 * u, s_szG3Title.c_str(), 0xFFFFFFFF, 1.1f);
    G3Rect close = { l + W - 60 * u, t, l + W, t + 46 * u };
    G3Label((close.l + close.r) * 0.5f, t + 10 * u, "X", 0xFFFFFFFF, 1.1f, true, 60 * u);
    s_G3RowHit.clear();
    s_G3RowHit.push_back({ close, G3A_CLOSE });
    float y = t + 46 * u + pad;
    for(int i = 0; i < shown; ++i)
    {
        const G3Row& r = s_G3Rows[s_nG3Scroll + i];
        G3Rect rr = { l + pad, y, l + W - pad, y + rowH - 4 * u };
        if(r.action != G3A_NONE) { Box(rr.l, rr.t, rr.r, rr.b, CRGBA{ 255, 255, 255, 22 }); s_G3RowHit.push_back({ rr, r.action }); }
        G3Label(rr.l + 10 * u, y + 7 * u, r.text.c_str(), r.color, 0.85f);
        y += rowH;
    }
    // footer: scroll + close
    const float fy = t + H - 46 * u;
    if(n > fit)
    {
        G3Rect up = { l + pad, fy, l + pad + 120 * u, fy + 38 * u }, dn = { l + pad + 130 * u, fy, l + pad + 250 * u, fy + 38 * u };
        G3Pill(hit, up, "Up", CRGBA{ 60, 60, 70, 230 }, 0xFFFFFFFF); s_G3RowHit.push_back({ up, G3A_UP });
        G3Pill(hit, dn, "Down", CRGBA{ 60, 60, 70, 230 }, 0xFFFFFFFF); s_G3RowHit.push_back({ dn, G3A_DOWN });
    }
    G3Rect cl = { l + W - pad - 160 * u, fy, l + W - pad, fy + 38 * u };
    G3Pill(hit, cl, "Close", CRGBA{ 60, 60, 70, 230 }, 0xFFFFFFFF); s_G3RowHit.push_back({ cl, G3A_CLOSE });
}
static void G3HandleTaps(bool inGame)
{
    std::vector<ImVec2> taps;
    { std::lock_guard<std::mutex> lk(s_G3Mx); taps.swap(s_G3Taps); }
    for(const ImVec2& p : taps)
    {
        if(s_nG3Panel != G3P_NONE)
        {
            bool done = false;
            for(auto& rh : s_G3RowHit) if(rh.first.In(p.x, p.y)) { G3DoAction(rh.second); done = true; break; }
            if(!done && !s_G3Panel.In(p.x, p.y)) s_nG3Panel = G3P_NONE;   // a tap outside closes it
            continue;
        }
        (void)inGame;   // 5.02.87: the menu has the same floating bar as the game (no MODS text button)
        if(s_G3Bar[G3B_DOTS].In(p.x, p.y)) G3Open(G3P_MENU);
        else if(s_G3Bar[G3B_CHAT].In(p.x, p.y)) { if(!s_bTyping) Ask(ASK_CHAT, "Chat - or a /command", "", MP_CHAT_LEN - 1, false); }
        else if(s_G3Bar[G3B_MIC].In(p.x, p.y)) VoiceMicToggle();
        else if(s_G3Bar[G3B_MONET].In(p.x, p.y)) G3Open(G3P_MODS);   // MonetLoader is SA only: the ML icon is the AML mods page
    }
}
static void G3Publish(std::vector<G3Rect>& hit)
{
    std::lock_guard<std::mutex> lk(s_G3Mx);
    s_G3Hit.swap(hit);
    s_bG3Modal.store(s_nG3Panel != G3P_NONE);
    s_nG3HitAt.store(MP_NowMs());
}

// ---- 5.02.87: the native bar icons (same shapes as src/ui/floatmenu.cpp DrawBubble, no text) --------------------
static void G3IconDots(ImDrawList* dl, ImVec2 c, float s, ImU32 fg)
{   // ⋮
    for(int k = -1; k <= 1; ++k) dl->AddCircleFilled(ImVec2(c.x, c.y + k * s * 0.26f), s * 0.10f, fg, 12);
}
static void G3IconChat(ImDrawList* dl, ImVec2 c, float s, ImU32 fg, bool on)
{   // speech bubble with three dots
    ImVec2 a0(c.x - s * 0.5f, c.y - s * 0.42f), a1(c.x + s * 0.5f, c.y + s * 0.26f);
    dl->AddRectFilled(a0, a1, fg, s * 0.22f);
    dl->AddTriangleFilled(ImVec2(c.x - s * 0.30f, a1.y - 1), ImVec2(c.x - s * 0.02f, a1.y - 1), ImVec2(c.x - s * 0.36f, c.y + s * 0.48f), fg);
    const ImU32 hole = on ? IM_COL32(255, 255, 255, 235) : IM_COL32(0, 0, 0, 200);
    for(int k = -1; k <= 1; ++k) dl->AddCircleFilled(ImVec2(c.x + k * s * 0.24f, (a0.y + a1.y) * 0.5f), s * 0.075f, hole, 12);
}
static void G3IconMic(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool slashed)
{
    const float t = r * 0.16f > 1.2f ? r * 0.16f : 1.2f, w = r * 0.36f, top = c.y - r * 0.92f, bot = c.y + r * 0.12f;
    dl->AddRectFilled(ImVec2(c.x - w, top), ImVec2(c.x + w, bot), col, w);
    dl->PathArcTo(ImVec2(c.x, c.y - r * 0.12f), r * 0.62f, 0.15f, 3.14159f - 0.15f, 12);
    dl->PathStroke(col, 0, t);
    dl->AddLine(ImVec2(c.x, c.y + r * 0.5f), ImVec2(c.x, c.y + r * 0.82f), col, t);
    dl->AddLine(ImVec2(c.x - r * 0.34f, c.y + r * 0.86f), ImVec2(c.x + r * 0.34f, c.y + r * 0.86f), col, t);
    if(slashed)
    {   // mic off: red X
        const ImVec2 x(c.x + r * 0.62f, c.y + r * 0.55f); const float h = r * 0.42f, tt = h * 0.42f > 1.5f ? h * 0.42f : 1.5f;
        dl->AddLine(ImVec2(x.x - h, x.y - h), ImVec2(x.x + h, x.y + h), IM_COL32(0, 0, 0, 210), tt + 2);
        dl->AddLine(ImVec2(x.x - h, x.y + h), ImVec2(x.x + h, x.y - h), IM_COL32(0, 0, 0, 210), tt + 2);
        dl->AddLine(ImVec2(x.x - h, x.y - h), ImVec2(x.x + h, x.y + h), IM_COL32(235, 40, 40, 255), tt);
        dl->AddLine(ImVec2(x.x - h, x.y + h), ImVec2(x.x + h, x.y - h), IM_COL32(235, 40, 40, 255), tt);
    }
}
static void G3IconMonet(ImDrawList* dl, ImVec2 c, float s, ImU32 fg)
{   // MonetLoader: crescent moon + a small star
    const float R = s * 0.46f, off = R * 0.52f, r = R * 0.86f;
    const ImVec2 mc(c.x - s * 0.06f, c.y + s * 0.02f);
    const int rows = (int)(R * 2) > 8 ? (int)(R * 2) : 8;
    for(int i = 0; i < rows; ++i)
    {
        const float y0 = -R + 2 * R * i / rows, y1 = -R + 2 * R * (i + 1) / rows, y = (y0 + y1) * 0.5f;
        const float xo = sqrtf(ImMax(0.0f, R * R - y * y)), yi = y + off * 0.45f;
        float x1 = xo;
        if(fabsf(yi) < r) x1 = ImMin(xo, off - sqrtf(r * r - yi * yi));
        if(x1 > -xo) dl->AddRectFilled(ImVec2(mc.x - xo, mc.y + y0), ImVec2(mc.x + x1, mc.y + y1 + 0.5f), fg);
    }
    const ImVec2 st(c.x + s * 0.30f, c.y - s * 0.26f); const float k = s * 0.13f, w = s * 0.035f;
    dl->AddTriangleFilled(ImVec2(st.x, st.y - k), ImVec2(st.x + w, st.y), ImVec2(st.x - w, st.y), fg);
    dl->AddTriangleFilled(ImVec2(st.x, st.y + k), ImVec2(st.x - w, st.y), ImVec2(st.x + w, st.y), fg);
    dl->AddTriangleFilled(ImVec2(st.x - k, st.y), ImVec2(st.x, st.y + w), ImVec2(st.x, st.y - w), fg);
    dl->AddTriangleFilled(ImVec2(st.x + k, st.y), ImVec2(st.x, st.y - w), ImVec2(st.x, st.y + w), fg);
}

// 5.02.87: the floating icon bar (game and main menu): [ ⋮ ][ chat ][ mic ][ ML ], icon-only pills, draggable
static void G3DrawBar(std::vector<G3Rect>& hit, float sw, float sh)
{
    // square icon pills like San Andreas (TopbarPlus): 56 px at 720 p, 10 px apart, no labels
    const float u = s_fG3U, bs = 56 * u, gap = 10 * u;
    const float total = bs * G3B_COUNT + gap * (G3B_COUNT - 1);
    s_fG3BarW = total; s_fG3BarH = bs + 8 * u;
    const float cx = ImClamp(s_fG3BarX.load() * sw, total * 0.5f, sw - total * 0.5f);
    const float y = ImClamp(s_fG3BarY.load() * sh, 0.0f, sh - bs) + 8 * u;
    float x = cx - total * 0.5f;
    const int mic = VoiceMicState();   // 0 offline, 1 off, 2 on, 3 talking
    bool on[G3B_COUNT] = { s_nG3Panel == G3P_MENU || (s_nG3Panel != G3P_NONE && s_nG3Panel != G3P_MONET && s_nG3Panel != G3P_MODS),
                           s_bTyping, mic >= 2, s_nG3Panel == G3P_MONET || s_nG3Panel == G3P_MODS };
    for(int i = 0; i < G3B_COUNT; ++i) { s_G3Bar[i] = { x, y, x + bs, y + bs }; x += bs + gap; }
    {
        std::lock_guard<std::mutex> lk(s_G3Mx);
        s_G3BarAll = { s_G3Bar[0].l, s_G3Bar[0].t, s_G3Bar[G3B_COUNT - 1].r, s_G3Bar[0].b };
    }
    if(ImDrawList* dl = G3DrawListBegin(sw, sh))
    {
        const bool held = s_nG3BarFinger >= 0;
        for(int i = 0; i < G3B_COUNT; ++i)
        {
            const G3Rect& r = s_G3Bar[i];
            const ImVec2 a(r.l, r.t), z(r.r, r.b), c((r.l + r.r) * 0.5f, (r.t + r.b) * 0.5f);
            ImU32 bg = on[i] ? IM_COL32(255, 255, 255, 235) : IM_COL32(0, 0, 0, 135);   // UI::kPillActive / kPill
            if(held) bg = on[i] ? IM_COL32(220, 220, 220, 235) : IM_COL32(40, 40, 40, 170);
            dl->AddRectFilled(a, z, bg, bs * 0.26f);
            const ImU32 fg = on[i] ? IM_COL32(10, 10, 10, 255) : IM_COL32_WHITE;   // black icon on the white (active) pill
            const float s = bs * 0.62f;
            switch(i)
            {
            case G3B_DOTS:  G3IconDots(dl, c, s, fg); break;
            case G3B_CHAT:  G3IconChat(dl, c, s, fg, on[i]); break;
            case G3B_MIC:
                G3IconMic(dl, c, bs * 0.30f, mic == 0 ? IM_COL32(255, 255, 255, 110) : fg, mic <= 1);
                if(mic == 3) dl->AddRect(ImVec2(a.x - 2 * u, a.y - 2 * u), ImVec2(z.x + 2 * u, z.y + 2 * u), IM_COL32(60, 220, 90, 255), bs * 0.28f, 0, 3 * u);
                break;
            default:        G3IconMonet(dl, c, s, fg); break;
            }
            G3Hit(hit, r);
        }
        if(Online()) dl->AddCircleFilled(ImVec2(s_G3Bar[0].l + 6 * u, s_G3Bar[0].b - 6 * u), 3.5f * u, IM_COL32(80, 255, 120, 235), 10);
        G3DrawListEnd(sw, sh);
    }
    else
    {   // no RenderWare 2D path: plain pills with the icons as CFont glyphs
        static const char* const kLabel[G3B_COUNT] = { ":", "...", "o", ")" };
        for(int i = 0; i < G3B_COUNT; ++i)
            G3Pill(hit, s_G3Bar[i], kLabel[i], on[i] ? CRGBA{ 255, 255, 255, 235 } : CRGBA{ 0, 0, 0, 135 }, on[i] ? 0xFF0A0A0Au : 0xFFFFFFFFu);
    }
}

// ---- 5.02.88: the join screen, like San Andreas (src/mp_join.inc): a black panel slides in from the left, an
// animated loader + the stage (connecting -> loading server data and Lua scripts -> connected), then slides out
static uint64_t s_nG3JoinAt = 0, s_nG3JoinOkAt = 0;
static bool s_bG3JoinShow = false;
static void G3JoinLabel(char* out, size_t n)
{
    if(!cfg.host[0]) MP_CopyStr(out, MP_G3_LAN_NAME, n);
    else if(cfg.host[0] == '@') MP_CopyStr(out, cfg.host + 1, n);
    else snprintf(out, n, "%s:%d", cfg.host, cfg.port);
}
static void G3DrawJoinScreen(float sw, float sh)
{
    if(!DrawRect || !FontPrint) return;
    const uint64_t now = MP_NowMs();
    const int st = s_Client.GetState();
    const bool online = Online();
    if(st != NET_DISCONNECTED && !online && !s_bG3JoinShow) { s_bG3JoinShow = true; s_nG3JoinAt = now; s_nG3JoinOkAt = 0; }
    if(!s_bG3JoinShow) return;
    if(st == NET_DISCONNECTED && !online && s_bManualOff) { s_bG3JoinShow = false; return; }
    if(online && !s_nG3JoinOkAt) s_nG3JoinOkAt = now;
    // slide: 0..1 in over 600 ms; out over 600 ms, 1.6 s after "connected" (the Lua stage runs in between)
    float k = (float)(now - s_nG3JoinAt) / 600.0f; if(k > 1.f) k = 1.f;
    if(s_nG3JoinOkAt && now > s_nG3JoinOkAt + 1600)
    {
        k = 1.f - (float)(now - s_nG3JoinOkAt - 1600) / 600.0f;
        if(k <= 0.f) { s_bG3JoinShow = false; return; }
    }
    const float e = 1.f - (1.f - k) * (1.f - k);   // ease out
    const float right = sw * e;
    Box(0, 0, right, sh, CRGBA{ 0, 0, 0, 255 });
    Box(right - 4.f * s_fG3U, 0, right, sh, CRGBA{ 255, 255, 255, 40 });
    if(e < 0.6f) return;
    // stage
    const char* stage;
    int step;   // 0 connect, 1 lua, 2 done
    if(!online) { stage = !G3NetUp() ? "No internet - turn on Wi-Fi or mobile data" : (st == NET_CONNECTED ? "Joining the server..." : "Connecting to the server..."); step = 0; }
    else if(now < s_nG3JoinOkAt + 900) { stage = "Loading server data and Lua scripts..."; step = 1; }
    else { stage = "Connected successfully!"; step = 2; }
    const float u = s_fG3U;
    const float cx = sw * 0.5f, cy = sh * 0.5f;
    char name[96]; G3JoinLabel(name, sizeof(name));
    if(FontSetScale) FontSetScale(1.1f * u, 1.4f * u);
    if(FontSetCentreOn) FontSetCentreOn();
    if(FontSetCentreSize) FontSetCentreSize(sw);
    Text(cx, cy - 120 * u, "MP " MP_VERSION_STR "  -  GTA III", 0xFFFFFFFF);
    if(FontSetScale) FontSetScale(0.8f * u, 1.05f * u);
    Text(cx, cy - 72 * u, name, 0xFFC8C8C8);
    Text(cx, cy + 46 * u, stage, step == 2 ? 0xFF80FF80 : 0xFFFFFFFF);
    char sub[96];
    if(step == 0) snprintf(sub, sizeof(sub), "%d s", (int)((now - s_nG3JoinAt) / 1000));
    else if(step == 1) { const int pct = (int)((now - s_nG3JoinOkAt) * 100 / 900); snprintf(sub, sizeof(sub), "Lua  %d%%", pct > 100 ? 100 : pct); }
    else snprintf(sub, sizeof(sub), "Welcome, %s", cfg.name);
    if(FontSetScale) FontSetScale(0.6f * u, 0.8f * u);
    Text(cx, cy + 84 * u, sub, 0xFFA0A0A0);
    if(FontSetCentreOff) FontSetCentreOff();
    // loader: 8 dots on a ring, one bright dot runs around (SA style)
    const float r = 26 * u, d = 5 * u;
    const int head = (int)(now / 90) % 8;
    for(int i = 0; i < 8; ++i)
    {
        const float a = i * 0.785398f;
        const float x = cx + cosf(a) * r, y = cy - 10 * u + sinf(a) * r;
        const int age = (head - i + 8) % 8;
        const uint8_t al = (uint8_t)(age == 0 ? 255 : age < 3 ? 160 - age * 40 : 50);
        Box(x - d, y - d, x + d, y + d, step == 2 ? CRGBA{ 128, 255, 128, al } : CRGBA{ 255, 255, 255, al });
    }
    // Lua progress bar
    if(step >= 1)
    {
        const float bw = 260 * u, bh = 6 * u, by = cy + 112 * u;
        float p = step == 2 ? 1.f : (float)(now - s_nG3JoinOkAt) / 900.0f; if(p > 1.f) p = 1.f;
        Box(cx - bw * 0.5f, by, cx + bw * 0.5f, by + bh, CRGBA{ 255, 255, 255, 50 });
        Box(cx - bw * 0.5f, by, cx - bw * 0.5f + bw * p, by + bh, CRGBA{ 255, 255, 255, 230 });
    }
    if(FontDrawFonts) FontDrawFonts();
}

// in the game: from Draw() (CHud::Draw) when ImGui is not running
static void G3DrawGame(float sw, float sh)
{
    if(!DrawRect || !FontPrint) return;
    s_fG3U = sh / 720.0f;
    s_nG3ScreenW = (int)sw; s_nG3ScreenH = (int)sh;
    if(s_bG3InMenu && s_nG3Panel != G3P_NONE) s_nG3Panel = G3P_NONE;   // a menu panel left open
    s_bG3InMenu = false;
    G3HandleTaps(true);
    if(s_bG3BarMoved) { s_bG3BarMoved = false; G3WriteBarPos(s_fG3BarX.load(), s_fG3BarY.load()); }
    if(FontDrawFonts) FontDrawFonts();   // the HUD's text first, so the bar and panels are on top of it
    std::vector<G3Rect> hit;
    G3DrawBar(hit, sw, sh);
    G3DrawPanel(hit, sw, sh);
    if(FontDrawFonts) FontDrawFonts();
    G3Publish(hit);
}

// the main menu / pause menu: CMenuManager::DrawFrontEnd
static void G3DrawMenu()
{
    if(!DrawRect || !FontPrint || !ScreenH) return;
    s_nG3MenuAt.store(MP_NowMs());
    const float sh = (float)ScreenH(), sw = ScreenW ? (float)ScreenW() : sh * 16.f / 9.f;
    s_fG3U = sh / 720.0f;
    if(!s_bG3InMenu && s_nG3Panel != G3P_NONE) s_nG3Panel = G3P_NONE;   // an in-game panel left open
    s_bG3InMenu = true;
    // 5.02.88: no floating bar in the main / pause menu - it is a gameplay bar (CHud::Draw). Empty hits = every
    // touch goes to the menu.
    G3HandleTaps(false);
    (void)sw;
    { std::lock_guard<std::mutex> lk(s_G3Mx); s_G3BarAll = { 0, 0, 0, 0 }; s_nG3BarFinger = -1; }   // no bar to grab here
    std::vector<G3Rect> hit;
    G3Publish(hit);
}
DECL_HOOKv(G3_DrawFrontEnd, void* self)
{
    G3_DrawFrontEnd(self);
    G3DrawMenu();
}

// ---- 5.02.87: the ML icon in ImGui: MonetLoader status + the AML mods (switch on / off), a draggable window ------
static void G3PageMonet(void* openPtr)
{
    bool* open = (bool*)openPtr;
    s_bMonetPage = *open;
    static bool s_bScanned = false;
    if(!s_bScanned) { s_bScanned = true; G3ScanMods(); s_szG3ModsNote.clear(); }
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ds.x * 0.55f, ds.y * 0.70f), ImGuiCond_FirstUseEver);
    if(!ImGui::Begin("MonetLoader / AML mods##G3Monet", open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
    { ImGui::End(); if(!*open) s_bScanned = false; return; }
    if(MonetEmbed::Handle()) ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "MonetLoader is running");
    else
    {
        ImGui::TextColored(ImVec4(1, 0.75f, 0.4f, 1), "MonetLoader (Lua) is San Andreas only");
        ImGui::TextWrapped("Its Lua API (moonloader, sampfuncs) is built on GTA San Andreas, so MP doesn't start it in GTA III. "
                           "GTA III mods are AML mods (.so) for libR1.so: switch them on or off below.");
    }
    ImGui::Separator();
    ImGui::TextDisabled("Android/data/com.rockstar.gta3/mods/");
    if(ImGui::Button("Refresh")) { G3ScanMods(); s_szG3ModsNote.clear(); }
    if(!s_szG3ModsNote.empty()) ImGui::TextColored(ImVec4(0.5f, 0.88f, 1, 1), "%s", s_szG3ModsNote.c_str());
    ImGui::BeginChild("##g3mods", ImVec2(0, 0), true);
    if(s_G3Mods.empty()) ImGui::TextDisabled("No mods: put .so files in the mods folder.");
    for(int i = 0; i < (int)s_G3Mods.size(); ++i)
    {
        bool on = s_G3Mods[i].on;
        char id[300]; snprintf(id, sizeof(id), "%s   (%ld KB)##m%d", s_G3Mods[i].file.c_str(), (s_G3Mods[i].size + 1023) / 1024, i);
        if(FloatMenu::ToggleSwitch(id, &on)) { G3ToggleMod(i); break; }
    }
    ImGui::EndChild();
    ImGui::End();
    if(!*open) s_bScanned = false;
}

static void G3UiStart()
{
    FontDrawFonts = (decltype(FontDrawFonts))aml->GetSym(s_hGame, "_ZN5CFont9DrawFontsEv");
    FontSetWrapx = (decltype(FontSetWrapx))aml->GetSym(s_hGame, "_ZN5CFont8SetWrapxEf");
    FontSetPropOn = (decltype(FontSetPropOn))aml->GetSym(s_hGame, "_ZN5CFont9SetPropOnEv");
    if(aml->GetSym(s_hGame, "_Z14AND_TouchEventiiii")) { HOOKSYM(G3_AND_TouchEvent, s_hGame, "_Z14AND_TouchEventiiii"); s_bG3TouchHooked = true; }
    if(aml->GetSym(s_hGame, "_ZN12CMenuManager12DrawFrontEndEv")) HOOKSYM(G3_DrawFrontEnd, s_hGame, "_ZN12CMenuManager12DrawFrontEndEv");
    G3LoadBarPos();
    G3RwInit();
    logger->Info(MP_LN ": GTA III interface on (gameplay icon bar: %s, none in the main menu; touch %s, DrawFonts %s)",
                 G3NativeForced() ? "native (g3_native_ui)" : "SA ImGui", s_bG3TouchHooked ? "hooked" : "MISSING - the bar can't be tapped", FontDrawFonts ? "yes" : "no");
}
