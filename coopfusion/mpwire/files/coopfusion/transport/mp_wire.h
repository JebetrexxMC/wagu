// MP Wire 1 - crossplay link between CoopFusion32 (libCoopFusion.so) and MP (libMP.so).
//
// libMP already joins CoopFusion32 servers as a normal co-op player (JOIN / INPUT / PLAYER / SHOTX ...).
// MP Wire adds a few extra lines on the same TCP connection so both mods know about each other and can chat:
//
//   client -> server   WIRE|1|<brand>|<version>        "I speak MP Wire 1" (brand: CF = CoopFusion32, MP = libMP)
//   server -> client   WIRE|1|<brand>|<version>        answer to the sender: the link is on
//   server -> clients  WIRE_PEER|<id>|<brand>          player <id> plays with <brand> (sent to everybody,
//                                                      and to a new player for everybody already wired)
//   client -> server   CHAT|<text>                     a chat line (max 120 chars, no '|', no line breaks)
//   server -> clients  CHAT|<id>|<name>|<brand>|<text> relayed to everybody except the sender
//
// Everything is additive: a stock CoopFusion32 build, a stock server and an older libMP ignore lines they do
// not know, so mixed versions still play together (just without chat / tags).
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace MpWire {

constexpr int kVersion = 1;
constexpr const char* kBrandCoopFusion = "CF";
constexpr const char* kBrandMP = "MP";
constexpr const char* kCoopFusionVersion = "CoopFusion32";
constexpr size_t kMaxChat = 120;
constexpr size_t kMaxName = 14;
constexpr uint64_t kChatMinGapMs = 400;   // server side: one chat line per 400 ms per player

uint64_t NowMs();
// printable ASCII only, '|' and control characters become '_', cut to `max`
std::string Clean(const std::string& s, size_t max);
// a brand is 1..8 letters / digits, upper case ("CF", "MP")
std::string CleanBrand(const std::string& s);

std::string HelloLine(const char* brand = kBrandCoopFusion, const char* version = kCoopFusionVersion);
std::string ChatSendLine(const std::string& text);   // "" when the text is empty after cleaning
std::string PeerLine(uint16_t id, const std::string& brand);
std::string ChatRelayLine(uint16_t id, const std::string& name, const std::string& brand, const std::string& text);

struct Chat {
    uint16_t id = 0;
    std::string name, brand, text;
    uint64_t atMs = 0;
};

// The client side of the link (one per CoopClient). Thread safe.
class Link {
public:
    void Reset();
    // Feed every line the server sends. Returns true when the line was an MP Wire line (then it needs no
    // other handling). REMOVE|<id> is watched (the brand of that id is forgotten) but returns false.
    bool OnLine(const std::string& line, uint16_t localId);

    bool Wired() const;                          // the server answered WIRE
    std::string ServerBrand() const;
    std::string PeerBrand(uint16_t id) const;    // "" = not wired (a stock CoopFusion32 player)
    bool IsMpPlayer(uint16_t id) const { return PeerBrand(id) == kBrandMP; }
    int CountBrand(const char* brand) const;

    std::vector<Chat> DrainChats();                                       // new lines since the last call
    std::vector<Chat> Recent(uint64_t nowMs, uint64_t keepMs, size_t max) const;   // for a HUD feed
    void AddLocal(const Chat& c);                                         // show our own line in the feed

private:
    mutable std::mutex m_mutex;
    bool m_wired = false;
    std::string m_serverBrand;
    std::unordered_map<uint16_t, std::string> m_brands;
    std::vector<Chat> m_inbox;
    std::vector<Chat> m_feed;
};

}  // namespace MpWire
