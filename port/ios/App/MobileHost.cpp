// SPDX-License-Identifier: GPL-2.0-or-later
#include "MobileHost.h"
#include "../../runtime/hle/slippi_version.h"
#include "../../runtime/gx/gx_texture.h"
#include "../../runtime/hle/mobile_platform.h"
#include "../../runtime/host/pad_bits.h"
#include "../../runtime/host/disc_fst_paths.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <unistd.h>

namespace {
constexpr uint32_t discSize = 1459978240;
struct File { uint32_t offset, size; bool present; };
struct Image {
  int fd = -1;
  std::vector<File> entries;
  std::unordered_map<std::string, int> paths;
  ~Image() { if (fd >= 0) close(fd); }
  bool read(uint32_t at, void *dst, uint32_t count) const {
    if (!dst || at > discSize || count > discSize - at) return false;
    return pread(fd, dst, count, at) == static_cast<ssize_t>(count);
  }
};
std::shared_ptr<Image> mounted;
std::mutex discLock, inputLock;
std::array<MuPadStatus, 4> ports = [] {
  std::array<MuPadStatus, 4> p{};
  for (auto &pad : p) pad.err = -1;
  return p;
}();
std::shared_ptr<Image> current() {
  std::lock_guard lock(discLock);
  return mounted;
}
uint32_t word(const uint8_t *b) {
  return uint32_t(b[0])<<24 | uint32_t(b[1])<<16 | uint32_t(b[2])<<8 | b[3];
}
std::string key(std::string path) {
  while (path.compare(0, 2, "./") == 0) path.erase(0, 2);
  if (path.empty() || path[0] != '/') path.insert(0, "/");
  for (char &c : path) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  return path;
}
bool indexFiles(Image &disc, const std::vector<uint8_t> &table) {
  const auto count = word(table.data()+8);
  if (table[0] != 1 || count < 2 || count > table.size()/12 || count > 65536) return false;
  disc.entries.resize(count);
  struct Dir { uint32_t index, end; std::string path; };
  std::vector<Dir> stack{{0, count, ""}};
  for (uint32_t i = 1; i < count; i++) {
    while (i >= stack.back().end) stack.pop_back();
    const auto *entry = &table[i*12];
    const uint32_t name = count*12 + (word(entry)&0xffffff);
    if (name >= table.size()) return false;
    auto start = reinterpret_cast<const char*>(&table[name]);
    const auto len = strnlen(start, std::min<size_t>(256, table.size()-name));
    if (!len || len == 256 || name + len >= table.size()) return false;
    const std::string component(start, len);
    if (component.find('/') != std::string::npos || component == ".." || component == ".") return false;
    const std::string path = stack.back().path + "/" + component;
    if (path.size() > 512) return false;
    const auto a = word(entry+4), b = word(entry+8);
    if (entry[0] == 1) {
      if (a != stack.back().index || b <= i || b > stack.back().end || stack.size() > 32) return false;
      stack.push_back({i, b, path});
    } else {
      if (entry[0] || a > discSize || b > discSize-a) return false;
      disc.paths.emplace(key(path), i);
      disc.entries[i] = {a, b, true};
    }
  }
  return !disc.paths.empty();
}
float unit(float x) { return std::isfinite(x) ? std::clamp(x, -1.f, 1.f) : 0.f; }
void stick(float x, float y, float dead, int8_t &outX, int8_t &outY) {
  x = unit(x); y = unit(y);
  float len = std::hypot(x,y);
  if (len <= dead) return;
  float scale = 80 * (std::min(len,1.f)-dead) / ((1-dead)*len);
  outX = std::lround(x*scale); outY = std::lround(y*scale);
}
}

MUDiscInfo mu_ios_disc(const char *path, int mount) {
  auto d = std::make_shared<Image>();
  if (!path || (d->fd = open(path, O_RDONLY)) < 0) return {MUDiscIO,0,0};
  struct stat s{};
  if (fstat(d->fd, &s)) return {MUDiscIO,0,0};
  uint8_t head[0x440];
  if (s.st_size < off_t(sizeof head)) return {MUDiscSize,0,0};
  if (!d->read(0, head, sizeof head)) return {MUDiscIO,0,0};
  if (memcmp(head, "GALE01",6) || word(head+0x1c) != 0xc2339f3d) return {MUDiscRegion,0,0};
  if (head[7] != 2) return {MUDiscRevision,0,0};
  if (!memcmp(head+0x200,"NKIT",4)) return {MUDiscNKit,0,0};
  if (s.st_size != discSize) return {MUDiscSize,0,0};
  const uint32_t at = word(head+0x424), n = word(head+0x428);
  if (at < sizeof head || n < 24 || n > 8*1024*1024) return {MUDiscTable,0,0};
  std::vector<uint8_t> table(n);
  std::vector<std::string> tracks;
  if (!d->read(at,table.data(),n) || !indexFiles(*d,table) ||
      !host::disc_fst::music_paths(table,&tracks) || tracks.empty()) return {MUDiscTable,0,0};
  if (mount) { std::lock_guard lock(discLock); mounted = d; }
  return {MUDiscOK,uint32_t(d->paths.size()),uint32_t(tracks.size())};
}
void mu_ios_unmount() { std::lock_guard lock(discLock); mounted.reset(); }

MuPadStatus mu_ios_pad(uint32_t actions, float x, float y, float cx, float cy,
                       float left, float right, float deadzone) {
  MuPadStatus pad{};
  for (size_t i=0; i<std::size(host::kActionPadBit); ++i)
    if (actions & (1u<<i)) pad.button |= host::kActionPadBit[i];
  float dead = std::clamp(unit(deadzone),0.f,0.8f);
  stick(x,y,dead,pad.stick_x,pad.stick_y);
  stick(cx,cy,dead,pad.sub_x,pad.sub_y);
  pad.trigger_l = std::lround(std::max(0.f,unit(left))*255);
  pad.trigger_r = std::lround(std::max(0.f,unit(right))*255);
  return pad;
}
void mu_ios_publish(const MuPadStatus pads[4]) {
  std::lock_guard lock(inputLock);
  std::copy_n(pads,4,ports.begin());
}
void mu_ios_attach_io(MuHostApi *api) {
  api->pad_read = [](MuPadStatus *out) {
    std::lock_guard lock(inputLock);
    std::copy(ports.begin(),ports.end(),out);
  };
  api->disc_entrynum = [](const char *path) -> int32_t {
    auto d = current();
    if (!d || !path) return -1;
    auto it = d->paths.find(key(path));
    return it == d->paths.end() ? -1 : it->second;
  };
  api->disc_file = [](int32_t i, uint32_t *start, uint32_t *length) -> int32_t {
    auto d = current();
    if (!d || i < 0 || size_t(i) >= d->entries.size() || !d->entries[i].present) return 0;
    if (start) *start = d->entries[i].offset;
    if (length) *length = d->entries[i].size;
    return 1;
  };
  api->disc_read = [](uint32_t at,void *dst,uint32_t size,MuDiscDone done,void *user) {
    auto d = current();
    bool ok = d && d->read(at,dst,size);
    if (done) done(ok ? int32_t(size) : -1,user);
  };
  api->disc_status = []() -> int32_t { return current() ? 0 : -1; };
  api->disc_id = [](void *dst, uint32_t size) -> uint32_t {
    auto d = current();
    auto length = std::min(size,32u);
    return d && d->read(0,dst,length) ? length : 0;
  };
}

MuPadStatus mu_ios_read_port(int32_t port) {
  static const MuHostApi io = [] {
    MuHostApi api{};
    mu_ios_attach_io(&api);
    return api;
  }();
  MuPadStatus pads[4]{};
  io.pad_read(pads);
  if (port >= 0 && port < 4) return pads[port];
  MuPadStatus invalid{};
  invalid.err = -1;
  return invalid;
}

int mu_ios_recent(int64_t timestamp, int64_t now) {
  return mu::platform::recent(timestamp,now);
}

int mu_ios_banner(uint8_t *rgba, uint32_t capacity) {
  if (!rgba || capacity < 96 * 32 * 4) return 0;
  auto disc = current();
  if (!disc) return 0;
  auto it = disc->paths.find("/opening.bnr");
  if (it == disc->paths.end()) return 0;
  const File file = disc->entries[it->second];
  constexpr uint32_t format = 5;  // GX_TF_RGB5A3
  std::vector<uint8_t> bytes(32 + gx::texture_level_bytes(96, 32, format));
  if (file.size < bytes.size() || !disc->read(file.offset,bytes.data(),uint32_t(bytes.size())) ||
      (memcmp(bytes.data(),"BNR1",4) && memcmp(bytes.data(),"BNR2",4))) return 0;
  std::vector<uint8_t> decoded;
  gx::decode_texture(bytes.data()+32,96,32,format,nullptr,0,decoded);
  if (decoded.size() != 96*32*4) return 0;
  memcpy(rgba,decoded.data(),decoded.size());
  return 1;
}

int32_t mu_ios_slippi_version(const char *latest) {
  if (!latest || !slippi::release_version_valid(latest)) return 0;
  return slippi::version_newer(latest, slippi::netplay_version) ? -1 : 1;
}
