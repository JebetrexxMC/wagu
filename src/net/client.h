#pragma once
#include <stdint.h>
#include <netinet/in.h>
#include <atomic>
#include <mutex>
#include <thread>
#include "protocol.h"
#include "homekit.h"   // 3.39

enum eNetState { NET_DISCONNECTED = 0, NET_CONNECTING, NET_CONNECTED };

class INetEvents
{
public:
    virtual void OnConnected(const PktWelcome& w) = 0;
    virtual void OnRejected(uint8_t reason) = 0;
    virtual void OnConnectFailed() = 0;
    virtual void OnLostConnection() = 0;
    // 5.02.84: the quick re-attach did not bring the link back: the client left (PKT_LEAVE sent) and the game
    // joins the same server again by itself, exactly like a manual leave + join
    virtual void OnAutoRejoin() { OnLostConnection(); }
    virtual void OnPlayerJoin(const PktPlayerJoin& p) = 0;
    virtual void OnPlayerLeave(const PktPlayerLeave& p) = 0;
    virtual void OnSync(const PktSync& p, const SyncExt* ext) = 0;   // ext: 2.13+ sender, else null
    virtual void OnChat(const PktChat& p) = 0;
    virtual void OnDeath(const PktDeath& p) = 0;
    virtual void OnDamage(const PktDamage& p) = 0;
    virtual void OnServerMessage(const PktServerMsg& p) = 0;
    virtual void OnSetColor(const PktSetColor& p) = 0;
    virtual void OnPause(const PktPause& p) = 0;
    virtual void OnWorld(const PktWorld& w) = 0;
    virtual void OnStatus(const PktStatus& s) = 0;   // 2.9: mission / cutscene
    // 2.13 environment
    virtual void OnExplosion(const PktExplosion&) {}
    virtual void OnFire(const PktFire&) {}
    virtual void OnPickupAdd(const PktPickupAdd&) {}
    virtual void OnPickupRemove(const PktPickupRemove&) {}
    virtual void OnPerms(const PktPerms&) {}   // 2.16
    virtual void OnPair(const PktPair&) {}     // 2.16 (mission sync)
    virtual void OnShot(const PktShot&) {}                       // 2.17
    virtual void OnVehState(const PktVehState&) {}               // 2.17
    virtual void OnMissionMarkers(const PktMissionMarkers&) {}   // 2.17
    virtual void OnNpc(const PktNpc&) {}                         // 2.18
    virtual void OnMissionNpc(const PktNpc&) {}                  // 3.02: my mission group's mission peds / cars
    virtual void OnNpcHit(const PktNpcHit&) {}                   // 2.18
    virtual void OnNpcClaim(const PktNpcClaim&) {}               // 2.18
    virtual void OnPlayerInfo(const PktPlayerInfo&) {}           // 2.19
    virtual void OnJack(const PktJack&) {}                       // 2.19
    virtual void OnKicked(const PktKicked&) {}                   // 2.25 (comes right before the PKT_REJECT)
    // 3.01: SA-MP features
    virtual void OnEvent(const PktEvent&) {}
    virtual void OnTeam(const PktTeam&) {}
    virtual void OnTurf(const PktTurf&) {}
    virtual void OnDialog(const PktDialog&) {}
    virtual void OnTextDraw(const PktTextDraw&) {}
    virtual void OnMw3(const uint8_t* /*data*/, int /*len*/) {}   // 3.23: PKT_MW3_STATE / PLAYERS / ME / EVENT
    virtual void OnRp(const uint8_t* /*data*/, int /*len*/) {}    // 3.25: PKT_RP_ME / PLAYERS / STATE / EVENT / CARD
    virtual void OnDz(const uint8_t* /*data*/, int /*len*/) {}
    virtual void OnLg(const uint8_t* /*data*/, int /*len*/) {}    // 4.13.4: PKT_LG (net/league.h)
    virtual void OnHostMap(const uint8_t* /*data*/, int /*len*/) {}   // 4.13.15: PKT_HOST_MAP (net/hostmap.h)
    virtual void OnCoop(const uint8_t* /*data*/, int /*len*/) {}      // 4.13.15: PKT_COOP (net/coop.h)
    virtual void OnVcmp(const uint8_t* /*data*/, int /*len*/) {}      // 4.13.40: PKT_VCMP (net/vcmp.h)
    virtual void OnNotify(const uint8_t* /*data*/, int /*len*/) {}    // 5.00.07: PKT_NOTIFY (notification system)
    virtual void OnSamp(const uint8_t* /*data*/, int /*len*/) {}   // 4.11: PKT_SAMP (net/samp.h)
    virtual void OnCg(const uint8_t* /*data*/, int /*len*/) {}    // 4.09: PKT_CG_ENT / ME / ACT (CGRP systems)    // 3.58: PKT_DZ_ME / INV / LOOT / EVENT
    virtual void OnBcw(const uint8_t* /*data*/, int /*len*/) {}   // 3.04: PKT_BCW_STATE / ROLL / SCORE / EVENT
    virtual void OnClothes(const PktClothes&) {}                  // 3.10: CJ clothing sync
    virtual void OnVoice(int /*id*/, uint16_t /*seq*/, uint8_t /*flags*/, const uint8_t* /*opus*/, int /*len*/) {}   // 3.11
    virtual void OnAuth(const uint8_t* /*data*/, int /*len*/) {}  // 3.21.6: PKT_AUTH challenge / result
    virtual void OnHome(const uint8_t* /*data*/, int /*len*/) {}  // 3.39: PKT_HOME_HEAD / OBJS / INDEX / DEL / MSG
    virtual void OnRules(const PktRules&) {}                      // 3.39
    virtual void OnSrvSettings(const PktSrvSettings&) {}          // 3.39
    virtual void OnHudConfig(const PktSrvSettings2&) {}           // 4.07: /settings > Textdraw of this server
    virtual void OnGmEvent(const uint8_t* /*data*/, int /*len*/) {}   // 3.39
    virtual void OnKickWait(int /*seconds*/) {}                   // 3.39: kicked: wait before joining again
    virtual void OnProgress(const PktProgress&) {}                // 3.39.1: my saved progress
    virtual void OnAdminAct(const PktAdminAct&) {}                // 3.54: staff command for me
};

class MPClient
{
public:
    MPClient();
    ~MPClient();
    // Tell the client the game is paused (pause menu). The heartbeat thread also treats
    // "game thread stopped calling Poll for 1.5 s" (app in background) as paused.
    void SetGamePaused(bool p) { m_bGamePaused = p; }
    void SetAfk(bool a) { m_bAfk = a; }   // 3.34: AFK (no move for a long time): PKT_PAUSE paused = 2
    bool IsPausedOnServer() const { return m_bSentPaused; }
    // viaLocalPort != 0: packets really go to 127.0.0.1:viaLocalPort (online relay proxy);
    // GetHost()/GetPort() still report host:port so the game logic sees the real server.
    bool Connect(const char* host, uint16_t port, const char* name, uint16_t skin, uint32_t color = 0, uint16_t viaLocalPort = 0);
    void SetJoinPassword(const char* pw) { MP_CopyStr(m_szPassword, pw ? pw : "", sizeof(m_szPassword)); }   // 2.19: before Connect
    void SetUid(const char* uid) { MP_CopyStr(m_szUid, uid ? uid : "", sizeof(m_szUid)); }   // 2.25: this phone's id
    uint32_t GetServerBuild() const { return m_nServerBuild; }   // 3.39.1
    uint32_t GetServerFlags() const { return m_nServerFlags; }   // 4.12: MP_SRVF_*
    bool HasModKey() const { return m_szModKey[0] != 0; }        // 3.39.1
    void SetModKey(const char* k) { MP_CopyStr(m_szModKey, k ? k : "", sizeof(m_szModKey)); }   // 3.35: moderator.txt
    void SetAdminKey(const char* k) { MP_CopyStr(m_szAdminKey, k ? k : "", sizeof(m_szAdminKey)); }   // 2.37: only for the reserved name SENJI
    // 3.11: direct UDP to a 24/7 server (its public address, found by Online's probe) instead of
    // the MQTT relay: one UDP hop, no TCP, no batching. Call right before Connect(); if the server
    // doesn't answer within 2.5 s the client switches to the relay proxy (fallbackVia) by itself.
    void SetDirect(uint32_t ipNetOrder, uint16_t fallbackVia) { m_nDirectIp = ipNetOrder; m_nDirectVia = fallbackVia; }
    bool IsDirect() const { return m_bDirect; }
    // 3.22.1: a fresh game start (not logged in yet): Connect() sends a PKT_LEAVE before the join, so a ghost
    // slot left on the server by the closed game (same relay / NAT address) is dropped and the join is a new
    // one: the server asks for the login again (the default server kept the old, already logged-in slot).
    void SetLeaveFirst(bool on) { m_bLeaveFirst = on; }
    bool DirectFellBack() const { return m_bDirectFellBack; }
    void Disconnect(bool sendLeave = true);
    void Poll(INetEvents* ev);           // call every frame from the game thread
    void Send(const void* data, int len);
    // 4.05.8: player sync. On a weak link (lost pings on bad Wi-Fi / mobile data, measured like sockperf's
    // ping-pong) every sync is sent a second time ~20 ms later; the receivers already drop a repeated
    // sequence number, so a copy only helps when the first one was lost.
    void SendSync(const void* data, int len);
    int  GetLossPct() const { return m_nLossPct; }   // 4.05.8: lost pings, last 20 s
    int  GetJitter() const  { return m_nJitter; }    // 4.05.8: ms, smoothed |rtt - last rtt|
    bool IsWeakLink() const { return m_bWeakLink; }
    // 4.13.22: nothing from the server for MP_TIMEOUT_MS: "reconnecting" (the session, the world and the player
    // list are kept; rebinds keep going) instead of a disconnect; given up after MP_RECONNECT_GRACE_MS
    bool IsReconnecting() const { return m_bReconnecting; }
    uint64_t ReconnectingSince() const { return m_nReconnSince; }

    eNetState GetState() const { return m_eState.load(); }
    uint8_t   GetMyId() const  { return m_nMyId; }
    int       GetPing() const  { return m_nPing; }   // 5.02.99: median of the last 5 measured round trips (0 = none yet)
    bool      HasPing() const  { return m_nRttN > 0; }
    const char* GetHost() const { return m_szHost; }
    uint16_t  GetPort() const  { return m_nPort; }
    const char* GetServerName() const { return m_szServerName; }
    int       GetMaxPlayers() const { return m_nMaxPlayers; }

private:
    void SendJoin(uint8_t flags = 0);   // 3.39: + MP_JOIN_REBIND
    void Heartbeat();

    int         m_Sock;
    sockaddr_in m_Server;
    std::atomic<eNetState> m_eState;
    std::mutex  m_SockMutex;
    std::thread m_Heartbeat;
    uint32_t    m_nServerBuild = 0;   // 3.39
    uint32_t    m_nServerFlags = 0;   // 4.12
    uint64_t    m_nLastRebind = 0;    // 3.39
    volatile bool m_bReconnecting = false;   // 4.13.22
    uint64_t    m_nReconnSince = 0;        // 4.13.22
    // 5.02.73: auto reconnect - re-attach to the same slot without leaving (no screen change, no welcome / rules)
    void        AutoReconnect(uint64_t now, const char* why);
    uint64_t    m_nLastPong = 0;      // last pong (any)
    uint64_t    m_nLastAutoRe = 0;    // last new-socket re-attach
    int         m_nUnknownPongs = 0;  // pongs that said "this address has no slot here"
    int         m_nAutoReN = 0;       // re-attaches this session
    bool        m_bRelayJoin = false; // 5.02.80: joined through the online relay
    uint64_t    m_nConnTickAt = 0, m_nConnectFirst = 0;   // 5.02.80: connect clock (paused while the lobby link is down)
    uint32_t    m_nNetGenSeen = 0;    // 4.05.8: Online::NetGeneration() at the last check
    uint64_t    m_nNetChangedMs = 0;  // 4.05.8
    // 4.05.8: link quality + redundancy
    void        TrackPingSent(uint32_t t);
    void        TrackPong(uint32_t sent, int rtt);
    void        UpdateLinkQuality(uint64_t now);
    struct PingRec { uint32_t t; bool got; };
    PingRec     m_Pings[24] = {};
    int         m_nPingRec = 0;
    int         m_nLossPct = 0, m_nJitter = 0, m_nLastRtt = -1;
    float       m_fJitter = 0;
    bool        m_bWeakLink = false;
    uint64_t    m_nWeakChangeMs = 0;
    uint8_t     m_Dup[400];
    int         m_nDupLen = 0;
    uint64_t    m_nDupAt = 0;
    int         m_nAltSeen = 0;       // 3.58: packets from the server's other hotspot address
    std::atomic<bool> m_bHbRun{false}, m_bGamePaused{false}, m_bSentPaused{false}, m_bAfk{false}, m_bSentAfk{false};
    std::atomic<uint64_t> m_nLastGamePoll{0};
    uint8_t     m_nMyId;
    int         m_nPing;
    float       m_fPingAvg = -1.0f;   // 2.17 (5.02.99: = m_nPing, the median below)
    int         m_RttWin[5] = {};     // 5.02.99: last 5 measured round trips (ms)
    int         m_nRttN = 0;
    int         MedianRtt() const;
    int         m_nMaxPlayers = 0;
    char        m_szHost[64];
    char        m_szName[MP_NAME_LEN];
    char        m_szServerName[32];
    char        m_szPassword[MP_PASSWORD_LEN + 1] = {0};
    uint8_t     m_nGame = 0;   // 4.13.35: MP_GAME_*
public:
    void SetGame(uint8_t g) { m_nGame = g; }
    uint8_t GetGame() const { return m_nGame; }
private:
    char        m_szUid[MP_UID_LEN + 1] = {0};
    char        m_szAdminKey[128 + 1] = {0};   // 2.37
    char        m_szModKey[120] = {0};         // 3.35
    uint16_t    m_nPort, m_nSkin;
    uint32_t    m_nColor = 0;
    uint64_t    m_nConnectStart, m_nLastJoinSend, m_nLastPing, m_nLastRecv;
    bool        m_bLeaveFirst = false;   // 3.22.1
    uint32_t    m_nDirectIp = 0;          // 3.11
    uint16_t    m_nDirectVia = 0, m_nFallbackVia = 0;
    bool        m_bDirect = false, m_bDirectFellBack = false, m_bGotReply = false;
};
