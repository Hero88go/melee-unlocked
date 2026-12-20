// SPDX-License-Identifier: GPL-2.0-or-later
#include "host_services.h"
#include "static_game.h"
#include "gx_core.h"
#include "gx_host_compat.h"
#include "slippi_net.h"
#include "PeerInputs.h"
#include "Rollback.h"
#include "DirectGame.h"
#include <cstdio>
#include <fstream>
#include <cassert>
#include <unistd.h>

std::unique_ptr<slippi::NetplayClient> mobilePair(uint16_t, int, uint16_t);
namespace {
int seat;
std::unique_ptr<slippi::NetplayClient> peer;
struct SilentVideo : gx::Backend {
    void submit_frame(const gx::Frame&) override {}
};
int32_t command(uint8_t op,const uint8_t* data,uint32_t n,uint8_t* dst,uint32_t cap,uint32_t* size) {
    // Linux AArch64 callers can leave the upper bits of a byte argument set.
    volatile uint8_t opcodeByte=op;
    op=opcodeByte;
    using namespace slippi::online;
    // Native self-test markers bracket a rewind of already confirmed inputs.
    if ((op==0xF0 || op==0xF1) && size && data && n==4) {
        static MuStatePod reference{};
        static uint32_t savedFrame=0;
        auto frame=bridge_detail::be32(data);
        *size=0;
        MuStatePod state{};
        assert(linux_host::state_snapshot(&state));
        if (op==0xF0) {
            reference=state;
            savedFrame=frame;
        } else {
            assert(frame==savedFrame && reference.rng==state.rng);
            assert(std::memcmp(reference.player,state.player,sizeof state.player)==0);
            std::fprintf(stderr,"REWIND %u\n",frame);
            savedFrame=0;
        }
        return NATIVE_COMMAND_OK;
    }
    static bool seen[256]{};
    if(!seen[op]) { std::fprintf(stderr,"COMMAND %02x n=%u\n",op,n); seen[op]=true; }
    if (op==CMD_SET_MATCH_SELECTIONS && n==9)
        std::fprintf(stderr,"PICK %d %d %d %d %d\n",data[1],data[2],data[3],data[5],data[6]);
    auto result=mu_ios::DirectGame::current->handle(op,data,n,dst,cap,size);
    if(result==NATIVE_COMMAND_OK && op==CMD_REPORT_GAME)
        std::fprintf(stderr,"RESULT %u %u %u\n",bridge_detail::be32(data+1),data[13],data[14]);
    if(result==NATIVE_COMMAND_OK && op==CMD_ONLINE_INPUTS) {
        auto frame=bridge_detail::be32(data+4), checksum=bridge_detail::be32(data+8);
        if (checksum && frame) std::fprintf(stderr,"FINAL %u %08x\n",frame,checksum);
    }
    return result;
}
}
int main(int argc,char** argv) {
    if(argc!=6 && argc!=7) return 2;
    alarm(90);
    seat=std::atoi(argv[3]);
    if(seat!=0 && seat!=1) return 2;
    setenv("MELEE_ONLINE_TEST_INPUTS","1",1);
#ifdef MU_TEST_FORCED_REWINDS
    setenv("MELEE_ONLINE_SELFTEST","30:5",1);
#endif
    setenv("MELEE_ONLINE_EARLY_CHECKSUMS","1",1);
    linux_host::Config cfg;
    cfg.iso_path=argv[1]; cfg.card_dir=argv[2];
#ifndef MU_TEST_FORCED_REWINDS
    // Use the same launch mode and pad callback as the app in normal runs.
    cfg.read_pads=[](MuPadStatus pads[4]) {
        static unsigned tick=0;
        ++tick;
        for(int i=0;i<4;i++) { pads[i]={}; pads[i].err=-1; }
        pads[0].err=0;
        pads[0].button=tick%31<4 ? 0x100 : 0;
        pads[0].stick_x=(tick/45+seat)%2 ? 60 : -60;
    };
#endif
    bool menus=std::getenv("MU_NATIVE_MENU")!=nullptr;
    if(menus) {
        cfg.read_pads=[](MuPadStatus pads[4]){
            static unsigned tick=0;
            ++tick;
            for(int i=0;i<4;++i){ pads[i]={};pads[i].err=-1; }
            pads[0].err=0;
            if(tick%70<6) pads[0].button=0x100;
            if(tick%70>=32 && tick%70<37) pads[0].button=0x1000;
            if(tick>160 && tick<182) pads[0].stick_y=80;
        };
    }
    if(menus) {
        cfg.trace_state=true;
        if(auto path=std::getenv("MU_MENU_SCRIPT")) cfg.input_script=path;
    }
    cfg.headless=true; cfg.pace=true; cfg.max_frames=menus?3600:1700;
    std::string error;
    if(!linux_host::initialize(cfg,&error)) {
        std::fprintf(stderr,"%s\n",error.c_str());
        return 1;
    }
    peer=mobilePair(std::atoi(argv[4]),seat,argc==7 ? std::atoi(argv[5]) : 0);
    mu_ios::DirectGame game(*peer,seat);
    game.menus=menus;
    game.prepare(1+seat,seat==0 ? 0x12340000 : 0x5678,[]{return false;});
    game.seconds=8;
    game.install();
    auto& api=const_cast<MuHostApi&>(linux_host::host_api());
#ifdef MU_TEST_FORCED_REWINDS
    api.online_test_match=[](MuOnlineMatch* match)->int32_t {
        *match={}; match->mode=2; return 1;
    };
#endif
    api.slippi_command=command;
    api.replay_event=[](uint8_t,const uint8_t*,uint32_t){};
    SilentVideo silent;
    linux_renderer::connect_host();
    gx::init(&silent);
    linux_host::set_video_sinks([](const uint8_t* data,uint32_t size,void*) {
        gx::write_fifo_bytes(data,size);
    },nullptr,nullptr);
    int result=linux_host::run();
    // Hold the socket open until the other game has also left its last frame.
    const std::string barrier=argv[argc-1];
    std::ofstream(barrier+std::to_string(seat)) << result;
    for(int i=0; i<500; ++i) {
        if (std::ifstream(barrier+std::to_string(1-seat))) break;
        usleep(10000);
    }
    peer.reset();
    return result;
}
