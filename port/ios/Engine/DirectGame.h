// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "PeerInputs.h"
#include "slippi_stage_pool.h"
#include "Rollback.h"
#include "../../runtime/mu_net/game_info.h"
#include "host_services.h"
#include <chrono>
#include <thread>

namespace mu_ios {
struct DirectGame {
    slippi::NetplayClient &peer;
    int seat;
    std::array<uint8_t,2> fighters{};
    uint32_t seed=0;
    uint32_t seconds=480;
    bool menus=false, started=false;
    uint16_t stage=31;
    uint32_t roll=0;
    std::array<uint8_t,2> colors{};
    int winner=-1;
    bool finished=false, disconnected=false;
    static inline thread_local DirectGame *current=nullptr;
    DirectGame(slippi::NetplayClient &client,int local):peer(client),seat(local) {}
    ~DirectGame() { if(current==this) current=nullptr; }

    template<typename Cancel>
    void prepare(uint8_t fighter,uint32_t contribution,Cancel cancelled) {
        using Status=slippi::NetplayClient::ConnectStatus;
        auto wait=[&](auto ready) {
            auto end=std::chrono::steady_clock::now()+std::chrono::seconds(25);
            while (!ready()) {
                auto state=peer.GetSlippiConnectStatus();
                if(cancelled()) throw std::runtime_error("Search cancelled.");
                if(state==Status::FAILED || state==Status::DISCONNECTED ||
                   std::chrono::steady_clock::now()>end)
                    throw std::runtime_error("Couldn’t connect. Both players need MU for iPhone and a network that supports UDP.");
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        };
        if (seat<0 || seat>1 || fighter>25 || peer.RemotePortCount()!=1)
            throw std::runtime_error("Expected a two-player match.");
        wait([&]{ return peer.GetSlippiConnectStatus()==Status::CONNECTED && peer.RemoteIsMobile(1-seat); });
        roll=contribution;
        if(menus) return;
        slippi::PlayerSelections local{};
        local.player_idx=seat;
        local.character_id=fighter;
        local.stage_id=31;
        local.is_character_selected=local.is_stage_selected=true;
        local.rng_offset=contribution;
        peer.SetMatchSelections(local);
        wait([&]{ return peer.GetMatchInfo().remote[0].is_character_selected; });
        auto other=peer.GetMatchInfo().remote[0];
        if (other.character_id>25 || other.stage_id!=31 || !other.is_stage_selected)
            throw std::runtime_error("The two phones have different match settings.");
        fighters[seat]=fighter;
        fighters[1-seat]=other.character_id;
        seed=contribution ^ other.rng_offset;
        peer.StartSlippiGame();
    }

    bool ingest(const slippi::PlayerSelections& pick, int index) {
        if (!pick.is_character_selected || pick.character_id>25 || pick.character_color>5) return false;
        if (index==0) {
            if(!pick.is_stage_selected || pick.stage_id<2 || pick.stage_id>32 || pick.stage_id==21) return false;
            stage=pick.stage_id;
        }
        fighters[index]=pick.character_id;
        colors[index]=pick.character_color;
        return true;
    }
    int32_t handle(uint8_t op,const uint8_t* data,uint32_t n,uint8_t* dst,uint32_t cap,uint32_t* size) {
        using namespace slippi::online;
        if(!size) return NATIVE_COMMAND_BOUNDS;
        *size=0;
        if(menus && op==CMD_GET_ONLINE_STATUS && dst && cap>=42) {
            std::memset(dst,0,42);
            dst[0]=1;
            std::memcpy(dst+1,"MOBILE",6);
            *size=42;
            return NATIVE_COMMAND_OK;
        }
        if(menus && op==CMD_SET_MATCH_SELECTIONS) {
            if(!command_payload_valid(op,data,n)) return NATIVE_COMMAND_BOUNDS;
            slippi::PlayerSelections pick{};
            pick.player_idx=seat;
            pick.character_id=data[1];
            pick.character_color=data[2];
            pick.is_character_selected=data[3]!=0;
            pick.stage_id=(uint16_t(data[4])<<8)|data[5];
            pick.is_stage_selected=data[6]==1;
            if(data[6]==3) { pick.stage_id=slippi::stage_pool::agreed_stage(roll,false); pick.is_stage_selected=true; }
            pick.rng_offset=roll;
            if (!ingest(pick,seat)) return NATIVE_COMMAND_BOUNDS;
            peer.SetMatchSelections(pick);
            return NATIVE_COMMAND_OK;
        }
        if(menus && op==CMD_CLEANUP_CONNECTION && n==1 && data) {
            if(data[0]!=1) return NATIVE_COMMAND_OK;
            disconnected=true;
            linux_host::request_stop();
            return NATIVE_COMMAND_OK;
        }
        if(menus && op==CMD_GET_NEW_SEED && dst && cap>=4) {
            for(int i=0;i<4;++i) dst[i]=uint8_t(roll>>(24-8*i));
            *size=4;
            return NATIVE_COMMAND_OK;
        }
        if(op!=CMD_GET_MATCH_STATE && op!=CMD_ONLINE_INPUTS && op!=CMD_REPORT_GAME && op!=CMD_PROAI_SEAT)
            return mu_rollback::command(op,data,n,dst,cap,size);
        if(!command_payload_valid(op,data,n)) return NATIVE_COMMAND_BOUNDS;
        if(op==CMD_REPORT_GAME) {
            finished=true;
            winner=data[13];
            disconnected|=data[14]==7;
            linux_host::request_stop();
            return NATIVE_COMMAND_OK;
        }
        if(!dst) return NATIVE_COMMAND_BOUNDS;
        std::vector<uint8_t> reply;
        if(op==CMD_GET_MATCH_STATE) {
            bool local=true,remote=true;
            if(menus) {
                if(peer.GetSlippiConnectStatus()!=slippi::NetplayClient::ConnectStatus::CONNECTED) {
                    disconnected=true;
                    linux_host::request_stop();
                }
                const auto picks=peer.GetMatchInfo();
                local=ingest(picks.local,seat);
                remote=ingest(picks.remote[0],1-seat);
                if(local && remote && !started) {
                    seed=roll ^ picks.remote[0].rng_offset;
                    peer.StartSlippiGame();
                    started=true;
                }
            }
            mu_net::SessionDescriptor match{};
            match.stage=stage;
            match.timer_seconds=seconds;
            for(int i=0;i<2;i++) {
                match.players[i].present=true;
                match.players[i].character=fighters[i];
                match.players[i].color=colors[i];
            }
            reply.assign(1030,0);
            reply[0]=4;
            reply[1]=local;
            reply[2]=remote;
            for(int off:{15,46,77,170}) std::memcpy(reply.data()+off,"MOBILE",6);
            reply[3]=seat;
            reply[4]=1-seat;
            for(int i=0;i<4;i++) reply[5+i]=uint8_t(seed>>(24-8*i));
            reply[9]=2;
            mu_net::build_game_info(match,reply.data()+598);
        } else if(op==CMD_PROAI_SEAT) reply.assign(4,0);
        else {
            if(!exchange(peer,data,n,reply)) return NATIVE_COMMAND_BOUNDS;
            if(reply[0]==3) disconnected=true;
        }
        if(reply.size()>cap) return NATIVE_COMMAND_BOUNDS;
        std::memcpy(dst,reply.data(),reply.size());
        *size=uint32_t(reply.size());
        return NATIVE_COMMAND_OK;
    }
    void install() {
        current=this;
        auto& api=const_cast<MuHostApi&>(linux_host::host_api());
        if(menus) api.game_options=[]()->uint32_t { return 0x8u; }; // MU_OPTION_SLIPPI_MENUS
        api.online_test_match=[](MuOnlineMatch* match)->int32_t {
            if(!current) return 0;
            *match={}; match->mode=2; return current->menus ? 3 : 2; // Native private match, real port 1 input.
        };
        api.slippi_command=[](uint8_t op,const uint8_t* data,uint32_t n,uint8_t* dst,uint32_t cap,uint32_t* size)->int32_t {
            // Linux AArch64 callers can leave the upper bits of a byte argument set.
            volatile uint8_t opcodeByte=op;
            op=opcodeByte;
            try { if(current) return current->handle(op,data,n,dst,cap,size); }
            catch(...) { linux_host::request_stop(1); }
            if(size) *size=0;
            return slippi::online::NATIVE_COMMAND_UNKNOWN;
        };
        // An offline recorder must never commit speculative frames.
        api.replay_event=[](uint8_t,const uint8_t*,uint32_t){};
    }
};
}
