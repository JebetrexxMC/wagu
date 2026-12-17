#pragma once
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>
#include <mutex>
#include <utility>
#include "protocol.h"
class MPServer {
public:
    struct BridgePeer { int slot; char name[MP_NAME_LEN]; uint16_t skin; bool hasSync; SyncData d; bool hasAnim; AnimSync anim; };
    struct PhoneHook { virtual void OnPhonePkt(int slot, const uint8_t* data, int len) = 0; virtual ~PhoneHook() {} };
    std::mutex m; int next = 10;
    std::vector<std::pair<int,std::string>> chatIn, chatOut, adds;
    void BridgeEnable(bool) {}
    void SetPhoneHook(PhoneHook*) {}
    void SetGhostFullSync(bool) {}
    int BridgeAdd(const char* name, uint32_t, uint16_t, const char* tag) { std::lock_guard<std::mutex> l(m); adds.push_back({next, std::string(name)+tag}); return next++; }
    void BridgeSync(int, const SyncData&, const SyncExt* = nullptr) {}
    void BridgeChat(int slot, const char* t) { std::lock_guard<std::mutex> l(m); chatIn.push_back({slot, t}); }
    void BridgeRemove(int) {}
    void BridgePeers(std::vector<BridgePeer>& out) { BridgePeer p{}; p.slot = 0; p.hasSync = true; p.d.health = 100; p.d.pos[2] = 3; out.push_back(p); }
    void BridgeTakeChat(std::vector<std::pair<int,std::string>>& out) { std::lock_guard<std::mutex> l(m); out.swap(chatOut); }
    void GateDamage(int, int, uint8_t, float) {}
    void GateDeath(int, int, uint8_t) {}
};
