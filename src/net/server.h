// MP server core. Used by the in-game "Host LAN server" toggle and by the standalone server.
#pragma once
#include <stdint.h>
#include <atomic>
#include <thread>
#include <mutex>
#include <vector>
#include "protocol.h"
#include "homekit.h"
#include "hostmap.h"   // 4.13.15
#include "coop.h"      // 4.13.15
#include "vcmp.h"      // 4.13.40
#include "turf.h"
#include "bcw.h"
#include "mw3.h"   // 3.23
#include "league.h"   // 4.13.4
#include <map>
#include <string>
#include "rp.h"
#include "dayz.h"    // 3.25: Mega Vil Futuristic
#include "dz_map.h"  // 4.10: Project Day Z dynamic mapping
#include "anticheat.h"   // 3.50
#include <string>
#include <map>

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
  typedef SOCKET mp_socket_t;
#else
  #include <netinet/in.h>
  typedef int mp_socket_t;
#endif

typedef void (*MPServerLogFn)(const char* msg);

class MPServer
{
public:
    MPServer();
    ~MPServer();

    bool Start(uint16_t port, const char* serverName, MPServerLogFn log = nullptr, int maxPlayers = MP_STD_MAX_PLAYERS, int region = REGION_ASIA);
    void Stop();
    bool IsRunning() const { return m_bRunning; }
    int  GetPlayerCount();
    uint16_t GetPort() const { return m_nPort; }
    const char* GetName() const { return m_szName; }

    // Persistent servers do not shut down when the original host/owner leaves.
    // The server process must remain running (phone app, PC, or VPS).
    void SetPersistent(bool b) { m_bPersistent = b; }
    bool IsPersistent() const { return m_bPersistent; }

    // Player limit 1..100. Lowering it never kicks anyone; it only blocks new joins.
    void SetMaxPlayers(int n) { m_nMaxPlayers = n < 1 ? 1 : (n > MP_STD_MAX_PLAYERS ? MP_STD_MAX_PLAYERS : n); if(IsBcwServer()) m_nMaxPlayers = MP_BCW_MAX_PLAYERS; else if(IsMw3Server()) m_nMaxPlayers = MP_MW3_MAX_PLAYERS; else if(IsRpServer()) m_nMaxPlayers = MP_RP_MAX_PLAYERS; else if(IsDayzServer()) m_nMaxPlayers = MP_DZ_MAX_PLAYERS; else if(IsLgServer()) m_nMaxPlayers = MP_LG_MAX_PLAYERS; else if(IsDefaultServer()) m_nMaxPlayers = MP_STD_MAX_PLAYERS; }   // 3.04: Brief Case War = 20; 3.10: the default server is always 100; 3.25: Mega Vil Futuristic = 250
    int  GetMaxPlayers() const { return m_nMaxPlayers; }
    void SetRegion(int r) { m_nRegion = (r >= 0 && r < REGION_COUNT) ? r : REGION_ASIA; }
    int  GetRegion() const { return m_nRegion; }
    // 2.24: server icon shown in everyone's server list (0 = default main_df_icon.png, 1..250 = icon_N.png)
    void SetIcon(int i) { m_nIcon = (i >= 0 && i <= MP_ICON_MAX) ? i : 0; }
    int  GetIcon() const { return m_nIcon; }
    uint32_t GetStartUnix() const { return m_nStartUnix; }   // 2.27
    // 2.25: server language shown in the server list ("English", "Filipino / English"...)
    void SetLang(const char* l);
    void GetLang(char* out, size_t n);
    void SetDetails(const char* cc, int modeCol, const char* mode, const char* tags, const char* desc);   // 4.03: CS:GO style list
    // 2.16: permissions (PERM_*). Turning mission pairs off ends every pair.
    void SetPerms(uint8_t perms);
    void SetModFile(const char* path);   // 3.35: moderator list (default ./moderator.txt)
    void SetAdminHash(const char* sha256Hex);   // 2.37: mp_server --admin-hash (default: MP_ADMIN_KEY_HASH)
    bool IsDefaultServer() const;               // 2.37: the name is MP_DEFAULT_SERVER_NAME
    void SetSafeZones(bool on) { m_bSafeZones = on; }   // 3.21: hospital safe zones (default on, --no-safezones)
    bool SafeZoneBlocks(int from, int to) const;       // 3.21: damage from -> to dropped (zone / spawn protection)
    bool IsBcwServer() const;                   // 3.04: the name is MP_BCW_SERVER_NAME (Brief Case War)
    bool IsMw3Server() const;                   // 3.23: Call Of Duty: Modern Warfare 3
    bool IsDayzServer() const;                  // 3.58: Project Day Z Legacy
    bool IsLgServer() const;                    // 4.13.4: Rocket League (was San Andreas Online League) (Rocket Soccer)
    void SetMw3File(const char* path);          // 3.23: MW3 stats + zone owners (default mw3_stats.txt)
    bool IsRpServer() const;                    // 3.25: Mega Vil Futuristic (Roleplay)
    void SetRpFile(const char* path);           // 3.25: citizens (money, bank, job, house...) + house owners (default rp_citizens.txt)
    void SetHostMapFile(const char* path);      // 4.13.15: host map editor objects (default hostmap.txt)
    void SetProgressFile(const char* path);     // 3.39.1: saved progress of every player (default progress.txt)
    void SetHomeFile(const char* path);         // 3.39: Home Kit houses (default homes.txt)
    // 3.50: Plugins > Textdraw (.mptd files from the MP Textdraw Editor): shown to every player
    // (ids 64..255, max 192; phones before 3.50 ignore ids >= 64). Live: joined players get them too.
    void SetPluginTextdraws(const std::vector<PktTextDraw>& tds);
    void SetRules(bool on, const char* title, const char* const lines[10]);   // 3.39: rules window (custom servers)
    void SetOwnerUid(const char* uid) { std::lock_guard<std::mutex> lk(m_Mutex); MP_CopyStr(m_szOwnerUid, uid ? uid : "", sizeof(m_szOwnerUid)); }   // 3.39: the host phone = the owner
    bool HomesOn() const;                       // 3.39: GM_HOME on (always on Mega Vil Futuristic)
    // 3.21.6: login system (Discord verification + account). Always on for the default server and
    // Brief Case War; custom servers: SetAuth(true) (Add server -> Authentication system, --auth)
    void SetAuth(bool on) { m_bAuthCustom = on; }
    void SetCineCam(bool on) { m_bCineCam = on; }   // 4.12: cinematic connection camera (custom servers)
    bool CineCamOn() const { return m_bCineCam; }
    void SetGame(uint8_t g) { m_nGame = g; }            // 4.13.35: MP_GAME_SA / MP_GAME_VC (phones of the other game are refused)
    uint8_t GetGame() const { return m_nGame.load(); }
    void SetDevStage(bool on) { m_bDevStage = on; }   // 4.13.2: "server in development" notice (off = finished)
    bool DevStageOn() const { return m_bDevStage; }
    void SetBrowserFmt(bool on) { m_bBrowserFmt = on; }   // 5.02.31: BrowserFormat Join/Leave messages
    bool BrowserFmtOn() const { return m_bBrowserFmt; }
    // 5.00.08: custom welcome message (Add server -> Custom welcome message, --welcome "text"). "" = the normal
    // "Welcome to <server>". {name} / {server} are filled in by the phone, {RRGGBB} colours work.
    void SetWelcome(const char* text) { std::lock_guard<std::mutex> lk(m_WelcomeMx); m_sWelcome = text ? text : ""; if(m_sWelcome.size() > MP_CHAT_LEN - 1) m_sWelcome.resize(MP_CHAT_LEN - 1); }
    std::string GetWelcome() const { std::lock_guard<std::mutex> lk(m_WelcomeMx); return m_sWelcome; }
    // 5.02.41: BrowserFormat Join/Leave with the owner's own lines ("" = the built in browser format)
    void SetJoinLeaveFmt(const char* join, const char* leave)
    {
        std::lock_guard<std::mutex> lk(m_WelcomeMx);
        m_sJoinFmt = join ? join : ""; m_sLeaveFmt = leave ? leave : "";
        if(m_sJoinFmt.size() > MP_CHAT_LEN - 1) m_sJoinFmt.resize(MP_CHAT_LEN - 1);
        if(m_sLeaveFmt.size() > MP_CHAT_LEN - 1) m_sLeaveFmt.resize(MP_CHAT_LEN - 1);
    }
    void GetJoinLeaveFmt(std::string& join, std::string& leave) const { std::lock_guard<std::mutex> lk(m_WelcomeMx); join = m_sJoinFmt; leave = m_sLeaveFmt; }
    // 4.12: open.mp cross-play bridge (crossplay/mp_crossplay.cpp, an open.mp server component).
    // Each PC player on the open.mp server is a "ghost" slot here (no address: nothing is sent to it),
    // each phone player here becomes an open.mp NPC there. All calls lock m_Mutex (any thread).
    struct BridgePeer { int slot; char name[MP_NAME_LEN]; uint16_t skin; bool hasSync; SyncData d; bool hasAnim; AnimSync anim; };   // 5.02.27: + strongest anim (SA-MP AnimationID)
    void BridgeEnable(bool on) { m_bBridge = on; }
    // 5.02.81: Discord live feed from the server itself (joins, leaves, missions, chat of EVERY player, any MP version)
    void FeedEnable(bool on) { m_bFeed = on; }
    int  BridgeAdd(const char* name, uint32_t color, uint16_t skin, const char* tag = " (PC)");   // -1 = full (5.02.79: tag after the name)
    void BridgeSync(int slot, const SyncData& d, const SyncExt* ext = nullptr);   // 5.02.27: + anims (PC player's ApplyAnimation)
    void BridgeChat(int slot, const char* text);
    void BridgeRemove(int slot);
    void BridgePeers(std::vector<BridgePeer>& out);                   // the real (phone) players
    void BridgeTakeChat(std::vector<std::pair<int, std::string>>& out);   // their chat since last call
    // 5.02: open.mp / SA-MP 0.3.7 crossplay built in (net/sampgate.h). The gate gets the phones' chat,
    // PKT_SAMP and dialog answers first (hooks), and drives the phones with these (slot -1 = every real player).
    // All of them lock m_Mutex (any thread).
    void SetGate(class SampGate* g);
    // 5.02.79: CoopFusion32 crossplay (net/coopgate.cpp): a copy of the phone's damage / shot / death packets, and
    // damage / deaths put in from the co-op server. OnPhonePkt is called while the server holds its mutex: queue only.
    struct PhoneHook { virtual void OnPhonePkt(int slot, const uint8_t* data, int len) = 0; virtual ~PhoneHook() {} };
    void SetPhoneHook(PhoneHook* h);
    void SetGhostFullSync(bool on) { m_bGhostFullSync = on; }   // every ghost sync goes straight to the phone (localhost)
    void GateDamage(int fromSlot, int target, uint8_t weapon, float amount);   // like a PKT_DAMAGE from fromSlot
    void GateDeath(int victim, int killer, uint8_t weapon);                     // a PKT_DEATH of a ghost (kill feed)
    class SampGate* GetGate() const { return m_pGate; }
    void GateAct(int slot, uint8_t act, int a = 0, int b = 0, int32_t val = 0, const float* pos = nullptr, float h = 0, const char* text = nullptr);
    void GateOp(int slot, uint8_t op, uint8_t a, uint8_t b, int32_t val, const float* f = nullptr, const char* text = nullptr);
    void GateLabel(int slot, int id, bool add, const float* p, float dist, uint32_t color, const char* text);
    void GateMsg(int slot, uint32_t color, const char* text);
    void GateChat(int fromSlot, const char* text);
    void GateDialog(int slot, int id, int style, const char* cap, const char* info, const char* b1, const char* b2);
    void GateTextDraw(int slot, const PktTextDraw& t);
    void GateObject(uint32_t row, uint16_t model, const float* p, const float* r, bool add);
    bool GatePos(int slot, float* pos, float* heading, int* health);
    int  GateWorldHour();
    void GateVoice(int fromSlot, int toSlot, uint16_t seq, uint8_t flags, const uint8_t* opus, int len);   // 5.02.29: SampVoice -> the phone
    // 3.23.5: the 3 featured servers (default 100, Brief Case War 20, MW3 64) always have the bot
    // "Broker" in them (id MP_BOT_ID): 1/100, 1/20, 1/64 with nobody else, on the VPS or a phone copy
    // 5.00.04: + the 24/7 VICE City LAN server (Vice City, port 7777): 1/100 with nobody else, 2/100 with one VICE Loader player
    bool IsVcLanServer() const;
    bool IsG3LanServer() const;   // 5.02.87
    bool HasBot() const { return IsDefaultServer() || IsBcwServer() || IsMw3Server() || IsRpServer() || IsDayzServer() || IsLgServer() || IsVcLanServer() || IsG3LanServer(); }
#ifdef MP_AUTH_OFF_FOR_TESTS   // 3.40.1: unit tests only (they have no login bot)
    bool AuthOn() const { return false; }
#else
    bool AuthOn() const { return (IsDefaultServer() && m_bAuthDefault) || IsBcwServer() || IsMw3Server() || IsRpServer() || IsDayzServer() || IsLgServer() || m_bAuthCustom; }
#endif
    // 3.50: anti-cheat (Nex-AC checks). Always on (every check) on the default server, Mega Vil
    // Futuristic, Brief Case War and MW3. Custom servers: Add server -> Gamemode -> Anti-cheat.
    void SetAntiCheat(bool on, uint64_t mask = AC_ALL_MASK) { m_bAcCustom = on; m_nAcMask = mask & AC_ALL_MASK; }
    bool AntiCheatOn() const { return AcIsOn(); }
    uint32_t AntiCheatEvents() const { return m_nAcEvents.load(); }
    bool AccountOf(int id, char* out, size_t n);   // the logged in account of player id (false = none)
    // 3.04.6: refuse + track old MP versions
    void SetMinBuild(uint32_t b) { m_nMinBuild = b; }
    void SetOutdatedLog(const char* path) { snprintf(m_szOutdatedLog, sizeof(m_szOutdatedLog), "%s", path ? path : ""); }
    uint32_t OutdatedRefused() const { return m_nOutdatedCount.load(); }
    void SetBcwMinPlayers(int n);               // 3.04: players in the queue that start a match (default 20)
    uint8_t GetPerms() const { return m_nPerms; }
    void     SetModes(uint16_t modes);   // 3.02: GM_* (the default server always has all of them)
    uint16_t GetModes() const;
    void     SetModes2(uint8_t modes);   // 5.02.31: GM2_* (Bounty Hunter); the default server always has them
    uint8_t  GetModes2() const;
    // 2.19: join password (max 16 chars, empty = open server)
    void SetPassword(const char* pw);
    // 3.01: SA-MP features. Welcome dialog (shown once on join, {RRGGBB} colours + \n lines),
    // banner textdraw (bottom right, like SA-MP server sites), turf owners file (kept across restarts).
    void SetMotd(const char* caption, const char* text);
    void SetBanner(const char* text);
    void SetTurfFile(const char* path);
    void SetTurfWars(bool on) { m_bTurfWars = on; }
    bool HasPassword() const { return m_szPassword[0] != 0; }

    // 2.25 player management. The administrator is the one who hosts the server.
    struct PlayerView { int id; char name[MP_NAME_LEN]; char uid[MP_UID_LEN + 1]; uint32_t color; uint64_t joinedMs; };
    struct BanEntry   { char uid[MP_UID_LEN + 1]; char name[MP_NAME_LEN]; uint32_t when; char admin[MP_NAME_LEN]; char reason[MP_REASON_LEN]; };
    void GetPlayers(std::vector<PlayerView>& out);
    bool Kick(int id, const char* admin, const char* reason, bool ban);   // ban = also add to the ban list
    void SetBanFile(const char* path);   // load now, saved after every change ("uid|name|unix|admin|reason")
    void GetBans(std::vector<BanEntry>& out);
    bool Unban(int index);
    bool AddBan(const char* name, const char* uid, const char* admin, const char* reason);   // offline ban by name
    std::map<std::string, int> m_AcRepeat;   // 3.58: fly / teleport kicks per phone id (3 = ban)
    bool BanNameLocked(const char* name, const char* uid, const char* admin, const char* reason);   // 3.58: + kicks online

    // ---- 4.11: SA-MP gamemodes (server_samp.inc): a PC SA-MP server folder runs on this server ----
    bool SampLoad(const char* dir, bool test = false); void SampUnload(); int SampSelfTest(const char* dir, const char* cmds); int SampTestRun(const char* dir, const char* cmds) { return SampSelfTest(dir, cmds); }
    bool SampOn() const { return m_bSampLoaded; } std::string SampModeName() const;
    void SetSampDir(const char* dir) { snprintf(m_szSampDir, sizeof(m_szSampDir), "%s", dir ? dir : ""); }
    // used by the natives
    void SampLog(const char* fmt, ...); std::string SampUid(int slot); std::string SampIp(int slot); bool SampIsAdmin(int slot); uint64_t SampOnlineMs(int slot);
    void SampGetPos(int slot, float* p); void SampTele(int slot, const float* p, float h);
    void SampAct(int slot, uint8_t act, int a = 0, int b = 0, int32_t val = 0, const float* pos = nullptr, float h = 0, const char* text = nullptr);
    void SampOp(int slot, uint8_t op, uint8_t a, uint8_t b, int32_t val, const float* f = nullptr, const char* text = nullptr);
    void SampMsg(int slot, uint32_t color, const std::string& s); void SampGameText(int slot, const std::string& s, int ms, int style);
    void SampDialog(int slot, int id, int style, const std::string& cap, const std::string& info, const std::string& b1, const std::string& b2);
    void SampKick(int slot, bool ban); void SampWorld(int slot); void SampSpawn(int slot);
    int  SampTdSlot(int slot, int key, bool alloc); void SampTdShow(int slot, int key, bool show); void SampTdChanged(int pl, int id, bool player);
    int  SampObjNew(int model, float x, float y, float z, float rx, float ry, float rz, int world, int interior); int SampObjDel(int id);
    void SampObjMove(int id, const float* p, const float* r); void SampLabelSend(int slot, int id);
    void SampCommand(int slot, const char* text);
private:
    bool SampLoadScript(const std::string& path, const std::string& name, bool gm); void SampReport();
    void SampOnJoin(int slot); void SampOnLeave(int slot, int reason); bool SampOnChat(int slot, const char* text);
    void SampOnDialog(int slot, const PktDialogResp& r); void SampOnSync(int slot, const SyncData& d); void SampOnDeath(int victim, int killer, int weapon);
    void SampHandle(int slot, const uint8_t* data, int len); void SampTick(uint64_t now);
    bool m_bSampLoaded = false; char m_szSampDir[512] = "";
public:
    // Server world: the server owns the time + weather. 1 game minute = 1 real second, like GTA SA,
    // from the real clock, so every server shows the same normal day. Sent on join and every 3 s.
    static uint32_t WorldMinute();     // server day clock (game minutes since epoch)

private:
    struct Slot
    {
        bool         used;
        sockaddr_in  addr;
        char         name[MP_NAME_LEN];
        uint32_t     color;
        uint16_t     skin;
        uint64_t     lastSeen;
        bool         paused;      // paused players stay connected and can't be damaged
        uint8_t      status;      // STATUS_* (mission / cutscene): own story world, can't be damaged
        char         mission[8];
        // 2.11 interest management (100 players): last known position + when each other player
        // last got a sync from this one. Far players get 1 update/s instead of 20.
        float        pos[3];
        bool         hasPos;
        uint8_t      lastFlags;
        uint32_t     lastSyncSeq; // 4.05.8 (memset on join): a weak-link phone sends each sync twice; relay it once
        uint64_t     spawnProtUntil;   // 3.21: 5 s spawn protection after every respawn (and the join)
        uint64_t     lastFwd[MP_MAX_PLAYERS];
        uint64_t     dlWinAt;     // 3.34: downlink budget - syncs relayed TO this player in the current 250 ms window
        uint16_t     dlN;
        float        dlScale;     //        1 = full rates, up to 6 = every far tier 6x slower (0 = not set yet = 1)
        uint8_t      pair;        // 2.31: mission-sync GROUP id (MP_INVALID_ID = none; was the partner id)
        uint8_t      pairReq;     // 2.16: who this player asked for Mission sync
        char         uid[MP_UID_LEN + 1];   // 2.25 (empty for phones older than 2.25)
        uint64_t     joinedMs;
        bool         admin;       // 2.37: SENJI with the right admin key ("[ADMIN] SENJI" on the default server)
        bool         mod;         // 3.35: moderator (moderator.txt) -> "[MOD] name"
        bool         muted;       // 2.37: muted by the admin
        uint8_t      team;        // 3.01: class selection team (TEAM_*), turf wars
        int16_t      classSkin;   // 3.01
        uint64_t     lastEvent;   // 3.01: PKT_EVENT rate limit
        uint64_t     raceQueuedAt;   // 3.01: in the race queue since (0 = not queued)
        bool         hasClothes;     // 3.10: CJ clothing sync (last PKT_CLOTHES, sent to new joiners)
        PktClothes   clothes;
        uint64_t     lastClothes;
        uint32_t     build;          // 3.11: the phone's MP build (0 = older than 3.04.6)
        uint64_t     voiceWin;       // 3.11: voice rate limit
        int          voiceCount;
        bool         reconn = false;   // 4.13.22: quiet for MP_TIMEOUT_MS: "reconnecting" (kept), dropped after MP_RECONNECT_GRACE_MS
        bool         ghost;          // 4.12: open.mp PC player (cross-play bridge), no address
        bool         hasSync;        // 4.12: lastSync is valid
        SyncData     lastSync;       // 4.12: for the bridge
        AnimSync     bAnim;          // 5.02.27: strongest anim of the last sync (crossplay AnimationID)
        bool         bHasAnim;
        bool         authed;         // 3.21.6: login done (always true on servers without the login system)
        char         account[24];    // 3.21.6: the account (only the server knows it, never sent to others)
        char         chal[33];       // 3.21.6: this connection's random challenge (hex)
        uint64_t     lastAuthTry;
        uint8_t      authFails;
        bool         owner;          // 3.39: the host phone of this custom server (kick / settings)
        uint64_t     hkLastCmd;      // 3.39: Home Kit flood guard
        uint64_t     progAt;         // 3.39.1: last progress save from this player
        uint64_t     gmEvAt;         // 3.39: PKT_GM_EVENT rate limit
        uint8_t      warns;          // 3.54: /warn count (3 = kicked)
        bool         vip;            // 3.54: /makevip -> "[VIP] name"
        bool         granted;        // 3.54: [MOD] given by /makeadmin (ranks.txt), not moderator.txt
        uint16_t     cookies;        // 3.54: /givecookie
        uint64_t     reportMuteUntil;// 3.54: /reportmute
        uint64_t     lastReport;     // 3.54: /report flood guard
        uint64_t     lastPay;        // 4.12.3: /pay flood guard
        bool         fedJoin;        // 5.02.81: "joined" sent to the Discord live feed (so "left" goes too)
    };
    // ---- 3.39: Home Kit (server_home.inc) ----
    struct HkHome { PktHomeHead h; std::vector<HkObj> obj; };
    std::vector<HkHome> m_Homes;
    char     m_szHomeFile[256] = "homes.txt";
    bool     m_bHomeLoaded = false, m_bHomeDirty = false;
    uint64_t m_nHomeSaveAt = 0;
    uint16_t m_nHomeNextId = 1;
    void HomeLoad(); void HomeSave(); void HomeTick(uint64_t now); void HomeChanged(int idx);
    int  HomeFind(uint16_t id) const; int HomeByName(const char* name) const;
    const char* HomeKey(int slot, char* buf, size_t n) const;
    bool HomeStaff(int slot) const;
    bool HomeOwns(int slot, const char* owner) const;   // 3.39.1
    // 4.13.15: host map editor (custom servers: only the host owner edits) + Co-op story pairs
    char     m_szHostMapFile[256] = "hostmap.txt";
    std::vector<DzMapRow> m_HostMap;
    bool     m_bHostMapLoaded = false, m_bHostMapDirty = false; uint64_t m_nHostMapSaveAt = 0; uint32_t m_nHostMapNext = 1;
    bool HostMapOn() const { return !IsDefaultServer() && !IsBcwServer() && !IsMw3Server() && !IsRpServer() && !IsDayzServer() && !IsLgServer(); }
    void HostMapLoad(); void HostMapSave(); void HostMapTick(uint64_t now);
    void HostMapSend(int slot); void HostMapBroadcast(uint8_t op, const DzMapRow& r, int bySlot);
    void HostMapHandle(int slot, const uint8_t* data, int len);
    // 4.13.40: VC:MP-style gamemode on Vice City servers (server_vcmp.inc, net/vcmp.h)
    struct VcmpVeh { PktVcmpVeh v; uint64_t freeAt; };
    PktVcmpInfo m_VcmpInfo; std::vector<PktVcmpClass> m_VcmpClasses; std::vector<VcmpVeh> m_VcmpVehs;
    uint8_t  m_VcmpTeam[MP_MAX_PLAYERS]; uint32_t m_nVcmpRespawnMs = 45000; bool m_bVcmp = false;
public:
    bool VcmpLoad(const char* path);   // VC:MP server.ini [GAME] format; false = file not found / nothing in it
private:
    void VcmpSend(int slot); void VcmpHandle(int slot, const uint8_t* data, int len); void VcmpTick(uint64_t now);
    // 5.00.07: notification system (server_notify.inc)
    std::vector<PktNotify> m_Notify; uint32_t m_nNotifySeq = 0; uint64_t m_NotifyAt[MP_MAX_PLAYERS] = {};
    bool NotifyOn() const; bool NotifyStaff(int slot) const;
    void NotifyHandle(int slot, const uint8_t* data, int len); void NotifyOnJoin(int slot);
    void VcmpLeave(int slot); bool VcmpOnDamage(int from, int to) const;
    uint8_t  m_CoopWith[MP_MAX_PLAYERS], m_CoopAsk[MP_MAX_PLAYERS]; bool m_CoopHost[MP_MAX_PLAYERS];
    bool     m_bCoopInit = false;
    void CoopInit(); void CoopHandle(int slot, const uint8_t* data, int len); void CoopEnd(int slot);
    // 3.39.1: saved progress (place, money, weapons, health, hunger) - the default + custom servers
    char     m_szProgFile[256] = "progress.txt";
    std::map<std::string, PktProgress> m_Prog;
    bool     m_bProgLoaded = false, m_bProgDirty = false; uint64_t m_nProgSaveAt = 0;
    bool ProgressOn() const { return !IsBcwServer() && !IsMw3Server() && !IsRpServer() && !IsLgServer(); }
    void ProgLoad(); void ProgSave(); void ProgTick(uint64_t now);
    void ProgSend(int slot); void OnProgress(int slot, const PktProgress& p);
    void HomeSendIndex(int slot); void HomeSend(int slot, int idx);
    void HomeMsg(int slot, bool ok, uint16_t id, int32_t cash, const char* fmt, ...);
    void HomeHandleCmd(int slot, const PktHomeCmd& c);
    // ---- 3.39: rules, live settings, owner, timed kicks ----
    bool     m_bRulesOn = false;
    char     m_szRules[11][100] = {};
    char     m_szOwnerUid[MP_UID_LEN + 1] = {0};
    struct TempKick { char uid[MP_UID_LEN + 1]; char name[MP_NAME_LEN]; char admin[MP_NAME_LEN]; char reason[MP_REASON_LEN]; uint32_t until; };
    std::vector<TempKick> m_TempKicks;
    void SendRules(int slot);
    bool CanManage(int slot) const;
    void SendSrvSettings(int slot);
    void OnSrvSettings(int slot, const PktSrvSettings& p, const PktSrvSettings2* hud = nullptr);
public:
    void SetHudConfig(uint8_t mode, uint8_t flags, uint8_t doorSecs) { m_nHudMode = mode > 5 ? 1 : mode; m_nHudFlags = (uint8_t)(flags & ~HUDF_PLAYER);   /* 4.12.5: HUD Player removed */ m_nDoorSecs = doorSecs > 10 ? 2 : doorSecs; }   // 4.07: host's saved choice
    void SetLogoPos(uint8_t x, uint8_t y, uint8_t z) { m_nLogoX = x > 100 ? 50 : x; m_nLogoY = y > 100 ? 2 : y; m_nLogoZ = (z < 10 || z > 250) ? 100 : z; }   // 4.07
private:
    std::atomic<uint8_t> m_nHudMode{1}, m_nHudFlags{HUD_DEFAULT_FLAGS}, m_nDoorSecs{2};
    std::atomic<uint8_t> m_nLogoX{50}, m_nLogoY{2}, m_nLogoZ{100};   // 4.07: title logo position / size
    void AuthBegin(int slot);                    // 3.21.6, m_Mutex held
    void AuthHandle(int slot, const uint8_t* data, int len);
    void AnnounceJoin(int slot);                 // 3.21.6: PKT_PLAYER_JOIN to everybody else
    std::atomic<bool> m_bAuthCustom{false};
    // 4.13.15: the default server's login: OFF by default (never saved). Its admin / moderators can turn it on in
    // Server management; it goes off again by itself when the last admin / moderator leaves the server.
    std::atomic<bool> m_bAuthDefault{false};
    void AuthDefaultOff(const char* why);
    std::atomic<bool> m_bCineCam{false};
    std::atomic<bool> m_bDevStage{false};
    std::atomic<bool> m_bBrowserFmt{false};   // 5.02.31
    uint8_t m_nModes2 = 0;                    // 5.02.31 (under m_Mutex)
    mutable std::mutex m_WelcomeMx;   // 5.00.08
    std::string m_sWelcome;
    std::string m_sJoinFmt, m_sLeaveFmt;   // 5.02.41
    std::atomic<uint8_t> m_nGame{0};   // 4.13.35
    std::atomic<bool> m_bFeed{false};                         // 5.02.81
    void FeedEv(int slot, const char* type, const char* msg);
    std::atomic<bool> m_bBridge{false};                       // 4.12
    class SampGate* m_pGate = nullptr;                        // 5.02 (set / cleared under m_Mutex)
    PhoneHook* m_pPhoneHook = nullptr;                        // 5.02.79 (set / cleared under m_Mutex)
    std::atomic<bool> m_bGhostFullSync{false};                // 5.02.79
    std::vector<std::pair<int, std::string>> m_BridgeChatOut;   // 4.12 (under m_Mutex)
    uint32_t m_nBridgeSeq = 1;
    void SetPermsLocked(uint8_t perms);                                         // 2.37, m_Mutex held
    bool KickLocked(int id, const char* admin, const char* reason, bool ban);   // 2.37, m_Mutex held
    char               m_szAdminHash[65] = {0};
    char               m_szModFile[256] = "moderator.txt";   // 3.35
    // 3.54: ranks given in game (/makeadmin, /makevip), kept in ranks.txt: "<M|V> <uid> <name>"
    std::map<std::string, char> m_Ranks; long m_nRanksStamp = -1;
    void RanksLoad(); void RanksSave(); char RankOf(const char* uid);
    void AdminCmd(int slot, const uint8_t* data, int len);
    void AdminAct(int slot, uint8_t act, int32_t amount, const float* pos, float heading, const char* text);
    void Retag(int slot);
    uint8_t            m_nBasePerms = PERM_MISSION_PAIR;   // 2.37: what the owner set; the admin's changes reset when everybody left
    int  FindBan(const char* name, const char* uid);   // m_Mutex held
    void SaveBans();                                   // m_Mutex held
    void SendKicked(const sockaddr_in& a, const BanEntry& b, bool banned);
    std::vector<BanEntry> m_Bans;
    char               m_szBanFile[512] = {0};
    void EndPair(int slot);                  // 2.31: slot leaves its mission group (everyone told)
    int  GroupSize(uint8_t g) const;
    void SendGroupLinks(int slot);           // PAIR_LINKED for every member, both ways
    uint8_t      m_nNextGroup = 0;

    void Loop();
    void Handle(const sockaddr_in& from, const uint8_t* data, int len);
    int  FindSlot(const sockaddr_in& a);
    void SendTo(int slot, const void* data, int len);
    void SendRaw(const sockaddr_in& a, const void* data, int len);
    void Broadcast(const void* data, int len, int except = -1);
    void RelaySync(int slot, const void* pkt, int len, bool important);
    void RelayNearOrPartner(int slot, const float pos[3], const void* pkt, int len);   // 2.17
    void RelayNear(int slot, const float pos[3], const void* pkt, int len, float range = MP_ENV_RANGE_M);   // 2.13 env events (2.18: range)
    void SendPickups(int slot);
    void ExpirePickups(uint64_t now);
    // 3.01: turf wars (m_Mutex held)
    void TurfTick(uint64_t now);
    void SendTurf(int slot);   // -1 = everybody
    void RaceQueueTick(uint64_t now, bool changed);   // 3.01: 14 players -> a GTA SA race starts
    int  m_nLastRace = -1;
    void LoadTurf();
    void SaveTurf();
    void SendJoinExtras(int slot, bool fresh);
    uint8_t m_TurfOwner[MP_TURF_MAX] = {0}, m_TurfAtk[MP_TURF_MAX] = {0};
    float   m_TurfProg[MP_TURF_MAX] = {0};
    bool    m_bTurfWars = true;
    bool    m_bSafeZones = true;   // 3.21
    uint64_t m_nLastTurfSend = 0;
    uint64_t m_nNextAd = 0;          // 3.11: next Discord message
    uint64_t m_nAdInterval = MP_AD_INTERVAL_MS;
    uint64_t m_nNextInfo = 0; int m_nInfoIdx = 0;   // 3.55: [INFO] tips every 35 min 20 s
    // 3.58: Project Day Z Legacy (server_dayz.inc)
    struct DzSurvivor
    {
        bool     loaded = false, alive = false, spawned = false;
        int      blood = 12000, hunger = 100, thirst = 100; bool infected = false;
        int      humanity = 2500, murders = 0, zkills = 0, bkills = 0, headshots = 0, points = 0;
        uint32_t aliveMin = 0;
        uint8_t  armor[5] = { 0, 0, 0, 0, 0 }; uint8_t bag = 0, hands = 0; bool gps = false;
        DzInvSlot inv[DZ_INV_MAX]; int nInv = 0;
        int      party = -1;
        uint64_t combatUntil = 0, lastNeeds = 0, lastZk = 0, lastMin = 0, lastPick = 0;
        bool     downed = false, relogDied = false, relogNotice = false;   // 3.58b: fake death (wait for a party revive) / ANTI-RELOG death
        uint64_t downedAt = 0, lastCombatCmd = 0, relogWarned = 0, lastList = 0; uint8_t fps = 0;
        // 3.59: MTA DayZ systems
        int      temp100 = 3700; uint16_t cond = 0; uint32_t ach = 0; uint8_t skills[DZSK_COUNT] = { 0 };
        int      skin = 0, confirmed = 0, revives = 0, adverts = 0, pingBad = 0, areaIdx = -1; bool hunted = false;
        uint64_t lastStatus = 0, lastAchCheck = 0, areaAt = 0, lastStation = 0, lastTreat = 0;
        // 3.60: the last REAL outdoor spot (never the connection-screen cabin under Grove Street)
        float    lastPos[3] = { 0, 0, 0 }; bool hasPos = false;
    };
    struct DzBody { int id, killer; char victim[24]; int weapon; float x, y, z; uint64_t at; bool checked, bandit; };
    struct DzLootSpot { uint8_t site, item, count; float x, y; uint64_t respawnAt; };
    struct DzParty { bool used = false; int leader = -1; uint32_t col = 0; char name[24] = ""; int members[MP_DZ_PARTY_MAX]; int n = 0; int invite[MP_MAX_PLAYERS / 8 + 1]; };
    DzSurvivor m_Dz[MP_MAX_PLAYERS];
    std::vector<DzLootSpot> m_DzLoot;
    DzParty  m_DzParty[64];
    std::map<std::string, std::string> m_DzSaved;   // account -> saved line
    uint64_t m_nDzInfoAt = 0, m_nDzSrvAt = 0, m_nDzGuideAt = 0, m_nDzFogAt = 0, m_nDzFogEnd = 0, m_nDzSaveAt = 0;
    int      m_nDzInfoIdx = 0, m_nDzSrvIdx = 0, m_nDzGuideIdx = 0, m_nDzInvite[MP_MAX_PLAYERS];
    bool     m_bDzFog = false, m_bDzDirty = false;
    void DzReset(); void DzLoad(); void DzSave(); void DzTick(uint64_t now);
    void DzOnAuthed(int slot); void DzOnJoin(int slot, bool fresh); void DzOnLeave(int slot); void DzOnDeath(int slot, int killer, int weapon);
    bool DzOnDamage(int from, int to, int amount); void DzHandleCmd(int slot, const PktDzCmd& c); bool DzChat(int slot, const char* text);
    void DzSendMe(int slot); void DzSendInv(int slot); void DzSendLoot(int slot, int onlyIdx = -1); void DzEvent(int slot, uint8_t ev, int a, int b, int32_t val, const float* pos, const char* text);
    void DzMsg(int slot, uint32_t col, const char* fmt, ...);
    void DzRoll(DzLootSpot& sp); bool DzGive(int slot, int item, int count); float DzKg(int slot) const; float DzMaxKg(int slot) const;
    void DzFresh(int slot); void DzSpawn(int slot, int region = 0); void DzCombat(int slot, uint64_t now); void DzDropBody(int slot); void DzPartyEvent(int slot, uint8_t ev, int a, int b, const char* text); void DzSetColor(int slot); void DzPartyLeave(int slot, bool quiet);
    bool DzCommand(int slot, const char* cmd, const char* arg);
    // 3.59: MTA DayZ systems
    int  m_DzVar[DZV_COUNT];
    std::vector<DzBody> m_DzBodies; int m_nDzBodyId = 1;
    int  m_DzStation[128];                         // petrol station fuel (% of a tank) per site, -1 = not a station
    uint64_t m_nDzWeatherAt = 0, m_nDzRainEnd = 0, m_nDzStationAt = 0; int m_nDzWeather = 1, m_nDzRain = 0;
    int  DzVar(int v) const { return m_DzVar[v]; }
    void DzLoadVars(); void DzSaveVars(); void DzLog(const char* fmt, ...);
    void DzCheckAch(int slot); void DzUnlock(int slot, int ach); int DzSkillPts(int slot) const;
    void DzSendWeather(int slot); int DzNearStation(int slot, float maxDist) const; void DzRemove1(int slot, int i);
    // 4.13.4: Rocket League (was San Andreas Online League) (server_league.inc)
    struct LgPlayer
    {
        bool loaded = false; uint8_t team = 255, car = 0; uint64_t teamAt = 0, teamCmdAt = 0, lastTouch = 0, lastShot = 0, qchatAt = 0;
        int score = 0, goals = 0, assists = 0, saves = 0, shots = 0, touches = 0; bool ffVote = false;
        int mmr = 600, peak = 600, streak = 0; uint32_t games = 0, wins = 0, tGoals = 0, tAssists = 0, tSaves = 0, tShots = 0, mvps = 0;
    };
    LgPlayer m_Lg[MP_MAX_PLAYERS];
    LgBall   m_LgBall;
    std::map<std::string, std::string> m_LgSaved;
    uint8_t  m_nLgPhase = 0; bool m_bLgOT = false, m_bLgDirty = false;
    int      m_nLgScore[2] = { 0, 0 }, m_nLgLast = -1, m_nLgPrev = -1, m_nLgMvp = -1, m_nLgTip = 0;
    uint32_t m_nLgClockMs = 0, m_nLgSeq = 0;
    uint64_t m_nLgPhaseEnd = 0, m_nLgLastAt = 0, m_nLgPrevAt = 0, m_nLgPushAt = 0, m_nLgPlayersAt = 0, m_nLgSaveAt = 0, m_nLgTickAt = 0, m_nLgTipAt = 0;
    void LgReset(); void LgLoad(); void LgSave(); void LgStore(int slot); void LgTick(uint64_t now);
    void LgOnAuthed(int slot); void LgOnJoin(int slot, bool fresh); void LgOnLeave(int slot); bool LgChat(int slot, const char* text);
    void LgHandleCmd(int slot, const PktLgCmd& c); void LgTouch(int slot, const PktLgCmd& c, uint64_t now);
    void ReconnMsg(const char* text, uint32_t col);   // 4.13.22: "{name} try to reconnecting" to everybody else
    void LgMsg(int slot, uint32_t col, const char* fmt, ...); void LgEvent(int slot, uint8_t ev, int a, int b, int c, int val, const float* pos, const char* text);
    void LgSendMe(int slot); int LgCount(int team) const; void LgSpawnOne(int slot, int order); void LgKickoff(uint64_t now); void LgNewMatch(uint64_t now);
    void LgBalance(bool quiet); void LgSetTeam(int slot, int want); void LgEndMatch(uint64_t now); void LgGoal(int team, uint64_t now);
    void LgPushState(uint64_t now); void LgPushPlayers();
    bool DzUseExtra(int slot, int i, const PktDzCmd& c); void DzTreat(int slot, const PktDzCmd& c); void DzCheckBody(int slot, int id);
    // 4.08: base building (net/server_dzbase.inc)
    struct DzPiece { DzBaseRow r; std::string owner; };
    std::vector<DzPiece> m_DzBase; uint32_t m_nDzBaseId = 1; bool m_bDzBaseDirty = false; uint64_t m_nDzBaseSaveAt = 0;
    void DzBaseLoad(); void DzBaseSave(); void DzBaseSend(int slot); void DzBaseSendOne(const DzPiece& p, uint8_t op);
    // 4.10: dynamic mapping (net/server_dzmap.inc)
    struct DzMapObj { DzMapRow r; std::string owner; };
    std::vector<DzMapObj> m_DzMap; uint32_t m_nDzMapId = 1; bool m_bDzMapDirty = false; uint32_t m_DzMapLast[MP_MAX_PLAYERS] = {};
    void DzMapLoad(); void DzMapSave(); void DzMapSend(int slot); void DzMapSendOne(const DzMapRow& r, uint8_t op);
    void DzMapAddRow(uint16_t model, float x, float y, float z, float rx, float ry, float rz, int interior, uint8_t flags, const char* owner);
    int  DzMapImportText(const char* text, uint8_t flags); bool DzMapCmd(int slot, const char* arg);

    // ---- 4.09: CGRP systems (server_cgrp.inc, net/cgrp.h) - the default server + Mega Vil Futuristic ----
    struct CgEnt { CgRow r; std::string ownerKey; int32_t till = 0, fee = 0; int capSlot = -1; uint64_t capStart = 0, openUntil = 0; int usedBy = -1; std::map<std::string, uint64_t> took; };
    struct CgPlayer { std::string name; int32_t gold = 0, bank = 0; uint16_t family = 0, faction = 0, motel = 0; uint8_t famRank = 0, facRank = 0, level = 0, helper = 0, irc = 0, hasMap = 0, paydays = 0;
                      int32_t warns = 0, jailS = 0, minutes = 0; std::string accent; };
    struct CgFamily { uint16_t id = 0; std::string name, leader; uint32_t color = 0xFFFFFFFF; int32_t safe = 0; };
    struct CgFaction { uint16_t id = 0; std::string name, leader; uint8_t type = 0; int32_t pay[7] = { 0 }; };
    struct CgSlot { bool beat = false; int32_t cash = 0; uint8_t area = 0, inCar = 0; uint16_t carModel = 0, speed = 0, inside = 0, vw = 0; float pos[3] = { 0, 0, 0 }, heading = 0;
                    bool frozen = false, nmute = false, admute = false, duty = false, masked = false, bigears = false; uint32_t dutyColor = 0;
                    uint16_t famInvite = 0, facInvite = 0; int saleTo = -1, saleFrom = -1, saleSlot = 0; int32_t salePrice = 0; uint16_t saleModel = 0; uint64_t saleAt = 0;
                    uint16_t carSpot = 0; uint64_t camAt = 0, pickAt = 0, lastMin = 0; };
    std::vector<CgEnt> m_Cg; std::map<std::string, CgPlayer> m_CgP; std::vector<CgFamily> m_CgFam; std::vector<CgFaction> m_CgFac; std::vector<std::string> m_CgIpBans;
    CgSlot m_CgS[MP_MAX_PLAYERS];
    uint16_t m_nCgNext = 1, m_nCgFamNext = 1, m_nCgFacNext = 1; bool m_bCgLoaded = false, m_bCgDirty = false; uint64_t m_nCgSaveAt = 0, m_nCgPaydayAt = 0;
    int m_nCgWeather = -1, m_nCgHour = -1;
    std::map<uint16_t, int> m_CgHouseLvl;   // Home Kit house id -> level needed to buy
    struct CgSync2 { uint8_t hp = 100, ar = 0, weapon = 0; };
    CgSync2 m_CgHp[MP_MAX_PLAYERS];
    void CgPayKey(const std::string& key, int32_t amount);   // pay an owner (online now or later)
    void CgWorldNow();
    void CgJail(int t, int minutes, const char* who);
public:
    bool CgOn() const;
    void CgFillWorld(PktWorld& w) const;
private:
    std::string CgFile() const; void CgLoad(); void CgSave();
    void CgTick(uint64_t now); void CgOnJoin(int slot); void CgOnLeave(int slot);
    void CgHandle(int slot, PktCgCmd& c); bool CgDialog(int slot, const PktDialogResp& r); void CgSync(int slot, const SyncData& d);
    void CgCommand(int slot, const char* cmd, char* args, const PktCgCmd& c);
    void CgSendAll(int slot); void CgSendOne(const CgEnt& e, uint8_t op); void CgSendMe(int slot); void CgRowFor(int slot, const CgEnt& e, CgRow& out);
    void CgTell(int slot, uint32_t col, const char* fmt, ...); void CgAct(int slot, uint8_t act, int a = 0, int b = 0, int32_t val = 0, const float* pos = nullptr, float h = 0, const char* text = nullptr);
    void CgDlg(int slot, uint16_t id, uint8_t style, const char* caption, const char* info, const char* b1, const char* b2);
    CgPlayer& CgP(int slot); const char* CgKey(int slot, char* buf, size_t n) const; int CgLevel(int slot); int CgPlayLevel(int slot);
    bool CgPay(int slot, int32_t amount, const char* why); void CgGive(int slot, int32_t amount, const char* why);
    bool CgIsVip(int slot); bool CgMember(int slot, const CgEnt& e); bool CgMine(int slot, const CgEnt& e);
    CgEnt* CgGet(int id, int kind = 0); int CgNear(int slot, int kind, float range, bool inside = false, int sub = -1); CgEnt& CgNew(int slot, int kind);
    void CgDel(int id); void CgChanged(CgEnt& e); int CgFindPlayer(const char* arg) const; CgFamily* CgFam(int id); CgFaction* CgFac(int id);
    void CgFamMsg(int fam, uint32_t col, const char* text); void CgFacMsg(int fac, uint32_t col, const char* text); void CgStaffMsg(uint32_t col, const char* text);
    void CgEnter(int slot); void CgExit(int slot); void CgPayday(); void CgRecolor(int slot, uint32_t color); void CgGate(int slot, int group, bool admin);
    void CgCarSale(int slot, char* args); void CgAcceptCar(int slot); void CgSaleClear(int slot);
    void CgEditorObj(int slot, const PktCgCmd& c); void CgHomeCmd(int slot, const char* cmd, char* args);
    void DzBaseCmd(int slot, const PktDzCmd& c); bool DzBaseMayUse(int slot, const DzPiece& p);
    void InfoTick(uint64_t now);
public:
    void     SetAdInterval(uint64_t ms) { m_nAdInterval = ms ? ms : MP_AD_INTERVAL_MS; }   // tests
private:
    void     AdTick(uint64_t now);
    char    m_szMotdCaption[64] = {0};
    char    m_szMotd[MP_DIALOG_INFO_LEN] = {0};
    char    m_szBanner[128] = {0};
    std::vector<PktTextDraw> m_PluginTd;   // 3.50 (guarded by m_Mutex)
    char    m_szTurfFile[256] = {0};
    struct NetPickup { bool used; uint16_t uid; uint8_t weapon; uint16_t ammo; float pos[3]; uint64_t born; };
    NetPickup m_Pickups[MP_MAX_PICKUPS];
    uint16_t  m_nNextPickup = 1;
    void Drop(int slot, uint8_t reason);
    // ---- 3.04: Brief Case War (server_bcw.inc) ----
    struct BcwSrvPlayer { uint8_t team; uint8_t vote; uint16_t kills, deaths, steals, caps, returns; float damage; uint64_t spawnedAt; };
    struct BcwSrvCase   { uint8_t state; uint8_t carrier; uint8_t stealer; uint64_t stealStart; uint64_t droppedAt; float pos[3]; };
    BcwSrvPlayer m_Bcw[MP_MAX_PLAYERS];
    BcwSrvCase   m_BcwCase[2];
    uint8_t      m_nBcwState = BCW_QUEUE, m_nBcwMap = 0;
    uint8_t      m_nBcwLeader[2] = { MP_INVALID_ID, MP_INVALID_ID };
    int          m_nBcwWinner = 0, m_nBcwMin = BCW_MIN_PLAYERS;
    uint64_t     m_nBcwStateAt = 0, m_nBcwMatchStart = 0, m_nBcwMatchEnd = 0, m_nBcwLastSend = 0;
    std::vector<std::string> m_BcwPastLeaders;
    void BcwReset();
    int  BcwCount(int team) const;
    void BcwEvent(uint8_t ev, uint8_t team, uint8_t who);
    void BcwSendState(int slot);
    void BcwSetState(uint8_t st);
    void BcwPickLeaders();
    void BcwStartMatch();
    void BcwSendScores();
    void BcwVictory(int team);
    void BcwDrop(int c, const float* at);
    void BcwTick(uint64_t now);
    void BcwHandleCmd(int slot, const PktBcwCmd& c);
    void BcwOnDeath(int victim, int killer);
    bool BcwOnDamage(int from, int target, float amount);
    void BcwOnLeave(int slot);
    void BcwOnJoin(int slot, bool fresh);
    // ---- 3.23: MW3 (server_mw3.inc) ----
    struct Mw3SrvPlayer
    {
        uint8_t  team, cls, arena, sub, rank;
        bool     spawned, loaded, zombie;
        int32_t  score, xp, cash;
        uint16_t kills, deaths, caps, deagle, spree, best;
        uint16_t hKills, hCaps, hDeagle, hSpree;   // this hour's tournament
        uint8_t  multi; uint64_t lastKill;
        uint64_t spawnedAt, lastHeal;
        uint8_t  duelAsk, duelAskW, duelWith; uint64_t duelAskAt;
        uint8_t  arenaSpot;
        uint32_t statT, cardT;              // 3.24: when the stats last changed / the last card we sent
        uint64_t cardWaitAt;
        int32_t  lastSc, lastXp, lastCash; uint16_t lastK, lastD, lastC;
        uint16_t evKills;
        bool     evIn;
    };
    struct Mw3SrvZone { uint8_t owner, atk, capper; uint64_t capStart; };
    struct Mw3Saved   { int32_t score, xp, cash; uint16_t kills, deaths, caps, best; uint8_t team, cls; uint32_t t = 0; };   // 3.24: + t
    Mw3SrvPlayer m_Mw3[MP_MAX_PLAYERS];
    Mw3SrvZone   m_Mw3Zone[MW3_ZONES_WIRE];
    std::map<std::string, Mw3Saved> m_Mw3Saved;
    char         m_szMw3File[256] = "mw3_stats.txt";
    uint64_t     m_nMw3LastSend = 0, m_nMw3LastPlayers = 0, m_nMw3LastSave = 0, m_nMw3TourneyStart = 0, m_nMw3NextEvent = 0, m_nMw3EvAt = 0, m_nMw3ZonePay = 0;
    uint8_t      m_nMw3TKind = 0, m_nMw3EvKind = 0, m_nMw3EvState = 0, m_nMw3EvNextKind = 1;
    bool         m_bMw3Dirty = false;
    void Mw3Reset();
    void Mw3Load();
    void Mw3Save();
    const char* Mw3Key(int slot, char* buf, size_t n);
    void Mw3Store(int slot);
    void Mw3SendState(int slot);
    void Mw3SendPlayers(int slot);
    void Mw3SendMe(int slot);
    void Mw3SendCard(int slot);
    void Mw3OnCard(int slot, const PktMw3Card& c);
    void Mw3Ev(int slot, uint8_t ev, uint8_t a, uint8_t b, uint8_t c, uint8_t who, int32_t val, const char* text = nullptr);
    void Mw3Msg(int slot, uint32_t rgba, const char* fmt, ...);
    void Mw3Reward(int slot, int score, int cash, int xp);
    void Mw3Tick(uint64_t now);
    void Mw3ZoneTick(uint64_t now);
    void Mw3TourneyTick(uint64_t now);
    void Mw3EventTick(uint64_t now);
    void Mw3EventStart(uint8_t kind);
    void Mw3EventEnd(int winnerSide, int winner);
    void Mw3EventLeave(int slot, bool msg);
    int  Mw3TeamCount(int team) const;
    uint16_t Mw3TourneyVal(int slot) const;
    void Mw3HandleCmd(int slot, const PktMw3Cmd& c);
    void Mw3OnDeath(int victim, int killer, int weapon);
    bool Mw3OnDamage(int from, int target, float amount);
    void Mw3OnLeave(int slot);
    void Mw3OnJoin(int slot, bool fresh);
    void Mw3OnAuthed(int slot);
    void Mw3Spawned(int slot);
    int  Mw3EvAlive(int side) const;
    uint16_t m_nMw3EvSideKills[2] = { 0, 0 };
    // ---- 3.25: Mega Vil Futuristic (server_rp.inc) ----
    struct RpSrvPlayer
    {
        bool     loaded, spawned, duty, cuffed;
        uint8_t  job, level, hunger, thirst, house, pet, wanted, nveh;
        int32_t  cash, bank, xp, number;
        uint32_t playMin, pets, items, statT, cardT;
        uint16_t veh[RP_VEH_SLOTS], skin, tasks, lotto;
        uint16_t jailS;
        uint64_t minuteAt, needAt, paydayAt, cardWaitAt, lastChat, lastBuy, lastVeh, lastSms, lastEmoteAsk, lastFest;
        // job task
        bool     jobOn; float target[3]; uint64_t taskAt; float taskDist;
        // phone call
        uint8_t  callWith, ringFrom; uint64_t ringAt;
        // shared emote / any request
        uint8_t  askFrom; uint8_t askEmote; uint64_t askAt;
        int32_t  fineAsk; uint8_t fineFrom;
        int32_t  lastCash, lastBank; uint8_t lastJob, lastHunger, lastThirst; uint16_t lastJail;
        int32_t  lastXp; uint32_t lastItems; uint16_t lastSkin, lastTasks; uint8_t lastHouse;   // 3.34: the card follows the level too
        char     fac[8];   // 3.34: faction tag ("" = none)
        RpInvSlot inv[RP_INV_SLOTS]; uint64_t lastInv;   // 3.26: the bag
        // 3.29: investments (units: worth = units * price / 1000), marriage, seatbelt
        int64_t  invU[RPN_COUNT]; uint64_t lastInvest;
        bool     belt; uint8_t proposeFrom; uint64_t proposeAt;   // proposeFrom = slot + 1
        char     spouse[24], spouseKey[40];
    };
    struct RpSaved
    {
        int32_t cash = 0, bank = 0, xp = 0, number = 0; uint8_t job = 0, house = 255, pet = 255, hunger = 100, thirst = 100, nveh = 0;
        uint32_t playMin = 0, pets = 0, items = 0, t = 0; uint16_t veh[RP_VEH_SLOTS] = {}, skin = 0, tasks = 0;
        RpInvSlot inv[RP_INV_SLOTS] = {};   // 3.26
        int64_t invU[RPN_COUNT] = {}; std::string spouse, spouseKey;   // 3.29
        std::string fac;   // 3.34
    };
    struct RpFaction { std::string tag, title, desc, rules, owner, ownerName; uint32_t col = 0x38BDF8FF; int limit = RP_FAC_LIMIT; };
    std::vector<RpFaction> m_RpFactions;   // 3.34
    void RpFacCmd(int slot, const PktRpCmd& c);
    void RpSendFactions(int slot);   // -1 = everyone
    void RpSendPFac(int slot);
    int  RpFacFind(const char* tag) const;
    int  RpFacMembers(const std::string& tag);
    RpSrvPlayer  m_Rp[MP_MAX_PLAYERS];
    std::map<std::string, RpSaved> m_RpSaved;
    std::string  m_RpHouseOwner[RP_HOUSES_WIRE];
    char         m_szRpFile[256] = "rp_citizens.txt";
    uint64_t     m_nRpLastSend = 0, m_nRpLastPlayers = 0, m_nRpLastSave = 0, m_nRpNextEvent = 0, m_nRpEvEnd = 0;
    uint8_t      m_nRpEvKind = 0, m_nRpEvState = 0, m_nRpEvNext = 1;
    float        m_fRpEvPos[3] = { 0, 0, 0 };
    int32_t      m_nRpLottoPot = 25000;
    float        m_fRpMarket[RPN_COUNT] = { 1000.0f, 1000.0f, 1000.0f }; int16_t m_nRpMarketChg[RPN_COUNT] = {}; uint64_t m_nRpMarketAt = 0;   // 3.29
    bool         m_bRpDirty = false;
    void RpReset();
    void RpLoad();
    void RpSave();
    const char* RpKey(int slot, char* buf, size_t n);
    void RpStore(int slot);
    void RpSendMe(int slot);
    void RpSendInv(int slot);                                        // 3.26: the bag
    void RpSendDrops(int slot);                                      // 3.30: items on the ground (-1 = everyone)
    struct RpSrvDrop { uint16_t uid; uint8_t id; uint16_t count; float pos[3]; uint64_t until; };
    RpSrvDrop    m_RpDrops[RP_DROPS_MAX] = {}; uint16_t m_nRpDropUid = 0;
    int  RpInvGive(int slot, uint8_t id, int n, const char* why);   // 3.26: into the bag + "Received" card, returns how many fit
    void RpSendPlayers(int slot);
    void RpSendState(int slot);
    void RpSendCard(int slot);
    void RpOnCard(int slot, const PktRpCard& c);
    void RpEv(int slot, uint8_t ev, uint8_t a, uint8_t b, uint8_t who, int32_t val, const float* f = nullptr, const char* text = nullptr);
    void RpMsg(int slot, uint32_t rgba, const char* fmt, ...);
    void RpNear(int slot, float range, uint32_t rgba, const char* text, bool fade = true);
    void RpAll(uint32_t rgba, const char* fmt, ...);
    bool RpPay(int slot, int32_t amount, const char* why);   // false = not enough cash (amount < 0)
    void RpXp(int slot, int xp);
    void RpTick(uint64_t now);
    void RpEventTick(uint64_t now);
    void RpNextTask(int slot);
    void RpHandleCmd(int slot, const PktRpCmd& c);
    bool RpOnDamage(int from, int target, float amount);
    bool RpCanHurt(int from) const;
    void RpOnDeath(int victim, int killer);
    void RpOnLeave(int slot);
    void RpOnJoin(int slot, bool fresh);
    void RpOnAuthed(int slot);
    void RpEndCall(int slot, const char* why);
    int  RpFindNumber(int32_t number) const;
    int  RpTarget(int slot, int id, float range, const char* what);
    int  RpCallPartner(int slot) const { return (slot >= 0 && slot < MP_MAX_PLAYERS && m_Rp[slot].callWith < MP_MAX_PLAYERS) ? m_Rp[slot].callWith : -1; }
    // ---- 3.50: anti-cheat (server_ac.inc), m_Mutex held ----
    #define AC_FLOOD_TYPES 12
    struct AcSlot
    {
        uint64_t joinAt, graceUntil, firstSyncAt, lastSyncAt, deadAt;
        int      lastSeat;
        bool     hasAnchor, hasZ;
        uint8_t  flags[AC_COUNT]; uint64_t flagAt[AC_COUNT];
        uint64_t floodAt[AC_FLOOD_TYPES]; uint8_t floodN[AC_FLOOD_TYPES];
        uint8_t  lastFlags; int lastInterior;
        uint64_t seatWin; int seatN;
        uint32_t clkBase, clkPrev; uint64_t clkBaseNow, clkPrevNow;
        bool     pauseAnchor; float pausePos[3];
        int      styleSkin; bool styleSeen;
        uint64_t healGrace, gmAt; uint16_t gmHp; float gmAmt;
        int      health, armour;
        bool     jetOk; uint64_t invisSince;
        bool     frozen, freezeAnchor; uint64_t frozenAt; float freezePos[3];
        bool     tpPending; uint64_t tpAt; float tpPos[3];
        float    vel[3]; uint64_t velAt;
        float    anchor[3]; uint64_t anchorAt; int overN;
        float    zMin; uint64_t zAt;
        uint8_t  shotWeapon; uint64_t shotWin; int shotN, magN; uint64_t lastShot;
        uint8_t  dmgHead; int hitBy[4]; uint64_t hitAt[4]; uint8_t hitHead;
        uint16_t modsModel; uint16_t mods[17];
        bool     dlgOpen; uint16_t dlgId;
        int      pingBad;
        int32_t  money; uint64_t moneyAt, moneyGrace; bool hasMoney;
    };
    struct AcAddr { uint32_t ip; uint16_t port; uint64_t seenAt, winAt; uint32_t pkts; uint64_t blockUntil; int keyFails; uint64_t keyWin, keyBlockUntil; int joins; uint64_t joinWin; };
    struct AcUid  { char uid[MP_UID_LEN + 1]; uint64_t winAt; int n; uint64_t blockUntil; };
    AcSlot               m_Ac[MP_MAX_PLAYERS];
    std::vector<AcAddr>  m_AcAddrs;
    std::vector<AcUid>   m_AcUids;
    std::atomic<bool>    m_bAcCustom{false};
    std::atomic<uint64_t> m_nAcMask{AC_ALL_MASK};
    std::atomic<uint32_t> m_nAcEvents{0};
    bool AcIsOn() const; uint64_t AcMask() const; bool AcCheck(int c) const; bool AcExempt(int slot) const;
    void AcReset(int slot); void AcGrace(int slot, uint32_t ms); void AcStaffNotice(const char* text);
    bool AcFlag(int slot, int check, int kickAt, const char* fmt, ...);
    AcAddr* AcAddrOf(const sockaddr_in& from, bool portToo); bool AcBlocked(const sockaddr_in& from);
    bool AcPacket(const sockaddr_in& from, int slot, const uint8_t* data, int len);
    bool AcJoin(const sockaddr_in& from, const char* name, const char* uid, uint32_t build, int proto);
    void AcKeyFail(const sockaddr_in& from, const char* what); bool AcKeyBlocked(const sockaddr_in& from);
    bool AcSync(int slot, const PktSync& p, const uint8_t* raw, int rawLen);
    bool AcShot(int slot, const PktShot& m);
    bool AcDamage(int from, const PktDamage& d);
    void AcDeath(int victim, PktDeath& d);
    bool AcPickup(int slot, const float pos[3]);
    bool AcJack(int slot, int victim);
    bool AcVehState(int slot, const PktVehState& v);
    bool AcDialog(int slot, PktDialogResp& r); void AcDialogShown(int slot, uint16_t id);
    void AcPing(int slot, int ping); void AcPause(int slot, bool paused);
    bool AcMoney(int slot, int32_t money);
    void AcServerTeleport(int slot, const float pos[3]); void AcServerFreeze(int slot, bool on);
    void AcServerHeal(int slot); void AcServerMoney(int slot); void AcServerJetpack(int slot);
    void AcTick(uint64_t now);
    void Log(const char* fmt, ...);
    void FillWorld(PktWorld& w);

    mp_socket_t        m_Sock;
    std::atomic<bool>  m_bRunning;
    std::atomic<bool>  m_bPersistent;
    std::thread        m_Thread;
    std::mutex         m_Mutex;
    uint16_t           m_nPort;
    std::atomic<uint32_t> m_nMinBuild{MP_MIN_BUILD};
    std::atomic<uint32_t> m_nOutdatedCount{0};
    char               m_szOutdatedLog[256] = "";
    std::mutex         m_OutdatedMutex;
    std::map<std::string, uint64_t> m_Outdated;
    void TrackOutdated(const sockaddr_in& from, const uint8_t* data, int len, uint32_t build);
    char               m_szName[32];
    Slot               m_Slots[MP_MAX_PLAYERS];
    MPServerLogFn      m_fnLog;
    std::atomic<int>   m_nMaxPlayers;
    std::atomic<int>   m_nRegion;
    std::atomic<int>   m_nIcon{0};
    char               m_szLang[MP_LANG_LEN] = {0};
    char               m_szCC[MP_CC_LEN] = {0}, m_szMode[MP_MODE_LEN] = {0}, m_szTags[MP_TAGS_LEN] = {0}, m_szDesc[MP_DESC_LEN] = {0};   // 4.03
    uint8_t            m_nModeCol = 0;
    std::atomic<uint32_t> m_nStartUnix{0};
    std::atomic<uint8_t> m_nPerms{PERM_MISSION_PAIR};
    std::atomic<uint16_t> m_nModes{0};   // 3.02: custom servers start with no gamemodes
    std::atomic<bool>     m_bStaffModes{false};   // 3.53: the default server's staff picked the gamemodes (else all)
    void MakePerms(PktPerms& p, uint8_t perms) const;
    char               m_szPassword[MP_PASSWORD_LEN + 1] = {0};
    bool IsPartner(int a, int b) const { return a >= 0 && b >= 0 && a < MP_MAX_PLAYERS && b < MP_MAX_PLAYERS && a != b && m_Slots[a].used && m_Slots[b].used && m_Slots[a].pair != MP_INVALID_ID && m_Slots[a].pair == m_Slots[b].pair; }
};

uint64_t MP_NowMs();

void MPServerSetLgFile(const char* path);   // 4.13.4: league ranks (default league_stats.txt)
void MPServerSetDzFile(const char* path);   // 3.58: Project Day Z survivors (default dayz_survivors.txt)
