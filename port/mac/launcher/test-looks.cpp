// Integration check using a disposable profile and the official, unmodified archives.
#include "launcher_core.h"
#include "core_internal.h"
#include <filesystem>
#include <iostream>
#include <thread>
#include <chrono>
using namespace core::mods;
namespace fs=std::filesystem;
int main(int argc,char** argv){
  if(argc!=6 || !fs::create_directory(argv[1])) return 2;
  core::settings::set_dir(argv[1]);
  core::internal::g_iso=argv[2];
  setenv("MELEE_HIGH_REFRESH","1",1);
  auto wait=[&](int index,bool expected) {
    for(int n=0;n<3000;n++){
      auto c=cards().at(index);
      if(c.primary.enabled && c.primary.label!="Cancel") {
        std::cout<<c.name<<": "<<c.state<<" "<<c.line<<std::endl;
        if(c.on!=expected) exit(1);
        std::vector<std::string> args{"game", "--vanilla-only"};
        core::internal::append_mac_look(args);
        if (expected && index<2) {
          auto disc=fs::absolute(fs::path(argv[1])/"Mods"/"Discs"/(c.id+".iso"));
          if(args.size()!=4 || args[2]!="--look-iso" || args[3]!=disc.string()) exit(6);
        } else if(args.size()!=2) exit(7);
        std::vector<std::string> custom{"--mod-iso","other.iso"};
        core::internal::append_mac_look(custom);
        if(custom.size()!=2) exit(8);
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    exit(3);
  };
  for(int i=0;i<5;i++) {
    auto id=cards().at(i).id;
    std::string source=argv[3+std::min(i,2)];
    if(source=="online") press(id,Slot::Primary);
    else import_look(id,source);
    wait(i,true);
    if(i && cards().at(i-1).on) return 4;
  }
  for(int i=0;i<5;i++) {
    auto id=cards().at(i).id;
    if(!cards().at(i).on) {press(id,Slot::Primary);wait(i,true);}
    press(id,Slot::Primary);wait(i,false);
    press(id,Slot::Remove);wait(i,false);
    if(cards().at(i).check) return 5;
  }
}
