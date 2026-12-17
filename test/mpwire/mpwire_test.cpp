// 5.02.85: MP Wire 1 end-to-end test (coopfusion/mpwire). libMP's real CoopGate (with a fake MPServer) and the real
// CoopFusion32 CoopClient talk through a CoopFusion32 server.
// Build (from the repo root, CoopFusion32 source with coopfusion/mpwire/coopfusion-mpwire.patch applied in $CF):
//   mkdir -p /tmp/mpw/fake && cp src/net/coopgate.h src/net/coopgate.cpp /tmp/mpw/fake/ && cp test/mpwire/fake_server.h /tmp/mpw/fake/server.h
//   A=$CF/coopfusion; g++ -std=c++17 -O1 -pthread -w -DAML32 -DCOOPFUSION32 -Itest/mpwire/android_stub -I/tmp/mpw/fake -Isrc/net \
//     -I$A/transport -I$A -I$A/world test/mpwire/mpwire_test.cpp /tmp/mpw/fake/coopgate.cpp \
//     $A/transport/coop_client.cpp $A/transport/mp_wire.cpp $A/transport/embedded_server.cpp -o mpwire_test
// Run:
//   (cd $A/server && PORT=16767 node index.mjs &) ; ./mpwire_test 16767 1         # patched Node server
//   ./mpwire_test 16768 1 embedded                                               # patched Host LAN (EmbeddedServer)
//   ./mpwire_test 16769 0                                                        # stock server: no MP Wire, still plays
#include "coopgate.h"
#include "coop_client.h"
#include "embedded_server.h"
#include <cstdio>
#include <thread>
#include <chrono>
#include <cstdlib>
using namespace std::chrono_literals;
static int fails = 0;
#define CHECK(c, msg) do { bool _ok = (c); printf("%s  %s\n", _ok ? "PASS" : "FAIL", msg); if(!_ok) ++fails; } while(0)
static void pump(CoopFusionNet::CoopClient& c, int ms) { for(int i = 0; i < ms / 10; ++i) { c.Pump(); std::this_thread::sleep_for(10ms); } }
int main(int argc, char** argv) {
    int port = atoi(argv[1]); bool expectWire = atoi(argv[2]) != 0; bool embedded = argc > 3;
    EmbeddedServer es; if(embedded) { CHECK(es.Start((uint16_t)port), "embedded CoopFusion32 host started"); std::this_thread::sleep_for(200ms); }
    MPServer srv; CoopGate gate;
    CHECK(gate.Start(&srv, "127.0.0.1", (uint16_t)port, "PhoneGuy"), "libMP CoopGate started");
    CoopFusionNet::CoopClient cf; cf.Configure("127.0.0.1", port, "CfFriend");
    CHECK(cf.Connect(), "CoopFusion32 client connected");
    pump(cf, 1500);
    CHECK(gate.Joined(), "libMP joined the co-op server");
    CHECK(gate.Wired() == expectWire, expectWire ? "libMP: MP Wire on" : "libMP: no MP Wire on a stock server (as expected)");
    CHECK(cf.MpWired() == expectWire, expectWire ? "CoopFusion32: MP Wire on" : "CoopFusion32: no MP Wire (as expected)");
    if(expectWire) {
        CHECK(cf.MpPlayerCount() == 1, "CoopFusion32 sees 1 MP player (WIRE_PEER)");
        CHECK(gate.MpPlayers() == 0, "libMP sees 0 MP players (the friend is CF)");
    }
    { std::lock_guard<std::mutex> l(srv.m); srv.chatOut.push_back({0, "hello from MP | phone"}); }
    pump(cf, 600);
    auto chats = cf.DrainChats();
    if(expectWire) {
        CHECK(chats.size() == 1 && chats[0].brand == "MP" && chats[0].name == "PhoneGuy" && chats[0].text == "hello from MP _ phone", "MP phone chat -> CoopFusion32 (CHAT id|name|MP|text)");
        if(!chats.empty()) printf("      got: [%s] %s: %s\n", chats[0].brand.c_str(), chats[0].name.c_str(), chats[0].text.c_str());
    } else CHECK(chats.empty(), "no chat relayed on a stock server");
    cf.SendChat("hi from CoopFusion");
    pump(cf, 600);
    { std::lock_guard<std::mutex> l(srv.m);
      if(expectWire) {
        CHECK(srv.chatIn.size() == 1 && srv.chatIn[0].second == "hi from CoopFusion", "CoopFusion32 chat -> libMP (ghost says it on the phone)");
        if(!srv.chatIn.empty()) printf("      ghost slot %d says: %s\n", srv.chatIn[0].first, srv.chatIn[0].second.c_str());
      } else CHECK(srv.chatIn.empty(), "stock server: no chat reaches libMP");
      bool ghost = false; for(auto& a : srv.adds) if(a.second.find("CfFriend") == 0) ghost = true;
      CHECK(ghost, "CoopFusion32 player shows up as a ghost on the MP side");
    }
    auto players = cf.GetRemotePlayers();
    bool seesPhone = false; for(auto& p : players) if(std::string(p.name) == "PhoneGuy") seesPhone = true;
    CHECK(seesPhone, "CoopFusion32 sees the MP phone as a co-op player");
    cf.Disconnect(); gate.Stop(); if(embedded) es.Stop();
    printf("%s (%d failed)\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails ? 1 : 0;
}
void WeaponFileLog(const char*, ...) {}
