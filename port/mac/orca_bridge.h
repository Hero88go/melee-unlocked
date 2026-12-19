// Mac adapter bridge. The Intel host consumes YGPM reports, not raw USB.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "pad_mirror_posix.h"
#include <libusb.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <spawn.h>
#include <sys/wait.h>
#include <stdexcept>
#include <unistd.h>
#include <crt_externs.h>

namespace orca {
using namespace yougame::pad_mirror;

struct Adapter {
  libusb_context* context = nullptr;
  libusb_device_handle* device = nullptr;
  Adapter() = default;
  Adapter(const Adapter&) = delete;
  ~Adapter() {
    if (device) { libusb_release_interface(device, 0); libusb_close(device); }
    if (context) libusb_exit(context);
  }
  bool open() {
    if (libusb_init(&context)) throw std::runtime_error("Cannot initialize USB");
    libusb_device** list = nullptr;
    const auto count = libusb_get_device_list(context, &list);
    if (count < 0) throw std::runtime_error("Cannot enumerate USB devices");
    int result = 0;
    for (ssize_t i=0; i<count; ++i) {
      libusb_device_descriptor d{};
      if (!libusb_get_device_descriptor(list[i], &d) && d.idVendor==0x057e && d.idProduct==0x0337) {
        result = libusb_open(list[i], &device);
        break;
      }
    }
    libusb_free_device_list(list, 1);
    if (result || (device && libusb_claim_interface(device, 0)))
      throw std::runtime_error("Cannot access the GameCube adapter. Quit Dolphin and Slippi, then reconnect the controller and retry.");
    if (!device) return false;
    unsigned char start = 0x13;
    int n = 0;
    if (libusb_interrupt_transfer(device, 2, &start, 1, &n, 500) || n != 1)
      throw std::runtime_error("GameCube adapter initialization failed. Reconnect the controller.");
    return true;
  }
  bool read(uint8_t (&report)[37]) {
    int n = 0;
    return !libusb_interrupt_transfer(device, 0x81, report, sizeof report, &n, 200) &&
           n == sizeof report && report[0] == 0x21;
  }
};

inline void publish(PadMirror& m, const uint8_t (&report)[37], float rate) {
  __atomic_add_fetch(&m.seq, 1u, __ATOMIC_ACQ_REL);
  for (size_t i=0; i<sizeof report; ++i) __atomic_store_n(&m.report[i], report[i], __ATOMIC_RELAXED);
  __atomic_store_n(&m.connected, 1, __ATOMIC_RELAXED);
  __atomic_add_fetch(&m.reports, 1u, __ATOMIC_RELAXED);
  __atomic_store(&m.rate_hz, &rate, __ATOMIC_RELAXED);
  __atomic_add_fetch(&m.seq, 1u, __ATOMIC_RELEASE);
}

// The file is unlinked before launch and the game inherits only a read-only descriptor.
struct Mirror {
  PadMirror* view = nullptr;
  int reader = -1;
  Mirror() = default;
  Mirror(const Mirror&) = delete;
  void create() {
    char path[] = "/tmp/melee-pad.XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0) throw std::runtime_error("Cannot create adapter mirror");
    reader = open(path, O_RDONLY);
    unlink(path);
    if (reader >= 3 && !ftruncate(fd, sizeof(PadMirror)))
      view = static_cast<PadMirror*>(mmap(nullptr, sizeof(PadMirror), PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0));
    close(fd);
    if (!view || view == MAP_FAILED) throw std::runtime_error("Cannot map adapter reports");
    memcpy(view->magic, "YGPM", 4);
    view->version = 1;
  }
  ~Mirror() {
    if (reader >= 0) close(reader);
    if (view && view != MAP_FAILED) munmap(view, sizeof(PadMirror));
  }
};

inline int test(Adapter& adapter) {
  Mirror m;
  m.create();
  Reader reader;
  if (!reader.attach({m.reader, sizeof(PadMirror)})) throw std::runtime_error("Mirror attachment failed");
  uint8_t report[37]{}, copy[37]{};
  unsigned ports = 0;
  for (int i=0; i<100; ++i) {
    if (!adapter.read(report)) throw std::runtime_error("No valid USB report");
    publish(*m.view, report, 0);
    if (!reader.read(copy) || memcmp(copy, report, sizeof copy)) throw std::runtime_error("Adapter report mismatch");
    for (int j=0; j<4; ++j) if (copy[1+j*9] & 0x30) ports |= 1u << j;
  }
  std::printf("100 USB reports verified through game reader, connected port mask 0x%x\n", ports);
  return ports ? 0 : 1;
}

// This launcher provides local controllers only. Reply promptly to app service
// requests so the host does not wait for an account or matchmaking service.
inline void offlineReplies(int fromGame, int toGame) {
  FILE* stream = fdopen(fromGame, "r");
  if (!stream) { close(fromGame); return; }
  char line[8192];
  while (fgets(line, sizeof line, stream)) {
    if (strncmp(line, "yg ", 3)) continue;
    @autoreleasepool {
      NSData* data = [NSData dataWithBytes:line+3 length:strlen(line+3)];
      id obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
      if ([obj isKindOfClass:[NSDictionary class]] && [obj[@"id"] isKindOfClass:[NSNumber class]])
        dprintf(toGame, "yg {\"re\":%lld,\"ok\":false,\"error\":\"offline\"}\n", [obj[@"id"] longLongValue]);
    }
  }
  fclose(stream);
}

inline int launch(Adapter& adapter, char** args) {
  uint8_t report[37]{};
  if (!adapter.read(report)) throw std::runtime_error("Cannot read GameCube adapter reports");
  Mirror m;
  m.create();
  publish(*m.view, report, 0);
  int input[2], output[2];
  if (pipe(input) || pipe(output)) throw std::runtime_error("Cannot create game pipes");
  posix_spawn_file_actions_t actions;
  posix_spawnattr_t attr;
  if (posix_spawn_file_actions_init(&actions) || posix_spawnattr_init(&attr) ||
      posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT) ||
      posix_spawn_file_actions_adddup2(&actions, input[0], STDIN_FILENO) ||
      posix_spawn_file_actions_adddup2(&actions, output[1], STDOUT_FILENO) ||
      posix_spawn_file_actions_addinherit_np(&actions, STDERR_FILENO) ||
      posix_spawn_file_actions_addinherit_np(&actions, m.reader) ||
      setenv("YOUGAME_STDIO", "1", 1))
    throw std::runtime_error("Cannot prepare game controller connection");
  pid_t child;
  int result = posix_spawn(&child, args[0], &actions, &attr, args, *_NSGetEnviron());
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attr);
  close(input[0]); close(output[1]);
  if (result) throw std::runtime_error(strerror(result));
  int writer = input[1];
  fcntl(writer, F_SETNOSIGPIPE, 1);
  dprintf(writer, "yg {\"push\":{\"type\":\"pads\",\"posix\":{\"version\":1,\"fd\":%d,\"size\":%zu}}}\n", m.reader, sizeof(PadMirror));
  std::thread replies(offlineReplies, output[0], writer);
  std::atomic<bool> done{false};
  std::thread poll([&] {
    auto start = Reader::Clock::now();
    unsigned samples = 0;
    float rate = 0;
    while (!done.load()) {
      if (!adapter.read(report)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        continue; // Reader releases stale inputs after 500 ms.
      }
      ++samples;
      auto now = Reader::Clock::now();
      float elapsed = std::chrono::duration<float>(now-start).count();
      if (elapsed >= 0.5f) { rate = samples/elapsed; samples = 0; start = now; }
      publish(*m.view, report, rate);
    }
  });
  int status = 0;
  pid_t waited;
  do { waited = waitpid(child, &status, 0); } while (waited < 0 && errno == EINTR);
  done = true;
  poll.join();
  replies.join();
  close(writer);
  std::fprintf(stderr, "GameCube adapter: %u reports sent\n", m.view->reports);
  return waited == child && WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
}
