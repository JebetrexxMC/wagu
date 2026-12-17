// 5.02.86: the GTA III MP interface, drawn with the game's own CSprite2d::DrawRect + CFont (included by
// src/vc/vc_layer.cpp after vc_gui.inc, MP_G3 builds only, inside namespace G3).
//
// Why not the ImGui top bar of San Andreas: on the War Drum Vice City engine the ImGui renderer never showed anything
// (4.13.54 - 4.13.56, kVcImGui = false), and GTA III 1.8 is the same engine. What the game draws itself (the MP chat,
// name tags, CFont buttons) does show, so the bar is made of that:
//
//   in the game (CHud::Draw):   [ ... ][ Chat ][ Mic ][ ML ]   at the top centre, always on while MP runs
//      ...  = the MP menu: Servers (saved list, players / ping), Players, Join host:port, Name, Reconnect /
//             Disconnect, Class, Liberty City LAN server, map markers, name tags, Mods, Help
//      Chat = the phone keyboard (chat or a /command)          Mic = voice chat on / off (green = on, bright = talking)
//      ML   = MonetLoader (its Lua API is San Andreas only: the page says so and lists moonloader/ if you have one)
//   in the main menu / pause menu (CMenuManager::DrawFrontEnd):   [ MODS ]  at the top right
//      the AML mods of Android/data/com.rockstar.gta3/mods/: tap one to switch it off (renamed to .so.off) or back on
//      (applies at the next start of the game)
//
// Touches: AND_TouchEvent (the game's touch entry). A touch that starts on one of these buttons, or anywhere while a
// panel is open, is MP's and the game doesn't get it.
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>

static void (*FontDrawFonts)() = nullptr;    // CFont::DrawFonts: the game buffers CFont text and draws it here
static void (*FontSetWrapx)(float) = nullptr;
static void (*FontSetPropOn)() = nullptr;

struct G3Rect { float l, t, r, b; bool In(float x, float y) const { return x >= l && x <= r && y >= t && y <= b; } };
enum { G3P_NONE = 0, G3P_MENU, G3P_SERVERS, G3P_PLAYERS, G3P_HELP, G3P_MONET, G3P_MODS };
static int  s_nG3Panel = G3P_NONE;
static int  s_nG3Scroll = 0;
static bool s_bG3InMenu = false;            // the panel was opened from the main menu (Mods only)

static std::mutex              s_G3Mx;
static std::vector<G3Rect>     s_G3Hit;      // this frame's buttons (the touch thread tests against them)
static std::vector<ImVec2>     s_G3Taps;     // taps for the game thread
static std::atomic<bool>       s_bG3Modal{ false };
static std::atomic<uint64_t>   s_nG3HitAt{ 0 };   // when s_G3Hit was last drawn (old rects don't take touches)
static bool                    s_bG3Swallow[16] = {};
static bool                    s_bG3TouchHooked = false;

DECL_HOOKv(G3_AND_TouchEvent, int type, int finger, int x, int y)
{
    if(finger >= 0 && finger < 16)
    {
        int mx = x, my = y; MapTouch(mx, my);
        if(type == 2)
        {
            bool mine = false;
            {
                std::lock_guard<std::mutex> lk(s_G3Mx);
                if(MP_NowMs() - s_nG3HitAt.load() < 500)
                {
                    mine = s_bG3Modal.load();
                    for(const G3Rect& r : s_G3Hit) if(r.In((float)mx, (float)my)) { mine = true; break; }
                }
                if(mine && s_G3Taps.size() < 16) s_G3Taps.push_back(ImVec2((float)mx, (float)my));
            }
            if(mine) { s_bG3Swallow[finger] = true; return; }
        }
        else if(s_bG3Swallow[finger])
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
static G3Rect s_G3ModsBtn;

// ---- panels -----------------------------------------------------------------------------------------------------
struct G3Row { std::string text; uint32_t color; int action; };
enum
{
    G3A_NONE = 0, G3A_SERVERS, G3A_PLAYERS, G3A_JOIN, G3A_NAME, G3A_RECONNECT, G3A_DISCONNECT, G3A_CLASS, G3A_LAN,
    G3A_BLIPS, G3A_TAGS, G3A_MODS, G3A_HELP, G3A_CLOSE, G3A_REFRESH, G3A_UP, G3A_DOWN,
    G3A_SERVER0 = 1000, G3A_MOD0 = 2000, G3A_MUTE0 = 3000,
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
        snprintf(t, sizeof(t), "%s  %s:%d", Online() ? "Online" : "Offline", cfg.host[0] ? cfg.host : "(no server)", cfg.port);
        s_G3Rows.push_back({ t, Online() ? 0xFF80FF80u : 0xFFB0B0B0u, G3A_NONE });
        s_G3Rows.push_back({ "Servers", 0xFFFFFFFF, G3A_SERVERS });
        s_G3Rows.push_back({ "Players", 0xFFFFFFFF, G3A_PLAYERS });
        s_G3Rows.push_back({ "Join a server (host:port)", 0xFFFFFFFF, G3A_JOIN });
        snprintf(t, sizeof(t), "Name: %s", cfg.name); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_NAME });
        s_G3Rows.push_back({ s_Client.GetState() != NET_DISCONNECTED ? "Disconnect" : "Reconnect", 0xFFFFFFFF, s_Client.GetState() != NET_DISCONNECTED ? G3A_DISCONNECT : G3A_RECONNECT });
        if(!s_VcClasses.empty()) s_G3Rows.push_back({ "Class", 0xFFFFFFFF, G3A_CLASS });
        snprintf(t, sizeof(t), "%s " VC_LAN_DEFAULT_NAME, s_VcLan.IsRunning() ? "Stop the" : "Host a"); s_G3Rows.push_back({ t, 0xFFFFFFFF, G3A_LAN });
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
        s_G3Rows.push_back({ "+ Join / add a server (host:port)", 0xFF80E0FF, G3A_JOIN });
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
        if(!n) s_G3Rows.push_back({ "No servers yet: + Join (mp_server --game iii, port 7779)", 0xFFB0B0B0, G3A_NONE });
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
    case G3P_HELP:
        s_szG3Title = "Help";
        s_G3Rows.push_back({ "... = this menu.  Chat = type a message or a /command.", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Mic = voice chat (players near you hear you).", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "GTA III phones play on GTA III servers only.", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Server: mp_server <port> <name> --game iii", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Settings file: files/TYFMC/MP/gta3.ini", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "Mods: main menu > MODS, or ... > Mods.", 0xFFFFFFFF, G3A_NONE });
        break;
    case G3P_MONET:
    {
        s_szG3Title = "MonetLoader";
        s_G3Rows.push_back({ "MonetLoader's Lua API (moonloader, sampfuncs) is built on", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "GTA San Andreas, so MP starts it in San Andreas only.", 0xFFFFFFFF, G3A_NONE });
        s_G3Rows.push_back({ "In GTA III use AML mods (.so) instead: MODS in the main menu.", 0xFF80E0FF, G3A_NONE });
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
        if(!inGame) { if(s_G3ModsBtn.In(p.x, p.y)) { s_bG3InMenu = true; G3Open(G3P_MODS); } continue; }
        if(s_G3Bar[G3B_DOTS].In(p.x, p.y)) { s_bG3InMenu = false; G3Open(G3P_MENU); }
        else if(s_G3Bar[G3B_CHAT].In(p.x, p.y)) { if(!s_bTyping) Ask(ASK_CHAT, "Chat - or a /command", "", MP_CHAT_LEN - 1, false); }
        else if(s_G3Bar[G3B_MIC].In(p.x, p.y)) VoiceMicToggle();
        else if(s_G3Bar[G3B_MONET].In(p.x, p.y)) G3Open(G3P_MONET);
    }
}
static void G3Publish(std::vector<G3Rect>& hit)
{
    std::lock_guard<std::mutex> lk(s_G3Mx);
    s_G3Hit.swap(hit);
    s_bG3Modal.store(s_nG3Panel != G3P_NONE);
    s_nG3HitAt.store(MP_NowMs());
}

// in the game: from Draw() (CHud::Draw), after the chat and name tags
static void G3DrawGame(float sw, float sh)
{
    if(!DrawRect || !FontPrint) return;
    s_fG3U = sh / 720.0f;
    if(s_bG3InMenu && s_nG3Panel != G3P_NONE) s_nG3Panel = G3P_NONE;   // a menu panel left open
    s_bG3InMenu = false;
    G3HandleTaps(true);
    if(FontDrawFonts) FontDrawFonts();   // the HUD's text first, so the bar and panels are on top of it
    std::vector<G3Rect> hit;
    const float u = s_fG3U, bw = 74 * u, bh = 42 * u, gap = 8 * u;
    const float total = bw * G3B_COUNT + gap * (G3B_COUNT - 1);
    float x = (sw - total) * 0.5f; const float y = 8 * u;
    const int mic = VoiceMicState();   // 0 offline, 1 off, 2 on, 3 talking
    static const char* const kLabel[G3B_COUNT] = { "...", "Chat", "Mic", "ML" };
    for(int i = 0; i < G3B_COUNT; ++i)
    {
        s_G3Bar[i] = { x, y, x + bw, y + bh };
        CRGBA bg = { 18, 20, 28, 200 };
        if(i == G3B_DOTS && s_nG3Panel == G3P_MENU) bg = CRGBA{ 40, 110, 200, 230 };
        if(i == G3B_CHAT && s_bTyping) bg = CRGBA{ 40, 110, 200, 230 };
        if(i == G3B_MIC && mic >= 2) bg = mic == 3 ? CRGBA{ 40, 200, 90, 240 } : CRGBA{ 30, 120, 60, 230 };
        if(i == G3B_MONET && s_nG3Panel == G3P_MONET) bg = CRGBA{ 40, 110, 200, 230 };
        G3Pill(hit, s_G3Bar[i], kLabel[i], bg, i == G3B_MIC && mic == 0 ? 0xFF909090u : 0xFFFFFFFFu);
        x += bw + gap;
    }
    if(Online())
    {   // a small online dot under the bar
        Box(s_G3Bar[0].l, y + bh + 3 * u, s_G3Bar[0].l + 10 * u, y + bh + 7 * u, CRGBA{ 80, 255, 120, 230 });
    }
    G3DrawPanel(hit, sw, sh);
    if(FontDrawFonts) FontDrawFonts();
    G3Publish(hit);
}

// the main menu / pause menu: CMenuManager::DrawFrontEnd
static void G3DrawMenu()
{
    if(!DrawRect || !FontPrint || !ScreenH) return;
    const float sh = (float)ScreenH(), sw = ScreenW ? (float)ScreenW() : sh * 16.f / 9.f;
    s_fG3U = sh / 720.0f;
    if(!s_bG3InMenu && s_nG3Panel != G3P_NONE) s_nG3Panel = G3P_NONE;   // an in-game panel left open
    s_bG3InMenu = true;
    G3HandleTaps(false);
    if(FontDrawFonts) FontDrawFonts();
    std::vector<G3Rect> hit;
    const float u = s_fG3U;
    s_G3ModsBtn = { sw - 190 * u, 14 * u, sw - 20 * u, 62 * u };
    G3Pill(hit, s_G3ModsBtn, "MODS", s_nG3Panel == G3P_MODS ? CRGBA{ 40, 110, 200, 240 } : CRGBA{ 18, 20, 28, 215 }, 0xFFFFFFFF);
    G3DrawPanel(hit, sw, sh);
    if(FontDrawFonts) FontDrawFonts();
    G3Publish(hit);
}
DECL_HOOKv(G3_DrawFrontEnd, void* self)
{
    G3_DrawFrontEnd(self);
    G3DrawMenu();
}

static void G3UiStart()
{
    FontDrawFonts = (decltype(FontDrawFonts))aml->GetSym(s_hGame, "_ZN5CFont9DrawFontsEv");
    FontSetWrapx = (decltype(FontSetWrapx))aml->GetSym(s_hGame, "_ZN5CFont8SetWrapxEf");
    FontSetPropOn = (decltype(FontSetPropOn))aml->GetSym(s_hGame, "_ZN5CFont9SetPropOnEv");
    if(aml->GetSym(s_hGame, "_Z14AND_TouchEventiiii")) { HOOKSYM(G3_AND_TouchEvent, s_hGame, "_Z14AND_TouchEventiiii"); s_bG3TouchHooked = true; }
    if(aml->GetSym(s_hGame, "_ZN12CMenuManager12DrawFrontEndEv")) HOOKSYM(G3_DrawFrontEnd, s_hGame, "_ZN12CMenuManager12DrawFrontEndEv");
    logger->Info(MP_LN ": native MP interface on (top bar ... / Chat / Mic / ML, main menu MODS; touch %s, DrawFonts %s)",
                 s_bG3TouchHooked ? "hooked" : "MISSING - the bar can't be tapped", FontDrawFonts ? "yes" : "no");
}
