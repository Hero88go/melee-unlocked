// Apple Silicon Mods page. Pins and two-step Diet recipe from cosmetic_mods.cpp.
// SPDX-License-Identifier: GPL-2.0-or-later
struct LookArchive { const char *url, *sha; uint64_t bytes; };
constexpr LookArchive archives[] = {
  {"https://www.mediafire.com/file/2ztqob93nrug8yg/ANIMELEE_-_COMPLETE_EDITION_-_PATCH_1.0.zip/file","8ed24c56cbcb46a7030fd56560563b85836cd7f44fc547de23fa5aa7a1621a3c",31549722},
  {"https://www.mediafire.com/file/pr8in3kum9kkvg4/ANIMELEE_-_CE_-_DRAGON_BALL_Z_v1.0.zip/file","8c5d7c091b3ba261dbd6cc9ebc46f8a6ce3d9ed4add25c3f5b35d9f26765b41c",31109499},
  {"https://www.mediafire.com/file/v6v5yuqd9le7jav/DietMeleeLinuxPatcher.tar.gz/file","3f27e034447aa9cdf93b401d78dc5c8f802cb504d416370e55dfb600b2af0a31",196228815}
};
struct MacLook {
  const char *id, *name, *disc, *member, *patchSha, *sha;
  uint64_t bytes;
  int preset[8];
};
constexpr MacLook looks[] = {
  {"animelee","Animelee Complete Edition","Mods/Discs/animelee.iso","ANIMELEE - COMPLETE EDITION/ANIMELEE - COMPLETE EDITION.xdelta",
   "4a3fde4a2119ce57e7894de99fce640063052f051c2395168c492fcc606d5b76","77607e4624f6576f2da35584e71116809db44863ecd768c9d94c0e742da1a94d",1434723876,{}},
  {"animelee-dbz","Animelee x Dragon Ball Z","Mods/Discs/animelee-dbz.iso","PATCHER/ANIMELEE - CE - DRAGON BALL Z.xdelta",
   "18a63bd7d46eb516ffd7415b26e46abc31df6ad0e8dbf2c07d6c979a76a54d78","ecc4750c121c948bb7bff7818dcc037e12b20f39e42ffc76496d72ea8b648bc3",1437484160,{}},
  {"diet-classic","Diet Melee Classic","Looks/Diet Classic.iso","DietMeleeLinuxPatcher/blob/patches/DietMeleeClassic.xdelta",
   "46eb93b7df529fdf7d988acb01483f5aee9e9dae6873e3fd28a282629864ab2e","6164d2e36bbc60e1b8f4ff6665c4eeb0dc43cece1803fe592b6346f2da517f58",287071536,{2,0,0,0,0,0,1,1}},
  {"diet-64","Diet Melee 64","Looks/Diet 64.iso","DietMeleeLinuxPatcher/blob/patches/64diff.xdelta",
   "f8992c8c5efdf66b1a0979ce361263059dc0615921a6df3b7ce7a3e9c6cfe00a","132bc40e3a9281e35d0294c8259f22df48b6ef121edc113f0568a025445fc60f",258289764,{1,1,1,1,1,0,0,1}},
  {"diet-crystal","Diet Melee Crystal","Looks/Crystal.iso","DietMeleeLinuxPatcher/blob/patches/crystaldiff.xdelta",
   "e4256addf1ae46c9c61ca3b648a6e0a1afc7cd8bda30a19203c3bf91a759b76d","6bb7bd8bc6b824623ab54f1db932a24983286f7b9040a27385d93f7153947bbf",251487184,{2,2,2,4,0,0,1,2}}
};
std::atomic<bool> lookBusy{false};
fs::path lookPath(int i) { return fs::path(g_dir)/looks[i].disc; }
bool lookReady(int i) {
  std::error_code ec;
  return fs::is_regular_file(lookPath(i),ec) && fs::file_size(lookPath(i),ec)==looks[i].bytes;
}
std::string lookKey(int i) { return "mod_enabled "+std::string(looks[i].sha,16); }
const char* const visualKeys[]={"lightweight","look_fighter","look_stage","look_menus","look_unfiltered","look_colours","look_background","effects","labview","look_own","look_full_models"};
using Profile = std::map<std::string,int>;
std::string settingKey(std::istringstream& row) {
  std::string k,hash; row>>k;
  if (k=="mod_enabled" && row>>hash) k+=" "+hash;
  return k;
}
Profile readProfile() {
  Profile p;
  std::ifstream f(settings_path());
  for(std::string line;std::getline(f,line);) {
    std::istringstream row(line); auto k=settingKey(row); int v;
    if(row>>v) p[k]=v;
  }
  return p;
}
bool activeLook(int i,Profile p) {
  if(i<2) return p[lookKey(i)]==1;
  for(int n=0;n<11;n++) if(p[visualKeys[n]]!=(n<8?looks[i].preset[n]:0)) return false;
  return true;
}
void selectLook(int i,bool on) {
  if(playing()) throw std::runtime_error("Quit the game before changing looks.");
  Profile changes, current=readProfile();
  if(on || i<2) for(int j=0;j<2;j++) if(on || j==i) changes[lookKey(j)]=on && j==i;
  if(i>=2 || activeLook(2,current)||activeLook(3,current)||activeLook(4,current)) {
    for(int n=0;n<11;n++) changes[visualKeys[n]]=on && n<8?looks[i].preset[n]:0;
  }
  const fs::path file=settings_path();
  std::ifstream in(file);
  if(!in && fs::exists(file)) throw std::runtime_error("Cannot read the game profile.");
  std::string text;
  for(std::string line;std::getline(in,line);) {
    std::istringstream row(line);
    if(!changes.count(settingKey(row))) text+=line+"\n";
  }
  if(in.bad()) throw std::runtime_error("Could not read all settings.");
  for(auto& [key,value]:changes) text+=key+" "+std::to_string(value)+"\n";
  auto temp=file.string()+".look-"+unique_suffix();
  std::ofstream out(temp); out<<text; out.close();
  if(!out) throw std::runtime_error("Unable to save game profile.");
  fs::rename(temp,file);
}
std::string mediaLink(const std::string& page) {
  const auto a=page.find("href=\"https://download");
  if(a==std::string::npos) return {};
  auto url=page.substr(a+6,page.find('"',a+6)-a-6);
  auto host=url.substr(8,url.find('/',8)-8);
  return ends_with(host,".mediafire.com") && host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")==std::string::npos ? url : "";
}
void buildLook(int i,const std::string& iso,const std::atomic<bool>* cancel,fs::path local={}) {
  auto& l=looks[i]; auto& a=archives[std::min(i,2)];
  auto status=[&](std::string s){set_status(l.id,s);};
  auto check=[&](bool ok,const std::string& msg){
    if(cancelled(cancel)) throw std::runtime_error(kCancelled);
    if(!ok) throw std::runtime_error(msg);
  };
  std::string error;
  status("Checking the original Melee ISO...");
  check(vanilla_iso_ok(iso,&error),error);
  check(enough_space(l.bytes+4*a.bytes+256*kMiB,&error),error);
  auto target=lookPath(i);
  check(!fs::exists(target),"A file at this location already exists. Check the folder first.");
  fs::create_directories(target.parent_path());
  auto work=target.parent_path()/(".build-"+unique_suffix());
  check(fs::create_directory(work),"Cannot prepare the build folder.");
  struct Cleanup { fs::path path; ~Cleanup(){std::error_code ec;fs::remove_all(path,ec);} } cleanup{work};
  auto archive=local;
  if(archive.empty()) {
    std::string html;
    status("Connecting to the official download...");
    check(https_get(a.url,&html,{}, {},0,cancel),"Download page unavailable. Use Import with the official archive.");
    auto url=mediaLink(html);
    archive=work/"archive";
    check(!url.empty() && https_get(url,nullptr,archive,l.id,a.bytes,cancel),"Download failed. Use Import with the official archive.");
    set_percent(l.id,-1);
  }
  status("Checking archive and patch checksums...");
  check(fs::file_size(archive)==a.bytes && cat::sha256_file(archive)==a.sha,"Wrong archive or checksum. Use the original patch package.");
  auto extract=[&](int j){
    auto& pin=looks[j];
    auto path=work/pin.member;
    check(run_tool({"/usr/bin/tar","-xf",archive.string(),"-C",work.string(),pin.member},cancel)==0 &&
          cat::sha256_file(path)==pin.patchSha,"Could not verify the extracted patch.");
    return path;
  };
  auto patch=extract(i);
  auto apply=[&](fs::path source,fs::path delta,fs::path output){
    check(run_tool({xdelta_tool(),"-d","-s",source.string(),delta.string(),output.string()},cancel)==0,
          "Patching failed. Check the original NTSC 1.02 ISO and available space.");
  };
  status("Building a separate game image...");
  if(i>2) { apply(extract(2),patch,work/"combined.xdelta"); patch=work/"combined.xdelta"; }
  auto result=work/"image.part";
  apply(iso,patch,result);
  status("Verifying the finished image...");
  check(fs::file_size(result)==l.bytes && cat::sha256_file(result)==l.sha,"Image verification failed. The original ISO was left unchanged.");
  // Atomic, no overwrite, including when another application creates the target during patching.
  fs::create_hard_link(result,target);
}
void lookAction(int i,core::mods::Slot slot,fs::path local={}) {
  using core::mods::Slot;
  std::string id=looks[i].id;
  if(is_busy(id)) {
    if(slot==Slot::Primary) { std::lock_guard<std::mutex> lock(g_mutex); if(g_jobs.count(id)) g_jobs[id]->store(true); }
    return;
  }
  if(playing() || lookBusy.exchange(true)) return;
  auto flag=begin_job(id);
  if(!flag){lookBusy=false;return;}
  std::thread([=,iso=g_iso] {
    try {
      std::lock_guard<std::mutex> lock(g_install_mutex);
      auto path=lookPath(i);
      bool ready=lookReady(i), on=activeLook(i,readProfile());
      if(ready && (slot==Slot::Remove || !on)) {
        set_status(id,"Verifying the installed file...");
        std::error_code ec;
        if(cat::sha256_file(path)!=looks[i].sha || fs::equivalent(path,iso,ec))
          throw std::runtime_error("Different file at this path. Check it in Finder.");
      }
      if(cancelled(flag.get())) throw std::runtime_error(kCancelled);
      if(slot==Slot::Remove) {
        if(!ready) throw std::runtime_error("Already removed.");
        if(on) selectLook(i,false);
        fs::remove(path);
        set_status(id,"Removed. Your original ISO and saves are unchanged.");
      } else {
        if(!ready) buildLook(i,iso,flag.get(),local);
        if(!playing()) {
          selectLook(i,!ready || !on);
          set_status(id,"Saved. Use Play Melee to start.");
        } else set_status(id,"Installed. Quit the game to switch looks.");
      }
      scan_installed();
    } catch(const std::exception& e) {set_status(id,e.what());}
    lookBusy=false; end_job(id);
  }).detach();
}
