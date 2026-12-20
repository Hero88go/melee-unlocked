// Test host only. Exercise the unmodified NetplayClient without desktop UI,
// voice, extensions or a signed-in account. Never linked into the application.
#ifndef MU_TEST_ENGINE
#define MU_STANDALONE_PEER
#endif
#include "../Engine/PeerCapabilities.inc"
// No access to a real Keychain in the standalone network harness.
#include "../Engine/SlippiGrant.h"
#include "slippi_net.h"
#include <cstring>
#include <stdexcept>
static const char *fixture = "";
extern "C" int32_t mu_ios_read_slippi_profile(uint8_t *out, int32_t capacity) {
    auto count = std::strlen(fixture);
    if (count > size_t(capacity)) return 0;
    std::memcpy(out, fixture, count);
    return int32_t(count);
}
void testMobileGrant() {
    using slippi::User;
    if (User::GrantedSlippiUser("")) throw std::runtime_error("missing grant accepted");
    fixture = R"({"uid":"fixture","connectCode":"ONE#1"})";
    if (User::GrantedSlippiUser("")) throw std::runtime_error("incomplete grant accepted");
    fixture = R"({"uid":"fixture","connectCode":"ONE#1","playKey":"test-only"})";
    auto account = User::GrantedSlippiUser("");
    if (!account || account->GetUserInfo().connect_code != "ONE#1")
        throw std::runtime_error("grant handoff failed");
    fixture = R"({"uid":"second","connectCode":"TWO#2","playKey":"second-only"})";
    if (!account->AttemptLogin() || account->GetUserInfo().uid != "second" ||
        account->GetUserInfo().play_key != "second-only")
        throw std::runtime_error("stale mobile user");
    fixture = "";
    if (account->AttemptLogin() || account->IsLoggedIn() || !account->GetUserInfo().play_key.empty())
        throw std::runtime_error("removed grant retained");
    std::puts("PASS: Slippi grant import, replacement and removal in native User");
}

#ifdef MU_TEST_LOOPBACK
#include "../Engine/SlippiSearch.h"
#include "../Engine/PeerInputs.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <poll.h>
#include <unistd.h>
#include <nlohmann/json.hpp>
namespace {
using namespace slippi::mm_service;
#include "../../tests/slippi_loopback.inc"
}
// With a seat supplied, a single simulator process owns that peer through gameplay.
std::unique_ptr<slippi::NetplayClient> mobilePair(uint16_t base, int seat, uint16_t roomPeer=0) {
    using namespace slippi;
    using json = nlohmann::json;
    FakeService server;
    Conn connections[2];
    mu_ios::SlippiSearch::Options options;
    options.verifiedVersion = SLIPPI_SEMVER;
    options.localServicePort = server.port();
    options.opponent = {'P','E','E','R',0x81,0x94,'1'};
    auto require=[](bool ok, const char *message) { if (!ok) throw std::runtime_error(message); };
    auto wait=[&](auto ready) {
        for(int i=0; i<5000; ++i) {
            if (ready()) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        throw std::runtime_error("loopback matchmaking timeout");
    };
    const char *grants[] = {
        R"({"uid":"p0","connectCode":"PEER#0","playKey":"fixture0"})",
        R"({"uid":"p1","connectCode":"PEER#1","playKey":"fixture1"})"
    };
    std::unique_ptr<mu_ios::SlippiSearch> searches[2];
    std::unique_ptr<NetplayClient> clients[2];
    Matchmaking::ParsedTicket tickets[2];
    if (roomPeer) {
        require(seat>=0 && seat<2 && enet_ready(),"invalid room seat");
        clients[seat]=std::make_unique<NetplayClient>(std::vector<std::string>{"127.0.0.1"},
            std::vector<uint16_t>{roomPeer},1,base,seat==0,seat,true);
    } else {
        for(int i=0; i<2; ++i) {
            if (seat>=0 && seat!=i) continue;
            fixture = grants[i];
            options.port = base+i;
            options.opponent.back() = uint8_t('1'-i);
            searches[i] = std::make_unique<mu_ios::SlippiSearch>(options);
            auto& c=connections[i];
            std::string wire;
            require(server.accept_one(&c,5000) && c.read_text(&wire,5000), "no mobile join");
            auto message = json::parse(wire);
            require(message["user"]["uid"] == "p"+std::to_string(i) &&
                    message["user"]["playKey"] == "fixture"+std::to_string(i) &&
                    message["search"]["mode"] == 2 && message["port"] == base+i &&
                    message["search"]["connectCode"] == options.opponent, "wrong grant or search");
            require(c.send_text(R"({"type":"joined","ticketId":"test","token":"fixture"})"), "join acknowledgement");
            wait([&]{return searches[i]->state() == State::Queued;});
        }
        for(int i=0; i<2; ++i) {
            if (seat>=0 && seat!=i) continue;
            fixture = grants[i];
            json match={{"type","match"},{"matchId","mode.direct-fixture"},{"isHost",i==0}};
            for(int j=0; j<2; ++j) {
                auto endpoint = "127.0.0.1:"+std::to_string(base+j);
                match["players"].push_back({{"uid","p"+std::to_string(j)},{"port",j+1},
                  {"isLocalPlayer",i==j},{"ipAddress",endpoint},{"ipAddressLan",endpoint}});
            }
            require(connections[i].send_text(match.dump()),"match delivery");
            wait([&]{return searches[i]->state()==State::Matched;});
            clients[i]=searches[i]->connect(tickets[i]);
            require(clients[i] && tickets[i].local_player_index==i, "wrong local seat");
        }
    }
    fixture="";
    if (seat>=0) return std::move(clients[seat]);
    for(auto& peer:clients) if (peer) wait([&]{return peer->GetSlippiConnectStatus()==NetplayClient::ConnectStatus::CONNECTED;});
    for(int i=0; i<2; ++i) {
        if (seat>=0 && seat!=i) continue;
        PlayerSelections selection{};
        selection.player_idx=i;
        selection.character_id=1+i;
        selection.stage_id=31;
        selection.is_stage_selected=selection.is_character_selected=true;
        clients[i]->SetMatchSelections(selection);
    }
    for(auto& c:clients) if (c) wait([&]{return c->GetMatchInfo().remote[0].is_character_selected;});
    for(auto& c:clients) if (c) c->StartSlippiGame();
    for(int f=1; f<=120; ++f) {
        for(int i=0; i<2; ++i) {
            uint8_t tx[36]{};
            tx[3]=uint8_t(f);
            tx[7]=uint8_t(std::max(0,f-6));
            tx[13]=uint8_t(1+i);
            tx[15]=uint8_t(f);
            std::vector<uint8_t> reply;
            require(mu_ios::exchange(*clients[i],tx,(f % 2 ? 27 : 36),reply) && reply.size()==559 && reply[0]==1, "game exchange");
        }
        for(int i=0; i<2; ++i) wait([&]{
            auto p=clients[i]->GetSlippiRemotePad(0,7);
            return p->latest_frame==f && p->data.size()>=3 && p->data[0]==2-i && p->data[2]==f;
        });
    }
    std::puts("PASS: two synthetic grants -> loopback Direct queue -> tickets -> ENet -> selections -> 120 bidirectional input frames");
    return {};
}
void testMobileSearch(uint16_t base) { mobilePair(base,-1); }
#endif
