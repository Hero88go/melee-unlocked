// SPDX-License-Identifier: GPL-2.0-or-later
#include <TargetConditionals.h>
#include "PeerCapabilities.inc"
#include "SlippiSearch.h"
#include "DirectGame.h"
#include "../App/MobileHost.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <unistd.h>
#include <nlohmann/json.hpp>

using namespace slippi;
using json=nlohmann::json;
namespace {
struct Socket {
    int fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    ~Socket() { if(fd>=0) close(fd); }
};

std::string endpoint(uint32_t ip,uint16_t port) {
    char address[INET_ADDRSTRLEN]{};
    if(!port || !ip || !inet_ntop(AF_INET,&ip,address,sizeof address)) return {};
    return std::string(address)+":"+std::to_string(port);
}

// Discover the mapped address from the same local port the game will use.
mm_service::StunObservation observe(const char *host,const char *service,uint16_t port,std::string &lan) {
    mm_service::StunObservation answer{};
    Socket sock;
    if(sock.fd<0) return answer;
    sockaddr_in local{};
    local.sin_family=AF_INET;
    local.sin_port=htons(port);
    if(bind(sock.fd,(sockaddr*)&local,sizeof local)) return answer;
    addrinfo hints{},*list=nullptr;
    hints.ai_family=AF_INET;
    hints.ai_socktype=SOCK_DGRAM;
    if(getaddrinfo(host,service,&hints,&list)) return answer;
    int status=connect(sock.fd,list->ai_addr,list->ai_addrlen);
    freeaddrinfo(list);
    if(status) return answer;
    socklen_t len=sizeof local;
    if(!getsockname(sock.fd,(sockaddr*)&local,&len)) lan=endpoint(local.sin_addr.s_addr,port);
    uint8_t request[mm_service::kStunRequestLen],reply[2048];
    mm_service::stun_build_request(request);
    if(send(sock.fd,request,sizeof request,0)!=sizeof request) return answer;
    pollfd waiter{sock.fd,POLLIN,0};
    if(poll(&waiter,1,1200)>0) {
        auto count=recv(sock.fd,reply,sizeof reply,MSG_DONTWAIT);
        if(count>0) mm_service::stun_parse_response(request,reply,count,&answer);
    }
    return answer;
}

thread_local std::unique_ptr<NetplayClient> client;
thread_local std::unique_ptr<mu_ios::DirectGame> game;
}

extern "C" const char *mu_ios_routes(uint16_t port) {
    thread_local std::string routes;
    try {
        std::string lan;
        auto first=observe("stun.l.google.com","19302",port,lan);
        auto next=observe("stun.cloudflare.com","3478",port,lan);
        if(!first.answered) std::swap(first,next);
        routes=json{{"lan",lan},{"ext",endpoint(first.ip_be,first.port)},{"second",endpoint(next.ip_be,next.port)}}.dump();
        return routes.c_str();
    } catch(...) { return nullptr; }
}

void start_private_match(const char* config,bool (*cancelled)()) {
    using namespace std::chrono;
    const json cfg=json::parse(config);
    const auto port=cfg.at("port").get<uint16_t>();
    const auto code=cfg.at("code").get<std::string>();
    if(!port || code.empty() || cancelled()) throw std::runtime_error("Invalid match settings.");
    int seat=0;
    if(cfg.at("service")=="Slippi") {
        mu_ios::SlippiSearch::Options options;
        options.port=port;
        options.lan=cfg.at("lan");
        options.verifiedVersion=cfg.at("version");
        for(auto c:code) {
            if(c=='#') options.opponent.insert(options.opponent.end(),{0x81,0x94});
            else options.opponent.push_back(uint8_t(c));
        }
        int i=0;
        for(const char* key:{"ext","second"}) {
            ENetAddress addr{};
            if(public_endpoint(cfg.at(key).get<std::string>(),addr))
                options.observations[i++]={true,addr.host,addr.port};
        }
        mu_ios::SlippiSearch search(options);
        auto deadline=steady_clock::now()+seconds(90);
        while(search.state()!=mm_service::State::Matched) {
            if(search.state()==mm_service::State::Failed) throw std::runtime_error("Slippi couldn’t pair the players. Check the imported account and both codes.");
            if(cancelled() || steady_clock::now()>=deadline) {
                search.cancel();
                throw std::runtime_error("Direct search ended.");
            }
            std::this_thread::sleep_for(milliseconds(50));
        }
        Matchmaking::ParsedTicket ticket;
        client=search.connect(ticket);
        seat=ticket.local_player_index;
        if(!client || ticket.players.size()!=2) throw std::runtime_error("Expected one opponent.");
    } else if(cfg.at("service")=="YouGame") {
        seat=cfg.at("seat");
        ENetAddress remote{};
        std::string route=cfg.at("peer");
        if((seat!=0 && seat!=1) || !public_endpoint(route,remote) || remote.port<1024 ||
            !enet_ready()) throw std::runtime_error("Invalid YouGame peer.");
        const auto ip=ntohl(remote.host);
        if((ip>>24)==127 || (ip>>24)==0 || (ip>>16)==0xa9fe || (ip>>24)>=224)
            throw std::runtime_error("Unusable YouGame address.");
        client=std::make_unique<NetplayClient>(std::vector<std::string>{route.substr(0,route.find(':'))},
            std::vector<uint16_t>{remote.port},1,port,seat==0,seat,true);
#if defined(MU_SIM_TESTS) && TARGET_OS_SIMULATOR
    } else if (cfg.at("service")=="Simulator" && port==48231 && enet_ready()) {
        client=std::make_unique<NetplayClient>(std::vector<std::string>{"127.0.0.1"},
            std::vector<uint16_t>{48232},1,48231,true,0,true);
#endif
    } else throw std::runtime_error("Choose a service.");
    game=std::make_unique<mu_ios::DirectGame>(*client,seat);
    game->menus=true;
    game->prepare(0,arc4random(),cancelled);
#if defined(MU_SIM_TESTS) && TARGET_OS_SIMULATOR
    if(cfg.at("service")=="Simulator") game->seconds=8;
#endif
    game->install();
}
int close_private_match() {
    int result=-1;
    if(game && game->finished) {
        result=game->disconnected ? -2 : game->winner==game->seat ? 1 : game->winner<=1 ? 0 : 2;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    game.reset();
    client.reset();
    return result;
}
