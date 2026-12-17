// MP Wire 1 - see mp_wire.h
#include "mp_wire.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace MpWire {
namespace {
std::vector<std::string> Split(const std::string& s, size_t maxParts) {
    std::vector<std::string> f;
    size_t a = 0;
    for (;;) {
        if (f.size() + 1 == maxParts) { f.push_back(s.substr(a)); break; }   // the last field keeps the rest
        const size_t b = s.find('|', a);
        f.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return f;
}
bool ParseId(const std::string& s, uint16_t& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 10);
    if (!end || *end || v == 0 || v > 65535) return false;
    out = static_cast<uint16_t>(v);
    return true;
}
constexpr size_t kFeedMax = 32;
}

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::string Clean(const std::string& s, size_t max) {
    std::string o;
    o.reserve(std::min(s.size(), max));
    for (unsigned char c : s) {
        if (o.size() >= max) break;
        o += (c == '|' || c < 32 || c > 126) ? '_' : static_cast<char>(c);
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    size_t lead = 0;
    while (lead < o.size() && o[lead] == ' ') ++lead;
    return o.substr(lead);
}

std::string CleanBrand(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (o.size() >= 8) break;
        if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) o += static_cast<char>(c);
    }
    return o;
}

std::string HelloLine(const char* brand, const char* version) {
    return "WIRE|" + std::to_string(kVersion) + "|" + CleanBrand(brand ? brand : kBrandCoopFusion) + "|" +
           Clean(version ? version : "", 24) + "\n";
}

std::string ChatSendLine(const std::string& text) {
    const std::string t = Clean(text, kMaxChat);
    return t.empty() ? std::string() : "CHAT|" + t + "\n";
}

std::string PeerLine(uint16_t id, const std::string& brand) {
    return "WIRE_PEER|" + std::to_string(id) + "|" + CleanBrand(brand) + "\n";
}

std::string ChatRelayLine(uint16_t id, const std::string& name, const std::string& brand, const std::string& text) {
    const std::string t = Clean(text, kMaxChat);
    if (t.empty()) return std::string();
    std::string n = Clean(name, kMaxName);
    if (n.empty()) n = "Player";
    std::string b = CleanBrand(brand);
    if (b.empty()) b = kBrandCoopFusion;
    return "CHAT|" + std::to_string(id) + "|" + n + "|" + b + "|" + t + "\n";
}

void Link::Reset() {
    std::scoped_lock lock(m_mutex);
    m_wired = false;
    m_serverBrand.clear();
    m_brands.clear();
    m_inbox.clear();
}

bool Link::OnLine(const std::string& line, uint16_t localId) {
    if (line.rfind("WIRE|", 0) == 0) {
        const auto f = Split(line, 4);
        if (f.size() < 3 || std::atoi(f[1].c_str()) < 1) return true;
        std::scoped_lock lock(m_mutex);
        m_wired = true;
        m_serverBrand = CleanBrand(f[2]);
        return true;
    }
    if (line.rfind("WIRE_PEER|", 0) == 0) {
        const auto f = Split(line, 3);
        uint16_t id = 0;
        if (f.size() < 3 || !ParseId(f[1], id) || id == localId) return true;
        const std::string b = CleanBrand(f[2]);
        std::scoped_lock lock(m_mutex);
        if (b.empty()) m_brands.erase(id); else m_brands[id] = b;
        return true;
    }
    if (line.rfind("CHAT|", 0) == 0) {
        const auto f = Split(line, 5);   // CHAT|id|name|brand|text (the text may be anything but a line break)
        uint16_t id = 0;
        if (f.size() < 5 || !ParseId(f[1], id) || id == localId) return true;
        Chat c;
        c.id = id;
        c.name = Clean(f[2], kMaxName);
        c.brand = CleanBrand(f[3]);
        c.text = Clean(f[4], kMaxChat);
        c.atMs = NowMs();
        if (c.text.empty()) return true;
        std::scoped_lock lock(m_mutex);
        if (m_inbox.size() < 64) m_inbox.push_back(c);
        m_feed.push_back(std::move(c));
        if (m_feed.size() > kFeedMax) m_feed.erase(m_feed.begin(), m_feed.begin() + (m_feed.size() - kFeedMax));
        return true;
    }
    if (line.rfind("REMOVE|", 0) == 0) {
        uint16_t id = 0;
        if (ParseId(line.substr(7), id)) { std::scoped_lock lock(m_mutex); m_brands.erase(id); }
        return false;   // CoopClient still handles REMOVE itself
    }
    return false;
}

bool Link::Wired() const { std::scoped_lock lock(m_mutex); return m_wired; }
std::string Link::ServerBrand() const { std::scoped_lock lock(m_mutex); return m_serverBrand; }

std::string Link::PeerBrand(uint16_t id) const {
    std::scoped_lock lock(m_mutex);
    const auto it = m_brands.find(id);
    return it == m_brands.end() ? std::string() : it->second;
}

int Link::CountBrand(const char* brand) const {
    std::scoped_lock lock(m_mutex);
    int n = 0;
    for (const auto& kv : m_brands) if (kv.second == brand) ++n;
    return n;
}

std::vector<Chat> Link::DrainChats() {
    std::scoped_lock lock(m_mutex);
    auto out = std::move(m_inbox);
    m_inbox.clear();
    return out;
}

std::vector<Chat> Link::Recent(uint64_t nowMs, uint64_t keepMs, size_t max) const {
    std::scoped_lock lock(m_mutex);
    std::vector<Chat> out;
    for (auto it = m_feed.rbegin(); it != m_feed.rend() && out.size() < max; ++it)
        if (nowMs - it->atMs <= keepMs) out.push_back(*it);
    std::reverse(out.begin(), out.end());
    return out;
}

void Link::AddLocal(const Chat& c) {
    std::scoped_lock lock(m_mutex);
    m_feed.push_back(c);
    if (m_feed.size() > kFeedMax) m_feed.erase(m_feed.begin(), m_feed.begin() + (m_feed.size() - kFeedMax));
}

}  // namespace MpWire
