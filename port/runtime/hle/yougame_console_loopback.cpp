// Tests only: the loopback SessionLink of yougame_console_loopback.h.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "yougame_console_loopback.h"
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace yougame::console::loopback {
namespace {
#ifdef _WIN32
using Socket = SOCKET;
const Socket kNoSocket = INVALID_SOCKET;
void close_socket(Socket s) { closesocket(s); }
#else
using Socket = int;
const Socket kNoSocket = -1;
void close_socket(Socket s) { ::close(s); }
#endif
constexpr uint32_t kNone = UINT32_MAX;
constexpr uint8_t kVersion = 1;
constexpr uint8_t kData = 1, kBye = 2;
constexpr size_t kMaxPads = 64, kMaxDigests = 32;
constexpr size_t kPadBytes = 11, kHeader = 17;
constexpr uint64_t kSilenceMs = 10000;   // after first contact; the frame-0 barrier covers the boot
constexpr uint32_t kKeep = 4096;         // received history kept behind the newest frame

uint64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
void put(std::vector<uint8_t>& b, uint64_t v, int n) { for (int i = n - 1; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i))); }
uint64_t get(const uint8_t* b, size_t& at, int n) { uint64_t v = 0; while (n--) v = (v << 8) | b[at++]; return v; }

class Link final : public SessionLink {
public:
  Link(Socket s, int my_port, uint16_t peer) : socket_(s), my_port_(my_port), peer_port_(3 - my_port) {
    std::memset(&peer_, 0, sizeof peer_);
    peer_.sin_family = AF_INET;
    peer_.sin_port = htons(peer);
    peer_.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    frame_zero_barrier = true;   // like a live link: wait for the other seat's frame-0 digest
    worker_ = std::thread([this] { service(); });
  }
  ~Link() override {
    { std::lock_guard<std::mutex> lock(mutex_); stop_ = true; }
    if (worker_.joinable()) worker_.join();
    // Say goodbye so the other seat ends its session at once instead of waiting out the silence.
    for (int i = 0; i < 3; ++i) send_packet(kBye);
    close_socket(socket_);
  }
  void send_pad(uint32_t frame, const MuPadStatus& pad) override {
    std::lock_guard<std::mutex> lock(mutex_);
    out_pads_[frame] = pad;
    dirty_ = true;
  }
  std::optional<MuPadStatus> pad(int port, uint32_t frame) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (port != peer_port_) return std::nullopt;
    auto it = in_pads_.find(frame);
    if (it == in_pads_.end()) return std::nullopt;
    return it->second;
  }
  void send_digest(uint32_t frame, uint64_t digest) override {
    std::lock_guard<std::mutex> lock(mutex_);
    out_digests_[next_serial_++] = {frame, digest};
    dirty_ = true;
  }
  std::optional<uint64_t> digest(int port, uint32_t frame) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (port != peer_port_) return std::nullopt;
    auto it = in_digests_.find(frame);
    if (it == in_digests_.end()) return std::nullopt;
    return it->second;
  }
  void pump(int wait_ms) override {
    // The service thread does the I/O; a wait just lets it deliver something first.
    if (wait_ms <= 0) return;
    std::unique_lock<std::mutex> lock(mutex_);
    const auto seen = received_;
    arrived_.wait_for(lock, std::chrono::milliseconds(wait_ms), [&] { return received_ != seen || !lost_.empty(); });
  }
  std::optional<std::string> lost() const override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (lost_.empty()) return std::nullopt;
    return lost_;
  }

private:
  struct Digest { uint32_t frame; uint64_t value; };

  void service() {
    uint64_t last_send = 0;
    for (;;) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) return;
      }
      fd_set read;
      FD_ZERO(&read);
      FD_SET(socket_, &read);
      timeval tv{0, 2000};
      if (select(int(socket_ + 1), &read, nullptr, nullptr, &tv) > 0) receive_all();
      const uint64_t now = now_ms();
      bool send = false;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool pending = !out_pads_.empty() || !out_digests_.empty();
        // New data at once; unacknowledged data again every 5 ms; otherwise a keepalive every 50 ms.
        send = dirty_ || now - last_send >= (pending ? 5u : 50u);
        if (contacted_ && lost_.empty() && now - last_heard_ >= kSilenceMs) {
          lost_ = "loopback: the other seat went silent";
          arrived_.notify_all();
        }
      }
      if (send) { send_packet(kData); last_send = now; }
    }
  }

  void send_packet(uint8_t kind) {
    std::vector<uint8_t> b;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      b.insert(b.end(), {'M', 'U', 'L', 'B', kVersion, uint8_t(my_port_), kind});
      std::vector<std::pair<uint32_t, MuPadStatus>> pads;
      std::vector<std::pair<uint32_t, Digest>> digests;
      if (kind == kData) {
        for (auto it = out_pads_.begin(); it != out_pads_.end() && pads.size() < kMaxPads; ++it) pads.push_back(*it);
        for (auto it = out_digests_.begin(); it != out_digests_.end() && digests.size() < kMaxDigests; ++it)
          digests.push_back(*it);
      }
      b.push_back(uint8_t(pads.size()));
      b.push_back(uint8_t(digests.size()));
      put(b, in_pad_through_ < 0 ? kNone : uint32_t(in_pad_through_), 4);
      put(b, in_serial_through_ < 0 ? kNone : uint32_t(in_serial_through_), 4);
      for (const auto& [frame, p] : pads) {
        put(b, frame, 4);
        put(b, p.button, 2);
        for (auto v : {uint8_t(p.stick_x), uint8_t(p.stick_y), uint8_t(p.sub_x), uint8_t(p.sub_y),
                       p.trigger_l, p.trigger_r, p.analog_a, p.analog_b, uint8_t(p.err)}) b.push_back(v);
      }
      for (const auto& [serial, d] : digests) { put(b, serial, 4); put(b, d.frame, 4); put(b, d.value, 8); }
      dirty_ = false;
    }
    sendto(socket_, reinterpret_cast<const char*>(b.data()), int(b.size()), 0,
           reinterpret_cast<const sockaddr*>(&peer_), sizeof peer_);
  }

  void receive_all() {
    uint8_t b[2048];
    for (;;) {
      sockaddr_in from{};
#ifdef _WIN32
      int from_size = sizeof from;
      u_long available = 0;
      if (ioctlsocket(socket_, FIONREAD, &available) != 0 || available == 0) return;
#else
      socklen_t from_size = sizeof from;
#endif
      const int n = int(recvfrom(socket_, reinterpret_cast<char*>(b), int(sizeof b), 0,
                                 reinterpret_cast<sockaddr*>(&from), &from_size));
      if (n <= 0) return;
      // Only the other seat, on this machine.
      if (from.sin_addr.s_addr != htonl(INADDR_LOOPBACK) || from.sin_port != peer_.sin_port) continue;
      handle(b, size_t(n));
#ifndef _WIN32
      fd_set read;
      FD_ZERO(&read);
      FD_SET(socket_, &read);
      timeval tv{0, 0};
      if (select(socket_ + 1, &read, nullptr, nullptr, &tv) <= 0) return;
#endif
    }
  }

  void handle(const uint8_t* b, size_t n) {
    if (n < kHeader || std::memcmp(b, "MULB", 4) || b[4] != kVersion || b[5] != peer_port_) return;
    const uint8_t kind = b[6];
    const size_t pads = b[7], digests = b[8];
    if (pads > kMaxPads || digests > kMaxDigests || n != kHeader + pads * (4 + kPadBytes) + digests * 16) return;
    size_t at = 9;
    const uint32_t ack_pad = uint32_t(get(b, at, 4)), ack_serial = uint32_t(get(b, at, 4));
    std::lock_guard<std::mutex> lock(mutex_);
    contacted_ = true;
    last_heard_ = now_ms();
    if (kind == kBye) {
      if (lost_.empty()) lost_ = "loopback: the other seat closed the session";
      arrived_.notify_all();
      return;
    }
    if (ack_pad != kNone) out_pads_.erase(out_pads_.begin(), out_pads_.upper_bound(ack_pad));
    if (ack_serial != kNone) out_digests_.erase(out_digests_.begin(), out_digests_.upper_bound(ack_serial));
    for (size_t i = 0; i < pads; ++i) {
      const uint32_t frame = uint32_t(get(b, at, 4));
      MuPadStatus p{};
      p.button = uint16_t(get(b, at, 2));
      p.stick_x = int8_t(b[at++]); p.stick_y = int8_t(b[at++]); p.sub_x = int8_t(b[at++]); p.sub_y = int8_t(b[at++]);
      p.trigger_l = b[at++]; p.trigger_r = b[at++]; p.analog_a = b[at++]; p.analog_b = b[at++]; p.err = int8_t(b[at++]);
      if (in_pad_through_ >= 0 && int64_t(frame) <= in_pad_through_) continue;
      in_pads_.emplace(frame, p);
    }
    while (in_pads_.count(uint32_t(in_pad_through_ + 1))) ++in_pad_through_;
    if (in_pad_through_ > int64_t(kKeep))
      in_pads_.erase(in_pads_.begin(), in_pads_.lower_bound(uint32_t(in_pad_through_ - kKeep)));
    for (size_t i = 0; i < digests; ++i) {
      const uint32_t serial = uint32_t(get(b, at, 4)), frame = uint32_t(get(b, at, 4));
      const uint64_t value = get(b, at, 8);
      if (in_serial_through_ >= 0 && int64_t(serial) <= in_serial_through_) continue;
      in_serials_.insert({serial, frame});
      in_digests_[frame] = value;
    }
    while (in_serials_.count(uint32_t(in_serial_through_ + 1))) in_serials_.erase(uint32_t(++in_serial_through_));
    if (!in_digests_.empty() && in_digests_.rbegin()->first > kKeep * 4)
      in_digests_.erase(in_digests_.begin(), in_digests_.lower_bound(in_digests_.rbegin()->first - kKeep * 4));
    ++received_;
    arrived_.notify_all();
  }

  Socket socket_;
  const int my_port_, peer_port_;
  sockaddr_in peer_;
  std::thread worker_;
  mutable std::mutex mutex_;
  std::condition_variable arrived_;
  bool stop_ = false, dirty_ = false, contacted_ = false;
  uint64_t last_heard_ = 0, received_ = 0;
  std::string lost_;
  std::map<uint32_t, MuPadStatus> out_pads_;
  std::map<uint32_t, Digest> out_digests_;
  uint32_t next_serial_ = 0;
  std::map<uint32_t, MuPadStatus> in_pads_;
  int64_t in_pad_through_ = -1;
  std::map<uint32_t, uint32_t> in_serials_;   // received serials above the contiguous run
  int64_t in_serial_through_ = -1;
  std::map<uint32_t, uint64_t> in_digests_;
};

bool number(const char*& p, long lo, long hi, long& out) {
  char* end = nullptr;
  const long v = std::strtol(p, &end, 10);
  if (end == p || v < lo || v > hi) return false;
  out = v;
  p = end;
  return true;
}
}  // namespace

std::optional<Request> parse(const char* value) {
  if (!value || !*value) return std::nullopt;
  const char* p = value;
  long port = 0, local = 0, peer = 0;
  if (!number(p, 1, 2, port) || *p++ != ',' || !number(p, 1024, 65535, local) || *p++ != ',' ||
      !number(p, 1024, 65535, peer) || *p != '\0' || local == peer)
    return std::nullopt;
  return Request{int(port), uint16_t(local), uint16_t(peer)};
}

SessionConfig config(const Request& r) {
  SessionConfig c;
  c.session_id = "loopback-test";
  c.room = "LOOPBACK";
  c.my_port = r.my_port;
  c.ports = {1, 2};
  c.seed = 0x5eed1234cafef00dull;
  c.epoch_ms = 1793443200000LL;   // a fixed boot clock: both seats' OS time starts here
  c.input_delay = 3;
  c.default_card = true;          // both seats get the same fresh card (no host save to share)
  return c;
}

std::unique_ptr<SessionLink> open(const Request& r, std::string& error) {
#ifdef _WIN32
  static const bool started = [] { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data) == 0; }();
  if (!started) { error = "loopback: no sockets"; return nullptr; }
#endif
  Socket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == kNoSocket) { error = "loopback: no socket"; return nullptr; }
  sockaddr_in at{};
  at.sin_family = AF_INET;
  at.sin_port = htons(r.local);
  at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // 127.0.0.1 only: nothing reaches another machine
  if (bind(s, reinterpret_cast<const sockaddr*>(&at), sizeof at) != 0) {
    close_socket(s);
    error = "loopback: cannot bind 127.0.0.1:" + std::to_string(r.local);
    return nullptr;
  }
#ifdef _WIN32
  // Without this, an ICMP "port unreachable" (the other seat not bound yet) fails later reads.
  BOOL reset = FALSE;
  DWORD bytes = 0;
  WSAIoctl(s, SIO_UDP_CONNRESET, &reset, sizeof reset, nullptr, 0, &bytes, nullptr, nullptr);
#endif
  return std::make_unique<Link>(s, r.my_port, r.peer);
}

}  // namespace yougame::console::loopback
