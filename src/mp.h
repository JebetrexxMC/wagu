#pragma once
// 4.07: media player host: the big music files are streamed from here (Wi-Fi / mobile data) when they
// are not in files/TYFMC/MP
#define MP_MEDIA_URL "https://mpsamp-open.github.io/Host/Media/"
#include <stdint.h>
#include <string>
#include <deque>
#include "net/protocol.h"
#include "net/client.h"
#include "game/game.h"

struct MPSettings
{
    char  name[MP_NAME_LEN] = "Player";
    char  host[64]          = MP_DEFAULT_HOST;
    int   port              = MP_DEFAULT_PORT;
    bool  hostLan           = false;
    char  serverName[32]    = MP_DEFAULT_SERVER_NAME; // name of the server you host (same name + port = same server)
    char  hostedName[32]    = MP_DEFAULT_SERVER_NAME; // server this phone hosted last (restored on start)
    int   hostedPort        = MP_DEFAULT_PORT;
    bool  hostedMine        = false;   // 5.02.98: hostedName is a server YOU made (Host button), not one you only joined
    float nametagSize       = 1.0f;
    float nametagDistance   = 60.0f;
    bool  showOwnTag        = true;
    bool  tdStretch         = false;   // 5.02.10: server textdraws stretched to the full width (PC style); off = 4:3, no stretch
    bool  chatBubbles       = false;   // 3.01: chat text over the head (SA-MP chat bubble); off until the player turns it on
    bool  showHealthBars    = true;
    bool  showRadarIcons    = true;
    int   radarStyle        = 2;       // 3.27: Mega Vil radar - 0 game radar, 1 Google 2D, 2 Google 3D
    bool  pubgCompass       = true;    // 3.27: MW3 - PUBG compass strip on top
    bool  dzWorldTex        = true;    // 4.05.5: Day Z - GTA V world textures (129 MB download)
    bool  dzModels          = true;    // 3.61: Day Z - MTA DayZ models (dff / txd) downloaded from GitHub
    bool  showChat          = true;
    bool  showKillFeed      = true;
    bool  showNameTags      = true;    // 3.35: player list > Settings: other players' name tags
    bool  showDmgInd        = true;    // 3.35: damage numbers over the name tags (when the server has them)
    bool  globalChat        = true;    // 3.35: Mega Vil: show (( [OOC] )) global chat
    bool  showStatus        = true;
    float chatX             = 0.22f;   // relative position (mobile radar sits top-left)
    float chatY             = 0.02f;
    // 2.19.6: chat layout, all adjustable in game (Server > Chat or /pagesize /fontsize /chatwidth /chatfade)
    int   chatLines         = 6;       // lines shown (SA-MP /pagesize), 0 = only while the chat box is open
    float chatSize          = 0.80f;   // text size (1 = old size)
    float chatScale         = 1.00f;   // 3.04.5: scales the whole chat (lines + chat box + suggestions), Settings > Chat / Display
    float chatWidth         = 0.42f;   // max width of a line (share of the screen), longer lines wrap
    int   chatFade          = 25;      // seconds a line stays before it fades out (0 = always shown)
    bool  chatFadeOn        = true;    // 3.55: Settings > Display > Chat fade (off = the lines stay)
    bool  chatBg            = true;    // dark see-through strip behind the chat
    // 2.22: chat box (the "Tap to chat" input under the chat), set in Server > Display / Chat
    bool  chatBoxBg         = true;    // dark box + white frame of the chat box
    bool  chatBoxLabel      = true;    // "Tap to chat - type / for commands" hint
    bool  chatBoxTap        = true;    // tapping the box opens the keyboard (off = only the Chat pill)
    float chatBoxX          = -1.0f;   // relative position of the box; -1 = under the chat lines
    float chatBoxY          = -1.0f;
    bool  realSkin          = true;    // 2.19.6: others see your real ped model (skin mods / story characters)
    bool  syncClothes       = false;   // 4.12.4: CJ clothing sync (3.10). OFF = 3.04.6 behaviour: cross-modpack safe (issue #9)
    int   skin              = 106;     // GSF member used for your remote avatar
    int   region            = 0;       // eRegion: 0 Asia, 1 Europe, 2 NA, 3 Oceania
    bool  lobbyAuto         = true;    // 2.20: regional brokers: lobby on the lowest-ping region
    bool  neonMusic         = true;    // 5.01.11: neon_mainmenu.mp3 on the neon title menu
    int   neonMusicVol      = 70;      // 5.01.11: its volume 0..100
    bool  regionPicked      = false;   // 2.20: the player chose a region (else it follows the lowest ping once)
    uint32_t nameColor      = 0;       // RGBA; 0 = automatic (server palette)
    uint32_t serverChatColor = 0;      // 3.53.1: RGBA of server / system chat lines, 0 = the server's own colours
    uint32_t playerChatColor = 0;      // 3.53.1: RGBA of players' chat text, 0 = white
    int   maxPlayers        = 100;     // limit for your hosted LAN server (1..100)
    int   serverIcon        = 0;       // 2.24: icon of the server you host: 0 = default (main_df_icon.png), 1..250 = icon_N.png
    bool  fullProgressDefault = true;  // 100% save while on the default server (2.10)
    bool  syncAnims         = true;    // 2.13: copy other players' animations onto their avatars
    bool  stickSprint       = false;   // 5.02.81: joystick pushed to the edge (up / side / down) = sprint (5.02.83: off by default)
    bool  noStickSprint     = true;    // 5.02.83: sliding the joystick up never sprints - the joystick walks / runs, the sprint button sprints
    bool  brokerStandby     = true;    // 3.24: one of the 100 standby Brokers (hosts an offline featured server in the background)
    bool  syncEnv           = true;    // 2.13: explosions, fires, dropped weapons
    bool  syncNpcs          = true;    // 2.18: people + traffic shared with the players around you
    bool  unlockWorld       = true;    // 2.21: all cities, shops, gyms, food, barbers, tattoo, clothes, Ammu-Nation, garages
    bool  girlfriends       = false;   // 2.21: girlfriend houses open too (optional)
    bool  eventTips         = true;    // 2.21: [Race] / [DM] / [Job] tips in the chat now and then
    // 3.01: SA-MP features
    bool  labels3d          = true;    // 3D text labels at job / race / derby / DM starts
    bool  mapIcons          = true;    // radar icons for jobs, races, derbies, DM zones
    bool  actors            = true;    // standing NPCs (actors) at the job starts
    bool  gangZones         = true;    // turf zones on the radar + map
    int   team              = 0;       // class selection team (TEAM_*, 0 = civilian)
    int   classSkin         = -1;      // class selection skin (-1 = keep my own skin)
    char  serverPassword[MP_PASSWORD_LEN + 1] = "";   // 2.19: password of the server you host (empty = open)
    char  uiLanguage[12] = "en";                     // 3.52: Settings > Language (files/TYFMC/MP/lang/<code>.lng)
    char  serverLang[MP_LANG_LEN] = "English";      // 2.25: language of the server you host (server list "Language")
    // 4.03: CS:GO style list (+ Add server): Server location, gamemode chip, tags, description
    char  serverCC[MP_CC_LEN] = "";
    char  serverMode[MP_MODE_LEN] = "";
    int   serverModeCol = 0;
    char  serverTags[MP_TAGS_LEN] = "";
    char  serverDesc[MP_DESC_LEN] = "";
    char  serverPreview[48] = "";                     // 4.03: pv_mine_<crc>.jpg in files/TYFMC/MP (Upload preview image)
    char  serverLogo[48] = "";                        // 4.07: lg_mine_<crc>.png in files/TYFMC/MP (Import title logo)
    int   hudMode = 1, hudFlags = 12, hudDoor = 2;   // 4.12.4: 12 = Ammo + Logo (HUD Player off)  
    int   logoX = 50, logoY = 2, logoZ = 100;           // 4.07: title logo X / Y (% of the screen) and Z (size %)  // 4.07: /settings > Textdraw of the server I host (HUD_DEFAULT_FLAGS)
    char  deviceId[MP_UID_LEN + 1] = "";            // 2.25: this phone's id (bans), made on first start
    char  adminKey[129] = "";                         // 2.37: read from files/TYFMC/MP/admin.txt (never saved in the config) - proof you are SENJI
    char  hostedPassword[MP_PASSWORD_LEN + 1] = "";   // 2.19: password of the server this phone hosted last
    bool  disableCheats     = false;   // 2.35: host setting: no MP chat cheats + no CLEO menu for everyone
    int   hostModes         = 0;       // 3.02: gamemodes (GM_*) of the custom server I host; new custom servers: none
    bool  hostAc            = false;   // 3.50: Add server > Gamemodes > Anti-cheat (custom servers; featured servers: always on)
    unsigned long long hostAcMask = 0xFFFFFFFFFFull;
    bool  hostPcGate        = false;   // 5.02: Add server > open.mp crossplay: PC SA-MP 0.3.7 / open.mp players join your server
    int   hostPcPort        = 7777;    // 5.02: its UDP port (the SA-MP default)
    char  pcName[24]        = "";      // 5.02.12: name on open.mp / SA-MP servers (RP: Firstname_Lastname); empty = the MP name
    char  pcServer[80]      = "";      // 5.02: the last PC server (ip:port) you joined   // 3.50: which anti-cheat checks (eAcCheck bits)
    bool  phoneKeyboard     = false;   // 4.12.3: Settings > Display > Keyboard: false = MP keyboard, true = the phone's own
    int   hostModes2        = 0;       // 5.02.31: GM2_* (Bounty Hunter) of a NEW custom server I host
    bool  hostBrowserFmt    = false;   // 5.02.31: Add server > BrowserFormat Join/Leave (the default server: always on)
    char  hostJoinFmt[MP_CHAT_LEN]  = "";   // 5.02.41: the owner's own join line ("" = the built in browser format), {name} {server}
    char  hostLeaveFmt[MP_CHAT_LEN] = "";   // 5.02.41: ... and the leave line, {name} {server} {reason}
    bool  bountyWelcomeOn   = true;    // 5.02.31: Bounty Hunter: the bloody deathmatch welcome + blood logo in chat
    bool  bountySound       = true;
    bool  soloOnJoin        = true;    // 5.02.31: Host/Media/solo.m4a plays (to the end) when you join the default server (Broker MQQ)    // 5.02.31: Bounty Hunter: kill / multi-kill sound
    char  bountyWelcome[MP_CHAT_LEN] = "{8B0000}>> {FF2020}Welcome to the Blood Deathmatch, {FFFFFF}{name}{FF2020}! {B07040}Kill or be killed - the fog takes the weak.";
    bool  hostDevStage      = false;   // 4.13.2: Add server > Development stage notice (custom servers you host)
    bool  hostWelcomeOn     = false;   // 5.00.08: Add server > Custom welcome message (off = "Welcome to <server>")
    char  hostWelcome[MP_CHAT_LEN] = "Welcome to {server}, {name}!";   // {name} / {server} / {RRGGBB} colours
    bool  hostCineCam       = true;    // 4.12: + Add server > Cinematic Join Camera (custom servers you host)
    bool  hostAuth          = false;   // 3.21.6: Add server > Authentication system (login with Discord) for a NEW server you host
    bool  allowCheatMenu    = false;   // 3.00: host permission (custom servers): players may use CheatMenu (libCheatMenu.so / libCheatMenu64.so)
    bool  hgDefaultOn       = true;    // 4.13.58: new custom servers start with Allow CheatMenu + MonetLoader cheats on (HG menu)
    bool  hitSound          = true;    // 3.00: play sound_010.mp3 when your shot hits a player
    bool  allowMissionPair  = true;
    // 3.34: custom server permissions (Add server page, scroll down): the 4 featured servers always have them
    bool  permAfk           = true;    // AFK: not moving for a long time shows AFK (and frees the seat after 20 min)
    bool  permDmgInd        = true;    // damage indicator over the name tag (-25.00 / "X hit the head")
    bool  permShowIds       = true;    // player ids in the player list + name tags: "name (1)"
    bool  permNeeds         = false;   // 3.39: hunger + energy HUD on my custom server (the default server: always)
    bool  rulesOn           = true;    // 3.39: Add server > Rules: show the rules window after the login
    char  rulesTitle[32]    = "SERVER RULES";
    char  rules[10][96]     = {};      // 1 ) .. 10 )
    // 3.34: Settings > Display
    int   uiFont            = 0;       // 0..8 (UI::FontName)
    int   uiFontFx          = 1;       // 0 none, 1 outline, 2 bold outline, 3 shadow
    float uiFontScale       = 1.0f;    // 0.6..1.6
    float uiScale           = 1.0f;    // 0.6..1.5
    bool  noCamShake        = true;    // camera shake (explosions, guns, cars) off
    // 3.11
    bool  chatTimestamps    = false;   // "[18:02:48]" in front of every chat line (Settings > Chat), off until turned on
    bool  voiceChat         = true;    // hear voice chat (the mic is turned on with the mic pill, only while connected)
    bool  sampVoice         = true;    // 5.02.29: SampVoice voice chat on PC servers (off = you neither hear PC players nor talk to them)
    float voiceVolume       = 1.0f;    // 0..2
    float micGain           = 1.0f;    // 0.5..3
    float voicePitch        = 1.0f;    // 0.6..1.6: how your voice sounds to the others    // 2.16: host permission (custom servers): "Mission sync" (players see each other + share mission markers on missions)
};

struct RemotePlayer
{
    bool      active = false;
    char      name[MP_NAME_LEN] = {0};
    uint32_t  color = 0xFFFFFFFF;
    uint16_t  skin = 106;

    SyncData  sync = {};
    bool      hasSync = false;
    uint64_t  syncTime = 0;
    uint32_t  lastSeq = 0;     // 2.18.3: newest sync applied (shared + direct updates can arrive out of order)
    Vec3      vel = {0, 0, 0};

    int       ped = 0, blip = 0, car = 0, carModel = 0, pedSkin = -1;
    // 3.10: clothing sync - what their CJ wears (clothesHash 0 = not CJ / no clothes). pedClothes =
    // the outfit the current avatar was made for (or tried: 0 + retry when no slot was free)
    PktClothes clothes = {};
    uint32_t  clothesHash = 0, pedClothes = 0;
    uint64_t  clothesRetryAt = 0;
    float     pedBase = 1.0f, carBase = 0.6f;
    // 2.35: visible enter / exit. leftCar = the car they just got out of (stays parked, handed to the
    // NPC copy of it); enterT / leaveT = when the enter / leave task started
    int       leftCar = 0, leftModel = 0; float leftBase = 0.6f; uint64_t leftT = 0, enterT = 0, leaveT = 0;
    // 3.24: passenger enter / exit with the real door anims (handle, open, get in, close)
    int       passCar = 0; uint64_t passEnterT = 0, passLeaveT = 0;
    int       weapon = 0;
    bool      ducking = false, deadApplied = false;
    bool      afk = false;               // 3.34: not moved for a long time (PKT_PAUSE paused = 2)
    bool      paused = false;            // player has their game paused (shown as PAUSED, can't be hurt)
    uint8_t   status = 0;                // STATUS_* : on a mission / in a cutscene (hidden, own story world)
    char      mission[8] = {0};          // mission script name, e.g. "SWEET1"
    int       moveState = 0;
    uint64_t  lastTask = 0, lastShoot = 0;

    Vec3      drawPos = {0, 0, 0};   // cached for the HUD (head position)
    bool      drawValid = false;

    // ---- 2.13 smooth motion ----------------------------------------------------------------
    // Every sync becomes a snapshot stamped with the SENDER's clock (mapped to ours), and the
    // avatar is drawn a little in the past, between two real snapshots. Relay bursts, Wi-Fi
    // jitter and lost packets no longer make avatars freeze, slide or teleport.
    struct Snap { uint64_t t; Vec3 pos; Vec3 vel; float heading; bool inCar; bool hasRot; float fwd[3], up[3]; };
    Snap      snaps[8];
    int       nSnaps = 0;
    bool      hasExt = false;            // sender is 2.13+ (clock, velocity, anims)
    bool      hasClock = false;
    double    clockOff = 0;              // our ms clock - sender's ms clock (least-delayed path)
    float     jitter = 0;                // ms
    float     delay = 100;               // ms we draw behind
    float     stale = 0;                 // 2.14: ms the drawn time is past the newest snapshot
    float     interval = 66;             // 2.14: average ms between this player's snapshots
    uint64_t  lastRecv = 0, lastFrame = 0;
    int       extMove = 0;               // sender's CPed move state
    Game::PedAnim anims[MP_ANIM_SLOTS];
    int       animCount = 0;
    Game::AppliedAnims applied;
    // 2.15: anims stamped like the snapshots, so the pose matches the drawn position
    struct AnimFrame { uint64_t t; int n; bool full; Game::PedAnim a[MP_ANIM_SLOTS]; };
    AnimFrame aframes[8];
    int       nAF = 0;
    double    renderT = 0;               // sender time (our clock) we are drawing
    bool      mirror = false;            // avatar driven by the mirrored blend tree (no walk task)
    uint64_t  gameWalkT = 0;             // 2.19.5: last time walk / run was left to the game's own walk task
    // 2.15: passenger in another player's car
    bool      hasVeh = false;
    uint8_t   vehOwner = 0;
    int8_t    vehSeat = 0;
    int       rideCar = 0;               // car handle this avatar sits in as a passenger (not its own)
    Vec3      lastGoal = {0, 0, 0};
    // ---- 2.17 --------------------------------------------------------------------------------
    bool      hasX2 = false;             // sender is 2.17+ (aim, interior, driver inputs)
    uint8_t   x2flags = 0;
    int       interior = 0;              // EnEx area the player is in (0 = outside)
    int       appliedArea = -1;          // area we put the avatar / its car in
    Game::VehFast vfast = {};
    Vec3      aimPoint = {0, 0, 0};
    uint64_t  lastShotPkt = 0;           // got PKT_SHOT recently: bullets are replayed one by one
    uint64_t  lastAim = 0, lastDuckFix = 0;
    float     lastAimPt[3] = { 0, 0, 0 };   // 2.32: where the aim task points (re-aim only when it moves)
    bool      gunUp = false;                // 2.32: aim pose is on (mirrored anims released)
    bool      phoneProp = false;            // 4.13.58 call sync: the cellphone is in this avatar's hand
    uint64_t  phoneSeen = 0;                // last time a phone anim came in (ms)
    uint64_t  dbT = 0, dbSeen = 0;                     // 4.13.61 drive-by: when the task was (re)issued (0 = off)
    Vec3      dbAt = { 0, 0, 0 };           //            its target point
    Game::VehState vwant = {}, vhave = {};   // car look: wanted (from the driver) / shown here
    uint16_t  vwantModel = 0;
    uint64_t  vApplied = 0;
    int       mmBlips[MP_MISSION_MARKERS_MAX] = {0};   // mission sync: partner's markers on my radar
    int       mmCount = 0;
    uint64_t  mmTime = 0;
    // ---- 2.19 --------------------------------------------------------------------------------
    float     stick = -1.0f;             // sender's joystick deflection 0..1 (-1 = old client)
    bool      jetpack = false, jetApplied = false;
    int       jetObj = 0;                // 2.19.1: jetpack object on the avatar's back
    bool      invisible = false;         // /invisible
    int       ping = -1, score = 0;      // scoreboard
    uint64_t  jackUntil = 0;             // we're pulling this player out of their car
    bool      tagBlocked = false;        // 2.19: a wall between us (name tag hidden unless /wallhack)
    uint64_t  losAt = 0;
};

struct ChatLine
{
    std::string prefix; uint32_t prefixColor;
    std::string text;   uint32_t textColor;
    uint64_t t = 0;     // 2.19.6: arrival time (fade out)
    char stamp[12] = ""; // 3.11: "[HH:MM:SS]" local time it arrived (shown when settings.chatTimestamps)
};

struct KillEntry
{
    std::string killer; uint32_t killerColor;   // empty killer = suicide / world
    std::string victim; uint32_t victimColor;
    uint8_t weapon;
    uint64_t time = 0;   // when it happened (2.17: lines no longer fade; the newest 5 stay)
    uint8_t victimId = 255;    // 2.37
    bool predicted = false;    // 2.37: my lethal hit, shown at once (confirmed / corrected by PKT_DEATH)
    uint16_t airModel = 0;     // 5.00.04: victim died in / just after a heli / jet / plane -> aircraft kill icon
};

struct ImDrawList;
namespace MP
{
    bool DrawMenuMapBackground(ImDrawList* dl);   // 3.34: Mega Vil's Google map on the pause map (false = nothing drawn)
    const char* MissionTitle(const char* scriptName);   // "SWEET1" -> "Tagging Up Turf"
    extern MPSettings   settings;
    extern RemotePlayer players[MP_MAX_PLAYERS];
    extern std::deque<ChatLine>  chat;
    extern std::deque<KillEntry> kills;
    extern MPClient     client;

    // local player (for own name tag)
    extern uint8_t  myId;
    extern Vec3     myDrawPos;
    extern bool     myDrawValid;
    extern bool     classSelect;
    bool ModeOn(uint16_t gm);   // 3.02: the server I am on has this gamemode (default server: all)   // 3.01: /class screen is open (no name tags, like SA-MP)
    extern int      myHealth, myArmour;
    extern uint32_t myColor;

    // connected logo animation
    extern uint64_t logoStartMs;

    void Init(const char* dataDir);
    void Process();                 // game thread, every frame
    void ToggleConnect();           // big Connect button: the default server (always online)
    void JoinServer(const char* host, int port, const char* name); // Join button of a custom server
    bool IsDefaultServer(const char* name, int port);
    bool IsHostingDefault();
    bool IsOnDefault();
    bool CheatMenuAllowed();   // 3.00: on a custom server whose host turned Cheat Menu on
    bool IsLocalAdmin();     // 2.37: this phone has a valid admin.txt and the name SENJI
    const char* LocalModName();   // 3.50.1: "[MOD] name" when moderator.txt has the MP moderator key (else nullptr)
    bool IsLocalMod();       // 3.35: connected with "[MOD] name" (moderator.txt)
    bool IsDefaultAdmin();   // 2.37: I am [ADMIN] SENJI on the default server (the server gave me the tag)
    bool AddResource(const char* name);  // ": server_example" -> listed in the chat on join (90 built in, +32)
    int  ResourceCount();             // connected/connecting to the default server
    void SetHostLan(bool on, bool autoConnect = true);
    bool HasNetwork();              // Wi-Fi, mobile data or hotspot is on
    bool IsSearching();             // LAN search in progress
    void SendChat(const char* text);
    bool IsConnected();
    bool VoiceSpeaking(int id);   // 3.11: this player's voice is playing right now
    bool VoiceMuted(int id);      // 3.11: muted in the player list
    bool MeTalking();             // 3.11: my mic is on and I'm talking
    void AddSystemMessage(uint32_t rgba, const char* text);
    void SaveConfig();
    const char* DataDir();
    const char* LanAddress();
    int  HostedPlayerCount();
    bool IsHosting();
    bool IsBotHosted();   // 3.23.5: a featured server (host shown as the bot "Broker")
    bool CheatsBlocked();   // 2.35: the server's host disabled cheats
    int  DisplayJitter();   // 5.02.99: measured jitter of the game link (was the broker's for a host)
    int  DisplayPing();   // 5.02.99: my real measured ping to the game server (host: its loopback ping, see HostRelayMs)
    int  HostRelayMs();   // 5.02.99: host on its own server: its lobby broker round trip (the relay leg), else -1
    const char* PingPath();              // 5.02.99: "host" / "direct" / "relay" / "" (not connected)
    void PingNote(char* out, int n);     // 5.02.99: " (relay)", " (host, relay 45 ms)" ... for status lines
    void SetNameColor(uint32_t rgba);  // 0 = automatic
    void ClampChatSettings();          // 2.19.6
    bool IsChatBoxOpen();              // 2.19.6: chat box (typing) shown -> all recent lines visible
    extern float chatDrawnH;           // 2.19.6: height of the chat lines drawn last frame
    int  OnlineCount();             // players on the current server (incl. you), 0 when offline
    int  OnlineMax();               // that server's limit (or your hosting limit when offline)
    // 2.19 join screen: black slide overlay (x0..x1 = covered part, 0..1 of the width) + spawn picker
    bool JoinOverlay(float& x0, float& x1);
    const char* SpawnSpotName(int i);
    int  SpawnSpotCount();
    bool SpawnPickerShown();
    bool DzConnScreenShown();       // 4.05.2: Project Day Z connection screen (cabin) - no chat over it
    int  SpawnSelected();
    void SpawnStep(int d);
    void SpawnConfirm();
    float SpawnPickerAlpha();
    void  DrawDefaultTitle(ImDrawList* dl);   // 3.53.1
    bool AuthScreenShown();    // 3.21.6: login screen on top
    bool DealerShown();   // 3.55: the dealership list / showroom is open (controller navigation)
    bool DealerBack();    // 3.55: controller B: back one step (false = not open)
    bool LauncherPadPage(int dir);
    void LauncherTouchDown(float x, float y);   // 4.05.8: raw finger press (touch thread) - region icon fallback   // 3.53: controller LB / RB = previous / next launcher page (false = launcher not open)
    // 4.13.4: main menu [Multiplayer] (mp_menu.inc)
    void InitMainMenu();          // all mods loaded: the SAUtils tile
    bool MenuMpBlack();           // the black server-select screen is up
    void SetTitleHookInstalled(bool on);   // 4.13.33
    bool TitleMenuHookWanted();   // 4.13.30: ServerBrowserMode neon / mp (default = no title menu hook)
    int  MainMenuMode();          // 4.13.34: 0 default / 1 mp / 2 neon (NEON_MODE_*)
    void SetMainMenuMode(int mode);
    bool MainMenuHookOn();
    bool MainMenuMpButton();      // 4.13.49: MainMenuMultiplayer (the button with ServerBrowserMode = default)
    void SetMainMenuMpButton(bool on);
    bool TitleButtonWanted();     // 4.13.51: the title menu is up (no game loaded) and the button should be drawn
    bool NeonMenuMode();          // 4.13.22: ServerBrowserMode = neon
    bool NeonCoversGameMenu();
    int  NeonPaintWanted();        // 4.13.28: 0 nothing / 1 neon title / 2 mp tile / 3 pill - painted after MobileMenu::Render
    bool NeonNativeTitle();        // 4.13.28: the title is painted natively (no ImGui on the title)
    void NeonPaintMenu(int what);
    bool NeonLoadingWanted();      // 5.02.64: neon mode: the neon loading screen for the whole Multiplayer load
    int  NeonLoadingFade();        // 5.02.64: 0..255 black over it (the end of the countdown)
    void NeonPaintLoading();       // 5.02.64: paints it (loading screen / after the HUD on the black screen)
    void NeonPad(int keys);        // 5.01.11: controller keys for the neon title menu (main.cpp, MobileMenu::Update)
    void NeonTouch(int kind, int finger, float x, float y);
    void NeonMenuTick();           // 4.13.28: game thread, runs the tapped title action    // 4.13.23: the neon title menu is up -> the game's own title menu is not drawn / touched
    bool MenuMpLoading();         // a Multiplayer load is running: MP draws the loading screen
    void DrawMenuLoading(ImDrawList* dl, float pct, bool loadingScreen);
    void MenuMpMenuTick();         // 4.13.9: MobileMenu::Update -> closes the menu after a Multiplayer load
    void DrawMenuMpBack(ImDrawList* bg);
    void DrawMenuMpFront();
    bool JoinScreenActive();   // 2.19.1: join screen / connection view / spawn picker on screen
    // 3.04: Brief Case War (private 24/7 gamemode server, pinned in the Internet list)
    void JoinMw3();            // 3.23: Call Of Duty: Modern Warfare 3 24/7 (join it, or leave it when you are on it)
    bool IsOnMw3();
    int  BrokerStandbyRank();     // 3.24: 1..100, this phone's place in the Broker standby pool
    bool IsBrokerStandbyHost();   // 3.24: hosting an offline featured server in the background
    bool Mw3OwnTagHidden();
    bool Mw3SubTag(int id, char* out, size_t n);   // "Rank - Class" over the name
    void JoinRp();             // 3.25: Mega Vil Futuristic 24/7 Roleplay (join it, or leave it when you are on it)
    bool IsOnRp();
    struct MultiplayerApi { int version; void (*Multiplayer)(); int (*Available)(); int (*Loading)(); int (*NeonMenu)(); };   // 4.13.25: v3 + NeonMenu (1 = MP's neon title menu owns the title screen)   // 4.13.12: v2 + Loading   // 4.13.10: AML "MPMultiplayer"
    MultiplayerApi* GetMultiplayerApi();
    void SetMenuApiReady();
    bool PCMenuLoadingActive();    // 4.13.12: PCMenu's PC loading screen is on (then MP does not draw its own)        // 4.13.11: OnModLoad got through
    void JoinLg();             // 4.13.4: Rocket League (was San Andreas Online League) 24/7 (join it, or leave it when you are on it)
    bool IsOnLg();
    int  LgClockMinute();   // 4.13.14: the League's own time of day (minute of the day) while you are in it, -1 = not
    bool LgOwnTags();          // 4.13.4: the league draws the name tags (navy boxes)
    void LgDrawTags(ImDrawList* dl);
    void JoinDz();             // 3.58: Project Day Z Legacy 24/7 (join it, or leave it when you are on it)
    bool IsOnDz();
    bool RpOwnTagHidden();
    bool RpSubTag(int id, char* out, size_t n);    // "Job - Lv N" over the name
    int  RpCallPartner();      // the player you are on the phone with (-1 = none)
    void JoinBcw();            // join it (or leave it when you are on it)
    bool IsOnBcw();
    bool BcwOwnTagHidden();    // 3.10: your ped is parked hidden (connection screen - e.g. Gustav's base view - or respawn wait)
    uint32_t BcwDecorate(int id, const char* name, uint32_t color, char* out, size_t n);
    void DrawDamageIndicator(ImDrawList* dl, int id, const Vec3& head);
    void DrawBountyTag(ImDrawList* dl, int id, const Vec3& head);         // 5.02.31 (mp_bounty.inc)   // 3.34 (mp_features.inc)
    void NameTagId(int id, char* name, size_t n);                          // 3.34: "name (id)"
    bool IsAfk(int id);                                                    // 3.34   // [GTV] / [SLZ] tag + team colour
}
bool MP_WallhackOn();   // 2.19 /wallhack
