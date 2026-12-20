// SPDX-License-Identifier: GPL-2.0-or-later
#include "../App/MobileHost.h"
#include "../../runtime/hle/mobile_platform.h"
#include "../../runtime/hle/yougame_mode_policy.h"
#include "../../runtime/host/pad_bits.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <fcntl.h>
using namespace mu::platform;

static void be(uint8_t *p, uint32_t n) {
  p[0]=n>>24; p[1]=n>>16; p[2]=n>>8; p[3]=n;
}
static void done(int32_t status, void *p) { *static_cast<int*>(p) = status; }
int main(int argc, char **argv) {
  assert(argc == 2);
#ifdef MU_IOS
  static_assert(localBit == 0x40);
#else
  static_assert(localBit == 0);
#endif
  for (int bits = 0; bits < 256; ++bits) {
    assert(!receivedMobile(false, bits));
    assert(receivedMobile(true, bits) == bool(bits & 64));
    assert(((bits | localBit) & ~64) == (bits & ~64));
  }
  assert(recent(1000,1119) && !recent(1000,1120) && !recent(1060,1000));
  assert(!refresh(1000,1044) && refresh(1000,1045) && refresh(0,1000));
  assert(((MU_BADGE_MOBILE | 2) & MU_BADGE_STYLE_MASK) == 2);
  using namespace yougame::mode_policy;
  assert(matchmaking_route(1,true,true,false,false,true) == MatchmakingRoute::Blend);
  for (int mode : {2,3,4}) {
    assert(matchmaking_route(mode,true,true,false,false,true) == MatchmakingRoute::Slippi);
    assert(matchmaking_route(mode,true,false,false,false,true) == MatchmakingRoute::Locked);
  }
  MuHostApi host{};
  mu_ios_attach_io(&host);
  MuPadStatus pads[4]{};
  host.pad_read(pads);
  for (const auto &pad:pads) assert(pad.err != 0 && !pad.button);
  for (int i=0;i<12;++i) assert(mu_ios_pad(1u<<i,0,0,0,0,0,0,0).button == host::kActionPadBit[i]);
  for (int i=0;i<4;++i) pads[i]=mu_ios_pad(1u<<i,1,-1,0.1f,0,0.5f,1.1f,0.12f);
  mu_ios_publish(pads);
  assert(mu_ios_read_port(-1).err == -1 && mu_ios_read_port(4).err == -1);
  assert(mu_ios_read_port(3).button == 0x800);
  memset(pads,0,sizeof pads);
  host.pad_read(pads);
  for (int i=0;i<4;++i) {
    assert(pads[i].button == (0x100<<i) && !pads[i].err);
    assert(pads[i].stick_x == 57 && pads[i].stick_y == -57 && !pads[i].sub_x);
    assert(pads[i].trigger_l == 128 && pads[i].trigger_r == 255);
  }
  auto p=mu_ios_pad(0,NAN,INFINITY,1,-1,NAN,-123,NAN);
  assert(!p.stick_x && !p.stick_y && !p.trigger_l && !p.trigger_r);
  const char* path = argv[1];
  int fd=open(path,O_RDWR|O_CREAT|O_TRUNC,0600);
  assert(fd>=0);
  assert(mu_ios_disc(path,0).error==MUDiscSize);
  assert(!ftruncate(fd,1459978240));
  uint8_t image[0x900]{};
  auto check=[&](int code) {
    assert(pwrite(fd,image,sizeof image,0)==sizeof image);
    assert(mu_ios_disc(path,0).error==code);
  };
  check(MUDiscRegion);
  memcpy(image,"GALE01",6); be(image+0x1c,0xc2339f3d); check(MUDiscRevision);
  image[7]=2; memcpy(image+0x200,"NKIT",4); check(MUDiscNKit);
  image[0x200]=0; check(MUDiscTable);
  be(image+0x424,0x800); be(image+0x428,64);
  auto t=image+0x800;
  t[0]=1; be(t+8,3); t[12]=1; be(t+20,3);
  be(t+24,6); be(t+28,0x880); be(t+32,4);
  memcpy(t+36,"audio\0Tune.hps",15); memcpy(image+0x880,"TEST",4);
  check(MUDiscOK);
  assert(host.disc_status() != 0);
  auto result=mu_ios_disc(path,1);
  assert(result.error==0 && result.tracks==1 && result.files==1);
  assert(host.disc_status()==0 && host.disc_entrynum("audio/tune.hps")==2);
  assert(host.disc_entrynum("/AUDIO/TUNE.HPS")==2 && host.disc_entrynum("missing")==-1);
  uint32_t offset, length;
  assert(!host.disc_file(-1,&offset,&length) && !host.disc_file(1,&offset,&length));
  assert(host.disc_file(2,&offset,&length) && offset==0x880 && length==4);
  char out[32]{};
  int status=0;
  host.disc_read(offset,out,length,done,&status);
  assert(status==4 && memcmp(out,"TEST",4)==0);
  host.disc_read(0xffffffff,out,2,done,&status); assert(status==-1);
  assert(host.disc_id(out,32)==32 && memcmp(out,"GALE01",6)==0);
  be(t+20,5); check(MUDiscTable); be(t+20,3);
  be(t+28,1459978240); check(MUDiscTable); be(t+28,0x880);
  be(t+24,0xFFFFFF); check(MUDiscTable); be(t+24,6);
  be(image+0x428,0xFFFFFFFF); check(MUDiscTable); be(image+0x428,64);
  check(MUDiscOK);
  uint8_t pixels[96*32*4]{};
  assert(!mu_ios_banner(pixels,sizeof pixels));
  // A synthetic 96x32 RGB5A3 banner, only its first pixel is solid red.
  be(t+8,4); be(t+36,15); be(t+40,0x1000); be(t+44,32+96*32*2);
  memcpy(t+48,"audio\0Tune.hps\0opening.bnr",27);
  be(image+0x428,80);
  uint8_t bnr[34]{'B','N','R','1'};
  bnr[32] = 0xfc;
  assert(pwrite(fd,bnr,sizeof bnr,0x1000)==sizeof bnr);
  check(MUDiscOK);
  assert(mu_ios_disc(path,1).files==2);
  assert(!mu_ios_banner(pixels,1) && mu_ios_banner(pixels,sizeof pixels));
  assert(pixels[0]==255 && !pixels[1] && !pixels[2] && pixels[3]==255 && !pixels[7]);
  mu_ios_unmount(); assert(host.disc_status()!=0);
  close(fd);
  puts("PASS  disc, FST, host callbacks, four ports, MOBILE and matchmaking routing");
}
