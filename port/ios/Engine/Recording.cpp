// Record the game's native pre/post-frame events with the Mac MU writer.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Recording.h"
#include "native_replay_stream.h"
#include "native_recording_codes.h"
#include <cstdlib>
#include <ctime>
#include <cstdio>
#include <unistd.h>

namespace mu_recording {
namespace {
slippi::NativeReplayStream stream;
std::filesystem::path folder;

void event(uint8_t command,const uint8_t *payload,uint32_t size) {
    if (folder.empty()) return;
    if (command==0x36 && payload && size) {
        finish();
        if (!stream.begin_slippi({payload,payload+size},
                {std::begin(native_recording_codes),std::end(native_recording_codes)},std::time(nullptr)))
            std::fprintf(stderr,"Slippi game start: %s\n",stream.error().c_str());
        return;
    }
    if (!stream.active() || stream.ended() || !stream.error().empty()) return;
    if (!stream.append(command,payload,size)) {
        std::fprintf(stderr,"Slippi recording: %s\n",stream.error().c_str());
        return;
    }
    if (command==0x39) finish();
}
}
void install(MuHostApi& api, const std::filesystem::path &directory) {
    stream={};
    folder=directory;
    api.replay_event=event;
    api.replay_finished=finish;
    api.replay_start=[]()->const MuReplayStart* { return nullptr; };
    if (!directory.empty()) setenv("MELEE_SOURCE_RECORD","1",1);
}
void finish() {
    if (!stream.active()) return;
    auto saved=std::move(stream);
    stream={};
    if (saved.last_frame()<0 || !saved.error().empty()) return;
    const auto data=saved.encode();
    if (data.empty()) return;
    std::error_code error;
    std::filesystem::create_directories(folder,error);
    if (error) { std::fprintf(stderr,"Failed to create the replay directory.\n"); return; }
    auto start=std::time_t(saved.start_time());
    struct tm timestamp{};
    localtime_r(&start,&timestamp);
    char stamp[48]{};
    std::strftime(stamp,sizeof stamp,"Game_%Y%m%dT%H%M%S",&timestamp);
    // Interrupted matches retain their actual events and never claim Game End.
    std::string name=std::string(stamp)+(saved.ended()?"":"_partial");
    for(unsigned i=0;i<1000;++i) {
        const auto file=folder/(name+(i?"_"+std::to_string(i):"")+".slp");
        FILE *out=std::fopen(file.c_str(),"wbx");
        if (!out) {
            if (errno==EEXIST) continue;
            break;
        }
        bool ok=std::fwrite(data.data(),1,data.size(),out)==data.size();
        if (std::fclose(out)==0 && ok) {
            std::fprintf(stderr,"Recorded Slippi through frame %d (%zu bytes)\n",saved.last_frame(),data.size());
            return;
        }
        unlink(file.c_str());
        break;
    }
    std::fprintf(stderr,"Unable to save Slippi recording.\n");
}
}

// Only play files created in this app's private replay directory with the
// same offline gameplay profile. No replay carries executable game code here.
#include "slippilib/SlippiGame.h"
#include "host_services.h"
namespace mu_recording {
namespace {
std::unique_ptr<Slippi::SlippiGame> replay;
MuReplayStart start{};
void frameData(int32_t frame, MuReplayFrame* out) {
    *out={};
    if(!replay || !replay->DoesFrameExist(frame)) {
        out->result=MU_REPLAY_TERMINATE;
        return;
    }
    auto *f=replay->GetFrame(frame);
    out->result=MU_REPLAY_CONTINUE;
    out->seed_exists=f->randomSeedExists;
    out->seed=f->randomSeed;
    for(uint8_t port=0;port<4;++port) {
        for(int follower=0;follower<2;++follower) {
            auto& players=follower ? f->followers : f->players;
            auto it=players.find(port);
            if(it==players.end()) continue;
            const auto& d=it->second;
            auto& c=out->character[port][follower];
            c.present=1;
            c.random_seed=d.randomSeed;
            c.joystick_x=d.joystickX; c.joystick_y=d.joystickY;
            c.cstick_x=d.cstickX; c.cstick_y=d.cstickY;
            c.trigger=d.trigger; c.buttons=d.buttons;
            c.x=d.locationX; c.y=d.locationY; c.facing=d.facingDirection;
            c.action_state=d.animation; c.percent=d.percent;
            c.joystick_x_raw=d.joystickXRaw; c.joystick_y_raw=d.joystickYRaw;
            c.cstick_x_raw=d.cstickXRaw; c.cstick_y_raw=d.cstickYRaw;
        }
    }
}
}
void closeReplay() { replay.reset(); start={}; }
bool play(MuHostApi& api,const std::string& file) {
    std::filesystem::path path(file);
    if (path.parent_path()!=folder || path.extension()!=".slp") return false;
    auto game=Slippi::SlippiGame::FromFile(file);
    if (!game || !game->AreSettingsLoaded() || !game->DoesFrameExist(-123)) return false;
    auto settings=game->GetSettings();
    if (!settings || settings->isPAL || settings->geckoCodes.size()!=sizeof native_recording_codes ||
        !std::equal(settings->geckoCodes.begin(),settings->geckoCodes.end(),std::begin(native_recording_codes))) return false;
    auto header=settings->header;
    for(int i=0;i<4;++i) {
        if(!game->DoesPlayerExist(i)) continue;
        auto ext=settings->players[i].characterId;
        if(ext==0x12 || ext==0x13) header[24+9*i]=(header[24+9*i]&0xffffff)|(uint32_t(ext)<<24);
    }
    for(size_t i=0;i<header.size();++i)
        for(int j=0;j<4;++j) start.game_info[i*4+j]=uint8_t(header[i]>>(24-j*8));
    start.random_seed=settings->randomSeed;
    start.preload_ps=1;
    start.frozen_ps=settings->isFrozenPS;
    start.codes=MU_REPLAY_CODE_UCF084|MU_REPLAY_CODE_NEUTRAL_SPAWN|MU_REPLAY_CODE_FREEZE_GLITCH;
    std::fprintf(stderr,"Slippi playback: %s, %d frames\n",game->GetVersionString().c_str(),game->GetLatestIndex());
    replay=std::move(game);
    api.replay_start=[]()->const MuReplayStart* { return &start; };
    api.replay_frame=frameData;
    api.replay_event=[](uint8_t,const uint8_t*,uint32_t){};
    api.replay_finished=[] { linux_host::request_stop(); };
    api.replay_stock_steal=[](int32_t frame,int32_t port)->int32_t {
        return replay->DoesFrameExist(frame) && replay->GetFrame(frame)->players.count(uint8_t(port));
    };
    return true;
}
}
