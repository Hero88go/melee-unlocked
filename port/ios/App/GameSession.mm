// SPDX-License-Identifier: GPL-2.0-or-later
#import <AudioToolbox/AudioToolbox.h>
#import <QuartzCore/CAMetalLayer.h>
#include "MobileHost.h"
#include "slippi_mm_service.h"
#include "slippi_net.h"
#include "host_services.h"
#include "gx_host_compat.h"
#include "gx_core.h"
#include <array>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <stdexcept>

std::unique_ptr<gx::Backend> mu_create_renderer(CAMetalLayer *);
namespace {
std::mutex lifecycle;
std::condition_variable wake;
bool active=false, stopping=false, paused=false;
std::atomic<bool> connected{false};
thread_local std::string failure;

bool running() {
    std::unique_lock lock(lifecycle);
    wake.wait(lock,[]{ return !paused || stopping; });
    return !stopping;
}

// One producer on the game thread, one consumer on the audio queue.
// The GameCube mixer writes right then left at 32 kHz.
class Audio {
    static constexpr unsigned capacity=4096, chunk=512;
    std::array<int16_t,capacity*2> samples{};
    std::atomic<unsigned> head{0},tail{0};
    AudioQueueRef queue=nullptr;
    static void fill(void *context,AudioQueueRef q,AudioQueueBufferRef block) {
        auto &self=*static_cast<Audio*>(context);
        auto p=self.tail.load(std::memory_order_relaxed);
        const auto n=std::min(chunk,self.head.load(std::memory_order_acquire)-p);
        auto out=static_cast<int16_t*>(block->mAudioData);
        for(unsigned i=0;i<n;++i) {
            const auto index=2*((p+i)%capacity);
            out[2*i]=self.samples[index]; out[2*i+1]=self.samples[index+1];
        }
        std::fill(out+2*n,out+chunk*2,0);
        self.tail.store(p+n,std::memory_order_release);
        block->mAudioDataByteSize=chunk*4;
        AudioQueueEnqueueBuffer(q,block,0,nullptr);
    }
public:
    Audio() {
#if TARGET_OS_SIMULATOR
        // Simulator tests must never play sound through the publisher’s Mac.
        return;
#endif
        AudioStreamBasicDescription format{32000,kAudioFormatLinearPCM,
            kAudioFormatFlagIsSignedInteger|kAudioFormatFlagIsPacked,4,1,4,2,16,0};
        if(AudioQueueNewOutput(&format,fill,this,nullptr,nullptr,0,&queue)) return;
        for(int i=0;i<3;++i) {
            AudioQueueBufferRef buffer=nullptr;
            if(AudioQueueAllocateBuffer(queue,chunk*4,&buffer)) return;
            fill(this,queue,buffer);
        }
        AudioQueueStart(queue,nullptr);
    }
    ~Audio() { if(queue) AudioQueueDispose(queue,true); }
    void write(const int16_t *raw,unsigned n) {
        if(!queue) return;
        const auto p=head.load(std::memory_order_relaxed);
        n=std::min(n,capacity-(p-tail.load(std::memory_order_acquire)));
        for(unsigned i=0;i<n;++i) {
            const auto index=2*((p+i)%capacity);
            samples[index]=raw[2*i+1]; samples[index+1]=raw[2*i];
        }
        head.store(p+n,std::memory_order_release);
    }
};
thread_local Audio *output=nullptr;
void fifo(const uint8_t* data,uint32_t size,void*) {
    // No exceptions may unwind into the statically linked C game.
    try { gx::write_fifo_bytes(data,size); }
    catch(const std::exception& e) { failure=e.what(); linux_host::request_stop(1); }
}
}

int mu_ios_slippi_grant_matches(const char *uid, const char *code) {
    if (!uid || !code) return 0;
    try {
        auto user = slippi::User::GrantedSlippiUser("");
        if (!user) return 0;
        const auto info = user->GetUserInfo();
        return info.uid == uid && info.connect_code == code && !info.play_key.empty();
    } catch (...) { return 0; }
}

int mu_ios_slippi_reachable() {
    // The shared MU client only opens and closes a WebSocket here.
    return slippi::mm_service::detail::probe(slippi::mm_service::default_url(slippi::SLIPPI_SEMVER)).empty();
}

int mu_ios_connected() { return connected.load(); }
int mu_ios_begin() {
    std::lock_guard guard(lifecycle);
    if(active) return 0;
    connected=false; active=true; paused=stopping=false;
    return 1;
}
void mu_ios_pause(int value) {
    std::lock_guard guard(lifecycle);
    paused=value!=0; wake.notify_all();
}
void mu_ios_end() {
    std::lock_guard guard(lifecycle);
    stopping=true; wake.notify_all();
}

void start_private_match(const char*,bool(*)());
int close_private_match();
const char *mu_ios_run(const char *iso,const char *card,const char *playback,void *surface,const char *direct,int32_t *result) {
    @autoreleasepool {
        failure.clear();
        std::unique_ptr<gx::Backend> renderer;
        linux_host::Config config;
        config.iso_path=iso;
        config.card_dir=card;
        if(playback) config.playback=playback;
        MuHostApi io{};
        mu_ios_attach_io(&io);
        config.read_pads=io.pad_read;
        config.continue_playing=running;
        config.play_audio=[](const int16_t *rl,uint32_t n) { if(output) output->write(rl,n); };
#if TARGET_OS_SIMULATOR && defined(MU_SIM_TESTS)
        if (const char *script=std::getenv("MU_TEST_INPUT")) {
            config.input_script=script;
            config.trace_state=true;
            config.pace=direct!=nullptr;
            linux_host::set_frame_observer([](const MuStatePod& state,const linux_host::Counters& counters,void*) {
                if(state.scene_major==2 && state.scene==2 && state.match_frame==150 &&
                   state.player[0].present && state.player[1].present) {
                    std::fprintf(stderr,"MU verified two-player match on simulator at frame %u\n",counters.retraces);
                    mu_ios_pause(1);
                }
            },nullptr);
        }
#endif
        try {
            renderer=mu_create_renderer((__bridge CAMetalLayer*)surface);
            if (linux_host::initialize(config,&failure)) {
                if (direct) start_private_match(direct,[]{
                    std::lock_guard guard(lifecycle);
                    return stopping;
                });
                connected=true;
                Audio sound; output=&sound;
                linux_renderer::connect_host();
                gx::init(renderer.get());
                linux_host::set_video_sinks(fifo,nullptr,nullptr);
                if(linux_host::run() && failure.empty()) failure="The game stopped unexpectedly.";
            }
        } catch(const std::exception& e) { failure=e.what(); }
        if (direct) {
            int status=close_private_match();
            if(result) *result=status;
        }
        output=nullptr;
        linux_host::set_frame_observer(nullptr,nullptr);
        linux_host::set_video_sinks(nullptr,nullptr,nullptr);
        gx::init(nullptr);
        linux_host::shutdown();
        std::lock_guard guard(lifecycle);
        active=false;
        if(stopping && direct) failure.clear();
        if(!failure.empty()) { NSLog(@"MU session error: %s",failure.c_str()); return failure.c_str(); }
        return nullptr;
    }
}
