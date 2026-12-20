// Statically linked native MU arm64 image. All game code is part of the application.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "static_game.h"
#include <array>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <mach/mach.h>
#include <sys/stat.h>

extern "C" {
uintptr_t mu_ios_memory_base = 0;
#define BOUNDS(name) extern uint8_t mu_native_##name[], mu_native_##name##_end[]
BOUNDS(text); BOUNDS(rodata); BOUNDS(data); BOUNDS(bss);
#undef BOUNDS
using Initializer = void(*)();
extern Initializer mu_ios_init_begin[], mu_ios_init_end[];
void mu_apple_sincosf(float x, float *s, float *c) { *s=std::sin(x); *c=std::cos(x); }
int mu_apple_mkdir(const char *path,uint32_t mode) { return ::mkdir(path,mode_t(mode)); }
struct GuestDirent { uint64_t ino; int64_t off; uint16_t length; uint8_t type; char name[256]; };
GuestDirent *mu_apple_readdir(DIR *dir) {
  static thread_local GuestDirent entry{};
  while (const dirent *item=::readdir(dir)) {
    if (item->d_namlen >= sizeof entry.name) continue;
    entry.ino=item->d_ino; entry.off=item->d_seekoff; entry.type=item->d_type;
    entry.length=sizeof entry;
    std::memcpy(entry.name,item->d_name,item->d_namlen+1);
    return &entry;
  }
  return nullptr;
}
}
namespace {
constexpr size_t memsize=40u<<20, cachesize=16384;
uintptr_t cache=0;
struct Segment {
  uint8_t *begin,*end;
  uint32_t guest;
  size_t size() const { return uintptr_t(end)-uintptr_t(begin); }
};
Segment sections[] = {
  {mu_native_text,mu_native_text_end,0x82800000},
  {mu_native_rodata,mu_native_rodata_end,0x82e00000},
  {mu_native_data,mu_native_data_end,0x83000000},
  {mu_native_bss,mu_native_bss_end,0x83200000}
};
std::vector<uint8_t> initial;
}

namespace mu_static {
bool reserve(std::string *error) {
  if (mu_ios_memory_base) return true;
  // The SDK truncates raw heap pointers to u32 for alignment. Preserve the low
  // bits of MEM1 in an unoccupied data range. Never replace a mapping.
  for (uintptr_t high=2;high<=256;++high) {
    vm_address_t mem=(high<<32)|0x80000000U;
    vm_address_t lc=(high<<32)|0xe0000000U;
    if (vm_allocate(mach_task_self(),&mem,memsize,VM_FLAGS_FIXED)!=KERN_SUCCESS) continue;
    if (vm_allocate(mach_task_self(),&lc,cachesize,VM_FLAGS_FIXED)==KERN_SUCCESS) {
      mu_ios_memory_base=mem;
      cache=lc;
      return true;
    }
    vm_deallocate(mach_task_self(),mem,memsize);
  }
  if (error) *error="No compatible 40 MB data window is available on this device.";
  return false;
}
void release() {
  if (!mu_ios_memory_base) return;
  vm_deallocate(mach_task_self(),mu_ios_memory_base,memsize);
  vm_deallocate(mach_task_self(),cache,cachesize);
  mu_ios_memory_base=cache=0;
}
bool prepare(std::vector<MuStateRegion>& mappings,std::vector<MuStateRegion>& writable,std::string *error) {
  for (size_t i=0;i<std::size(sections);++i) {
    const auto &s=sections[i];
    uint32_t limit = i+1==std::size(sections) ? 0x84000000 : sections[i+1].guest;
    if (s.size()>limit-s.guest) { if (error) *error="Native image exceeds guest address range."; return false; }
    mappings.push_back({s.begin,uint32_t(s.size())});
    if (i>=2) writable.push_back(mappings.back());
  }
  auto &data=sections[2], &bss=sections[3];
  if (initial.empty()) initial.assign(data.begin,data.end);
  else std::memcpy(data.begin,initial.data(),data.size());
  std::memset(bss.begin,0,bss.size());
  for (auto p=mu_ios_init_begin;p!=mu_ios_init_end;++p) if (*p) (*p)();
  return true;
}
uint8_t *audio(uint32_t addr,uint32_t size) {
  // AXOut sends the native low word of the command list in DSP mail. Unlike
  // a GX texture address this names an SDK buffer in writable static storage.
  for (size_t i=2;i<std::size(sections);++i) {
    const auto& s=sections[i];
    const uint32_t offset=addr-uint32_t(uintptr_t(s.begin));
    if (uint64_t(offset)+size<=s.size()) return s.begin+offset;
  }
  return memory(addr,size);
}
uint8_t *memory(uint32_t addr,uint32_t size) {
  // GX provides physical addresses. A small ASLR slide can give an
  // executable section the same low word as a texture in MEM1. Resolve the
  // console bus first. The CPU and DSP have separate pointer conventions.
  if (addr<(64u<<20)) addr+=0x80000000;
  if (addr>=0xc0000000 && addr<0xc4000000) addr-=0x40000000;
  const uint64_t end=uint64_t(addr)+size;
  if (addr>=0x80000000 && end<=0x82800000 && mu_ios_memory_base)
    return reinterpret_cast<uint8_t*>(mu_ios_memory_base+(addr-0x80000000));
  if (addr>=0xe0000000 && end<=0xe0000000+cachesize && cache)
    return reinterpret_cast<uint8_t*>(cache+(addr-0xe0000000));
  for (const auto &s:sections)
    if (addr>=s.guest && end<=s.guest+s.size()) return s.begin+(addr-s.guest);
  for (const auto& s:sections) {
    for (uint32_t base:{addr,addr^0x80000000u}) {
      uint32_t off=base-uint32_t(uintptr_t(s.begin));
      if (uint64_t(off)+size<=s.size()) return s.begin+off;
    }
  }
  return nullptr;
}
}
extern "C" int mu_ios_text_address(const void *p) {
  const auto address=reinterpret_cast<uintptr_t>(p);
  if (mu_ios_memory_base && address-mu_ios_memory_base<memsize) return 1;
  for (const auto& s:sections) if (address-uintptr_t(s.begin)<s.size()) return 1;
  return 0;
}
uintptr_t mu_ios_widen(uint32_t raw) {
  // Disc unions also store small scalar IDs (e.g. WaitStruct's animation
  // index). CPU widening must preserve their low word. They aren't physical
  // GX addresses in the first page of MEM1.
  if (raw < 4096) return raw;
  // Old SDK casts of native pointers can also retain their actual low word.
  for (const auto &s:sections) {
    uint32_t off=raw-uint32_t(uintptr_t(s.begin));
    if (off<s.size()) return uintptr_t(s.begin)+off;
  }
  if (auto *p=mu_static::memory(raw,0)) return uintptr_t(p);
  return (mu_ios_memory_base & ~uintptr_t(0xffffffff)) | raw;
}
uint32_t mu_ios_narrow(uintptr_t p) {
  for (const auto &s:sections) if (p>=uintptr_t(s.begin) && p<uintptr_t(s.end))
    return s.guest+uint32_t(p-uintptr_t(s.begin));
  return uint32_t(p);
}
