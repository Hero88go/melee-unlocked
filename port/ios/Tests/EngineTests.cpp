// SPDX-License-Identifier: GPL-2.0-or-later
#include "host_services.h"
#include "static_game.h"
#include "gx_core.h"
#include "gx_host_compat.h"
#include "native_slippi_bridge.h"
#include <array>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <memory>
#include <cstdlib>
std::unique_ptr<gx::Backend> mu_test_renderer();
struct Capture : gx::Backend {
    std::unique_ptr<gx::Backend> gpu;
    uint64_t frames=0,draws=0,match=0;
    void submit_frame(const gx::Frame &frame) override {
        ++frames;
        if (gpu && (frames<=3 || frames%30==0 || (frames>=1550 && frames<=1600))) gpu->submit_frame(frame);
        MuStatePod state{};
        if(linux_host::state_snapshot(&state) && ((state.scene_major==2 && state.scene==2) || (!std::getenv("MU_EXPECT_VS") && state.scene_major==14)) &&
           state.player[0].present && state.player[1].present) match++;
        draws+=frame.draws.size();
    }
};
#include <string>
#include <csignal>
#include <execinfo.h>

// Exercise the native host boundary with a live local match. In this part of
// versus.txt P1 holds the stick right for both passes through these frames.
struct RollbackCheck {
    static constexpr int first=402,depth=7;
    MuStatePod origin{};
    std::array<MuStatePod,depth> simulated{};
    int captured=0,recorded=0,compared=0;
    bool restored=false, wrongPrediction=false;
    std::array<MuStatePod,depth> confirmed{};
    bool predicting=false;
    static inline RollbackCheck* observer=nullptr;
    static int command(uint8_t op,int32_t frame,uint32_t length=32,bool preserve=false) {
        uint8_t payload[32]{},response[MU_SLIPPI_RESPONSE_CAPACITY]{};
        for (int i=0;i<4;++i) payload[i]=uint8_t(uint32_t(frame)>>(24-8*i));
        payload[7]=preserve;
        uint32_t written=1;
        int result=linux_host::host_api().slippi_command(op,payload,length,response,sizeof response,&written);
        assert(written==0);
        return result;
    }
    static void compare(const MuStatePod& state,const MuStatePod& expected) {
        assert(state.match_frame==expected.match_frame && state.rng==expected.rng);
        assert(std::memcmp(state.player,expected.player,sizeof state.player)==0);
    }
    // One VI retrace can cover two game updates while catching up after a
    // load. Observe every simulation frame at Slippi's frame bookend instead.
    static void event(uint8_t op,const uint8_t*,uint32_t) {
        if (!observer || op!=0x3c || !observer->captured) return;
        auto& test=*observer;
        if (test.compared==depth) return;
        MuStatePod state{};
        assert(linux_host::state_snapshot(&state));
        if (!test.restored) {
            if (test.recorded<depth) test.simulated.at(test.recorded++)=state;
        }
        else {
            const auto i=test.compared++;
            compare(state,test.wrongPrediction ? test.confirmed.at(i) : test.simulated.at(i));
            if (test.compared==depth) {
                std::fprintf(stderr,"Seven-frame restore and resimulation passed at frame %u.\n",state.match_frame);
                if (test.wrongPrediction)
                    std::fprintf(stderr,"Corrected P2 input converged to the on-time baseline across all seven frames.\n");
                linux_host::request_stop();
            }
        }
    }
    void tick(const MuStatePod& state) {
        using namespace slippi::online;
        if (state.scene_major!=2 || state.scene!=2 || state.match_frame<first-1) return;
        if (restored) return;
        if (state.match_frame==first-1) {
            assert(command(CMD_LOAD_SAVESTATE,first)!=0);
            assert(command(CMD_CAPTURE_SAVESTATE,first,31)==NATIVE_COMMAND_BOUNDS);
            assert(command(CMD_CAPTURE_SAVESTATE,first-1)==0);
            return;
        }
        if (!predicting) assert(state.match_frame==first+captured);
        if (!captured) origin=state;
        if (predicting && recorded<depth) return;
        if (captured<depth) {
            assert(command(CMD_CAPTURE_SAVESTATE,first+captured)==0);
            ++captured;
            return;
        }
        assert(recorded==depth);
        if (predicting) {
            linux_host::clear_pad_override(1);
            bool diverged=false;
            for (int i=0; i<depth; ++i)
                diverged |= std::memcmp(&simulated[i].player[1],&confirmed[i].player[1],sizeof confirmed[i].player[1])!=0;
            assert(diverged && "the wrong prediction must have changed P2");
        }
        assert(command(CMD_LOAD_SAVESTATE,first-1)!=0); // oldest slot evicted
        assert(command(CMD_LOAD_SAVESTATE,first,32,true)==NATIVE_COMMAND_BOUNDS);
        assert(command(CMD_LOAD_SAVESTATE,first)==0);
        assert(command(CMD_LOAD_SAVESTATE,first)!=0); // consumed
        MuStatePod loaded{};
        assert(linux_host::state_snapshot(&loaded));
        compare(loaded,origin);
        if (wrongPrediction && !predicting) {
            // Repeat from this match's snapshot. Separate game starts use
            // independent random seeds and can reach versus on different ticks.
            confirmed=simulated;
            recorded=0;
            predicting=true;
            assert(command(CMD_CAPTURE_SAVESTATE,first)==0);
            MuPadStatus prediction{};
            prediction.stick_x=-80;
            prediction.button=0x0400;
            linux_host::set_pad_override(1,prediction);
            return;
        }
        restored=true;
    }
};

static void trace(int signal, siginfo_t *info, void *) {
    extern unsigned char mu_native_text[] asm("_mu_native_text");
    std::fprintf(stderr,"Fault %d address %p, guest %p\n",signal,info->si_addr,mu_native_text);
    void *frames[40];
    auto n=backtrace(frames,40);
    backtrace_symbols_fd(frames,n,2);
    std::_Exit(1);
}

int main(int argc,char** argv) {
    if (argc < 3) return 2;
    struct sigaction action{};
    action.sa_sigaction=trace;
    action.sa_flags=SA_SIGINFO;
    for (int sig:{SIGBUS,SIGSEGV,SIGILL,SIGTRAP,SIGABRT}) sigaction(sig,&action,nullptr);
    const int sessions=std::getenv("MU_TEST_RESTART")?2:1;
    for (int cycle=0;cycle<sessions;++cycle) {
        linux_host::Config cfg;
        cfg.iso_path=argv[1];
        cfg.card_dir=argv[2];
        cfg.max_frames=argc>3?std::atoi(argv[3]):180;
        if (argc>4) cfg.input_script=argv[4];
        if (const char *path=std::getenv("MU_PLAYBACK")) cfg.playback=path;
        cfg.trace_state=true;cfg.headless=true;cfg.pace=false;
        std::string err;
        if (!linux_host::initialize(cfg,&err)) { std::fprintf(stderr,"%s\n",err.c_str()); return 1; }
        extern unsigned char mu_native_text[] asm("_mu_native_text");
        std::fprintf(stderr,"Image %p\n",mu_native_text);
        Capture capture;
        RollbackCheck rollback;
        bool checkRollback=std::getenv("MU_TEST_ROLLBACK")!=nullptr;
        if (checkRollback) {
            rollback.wrongPrediction=cycle==1;
            RollbackCheck::observer=&rollback;
            // Redirect this test's mutable host callback table before boot.
            // Speculative frames must not go to the offline recording writer.
            const_cast<MuHostApi&>(linux_host::host_api()).replay_event=RollbackCheck::event;
            linux_host::set_frame_observer([](const MuStatePod& state,
                const linux_host::Counters&,void* test) {
                static_cast<RollbackCheck*>(test)->tick(state);
            },&rollback);
        }
        if(std::getenv("MU_METAL_TEST")) capture.gpu=mu_test_renderer();
        linux_renderer::connect_host();
        gx::init(&capture);
        linux_host::set_video_sinks([](const uint8_t* data,uint32_t size,void*) {
            gx::write_fifo_bytes(data,size);
        },nullptr,nullptr);
        int status=linux_host::run();
        linux_host::set_frame_observer(nullptr,nullptr);
        RollbackCheck::observer=nullptr;
        gx::init(nullptr);
        std::fprintf(stderr,"GX: %llu pictures, %llu draws\n",capture.frames,capture.draws);
        auto result=linux_host::counters();
        std::fprintf(stderr,"Exit %d: %u frames, %llu FIFO bytes, %llu reads, %llu AX blocks\n",status,
            result.retraces,result.fifo_bytes,result.disc_reads,result.audio_blocks);
        linux_host::shutdown();
        std::fprintf(stderr,"Frames in two-player versus: %llu\n",capture.match);
        if (std::getenv("MU_EXPECT_VS") && capture.match<100) return 1;
        if (checkRollback && rollback.compared!=RollbackCheck::depth) return 1;
        if (!capture.draws || status || !result.fifo_bytes || (result.retraces>120 && !result.audio_blocks) ||
            (!checkRollback && result.retraces<cfg.max_frames && (cfg.playback.empty() || capture.match<=100))) return 1;
    }
    return 0;
}
