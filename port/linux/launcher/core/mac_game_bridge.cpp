// See mac_game_bridge.h. Adapter reads and the YGPM mirror follow port/mac/orca_bridge.h.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef __APPLE__
#include "mac_game_bridge.h"
#include "pad_mirror_posix.h"
#include <curl/curl.h>
#include <libusb.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <spawn.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

namespace mac_game_bridge {
namespace {
using yougame::pad_mirror::PadMirror;
using Json = nlohmann::json;
constexpr uint16_t kVendor = 0x057e, kProduct = 0x0337;

struct Adapter {
  libusb_context* context = nullptr;
  libusb_device_handle* device = nullptr;
  ~Adapter() {
    if (device) { libusb_release_interface(device, 0); libusb_close(device); }
    if (context) libusb_exit(context);
  }
  bool open(std::string* why) {
    if (libusb_init(&context)) { if (why) *why = "USB is unavailable"; return false; }
    libusb_device** list = nullptr;
    const ssize_t count = libusb_get_device_list(context, &list);
    for (ssize_t i = 0; i < count; ++i) {
      libusb_device_descriptor d{};
      if (!libusb_get_device_descriptor(list[i], &d) && d.idVendor == kVendor && d.idProduct == kProduct) {
        if (libusb_open(list[i], &device)) device = nullptr;
        break;
      }
    }
    if (count >= 0) libusb_free_device_list(list, 1);
    if (!device) { if (why) *why = "no GameCube adapter"; return false; }
    if (libusb_claim_interface(device, 0)) {
      libusb_close(device); device = nullptr;
      if (why) *why = "the GameCube adapter is in use (quit Dolphin and Slippi)";
      return false;
    }
    unsigned char start = 0x13;
    int n = 0;
    if (libusb_interrupt_transfer(device, 0x02, &start, 1, &n, 500) || n != 1) {
      if (why) *why = "the GameCube adapter did not start; reconnect it";
      return false;
    }
    return true;
  }
  bool read(uint8_t (&report)[37]) {
    int n = 0;
    return !libusb_interrupt_transfer(device, 0x81, report, sizeof report, &n, 200) && n == int(sizeof report) && report[0] == 0x21;
  }
};

void publish(PadMirror& m, const uint8_t (&report)[37], float rate) {
  __atomic_add_fetch(&m.seq, 1u, __ATOMIC_ACQ_REL);
  for (size_t i = 0; i < sizeof report; ++i) __atomic_store_n(&m.report[i], report[i], __ATOMIC_RELAXED);
  __atomic_store_n(&m.connected, 1, __ATOMIC_RELAXED);
  __atomic_add_fetch(&m.reports, 1u, __ATOMIC_RELAXED);
  __atomic_store(&m.rate_hz, &rate, __ATOMIC_RELAXED);
  __atomic_add_fetch(&m.seq, 1u, __ATOMIC_RELEASE);
}

size_t append_body(char* ptr, size_t size, size_t n, void* out) {
  auto& s = *static_cast<std::string*>(out);
  if (s.size() + size * n > (1u << 20)) return 0;
  s.append(ptr, size * n);
  return size * n;
}

// One game run: the adapter, the mirror the game reads, the pipes and the threads that serve them.
struct Run {
  Adapter adapter;
  bool have_adapter = false;
  PadMirror* view = nullptr;
  int mirror_fd = -1;           // read-only; the game inherits it at the same number
  int to_game = -1, from_game = -1;
  std::mutex write_mutex;
  std::atomic<bool> done{false};
  std::string bridge, token;
  ~Run() {
    if (view) munmap(view, sizeof(PadMirror));
    if (mirror_fd >= 0) close(mirror_fd);
    if (to_game >= 0) close(to_game);
    if (from_game >= 0) close(from_game);
  }
  bool make_mirror() {
    char path[] = "/tmp/melee-pad.XXXXXX";
    const int fd = mkstemp(path);
    if (fd < 0) return false;
    mirror_fd = open(path, O_RDONLY);
    unlink(path);
    if (mirror_fd >= 3 && !ftruncate(fd, sizeof(PadMirror))) {
      void* v = mmap(nullptr, sizeof(PadMirror), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
      if (v != MAP_FAILED) view = static_cast<PadMirror*>(v);
    }
    close(fd);
    if (!view) return false;
    std::memcpy(view->magic, "YGPM", 4);
    view->version = 1;
    return true;
  }
  void write_line(const std::string& line) {
    std::lock_guard<std::mutex> lock(write_mutex);
    std::string out = line + "\n";
    for (size_t off = 0; off < out.size();) {
      const ssize_t n = write(to_game, out.data() + off, out.size() - off);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) return;
      off += size_t(n);
    }
  }
  // The launcher's bridge answers the request exactly as it does for a game started with YOUGAME_BRIDGE.
  Json ask_bridge(const Json& request, long timeout_s) {
    if (bridge.empty() || token.empty())
      return {{"ok", false}, {"error", "Sign in with a YouGame code in the Melee Unlocked launcher to play YouGame modes"},
              {"code", "not_signed_in"}};
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> c(curl_easy_init(), curl_easy_cleanup);
    if (!c) return {{"ok", false}, {"error", "Networking is unavailable"}};
    const std::string url = bridge + "/sdk", body = request.dump(), auth = "Authorization: Bearer " + token;
    curl_slist* headers = curl_slist_append(nullptr, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth.c_str());
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> guard(headers, curl_slist_free_all);
    std::string reply;
    curl_easy_setopt(c.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(c.get(), CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c.get(), CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(c.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c.get(), CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(c.get(), CURLOPT_PROXY, "");
    curl_easy_setopt(c.get(), CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(c.get(), CURLOPT_TIMEOUT, timeout_s);
    curl_easy_setopt(c.get(), CURLOPT_WRITEFUNCTION, append_body);
    curl_easy_setopt(c.get(), CURLOPT_WRITEDATA, &reply);
    if (curl_easy_perform(c.get()) != CURLE_OK)
      return {{"ok", false}, {"error", "The Melee Unlocked launcher is not answering. Keep it open while you play YouGame modes."}};
    Json j = Json::parse(reply, nullptr, false);
    if (!j.is_object()) return {{"ok", false}, {"error", "The launcher sent an invalid answer"}};
    return j;
  }
  // A request line from the game: "yg {...,"id":N}". Answered on its own thread (a ticket can wait for a match).
  void request(const std::string& line, const std::shared_ptr<Run>& self) {
    if (line.compare(0, 3, "yg ") != 0) return;
    Json q = Json::parse(line.substr(3), nullptr, false);
    if (!q.is_object() || !q.count("id") || !q["id"].is_number_integer()) return;   // pushes and signals: nothing to answer
    std::thread([self, q]() mutable {
      const auto id = q["id"];
      q.erase("id");
      Json answer = self->ask_bridge(q, 600);
      answer["re"] = id;
      if (!self->done.load()) self->write_line("yg " + answer.dump());
    }).detach();
  }
  void relay(const std::shared_ptr<Run>& self) {
    std::string pending;
    char buf[4096];
    while (true) {
      const ssize_t n = read(from_game, buf, sizeof buf);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) break;
      pending.append(buf, size_t(n));
      for (size_t nl; (nl = pending.find('\n')) != std::string::npos;) {
        std::string line = pending.substr(0, nl);
        pending.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        request(line, self);
      }
      if (pending.size() > (1u << 20)) pending.clear();
    }
    done = true;   // the game closed its end: it has exited
  }
  void poll() {
    uint8_t report[37]{};
    auto start = std::chrono::steady_clock::now();
    unsigned samples = 0;
    float rate = 0;
    while (!done.load()) {
      if (!adapter.read(report)) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
      ++samples;
      const auto now = std::chrono::steady_clock::now();
      const float elapsed = std::chrono::duration<float>(now - start).count();
      if (elapsed >= 0.5f) { rate = samples / elapsed; samples = 0; start = now; }
      publish(*view, report, rate);
    }
    std::fprintf(stderr, "GameCube adapter: %u reports sent to the game\n", view->reports);
  }
};
}  // namespace

bool adapter_present() {
  libusb_context* context = nullptr;
  if (libusb_init(&context)) return false;
  libusb_device** list = nullptr;
  bool found = false;
  const ssize_t count = libusb_get_device_list(context, &list);
  for (ssize_t i = 0; i < count && !found; ++i) {
    libusb_device_descriptor d{};
    found = !libusb_get_device_descriptor(list[i], &d) && d.idVendor == kVendor && d.idProduct == kProduct;
  }
  if (count >= 0) libusb_free_device_list(list, 1);
  libusb_exit(context);
  return found;
}

pid_t spawn(const std::vector<std::string>& argv, std::vector<std::string> env, const std::string& cwd,
            const std::string& stderr_log, const std::string& bridge_url, const std::string& token, std::string* why) {
  auto run = std::make_shared<Run>();
  run->bridge = bridge_url;
  run->token = token;
  std::string adapter_why;
  run->have_adapter = run->adapter.open(&adapter_why);
  if (!run->have_adapter) std::fprintf(stderr, "GameCube adapter: %s; the game starts without it\n", adapter_why.c_str());
  if (!run->make_mirror()) { if (why) *why = "the controller connection could not be set up"; return 0; }
  int input[2], output[2];
  if (pipe(input)) { if (why) *why = std::strerror(errno); return 0; }
  if (pipe(output)) { close(input[0]); close(input[1]); if (why) *why = std::strerror(errno); return 0; }
  run->to_game = input[1];
  run->from_game = output[0];
  fcntl(run->to_game, F_SETNOSIGPIPE, 1);

  for (auto it = env.begin(); it != env.end();) {
    // The bridge's own variables give way to the stdio channel; the Slippi sign-in grant (launcher_core) stays.
    if ((it->rfind("YOUGAME_", 0) == 0 && it->rfind("YOUGAME_SLIPPI_USER_JSON=", 0) != 0) || it->rfind("MELEE_YOUGAME_", 0) == 0) it = env.erase(it);
    else ++it;
  }
  env.push_back("YOUGAME_STDIO=1");
  std::vector<char*> envp, args;
  for (auto& e : env) envp.push_back(e.data());
  envp.push_back(nullptr);
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);

  posix_spawn_file_actions_t actions;
  posix_spawnattr_t attr;
  posix_spawn_file_actions_init(&actions);
  posix_spawnattr_init(&attr);
  // Only stdin, stdout, stderr and the mirror reach the game.
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
  posix_spawn_file_actions_addchdir_np(&actions, cwd.c_str());
  posix_spawn_file_actions_adddup2(&actions, input[0], STDIN_FILENO);
  posix_spawn_file_actions_adddup2(&actions, output[1], STDOUT_FILENO);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, stderr_log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_addinherit_np(&actions, run->mirror_fd);
  pid_t pid = 0;
  const int rc = posix_spawn(&pid, args[0], &actions, &attr, args.data(), envp.data());
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attr);
  close(input[0]);
  close(output[1]);
  if (rc != 0) { if (why) *why = std::strerror(rc); return 0; }

  if (run->have_adapter) {
    uint8_t report[37]{};
    if (run->adapter.read(report)) publish(*run->view, report, 0);
    char line[160];
    std::snprintf(line, sizeof line, "yg {\"push\":{\"type\":\"pads\",\"posix\":{\"version\":1,\"fd\":%d,\"size\":%zu}}}",
                  run->mirror_fd, sizeof(PadMirror));
    run->write_line(line);
    std::thread([run] { run->poll(); }).detach();
  }
  std::thread([run] { run->relay(run); }).detach();
  return pid;
}
}  // namespace mac_game_bridge
#endif
