#include "client.h"
#include "server.h" // MP_NowMs
#include "admin.h" // 3.35: MP_IsReservedName
#include "online.h" // 4.05.8: network change
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <linux/sockios.h>

#define CONNECT_TIMEOUT_MS 10000
#define CONNECT_HARD_MS    30000   // 5.02.80: a relayed join waits for a far lobby broker, but never "Connecting..." forever
#define AUTORE_GIVEUP_MS   70000   // 5.02.80: 6 re-attaches and still nothing: rejoin for real instead of 5 min of reconnecting
#define JOIN_RETRY_MS      1000
#define PING_INTERVAL_MS   1000

MPClient::MPClient() : m_Sock(-1), m_eState(NET_DISCONNECTED), m_nMyId(MP_INVALID_ID), m_nPing(0),
    m_nPort(MP_DEFAULT_PORT), m_nSkin(0), m_nConnectStart(0), m_nLastJoinSend(0), m_nLastPing(0), m_nLastRecv(0)
{
    m_szHost[0] = m_szName[0] = m_szServerName[0] = 0;
    memset(&m_Server, 0, sizeof(m_Server));
}

MPClient::~MPClient()
{
    m_bHbRun = false;
    if(m_Heartbeat.joinable()) m_Heartbeat.join();
}

// Runs on its own thread so a paused (or backgrounded) game keeps its seat on the server:
// sends PKT_PAUSE on change and pings every second while the game thread is not running.
void MPClient::Heartbeat()
{
    uint64_t lastPing = 0, lastPause = 0;
    while(m_bHbRun)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if(m_eState != NET_CONNECTED) { m_bSentPaused = false; continue; }
        uint64_t now = MP_NowMs();
        bool paused = m_bGamePaused || (now - m_nLastGamePoll > 1500);
        bool afk = m_bAfk && !paused;
        if(paused != m_bSentPaused || afk != m_bSentAfk || ((paused || afk) && now - lastPause > 3000))
        {
            PktPause p; p.type = PKT_PAUSE; p.id = m_nMyId; p.paused = paused ? 1 : (afk ? 2 : 0);
            Send(&p, sizeof(p));
            if(paused != m_bSentPaused || afk != m_bSentAfk) Send(&p, sizeof(p)); // UDP: state changes twice
            m_bSentPaused = paused; m_bSentAfk = afk;
            lastPause = now;
        }
        if(paused && now - lastPing > 1000)
        {
            PktPing pg; pg.type = PKT_PING; pg.time = (uint32_t)now;
            Send(&pg, sizeof(pg));
            lastPing = now;
        }
    }
}

bool MPClient::Connect(const char* host, uint16_t port, const char* name, uint16_t skin, uint32_t color, uint16_t viaLocalPort)
{
    Disconnect(false);
    m_fPingAvg = -1.0f; m_nPing = 0; m_nRttN = 0;   // 5.02.99
    m_bDirect = false; m_bDirectFellBack = false; m_bGotReply = false; m_nFallbackVia = 0; m_nAltSeen = 0;
    m_nNetGenSeen = Online::NetGeneration(); m_nNetChangedMs = 0;   // 4.05.8
    m_nLastPong = 0; m_nLastAutoRe = 0; m_nUnknownPongs = 0; m_nAutoReN = 0;   // 5.02.73
    m_bRelayJoin = viaLocalPort != 0; m_nConnTickAt = MP_NowMs();   // 5.02.80
    memset(m_Pings, 0, sizeof(m_Pings)); m_nPingRec = 0; m_nLossPct = 0; m_nJitter = 0; m_fJitter = 0; m_nLastRtt = -1; m_bWeakLink = false; m_nDupLen = 0;

    if(m_nDirectIp)   // 3.11: straight to the 24/7 server's public address (relay only as fallback)
    {
        memset(&m_Server, 0, sizeof(m_Server));
        m_Server.sin_family = AF_INET;
        m_Server.sin_addr.s_addr = m_nDirectIp;
        m_Server.sin_port = htons(port);
        m_bDirect = true;
        m_nFallbackVia = m_nDirectVia ? m_nDirectVia : viaLocalPort;
        m_nDirectIp = 0; m_nDirectVia = 0;
    }
    else if(viaLocalPort)
    {
        memset(&m_Server, 0, sizeof(m_Server));
        m_Server.sin_family = AF_INET;
        m_Server.sin_addr.s_addr = htonl(0x7F000001u);
        m_Server.sin_port = htons(viaLocalPort);
    }
    else
    {
        addrinfo hints, *res = nullptr;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if(getaddrinfo(host, nullptr, &hints, &res) != 0 || !res) return false;
        m_Server = *(sockaddr_in*)res->ai_addr;
        m_Server.sin_port = htons(port);
        freeaddrinfo(res);
    }

    m_Sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if(m_Sock < 0) return false;
    fcntl(m_Sock, F_SETFL, fcntl(m_Sock, F_GETFL, 0) | O_NONBLOCK);
    { int sb = MP_SOCK_BUF; setsockopt(m_Sock, SOL_SOCKET, SO_RCVBUF, &sb, sizeof(sb)); }   // 99 others' syncs
    // 4.05.8: voice-class priority (DSCP EF), same as the server's socket. Wi-Fi (WMM) puts these packets in
    // the voice queue of the phone and the router, ahead of downloads / video on the same Wi-Fi; mobile
    // networks and VPS providers that honour QoS do the same. No root needed.
    { int tos = 0xB8; setsockopt(m_Sock, IPPROTO_IP, IP_TOS, &tos, sizeof(tos)); }

    MP_CopyStr(m_szHost, host, sizeof(m_szHost));
    MP_CopyStr(m_szName, name, sizeof(m_szName));
    m_nPort = port; m_nSkin = skin; m_nColor = color;
    m_eState = NET_CONNECTING;
    m_nConnectStart = MP_NowMs(); m_nConnectFirst = m_nConnectStart;
    m_nLastJoinSend = 0;
    m_nMyId = MP_INVALID_ID;
    m_nLastGamePoll = MP_NowMs();
    m_bSentPaused = false;
    if(!m_bHbRun) { m_bHbRun = true; m_Heartbeat = std::thread(&MPClient::Heartbeat, this); }
    if(m_bLeaveFirst)
    {   // 3.22.1: drop a ghost slot of the closed game first (the server ignores a leave without a slot)
        m_bLeaveFirst = false;
        PktLeave l; l.type = PKT_LEAVE;
        Send(&l, sizeof(l));
    }
    SendJoin();
    return true;
}

void MPClient::SendJoin(uint8_t flags)
{
    PktJoin6 j6; memset(&j6, 0, sizeof(j6));   // 3.39: + flags (rebind = same session on a new network path)
    j6.flags = flags;
    j6.game = m_nGame;                          // 4.13.35: SA / VC never mix
    PktJoin5& j5 = j6.j5;                       // 3.04.6: + build (servers refuse old MP versions)
    PktJoin4& j4 = j5.j4;                       // 2.37: + admin key (older servers read only the first part)
    PktJoin3& j3 = j4.j3;                       // 2.25: + phone id
    PktJoin2& j2 = j3.j2;
    PktJoin& j = j2.j;
    j.type = PKT_JOIN; j.proto = MP_PROTO_VERSION; j.skin = m_nSkin; j.color = m_nColor;
    MP_CopyStr(j.name, m_szName, MP_NAME_LEN);
    MP_CopyStr(j2.password, m_szPassword, sizeof(j2.password));   // 2.19
    MP_CopyStr(j3.uid, m_szUid, sizeof(j3.uid));
    MP_CopyStr(j4.adminKey, m_szAdminKey, sizeof(j4.adminKey));
    if(m_szModKey[0] && !MP_IsReservedName(m_szName)) snprintf(j4.adminKey, sizeof(j4.adminKey), "MOD:%s", m_szModKey);   // 3.35
    j5.build = MP_BUILD;
    Send(&j6, sizeof(j6));
    m_nLastJoinSend = MP_NowMs();
}

void MPClient::Disconnect(bool sendLeave)
{
    m_bReconnecting = false;   // 4.13.22
    if(m_Sock >= 0)
    {
        if(sendLeave && m_eState == NET_CONNECTED)
        {
            PktLeave l; l.type = PKT_LEAVE;
            Send(&l, sizeof(l)); Send(&l, sizeof(l)); // UDP: send twice
        }
        std::lock_guard<std::mutex> lk(m_SockMutex);
        close(m_Sock);
        m_Sock = -1;
    }
    m_Sock = -1;
    m_eState = NET_DISCONNECTED;
    m_nMyId = MP_INVALID_ID;
}

// 5.02.73: auto reconnect - a virtual leave + join that nobody sees: a new UDP socket (= a new NAT mapping on the
// phone's router / carrier), then a rebind join for the same slot. The state stays NET_CONNECTED, so the game
// keeps the world, the players, the textdraws and the HUD; the server takes the slot over by the phone id
// (no "left" / "joined", no welcome or rules) and tells the others "{name} reconnected to the server successfully".
void MPClient::AutoReconnect(uint64_t now, const char* why)
{
    m_nLastAutoRe = now;
    if(m_eState != NET_CONNECTED) return;
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if(fd >= 0)
    {
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
        { int sb = MP_SOCK_BUF; setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &sb, sizeof(sb)); }
        { int tos = 0xB8; setsockopt(fd, IPPROTO_IP, IP_TOS, &tos, sizeof(tos)); }
        std::lock_guard<std::mutex> lk(m_SockMutex);
        if(m_Sock >= 0) close(m_Sock);
        m_Sock = fd;
    }
    m_nAltSeen = 0; m_nUnknownPongs = 0; m_nLastPong = now;   // give the new path 12 s
    ++m_nAutoReN;
    if(!m_bDirect && m_Server.sin_addr.s_addr == htonl(0x7F000001u)) Online::RelayStalled();   // 5.02.80: relayed: the new socket alone does not help
    (void)why;   // (the reason is for reading the code: the client has no log)
    SendJoin(MP_JOIN_REBIND);
    SendJoin(MP_JOIN_REBIND);   // UDP: twice
    m_nLastRebind = now;
}

void MPClient::Send(const void* data, int len)
{
    std::lock_guard<std::mutex> lk(m_SockMutex);
    if(m_Sock < 0) return;
    sendto(m_Sock, data, len, 0, (sockaddr*)&m_Server, sizeof(m_Server));
}

// ---- 4.05.8: link quality (ping-pong loss / jitter) + sync redundancy on weak links ----
// 5.02.99: median of the (up to 5) last measured round trips
int MPClient::MedianRtt() const
{
    int n = m_nRttN < 5 ? m_nRttN : 5;
    if(n <= 0) return 0;
    int v[5]; for(int i = 0; i < n; ++i) v[i] = m_RttWin[i];
    std::sort(v, v + n);
    return v[n / 2];
}
void MPClient::TrackPingSent(uint32_t t)
{
    m_Pings[m_nPingRec % 24] = { t, false };
    ++m_nPingRec;
}
void MPClient::TrackPong(uint32_t sent, int rtt)
{
    for(PingRec& p : m_Pings) if(p.t == sent && !p.got) { p.got = true; break; }
    // 4.06: float average (the integer one stayed at 0 for small changes: (0 * 7 + 3 + 4) / 8 = 0)
    if(m_nLastRtt >= 0) { int d = rtt - m_nLastRtt; if(d < 0) d = -d; m_fJitter += ((float)d - m_fJitter) / 8.0f; m_nJitter = (int)(m_fJitter + 0.5f); }
    m_nLastRtt = rtt;
}
void MPClient::UpdateLinkQuality(uint64_t now)
{
    int n = 0, lost = 0;
    for(const PingRec& p : m_Pings)
    {
        if(!p.t) continue;
        uint32_t age = (uint32_t)now - p.t;
        if(age < 2500 || age > 25000) continue;   // still on its way / too old
        ++n; if(!p.got) ++lost;
    }
    m_nLossPct = n >= 5 ? lost * 100 / n : 0;
    // on: >= 5 % lost (1 of 20) or the jitter of a bad radio link. Not when the uplink is simply full
    // (Online congestion / ping > 600 ms): a copy would only add to the queue.
    bool congested = Online::CongestionMs() > 0 || m_nPing > 600;
    if((ntohl(m_Server.sin_addr.s_addr) >> 24) == 127) congested = true;   // 4.06: relay (TCP) or own server: no copies
    bool want = !congested && (m_nLossPct >= 5 || m_nJitter >= 45);
    bool calm = m_nLossPct == 0 && m_nJitter < 25;
    if(want && !m_bWeakLink && now - m_nWeakChangeMs > 3000) { m_bWeakLink = true; m_nWeakChangeMs = now; }
    else if(m_bWeakLink && (congested || calm) && now - m_nWeakChangeMs > 15000) { m_bWeakLink = false; m_nWeakChangeMs = now; }
}
void MPClient::SendSync(const void* data, int len)
{
    Send(data, len);
    // also right after a network switch (Wi-Fi <-> mobile data) the first packets on the new path get lost
    bool netNew = m_nNetChangedMs && MP_NowMs() - m_nNetChangedMs < 10000;
    // 4.06: only on a direct UDP path. Through the lobby relay (127.0.0.1 -> TCP broker) nothing gets lost,
    // a copy only doubled the broker messages (rate limits, queue = higher ping)
    const uint32_t sa = ntohl(m_Server.sin_addr.s_addr);
    if((sa >> 24) == 127) return;
    if((m_bWeakLink || netNew) && len > 0 && len <= (int)sizeof(m_Dup))
    {
        memcpy(m_Dup, data, len); m_nDupLen = len; m_nDupAt = MP_NowMs() + 20;   // Wi-Fi loss comes in bursts: not back to back
    }
}

void MPClient::Poll(INetEvents* ev)
{
    if(m_Sock < 0) return;
    uint64_t now = MP_NowMs();
    m_nLastGamePoll = now;
    if(m_nDupLen && now >= m_nDupAt) { Send(m_Dup, m_nDupLen); m_nDupLen = 0; }   // 4.05.8

    alignas(8) uint8_t buf[1024];
    for(int guard = 0; guard < 2048; ++guard)   // 2.11: a full server sends ~2000 packets/s
    {
        sockaddr_in from; socklen_t fl = sizeof(from);
        int r = (int)recvfrom(m_Sock, buf, sizeof(buf), 0, (sockaddr*)&from, &fl);
        if(r <= 0) break;
        if(from.sin_addr.s_addr != m_Server.sin_addr.s_addr || from.sin_port != m_Server.sin_port)
        {
            // 3.53 hotspot fix: a phone that is a Wi-Fi hotspot AND on Wi-Fi / mobile data has several
            // addresses. Typed or found on one of them, its server answers from the hotspot address, so every
            // answer was thrown away: the friend hung on the black "Connecting..." screen. While connecting,
            // an answer to our join from the same port on a private (LAN / hotspot) address = that server.
            auto priv = [](uint32_t be) { const uint32_t a = ntohl(be); return (a >> 24) == 10 || (a >> 20) == 0xAC1 || (a >> 16) == 0xC0A8 || (a >> 22) == 0x191; };   // 10/8 172.16/12 192.168/16 100.64/10
            // 3.58 hotspot freeze fix: the same can happen IN the game - the host phone's mobile data / Wi-Fi
            // reconnects (or the hotspot DHCP lease renews, ~5 min) and from then on its packets leave from its
            // other private address. They were all dropped: everyone froze in place and timed out. While
            // connected, a private address on the same port that keeps talking to us is the same server.
            const bool sameSrv = from.sin_port == m_Server.sin_port && priv(from.sin_addr.s_addr) && priv(m_Server.sin_addr.s_addr);
            if(m_eState == NET_CONNECTED && sameSrv && now - m_nLastRecv > 1200) m_nAltSeen++;
            if(sameSrv && ((m_eState == NET_CONNECTING && (buf[0] == PKT_WELCOME || buf[0] == PKT_REJECT))
                           || (m_eState == NET_CONNECTED && m_nAltSeen >= 3)))
            {
                char oldIp[32], newIp[32];
                inet_ntop(AF_INET, &m_Server.sin_addr, oldIp, sizeof(oldIp)); inet_ntop(AF_INET, &from.sin_addr, newIp, sizeof(newIp));
                { std::lock_guard<std::mutex> lk(m_SockMutex); m_Server.sin_addr = from.sin_addr; }
                if(!strcmp(m_szHost, oldIp)) MP_CopyStr(m_szHost, newIp, sizeof(m_szHost));
                m_nAltSeen = 0;
            }
            else continue;
        }
        m_nLastRecv = now;
        m_bGotReply = true;
        m_bReconnecting = false;   // 4.13.22: done reconnecting

        switch(buf[0])
        {
            case PKT_WELCOME:
                if(r >= (int)sizeof(PktWelcome) && m_eState == NET_CONNECTING)
                {
                    // 3.04.6: a server without a build number (or an older one) runs an old MP that lets
                    // old phones in with cheats: refuse it
                    uint32_t sb = 0;
                    if(r >= (int)sizeof(PktWelcome2)) memcpy(&sb, buf + offsetof(PktWelcome2, build), sizeof(sb));
                    if(sb < MP_MIN_BUILD) { Disconnect(true); ev->OnRejected(REJECT_OLD_SERVER); return; }
                    m_nServerBuild = sb;   // 3.39
                    m_nServerFlags = 0; if(r >= (int)sizeof(PktWelcome3)) memcpy(&m_nServerFlags, buf + offsetof(PktWelcome3, flags), 4);   // 4.12
                    const PktWelcome* w = (const PktWelcome*)buf;
                    m_nMyId = w->yourId;
                    MP_CopyStr(m_szServerName, w->serverName, sizeof(m_szServerName));
                    m_nMaxPlayers = w->maxPlayers;
                    m_eState = NET_CONNECTED;
                    m_nLastPing = 0;
                    ev->OnConnected(*w);
                }
                break;
            case PKT_REJECT:
                if(r >= (int)sizeof(PktReject)) { uint8_t rs = ((PktReject*)buf)->reason; Disconnect(false); ev->OnRejected(rs); return; }
                break;
            case PKT_KICKED:       if(r >= (int)sizeof(PktKicked)) { PktKicked k; memcpy(&k, buf, sizeof(k)); k.admin[MP_NAME_LEN - 1] = 0; k.reason[MP_REASON_LEN - 1] = 0;
                                       if(r >= (int)sizeof(PktKicked2)) { PktKicked2 k2; memcpy(&k2, buf, sizeof(k2)); ev->OnKickWait(k.banned ? 0 : k2.waitSec); }
                                       ev->OnKicked(k); } break;   // 2.25   // 3.39: + the wait
            case PKT_HOME_HEAD: case PKT_HOME_OBJS: case PKT_HOME_INDEX: case PKT_HOME_DEL: case PKT_HOME_MSG: ev->OnHome(buf, r); break;   // 3.39
            case PKT_RULES:        if(r >= (int)sizeof(PktRules)) { PktRules m; memcpy(&m, buf, sizeof(m)); m.text[sizeof(m.text) - 1] = 0; ev->OnRules(m); } break;
            case PKT_SRV_SETTINGS: if(r >= (int)sizeof(PktSrvSettings)) { PktSrvSettings m; memcpy(&m, buf, sizeof(m)); ev->OnSrvSettings(m);
                if(r >= (int)sizeof(PktSrvSettings2)) { PktSrvSettings2 h; memcpy(&h, buf, sizeof(h)); if(h.hudMagic == HUD_MAGIC) ev->OnHudConfig(h); } } break;   // 4.07
            case PKT_GM_EVENT:     ev->OnGmEvent(buf, r); break;
            case PKT_PROGRESS:     if(r >= (int)sizeof(PktProgress)) { PktProgress m; memcpy(&m, buf, sizeof(m)); ev->OnProgress(m); } break;   // 3.39.1
            case PKT_ADMIN_ACT:    if(r >= (int)sizeof(PktAdminAct)) { PktAdminAct m; memcpy(&m, buf, sizeof(m)); ev->OnAdminAct(m); } break;   // 3.54
            case PKT_PLAYER_JOIN:  if(r >= (int)sizeof(PktPlayerJoin))  ev->OnPlayerJoin(*(PktPlayerJoin*)buf);   break;
            // 3.01: SA-MP features (copied out: packed + unaligned)
            case PKT_EVENT:    if(r >= (int)sizeof(PktEvent)) { PktEvent e; memcpy(&e, buf, sizeof(e)); ev->OnEvent(e); } break;
            case PKT_TEAM:     if(r >= (int)sizeof(PktTeam))  { PktTeam t; memcpy(&t, buf, sizeof(t)); ev->OnTeam(t); } break;
            case PKT_TURF:     if(r >= (int)sizeof(PktTurf))  { PktTurf t; memcpy(&t, buf, sizeof(t)); if(t.count > MP_TURF_MAX) t.count = MP_TURF_MAX; ev->OnTurf(t); } break;
            case PKT_DIALOG:   if(r >= (int)sizeof(PktDialog)) { static PktDialog d; memcpy(&d, buf, sizeof(d)); d.caption[63] = d.button1[15] = d.button2[15] = d.info[MP_DIALOG_INFO_LEN - 1] = 0; ev->OnDialog(d); } break;
            case PKT_TEXTDRAW: if(r >= (int)sizeof(PktTextDraw)) { PktTextDraw t; memcpy(&t, buf, sizeof(t)); t.text[255] = 0; ev->OnTextDraw(t); } break;
            case PKT_PLAYER_LEAVE: if(r >= (int)sizeof(PktPlayerLeave)) ev->OnPlayerLeave(*(PktPlayerLeave*)buf); break;
            case PKT_SYNC:
                if(r >= (int)sizeof(PktSync))
                {
                    // 2.13: copy out of the receive buffer (packed, unaligned) before use
                    PktSync ps; memcpy(&ps, buf, sizeof(ps));
                    SyncExt ext; bool hasExt = false;
                    if(r > (int)sizeof(PktSync))   // 2.13 raw (v1) or 2.14 compact (v2)
                        hasExt = MP_DecodeSyncExt(buf + sizeof(PktSync), r - (int)sizeof(PktSync), ext);
                    ev->OnSync(ps, hasExt ? &ext : nullptr);
                }
                break;
            case PKT_EXPLOSION:     if(r >= (int)sizeof(PktExplosion))    { PktExplosion e; memcpy(&e, buf, sizeof(e)); ev->OnExplosion(e); } break;
            case PKT_FIRE:          if(r >= (int)sizeof(PktFire))         { PktFire f; memcpy(&f, buf, sizeof(f)); ev->OnFire(f); } break;
            case PKT_PICKUP_ADD:    if(r >= (int)sizeof(PktPickupAdd))    { PktPickupAdd a; memcpy(&a, buf, sizeof(a)); ev->OnPickupAdd(a); } break;
            case PKT_PERMS:         if(r >= 2)                            { PktPerms m; memset(&m, 0, sizeof(m)); memcpy(&m, buf, r < (int)sizeof(m) ? (size_t)r : sizeof(m)); ev->OnPerms(m); } break;   // 3.02: 2 bytes (old) or 6
            case PKT_PAIR:          if(r >= (int)sizeof(PktPair))         { PktPair m; memcpy(&m, buf, sizeof(m)); ev->OnPair(m); } break;
            case PKT_SHOT:
                if(r >= MP_PKT_SHOT_HDR + (int)sizeof(ShotEntry))
                {
                    PktShot m; memset(&m, 0, sizeof(m));
                    memcpy(&m, buf, r < (int)sizeof(m) ? (size_t)r : sizeof(m));
                    int fit = (r - MP_PKT_SHOT_HDR) / (int)sizeof(ShotEntry);
                    if(m.count > fit) m.count = (uint8_t)fit;
                    if(m.count > MP_SHOT_MAX) m.count = MP_SHOT_MAX;
                    ev->OnShot(m);
                }
                break;
            case PKT_VEH_STATE:     if(r >= (int)sizeof(PktVehState))     { PktVehState m; memcpy(&m, buf, sizeof(m)); ev->OnVehState(m); } break;
            case PKT_MISSION_MARKERS:
                if(r >= MP_PKT_MM_HDR)
                {
                    PktMissionMarkers m; memset(&m, 0, sizeof(m));
                    memcpy(&m, buf, r < (int)sizeof(m) ? (size_t)r : sizeof(m));
                    int fit = (r - MP_PKT_MM_HDR) / (int)sizeof(MissionMarker);
                    if(m.count > fit) m.count = (uint8_t)fit;
                    if(m.count > MP_MISSION_MARKERS_MAX) m.count = MP_MISSION_MARKERS_MAX;
                    ev->OnMissionMarkers(m);
                }
                break;
            case PKT_NPC:           { static PktNpc m; if(MP_DecodeNpc(buf, r, m)) ev->OnNpc(m); } break;   // 2.18
            case PKT_MW3_STATE: case PKT_MW3_PLAYERS: case PKT_MW3_ME: case PKT_MW3_EVENT: case PKT_MW3_CARD: ev->OnMw3(buf, r); break;   // 3.24: + CARD   // 3.23
            case PKT_DZ_ME: case PKT_DZ_INV: case PKT_DZ_LOOT: case PKT_DZ_EVENT: case PKT_DZ_LIST: case PKT_DZ_BASE: case PKT_DZ_MAP: ev->OnDz(buf, r); break;   // 3.58: Project Day Z
            case PKT_CG_ENT: case PKT_CG_ME: case PKT_CG_ACT: ev->OnCg(buf, r); break;
            case PKT_LG: ev->OnLg(buf, r); break;
            case PKT_HOST_MAP: ev->OnHostMap(buf, r); break;   // 4.13.15
            case PKT_VCMP: ev->OnVcmp(buf, r); break;          // 4.13.40
            case PKT_NOTIFY: ev->OnNotify(buf, r); break;      // 5.00.07
            case PKT_COOP: ev->OnCoop(buf, r); break;          // 4.13.15       // 4.13.4: Rocket League (was San Andreas Online League)
            case PKT_SAMP: ev->OnSamp(buf, r); break;   // 4.11   // 4.09: CGRP systems
            case PKT_RP_ME: case PKT_RP_PLAYERS: case PKT_RP_STATE: case PKT_RP_EVENT: case PKT_RP_CARD: case PKT_RP_INV: case PKT_RP_DROPS: case PKT_RP_FAC: case PKT_RP_PFAC: ev->OnRp(buf, r); break;   // 3.25: Mega Vil Futuristic
            case PKT_BCW_STATE: case PKT_BCW_ROLL: case PKT_BCW_SCORE: case PKT_BCW_EVENT: ev->OnBcw(buf, r); break;   // 3.04
            case PKT_AUTH:     ev->OnAuth(buf, r); break;   // 3.21.6: login system
            case PKT_MISSION_NPC:   { static PktNpc m; if(MP_DecodeNpc(buf, r, m)) ev->OnMissionNpc(m); } break;   // 3.02
            case PKT_NPC_HIT:       if(r >= (int)sizeof(PktNpcHit))       { PktNpcHit m; memcpy(&m, buf, sizeof(m)); ev->OnNpcHit(m); } break;
            case PKT_NPC_CLAIM:     if(r >= (int)sizeof(PktNpcClaim))     { PktNpcClaim m; memcpy(&m, buf, sizeof(m)); ev->OnNpcClaim(m); } break;
            case PKT_PLAYER_INFO:   if(r >= (int)sizeof(PktPlayerInfo))   { PktPlayerInfo m; memcpy(&m, buf, sizeof(m)); ev->OnPlayerInfo(m); } break;   // 2.19
            case PKT_JACK:          if(r >= (int)sizeof(PktJack))         { PktJack m; memcpy(&m, buf, sizeof(m)); ev->OnJack(m); } break;
            case PKT_PICKUP_REMOVE: if(r >= (int)sizeof(PktPickupRemove)) { PktPickupRemove m; memcpy(&m, buf, sizeof(m)); ev->OnPickupRemove(m); } break;
            case PKT_CHAT:         if(r >= (int)sizeof(PktChat))        { ((PktChat*)buf)->text[MP_CHAT_LEN-1] = 0; ev->OnChat(*(PktChat*)buf); } break;
            case PKT_DEATH:        if(r >= (int)sizeof(PktDeath))       ev->OnDeath(*(PktDeath*)buf);             break;
            case PKT_DAMAGE:       if(r >= (int)sizeof(PktDamage))      ev->OnDamage(*(PktDamage*)buf);           break;
            case PKT_SERVER_MSG:   if(r >= (int)sizeof(PktServerMsg))   { ((PktServerMsg*)buf)->text[MP_CHAT_LEN-1] = 0; ev->OnServerMessage(*(PktServerMsg*)buf); } break;
            case PKT_PAUSE:        if(r >= (int)sizeof(PktPause))       ev->OnPause(*(PktPause*)buf);             break;
            case PKT_STATUS:       if(r >= (int)sizeof(PktStatus))      { ((PktStatus*)buf)->mission[7] = 0; ev->OnStatus(*(PktStatus*)buf); } break;
            case PKT_WORLD:
                if(r >= MP_PKT_WORLD_V1_SIZE)
                {
                    PktWorld w; memset(&w, 0, sizeof(w));
                    memcpy(&w, buf, r < (int)sizeof(w) ? (size_t)r : sizeof(w));
                    if(r < (int)sizeof(w)) { w.mode = WORLD_FORCED; w.absMinute = (uint32_t)(w.hour * 60 + w.minute); }   // old server
                    ev->OnWorld(w);
                }
                break;
            case PKT_SET_COLOR:    if(r >= (int)sizeof(PktSetColor))    ev->OnSetColor(*(PktSetColor*)buf);       break;
            case PKT_VOICE:        if(r >= (int)sizeof(PktVoiceHdr)) { PktVoiceHdr h; memcpy(&h, buf, sizeof(h)); if(h.len && (int)sizeof(h) + h.len <= r) ev->OnVoice(h.id, h.seq, h.flags, buf + sizeof(h), h.len); } break;   // 3.11
            case PKT_CLOTHES:      if(r >= (int)sizeof(PktClothes))     { PktClothes c; memcpy(&c, buf, sizeof(c)); ev->OnClothes(c); } break;   // 3.10
            case PKT_PONG:
                if(r >= (int)sizeof(PktPing))
                {
                    // 2.17: the pong is read once per game frame, so a busy frame (more avatars on
                    // screen = more work) used to be counted as network ping. Use the time the
                    // kernel received it instead, and smooth the value.
                    // 5.02.99: "now" was taken once at the top of Poll(); after a few hundred syncs were handled
                    // in this call it is already old, and "old now - kernel lateness (measured against the clock
                    // right now)" made the ping read LOWER than the real round trip. Both sides are read fresh here.
                    uint32_t sent; memcpy(&sent, buf + 1, 4);
                    uint32_t arrived = (uint32_t)MP_NowMs();
                    struct timeval tv;
                    if(ioctl(m_Sock, SIOCGSTAMP, &tv) == 0)
                    {
                        struct timeval nowTv; gettimeofday(&nowTv, nullptr);
                        int64_t lateUs = ((int64_t)nowTv.tv_sec - tv.tv_sec) * 1000000 + ((int64_t)nowTv.tv_usec - tv.tv_usec);
                        if(lateUs > 0 && lateUs < 2000000) arrived -= (uint32_t)((lateUs + 500) / 1000);
                    }
                    int rtt = (int)(arrived - sent);
                    if(rtt < 0) rtt = 0;
                    if(rtt < 60000)
                    {
                        // 5.02.99: real ping. The old average fell fast and rose slowly (0.5 down, 0.25 up), so a
                        // link that really went from 40 to 120 ms showed ~60 for seconds: the number looked better
                        // than the link. Now it is the median of the last 5 measured round trips - always one real
                        // sample (no made-up value between samples), and one slow frame still is no spike.
                        m_RttWin[m_nRttN % 5] = rtt; ++m_nRttN;
                        m_nPing = MedianRtt();
                        m_fPingAvg = (float)m_nPing;
                        TrackPong(sent, rtt);   // 4.05.8
                    }
                    m_nLastPong = now;
                    // 5.02.73: auto reconnect. The server answers pings from any address, so a phone whose NAT /
                    // relay port changed still saw pongs and a "good" link, while the server dropped all its game
                    // packets (unknown address): everybody read "{name} is reconnecting to the server..." and saw
                    // the player frozen until the 5 min drop. Now the pong says so and the phone re-attaches to
                    // its own slot at once (rebind = same id, same session, nothing on the screen changes).
                    if(r >= (int)sizeof(PktPong2) && m_eState == NET_CONNECTED && m_nServerBuild >= MP_PONG_KNOWN_BUILD)
                    {
                        if(buf[offsetof(PktPong2, known)]) m_nUnknownPongs = 0;
                        else if(++m_nUnknownPongs >= 2 && now - m_nLastRebind > 1000)
                        {
                            SendJoin(MP_JOIN_REBIND); m_nLastRebind = now;
                            if(m_nUnknownPongs >= 5 && m_nAutoReN < 2) AutoReconnect(now, "the server does not know this address");   // 5.02.84: then a real rejoin (Poll)
                        }
                    }
                }
                break;
        }
        if(m_Sock < 0) return;
    }

    if(m_eState == NET_CONNECTING)
    {
        // 5.02.80: a relayed join (internet server) may first need the lobby link to move to a far broker (EU / NA /
        // Oceania / public); the 10 s only count while that link is up, never more than 30 s in all
        if(m_bRelayJoin && !m_bGotReply && !Online::IsConnected()) m_nConnectStart += std::min<uint64_t>(now - m_nConnTickAt, 1000);
        m_nConnTickAt = now;
        if(now - m_nConnectStart > CONNECT_TIMEOUT_MS || now - m_nConnectFirst > CONNECT_HARD_MS) { Disconnect(false); ev->OnConnectFailed(); return; }
        // 3.11: direct UDP got no answer (UDP blocked on this network?) -> use the relay from now on
        if(m_bDirect && !m_bGotReply && m_nFallbackVia && now - m_nConnectStart > 2500)
        {
            std::lock_guard<std::mutex> lk(m_SockMutex);
            memset(&m_Server, 0, sizeof(m_Server));
            m_Server.sin_family = AF_INET;
            m_Server.sin_addr.s_addr = htonl(0x7F000001u);
            m_Server.sin_port = htons(m_nFallbackVia);
            m_bDirect = false; m_bDirectFellBack = true;
            m_nLastJoinSend = 0;
        }
        if(now - m_nLastJoinSend > JOIN_RETRY_MS) SendJoin();
    }
    else if(m_eState == NET_CONNECTED)
    {
        if(now - m_nLastPing > PING_INTERVAL_MS)
        {
            PktPing p; p.type = PKT_PING; p.time = (uint32_t)MP_NowMs();   // 5.02.99: the send time, not the start of Poll()
            Send(&p, sizeof(p));
            m_nLastPing = now;
            TrackPingSent(p.time);   // 4.05.8
            UpdateLinkQuality(now);
        }
        // 3.39: nothing from the server for 5 s (Wi-Fi <-> mobile data switch, NAT mapping gone, a stalled
        // relay): say "same session" again on the current path, and after 9 s move a direct link to the
        // relay. The server keeps the slot, the id and the login - no "(Timeout)" for a network hiccup.
        const uint64_t quiet = now - m_nLastRecv;
        // 4.05.8: the phone changed networks (Wi-Fi <-> mobile data): say "same session" on the new path
        // right away (and again every 1 s while the server is quiet) instead of freezing for 5 s first
        const uint32_t ng = Online::NetGeneration();
        if(ng != m_nNetGenSeen) { m_nNetGenSeen = ng; m_nNetChangedMs = now; if(m_nServerBuild >= 33900) { SendJoin(MP_JOIN_REBIND); m_nLastRebind = now; } }
        const bool netNew = m_nNetChangedMs && now - m_nNetChangedMs < 15000;
        if(netNew && quiet > 800 && m_nServerBuild >= 33900 && now - m_nLastRebind > 1000) { SendJoin(MP_JOIN_REBIND); m_nLastRebind = now; }
        if(quiet > 5000 && m_nServerBuild >= 33900 && now - m_nLastRebind > 2000)
        {
            const uint32_t sa = ntohl(m_Server.sin_addr.s_addr);
            const bool lanSrv = (sa >> 24) == 10 || (sa >> 20) == 0xAC1 || (sa >> 16) == 0xC0A8;   // 3.58: hotspot / Wi-Fi: stay direct
            if(quiet > 9000 && m_bDirect && m_nFallbackVia && !lanSrv)
            {
                std::lock_guard<std::mutex> lk(m_SockMutex);
                memset(&m_Server, 0, sizeof(m_Server));
                m_Server.sin_family = AF_INET;
                m_Server.sin_addr.s_addr = htonl(0x7F000001u);
                m_Server.sin_port = htons(m_nFallbackVia);
                m_bDirect = false; m_bDirectFellBack = true;
            }
            SendJoin(MP_JOIN_REBIND);
            m_nLastRebind = now;
        }
        // 5.02.73: auto reconnect (the "bot" in the background): the link is stuck although the phone's internet
        // is fine - nothing from the server for 12 s, or packets come but no pong for 12 s (our side does not
        // arrive) - then a fresh socket (new NAT mapping) re-attaches to the same slot, every 10 s until it works.
        // The world, the players, the textdraws and the logo stay as they are; no welcome, no rules, no spawn.
        if(m_nServerBuild >= 33900 && now - m_nLastAutoRe > 10000 && now - m_nConnectStart > 15000)
        {
            const bool noPong = m_nLastPong && now - m_nLastPong > 12000;
            if(quiet > 12000) AutoReconnect(now, "no packets from the server");
            else if(noPong) AutoReconnect(now, "no pong from the server");
        }
        // 5.02.80: it came back. 5.02.84: only when the server knows us again - pongs alone (they are answered from any
        // address) kept resetting this, so a stuck link re-attached forever and never rejoined (ping "-" in the list)
        if(quiet < 3000 && m_nAutoReN && m_nUnknownPongs == 0 && m_nLastPong && now - m_nLastPong < 3000) m_nAutoReN = 0;
        // 5.02.84: auto reconnect = rejoin. Two re-attaches on a fresh socket did not help: leave for real and join
        // again (the same thing a player does by hand: Disconnect, then Join - which always fixed it)
        if(m_nServerBuild >= 33900 && m_nAutoReN >= 2 && now - m_nLastAutoRe > 8000)
        {
            const bool noPong2 = m_nLastPong && now - m_nLastPong > 12000;
            if(quiet > 12000 || noPong2 || m_nUnknownPongs >= 5) { m_bReconnecting = false; m_nAutoReN = 0; Disconnect(true); ev->OnAutoRejoin(); return; }
        }
        // 5.02.80: re-attaching to a server that forgot us (restart, other region host) never ends; after 6 tries and
        // 70 s of silence the client leaves and the normal rejoin / takeover (OnLostServer) runs instead
        if(m_nAutoReN >= 6 && quiet > AUTORE_GIVEUP_MS) { m_bReconnecting = false; m_nAutoReN = 0; Disconnect(false); ev->OnAutoRejoin(); return; }
        // 4.13.22: no "Lost connection (Timeout)" any more: keep the session and keep trying (the server keeps
        // the slot, the gamemode and the world for MP_RECONNECT_GRACE_MS too); give up only after that
        if(quiet > MP_TIMEOUT_MS && m_nServerBuild >= 33900 && quiet <= MP_RECONNECT_GRACE_MS)
        {
            if(!m_bReconnecting) { m_bReconnecting = true; m_nReconnSince = now; }
        }
        else if(quiet > MP_TIMEOUT_MS) { m_bReconnecting = false; Disconnect(false); ev->OnLostConnection(); }
    }
}
