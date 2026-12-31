// LAN play (see lan_play.h): the room server the host's game runs, the question that finds rooms on the network, and
// the answers the rest of the game gets while LAN is on.
//
// Finding: a game with its LAN page open asks the whole network once a second, from a socket the system binds itself;
// a host answers that game alone. So only the PC that makes a room listens, and only there Windows Firewall asks.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "lan_play.h"
#include "lan_rules.h"
#include "../host/test_env.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <thread>

namespace yougame::lan {
namespace {
#ifdef _WIN32
using Sock = SOCKET;
constexpr Sock kNone = INVALID_SOCKET;
void close_sock(Sock s) { closesocket(s); }
void shut(Sock s) { shutdown(s, SD_BOTH); }
void shut_send(Sock s) { shutdown(s, SD_SEND); }
void timeout(Sock s, int which, int ms) { DWORD v = (DWORD)ms; setsockopt(s, SOL_SOCKET, which, (const char*)&v, sizeof v); }
bool net_ready() {
  static const bool ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
  return ok;
}
#else
using Sock = int;
constexpr Sock kNone = -1;
void close_sock(Sock s) { ::close(s); }
void shut(Sock s) { shutdown(s, SHUT_RDWR); }
void shut_send(Sock s) { shutdown(s, SHUT_WR); }
void timeout(Sock s, int which, int ms) { timeval v{ms / 1000, (ms % 1000) * 1000}; setsockopt(s, SOL_SOCKET, which, &v, sizeof v); }
bool net_ready() { return true; }
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

constexpr uint16_t kAskPort = 51448;    // hosts listen on the first free one of these (several games on one PC)
constexpr int kAskPorts = 4;
constexpr uint64_t kSeenMs = 4000;      // a room not heard for this long is gone
constexpr size_t kMessageMax = 1u << 20;
constexpr int kSilentMs = 20000;        // a game sends something every 5 s

uint64_t now_ms() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
uint32_t random32() {
  static std::mutex m;
  static std::mt19937 g{std::random_device{}()};
  std::lock_guard<std::mutex> lock(m);
  return g();
}
// Tests on one PC (MELEE_TEST_LAN_LOOPBACK=1): everything stays on 127.0.0.1, so Windows Firewall asks nothing.
bool loopback_only() { static const bool v = host::test_env::getenv("MELEE_TEST_LAN_LOOPBACK") != nullptr; return v; }
// Tests at the same time: MELEE_TEST_LAN_LOOPBACK=<n> above 1 asks on ports of its own.
int ask_port() {
  static const int v = [] { const char* t = host::test_env::getenv("MELEE_TEST_LAN_LOOPBACK"); const int n = t ? std::atoi(t) : 1; return kAskPort + (n > 1 && n < 100 ? (n - 1) * kAskPorts : 0); }();
  return v;
}

std::mutex g_log_mutex;
std::function<void(const char*)> g_log;
void log(const std::string& s) {
  std::lock_guard<std::mutex> lock(g_log_mutex);
  if (g_log) g_log(s.c_str());
}

// ---- small pieces of HTTP and WebSocket (RFC 6455) ----
std::array<uint8_t, 20> sha1(const std::string& text) {
  uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  std::string m = text;
  m += (char)0x80;
  while (m.size() % 64 != 56) m += '\0';
  const uint64_t bits = (uint64_t)text.size() * 8;
  for (int s = 56; s >= 0; s -= 8) m += (char)(bits >> s);
  const auto rol = [](uint32_t v, int n) { return (v << n) | (v >> (32 - n)); };
  for (size_t at = 0; at < m.size(); at += 64) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i)
      w[i] = (uint32_t)(uint8_t)m[at + i * 4] << 24 | (uint32_t)(uint8_t)m[at + i * 4 + 1] << 16 |
             (uint32_t)(uint8_t)m[at + i * 4 + 2] << 8 | (uint32_t)(uint8_t)m[at + i * 4 + 3];
    for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
      const uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
      const uint32_t k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
      const uint32_t t = rol(a, 5) + f + e + k + w[i];
      e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
  }
  std::array<uint8_t, 20> out{};
  for (int i = 0; i < 20; ++i) out[(size_t)i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
  return out;
}
std::string base64(const uint8_t* p, size_t n) {
  static const char* d = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < n; i += 3) {
    const uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
    out += d[v >> 18]; out += d[(v >> 12) & 63];
    out += i + 1 < n ? d[(v >> 6) & 63] : '=';
    out += i + 2 < n ? d[v & 63] : '=';
  }
  return out;
}
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string hex(const std::string& s) {
  static const char* d = "0123456789abcdef";
  std::string out;
  for (unsigned char c : s) { out += d[c >> 4]; out += d[c & 15]; }
  return out;
}
bool unhex(const std::string& s, std::string* out) {
  const auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  if (s.size() % 2) return false;
  out->clear();
  for (size_t i = 0; i < s.size(); i += 2) {
    const int a = v(s[i]), b = v(s[i + 1]);
    if (a < 0 || b < 0) return false;
    *out += (char)(a << 4 | b);
  }
  return true;
}
// A ticket is who the player is and which build they play, for the host's server alone: "<id>.<name>.<compat>", hex.
std::string make_ticket(const Player& p, const std::string& compat) { return hex(p.id) + "." + hex(p.name) + "." + hex(compat); }
bool read_ticket(const std::string& t, Player* p, std::string* compat) {
  const size_t a = t.find('.'), b = a == std::string::npos ? a : t.find('.', a + 1);
  return b != std::string::npos && unhex(t.substr(0, a), &p->id) && unhex(t.substr(a + 1, b - a - 1), &p->name) &&
         unhex(t.substr(b + 1), compat) && !p->id.empty() && p->id.size() <= 64 && p->name.size() <= 64;
}
std::string param(const std::string& target, const std::string& key) {
  const size_t q = target.find('?');
  size_t at = q == std::string::npos ? q : q + 1;
  while (at != std::string::npos && at < target.size()) {
    const size_t end = std::min(target.find('&', at), target.size());
    if (target.compare(at, key.size() + 1, key + "=") == 0) return target.substr(at + key.size() + 1, end - at - key.size() - 1);
    at = end + 1;
  }
  return {};
}

bool send_all(Sock s, const char* p, size_t n) {
  while (n) {
    const auto got = ::send(s, p, (int)std::min<size_t>(n, 1u << 20), MSG_NOSIGNAL);
    if (got <= 0) return false;
    p += got; n -= (size_t)got;
  }
  return true;
}
// `over` ends the wait: closing a socket from another thread does not wake a read on Windows.
bool recv_all(Sock s, char* p, size_t n, const std::atomic<bool>& over) {
  const uint64_t until = now_ms() + kSilentMs;
  while (n) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval wait{0, 100000};
    const int ready = select((int)s + 1, &set, nullptr, nullptr, &wait);
    if (over || ready < 0 || now_ms() > until) return false;
    if (ready == 0) continue;
    const auto got = ::recv(s, p, (int)std::min<size_t>(n, 1u << 20), 0);
    if (got <= 0) return false;
    p += got; n -= (size_t)got;
  }
  return true;
}
std::string ws_frame(uint8_t opcode, const std::string& body) {
  std::string f;
  f += (char)(0x80 | opcode);
  if (body.size() < 126) f += (char)body.size();
  else if (body.size() < 65536) { f += (char)126; f += (char)(body.size() >> 8); f += (char)body.size(); }
  else { f += (char)127; for (int s = 56; s >= 0; s -= 8) f += (char)((uint64_t)body.size() >> s); }
  return f + body;
}

// ---- the host's room server ----
class Server {
 public:
  Server(std::string room, std::string compat) : room_(std::move(room)), compat_(std::move(compat)), rules_(random32) {}
  ~Server() { stop(); }

  bool start(std::string* error) {
    if (!net_ready()) { *error = "Networking is unavailable"; return false; }
    listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(loopback_only() ? INADDR_LOOPBACK : INADDR_ANY);
    socklen_t len = sizeof a;
    if (listener_ == kNone || bind(listener_, (sockaddr*)&a, sizeof a) != 0 || listen(listener_, 16) != 0 ||
        getsockname(listener_, (sockaddr*)&a, &len) != 0) {
      if (listener_ != kNone) close_sock(listener_);
      listener_ = kNone;
      *error = "Could not open a room on this network";
      return false;
    }
    port_ = ntohs(a.sin_port);
    accept_ = std::thread([this] { accept_loop(); });
    return true;
  }
  uint16_t port() const { return port_; }
  const std::string& room() const { return room_; }
  json summary() { std::lock_guard<std::mutex> lock(mutex_); return rules_.summary(); }
  std::string reached() { std::lock_guard<std::mutex> lock(mutex_); return reached_; }

  void stop() {
    if (stopping_.exchange(true)) return;
    if (listener_ != kNone) { shut(listener_); close_sock(listener_); }
    if (accept_.joinable()) accept_.join();
    std::vector<std::shared_ptr<Conn>> all;
    { std::lock_guard<std::mutex> lock(mutex_); all = conns_; all.insert(all.end(), watchers_.begin(), watchers_.end()); }
    streamed_.notify_all();
    for (auto& c : all) close_conn(*c, 4004, "room closed");
    std::vector<std::thread> threads;
    { std::lock_guard<std::mutex> lock(mutex_); threads.swap(threads_); }
    for (auto& t : threads) if (t.joinable()) t.join();
  }

 private:
  struct Conn {
    Sock s = kNone;
    std::string id, name;
    std::mutex send_mutex;
    std::atomic<bool> dead{false};
    bool send(const std::string& frame) {
      std::lock_guard<std::mutex> lock(send_mutex);
      if (dead || !send_all(s, frame.data(), frame.size())) { dead = true; shut(s); return false; }
      return true;
    }
  };
  using ConnPtr = std::shared_ptr<Conn>;

  static void close_conn(Conn& c, int code, const char* why) {
    std::string body;
    body += (char)(code >> 8); body += (char)code; body += why;
    c.send(ws_frame(8, body));
    // Only the sending side ends here: what is on its way, the close frame last, still arrives. The reader sees
    // `dead` within 0.1 s and closes the socket.
    c.dead = true;
    shut_send(c.s);
  }
  static std::string text(const json& m) { return ws_frame(1, m.dump(-1, ' ', false, json::error_handler_t::replace)); }

  void accept_loop() {
    while (!stopping_) {
      sockaddr_in from{};
      socklen_t len = sizeof from;
      const Sock s = accept(listener_, (sockaddr*)&from, &len);
      if (s == kNone) { if (stopping_) return; std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
      int one = 1;
      setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
      timeout(s, SO_SNDTIMEO, 2000);
      timeout(s, SO_RCVTIMEO, 5000);
      std::lock_guard<std::mutex> lock(mutex_);
      threads_.emplace_back([this, s] { serve(s); });
    }
  }
  static void refuse(Sock s, const char* status, const char* words, const char* code) {
    const std::string body = json{{"error", words}, {"code", code}}.dump();
    const std::string out = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: application/json\r\nContent-Length: " +
                            std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    send_all(s, out.data(), out.size());
    shut(s);
  }

  void serve(Sock s) {
    struct Closer { Sock s; ~Closer() { close_sock(s); } } closer{s};
    std::string head;
    char ch;
    while (head.size() < 16384 && head.find("\r\n\r\n") == std::string::npos) {
      if (::recv(s, &ch, 1, 0) != 1) return;
      head += ch;
    }
    const size_t a = head.find(' '), b = a == std::string::npos ? a : head.find(' ', a + 1);
    if (b == std::string::npos) return;
    const std::string target = head.substr(a + 1, b - a - 1), low = lower(head);
    const size_t k = low.find("sec-websocket-key:");
    std::string key;
    if (k != std::string::npos) {
      size_t at = k + 18;
      while (at < head.size() && head[at] == ' ') ++at;
      key = head.substr(at, head.find('\r', at) - at);
    }
    auto conn = std::make_shared<Conn>();
    Player who;
    std::string compat;
    const bool watch = target.compare(0, target.find('?'), "/watch/" + room_) == 0;   // someone who watches the room's matches
    if (key.empty() || (!watch && target.compare(0, target.find('?'), "/room/" + room_) != 0)) return refuse(s, "404 Not Found", "No such room", "not_found");
    if (!read_ticket(param(target, "ticket"), &who, &compat)) return refuse(s, "403 Forbidden", "Bad ticket", "bad_ticket");
    if (compat != compat_) {
      log("lan: a player with another version was refused");
      return refuse(s, "403 Forbidden", "This room uses a different lobby protocol or configuration", "lobby_mismatch");
    }
    {   // the address this PC was reached at: where the host's own match port is, too (not another adapter's)
      sockaddr_in here{};
      socklen_t len = sizeof here;
      char ip[INET_ADDRSTRLEN] = {};
      if (getsockname(s, (sockaddr*)&here, &len) == 0 && inet_ntop(AF_INET, &here.sin_addr, ip, sizeof ip)) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (reached_.empty() || ntohl(here.sin_addr.s_addr) >> 24 != 127) reached_ = ip;
      }
    }
    conn->s = s; conn->id = who.id; conn->name = who.name.empty() ? "Player" : who.name;
    if (!watch) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (kicked_.count(conn->id)) return refuse(s, "403 Forbidden", "The host removed you from this room", "kicked");
      // The seat is taken here, not once the socket is up: two PCs arriving together never share the last one.
      if (!rules_.join(conn->id, conn->name)) return refuse(s, "409 Conflict", "Room is full", "full");
    }
    const auto digest = sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
    const std::string up = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                           base64(digest.data(), digest.size()) + "\r\n\r\n";
    if (watch) { if (conn->send(up)) watch_loop(conn); return; }
    if (!conn->send(up)) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (std::none_of(conns_.begin(), conns_.end(), [&](const ConnPtr& c) { return c->id == conn->id; })) rules_.leave(conn->id);
      return;
    }
    enter(conn);
    read_loop(conn);
    gone(conn);
  }
  // ---- the room's match for those who watch it (yougame_live_stream.h) ----
  // The players' games send the match's recording as "rs" frames. One player's is kept, from its header on, and each
  // watcher is sent all of it so far and then the rest, by its own thread: a slow one never holds the room up.
  void take_stream(const ConnPtr& c, const json& m) {   // mutex_ held
    const std::string b = m.value("b", json()).is_string() ? m["b"].get<std::string>() : std::string();
    const bool header = b.compare(0, 5, "WUdSU") == 0;   // "YGRS", the recording's first bytes, in base64
    if (header) {
      const bool other_streams = !stream_from_.empty() && stream_from_ != c->id;
      if (other_streams) return;
      stream_from_ = c->id; stream_.clear(); stream_bytes_ = 0; ++stream_number_;
      log("lan: " + c->name + "'s game sends the match out for who watches");
    } else if (stream_from_.empty()) {
      if (rules_.playing()) c->send(text({{"t", "rs_header"}}));   // the one who sent it left: this one from its start
      return;
    } else if (stream_from_ != c->id) return;
    if (stream_bytes_ > kStreamMax) return;
    stream_.push_back(text({{"t", "rs"}, {"b", b}}));
    stream_bytes_ += stream_.back().size();
    streamed_.notify_all();
  }
  void watch_loop(const ConnPtr& c) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      watchers_.push_back(c);
      log("lan: " + c->name + " watches (" + std::to_string(watchers_.size()) + ")");
    }
    size_t at = 0;
    int number = 0;
    while (!c->dead && !stopping_) {
      std::vector<std::string> out;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        streamed_.wait_for(lock, std::chrono::milliseconds(100), [&] { return stopping_ || number != stream_number_ || at < stream_.size(); });
        if (number != stream_number_) {   // another match
          if (number) out.push_back(text({{"t", "reset"}}));
          number = stream_number_; at = 0;
        }
        while (at < stream_.size() && out.size() < 64) out.push_back(stream_[at++]);
      }
      for (const auto& f : out) if (!c->send(f)) break;
      // What a watcher says (pings, its goodbye) needs no answer; the end of its socket ends this.
      fd_set set;
      FD_ZERO(&set); FD_SET(c->s, &set);
      timeval none{0, 0};
      char skip[512];
      if (select((int)c->s + 1, &set, nullptr, nullptr, &none) > 0 && ::recv(c->s, skip, sizeof skip, 0) <= 0) break;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    watchers_.erase(std::remove(watchers_.begin(), watchers_.end(), c), watchers_.end());
    log("lan: " + c->name + " stopped watching");
  }

  json roster() const {
    json out = json::array();
    int slot = 0;
    for (const auto& c : conns_)
      out.push_back({{"id", c->id}, {"connectionId", c->id}, {"slot", slot++}, {"localIndex", 0}, {"user", c->id}, {"hn", true}, {"name", c->name}});
    return out;
  }
  void to_all(const json& m, const Conn* but = nullptr) {
    const std::string f = text(m);
    for (const auto& c : conns_) if (c.get() != but) c->send(f);
  }
  void enter(const ConnPtr& c) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = conns_.begin(); it != conns_.end();) {   // the same player again (their game reconnected): the new one stays
      if ((*it)->id == c->id) { (*it)->dead = true; shut((*it)->s); it = conns_.erase(it); } else ++it;
    }
    conns_.push_back(c);
    rules_.join(c->id, c->name);   // (their older connection may have closed in between, and given the seat back)
    ++revision_;
    log("lan: " + c->name + " came in (" + std::to_string(conns_.size()) + " PCs)");
    json welcome = {{"t", "welcome"}, {"me", c->id}, {"room", {{"code", room_}}}, {"participants", roster()}, {"revision", revision_},
                    {"host", rules_.host()}, {"muLobby", rules_.state()}};
    c->send(text(welcome));
    to_all({{"t", "join"}, {"participants", roster()}, {"revision", revision_}}, c.get());
    to_all(rules_.state(), c.get());
  }
  void gone(const ConnPtr& c) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find(conns_.begin(), conns_.end(), c);
    if (it == conns_.end()) return;   // replaced by the same player's newer connection
    conns_.erase(it);
    rules_.leave(c->id);
    if (stream_from_ == c->id) stream_from_.clear();
    ++revision_;
    log("lan: " + c->name + " left (" + std::to_string(conns_.size()) + " PCs)");
    to_all({{"t", "leave"}, {"player", c->id}, {"participants", roster()}, {"players", roster()}, {"revision", revision_},
            {"host", rules_.host()}, {"reason", "left"}});
    to_all(rules_.state());
  }
  void deliver(const ConnPtr& c, const RoomRules::Out& out) {
    for (const auto& m : out.sender) c->send(text(m));
    for (const auto& m : out.all) to_all(m);
  }

  void read_loop(const ConnPtr& c) {
    std::string message;
    for (;;) {
      uint8_t h[2];
      if (c->dead || !recv_all(c->s, (char*)h, 2, c->dead)) return;
      const int op = h[0] & 15;
      uint64_t n = h[1] & 127;
      uint8_t x[8];
      if (n == 126) { if (!recv_all(c->s, (char*)x, 2, c->dead)) return; n = (uint64_t)x[0] << 8 | x[1]; }
      else if (n == 127) { if (!recv_all(c->s, (char*)x, 8, c->dead)) return; n = 0; for (uint8_t v : x) n = n << 8 | v; }
      if (n > kMessageMax || message.size() + n > kMessageMax) return;
      uint8_t mask[4] = {};
      if ((h[1] & 128) && !recv_all(c->s, (char*)mask, 4, c->dead)) return;
      std::string body((size_t)n, '\0');
      if (n && !recv_all(c->s, body.data(), body.size(), c->dead)) return;
      for (size_t i = 0; i < body.size(); ++i) body[i] = (char)((uint8_t)body[i] ^ mask[i & 3]);
      if (op == 8) { c->send(ws_frame(8, body.substr(0, 2))); return; }
      if (op == 9) { c->send(ws_frame(10, body)); continue; }
      if (op != 1 && op != 0) continue;
      message += body;
      if (!(h[0] & 0x80)) continue;
      const json m = json::parse(message, nullptr, false);
      message.clear();
      if (m.is_object() && !handle(c, m)) return;
    }
  }
  // False: this connection is over.
  bool handle(const ConnPtr& c, const json& m) {
    const json tv = m.value("t", json());
    const std::string t = tv.is_string() ? tv.get<std::string>() : std::string();
    std::unique_lock<std::mutex> lock(mutex_);
    if (std::find(conns_.begin(), conns_.end(), c) == conns_.end()) return false;
    if (t == "ping") { c->send(text({{"t", "pong"}, {"at", m.value("at", json())}})); return true; }
    if (t == lobby::kType) { deliver(c, rules_.frame(c->id, m)); return true; }
    if (t == "rs") { take_stream(c, m); return true; }
    if (t == "finish") { deliver(c, rules_.finish(m)); if (!rules_.playing()) stream_from_.clear(); return true; }
    if (t == "end-session") { deliver(c, rules_.end_session(m)); if (!rules_.playing()) stream_from_.clear(); return true; }
    if (t == "leave") return false;
    if (t == "msg") {
      json out = {{"t", "msg"}, {"from", c->id}, {"d", m.value("d", json())}};
      if (m.count("to") && m["to"].is_string()) {
        for (const auto& x : conns_) if (x->id == m["to"].get_ref<const std::string&>()) x->send(text(out));
      } else to_all(out, c.get());
      return true;
    }
    if (t == "kick" && m.count("id") && m["id"].is_string() && rules_.may_kick(c->id, m["id"].get<std::string>())) {
      ConnPtr who;
      for (const auto& x : conns_) if (x->id == m["id"].get_ref<const std::string&>()) who = x;
      if (who) {
        kicked_[who->id] = true;
        log("lan: the host removed " + who->name);
        lock.unlock();
        close_conn(*who, 4003, "kicked");
      }
    }
    return true;
  }

  const std::string room_, compat_;
  Sock listener_ = kNone;
  uint16_t port_ = 0;
  std::thread accept_;
  std::atomic<bool> stopping_{false};
  std::mutex mutex_;                 // everything below, and the order frames go out in
  RoomRules rules_;
  std::vector<ConnPtr> conns_;
  std::vector<std::thread> threads_;
  std::map<std::string, bool> kicked_;
  int revision_ = 0;
  std::string reached_;
  static constexpr size_t kStreamMax = 12u << 20;   // (a player sends 8 MiB of a match at most, a third more as text)
  std::vector<ConnPtr> watchers_;
  std::condition_variable streamed_;
  std::deque<std::string> stream_;   // the running match so far, as the frames a watcher gets
  size_t stream_bytes_ = 0;
  std::string stream_from_;          // whose game sends it, empty between matches
  int stream_number_ = 0;
};

// ---- finding ----
std::vector<uint32_t> own_addresses() {   // this PC's IPv4 addresses, network order
  std::vector<uint32_t> out;
  if (loopback_only()) return {htonl(INADDR_LOOPBACK)};
#ifdef _WIN32
  char name[256] = {};
  addrinfo hints{}, *list = nullptr;
  hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
  if (gethostname(name, sizeof name - 1) == 0 && getaddrinfo(name, nullptr, &hints, &list) == 0) {
    for (auto* a = list; a; a = a->ai_next) out.push_back(((sockaddr_in*)a->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(list);
  }
#else
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) == 0) {
    for (auto* a = list; a; a = a->ifa_next)
      if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET && (a->ifa_flags & IFF_UP) && !(a->ifa_flags & IFF_LOOPBACK))
        out.push_back(((sockaddr_in*)a->ifa_addr)->sin_addr.s_addr);
    freeifaddrs(list);
  }
#endif
  return out;
}
const char kAsk[] = "MU-LAN? 1";

// The host's ear: answers each question with the room as it is now.
class Beacon {
 public:
  Beacon(Server& server, json base) : server_(server), base_(std::move(base)) {}
  ~Beacon() { stop_ = true; if (s_ != kNone) shut(s_); if (t_.joinable()) t_.join(); if (s_ != kNone) close_sock(s_); }
  bool start() {
    s_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_ == kNone) return false;
    timeout(s_, SO_RCVTIMEO, 250);
    for (int i = 0; i < kAskPorts; ++i) {
      sockaddr_in a{};
      a.sin_family = AF_INET;
      a.sin_addr.s_addr = htonl(loopback_only() ? INADDR_LOOPBACK : INADDR_ANY);
      a.sin_port = htons((uint16_t)(ask_port() + i));
      if (bind(s_, (sockaddr*)&a, sizeof a) == 0) { t_ = std::thread([this] { run(); }); return true; }
    }
    return false;
  }
 private:
  void run() {
    char buf[64];
    while (!stop_) {
      sockaddr_in from{};
      socklen_t len = sizeof from;
      const auto n = recvfrom(s_, buf, sizeof buf, 0, (sockaddr*)&from, &len);
      if (n != (int)sizeof kAsk - 1 || std::memcmp(buf, kAsk, sizeof kAsk - 1) != 0) {
        if (n < 0 && !stop_) std::this_thread::sleep_for(std::chrono::milliseconds(5));   // (a closed peer's ICMP on Windows)
        continue;
      }
      json m = base_;
      m["port"] = server_.port(); m["info"] = server_.summary();
      const std::string out = m.dump(-1, ' ', false, json::error_handler_t::replace);
      if (out.size() <= 1400) sendto(s_, out.data(), (int)out.size(), 0, (const sockaddr*)&from, sizeof from);
    }
  }
  Server& server_;
  json base_;
  Sock s_ = kNone;
  std::atomic<bool> stop_{false};
  std::thread t_;
};

std::mutex g_mutex;                         // the state below
Player g_me;
std::map<std::string, Found> g_found;       // by the host's id
std::unique_ptr<Server> g_server;
std::unique_ptr<Beacon> g_beacon;
bool g_on = false;
std::string g_room, g_url, g_compat;
std::atomic<bool> g_looking{false};
std::thread g_finder;                       // g_look_mutex
std::mutex g_look_mutex;

void hear(const std::string& text, const sockaddr_in& from) {
  const json m = json::parse(text, nullptr, false);
  if (!m.is_object() || m.value("mu-lan", 0) != 1) return;
  Found f;
  try {
    f.id = m.at("id").get<std::string>(); f.name = m.at("name").get<std::string>().substr(0, 32);
    f.room = m.at("room").get<std::string>(); f.compat = m.at("compat").get<std::string>();
    f.version = m.value("version", std::string()).substr(0, 16);
    f.port = m.at("port").get<uint16_t>(); f.info = m.at("info");
  } catch (...) { return; }
  char ip[INET_ADDRSTRLEN] = {};
  inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
  f.address = ip; f.seen = now_ms();
  if (f.id.empty() || !f.port || !f.info.is_object() || !local_address(f.address)) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (f.id == g_me.id) return;   // this PC's own room
  const bool fresh = !g_found.count(f.id);
  if (fresh && g_found.size() >= 64) return;
  g_found[f.id] = f;
  if (fresh) log("lan: found " + f.name + "'s room");
}
void find_loop() {
  // One socket an address: a question to 255.255.255.255 leaves by the address its socket has, so a PC with a cable
  // and Wi-Fi asks on both. The first send binds each one's port.
  std::vector<Sock> socks;
  uint64_t asked = 0, listed = 0;
  while (g_looking) {
    const uint64_t t = now_ms();
    if (socks.empty() || t - listed > 10000) {   // a cable plugged in while the page is open
      for (Sock s : socks) close_sock(s);
      socks.clear();
      for (uint32_t ip : own_addresses()) {
        const Sock s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == kNone) continue;
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&one, sizeof one);
        sockaddr_in a{};
        a.sin_family = AF_INET; a.sin_addr.s_addr = ip;
        if (bind(s, (sockaddr*)&a, sizeof a) != 0) { close_sock(s); continue; }
        socks.push_back(s);
      }
      listed = t; asked = 0;
    }
    if (t - asked >= 1000) {
      asked = t;
      for (Sock s : socks)
        for (int i = 0; i < kAskPorts; ++i) {
          sockaddr_in to{};
          to.sin_family = AF_INET;
          to.sin_addr.s_addr = htonl(loopback_only() ? INADDR_LOOPBACK : INADDR_BROADCAST);
          to.sin_port = htons((uint16_t)(ask_port() + i));
          sendto(s, kAsk, sizeof kAsk - 1, 0, (const sockaddr*)&to, sizeof to);
        }
    }
    fd_set set;
    FD_ZERO(&set);
    Sock top = 0;
    for (Sock s : socks) { FD_SET(s, &set); top = std::max(top, s); }
    timeval wait{0, 100000};
    if (socks.empty()) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); continue; }
    if (select((int)top + 1, &set, nullptr, nullptr, &wait) <= 0) continue;
    for (Sock s : socks) {
      if (!FD_ISSET(s, &set)) continue;
      char buf[2048];
      sockaddr_in from{};
      socklen_t len = sizeof from;
      const auto n = recvfrom(s, buf, sizeof buf, 0, (sockaddr*)&from, &len);
      if (n > 0) hear(std::string(buf, (size_t)n), from);
    }
  }
  for (Sock s : socks) close_sock(s);
}
}  // namespace

void set_log(std::function<void(const char*)> f) { std::lock_guard<std::mutex> lock(g_log_mutex); g_log = std::move(f); }
void set_player(const Player& me) { std::lock_guard<std::mutex> lock(g_mutex); g_me = me; }
Player player() { std::lock_guard<std::mutex> lock(g_mutex); return g_me; }

bool local_address(const std::string& host) {
  in_addr a{};
  if (inet_pton(AF_INET, host.c_str(), &a) != 1) return false;
  const uint32_t v = ntohl(a.s_addr);
  return v >> 24 == 127 || v >> 24 == 10 || v >> 20 == 0xAC1 || v >> 16 == 0xC0A8 || v >> 16 == 0xA9FE;   // 169.254: a cable between two PCs
}

void look(bool on) {
  std::lock_guard<std::mutex> lock(g_look_mutex);
  if (on == g_looking.load()) return;
  if (on) {
    if (!net_ready()) return;
    g_looking = true;
    g_finder = std::thread(find_loop);
  } else {
    g_looking = false;
    if (g_finder.joinable()) g_finder.join();
    std::lock_guard<std::mutex> state(g_mutex);
    g_found.clear();
  }
}
std::vector<Found> found() {
  std::lock_guard<std::mutex> lock(g_mutex);
  std::vector<Found> out;
  const uint64_t t = now_ms();
  for (auto it = g_found.begin(); it != g_found.end();) {
    if (t - it->second.seen > kSeenMs) it = g_found.erase(it);
    else { out.push_back(it->second); ++it; }
  }
  std::stable_sort(out.begin(), out.end(), [](const Found& a, const Found& b) { return a.name < b.name; });
  return out;
}

bool create(const std::string& room, const std::string& compat, const std::string& version, std::string* error) {
  leave();
  auto server = std::make_unique<Server>(room, compat);
  if (!server->start(error)) return false;
  const Player me = player();
  auto beacon = std::make_unique<Beacon>(*server, json{{"mu-lan", 1}, {"id", me.id}, {"name", me.name}, {"room", room},
                                                       {"compat", compat}, {"version", version}});
  if (!beacon->start()) { *error = "Four games on this PC already host a room"; return false; }
  log("lan: this PC hosts a room");
  std::lock_guard<std::mutex> lock(g_mutex);
  g_url = "ws://127.0.0.1:" + std::to_string(server->port());
  g_server = std::move(server); g_beacon = std::move(beacon);
  g_room = room; g_compat = compat; g_on = true;
  return true;
}
void join(const Found& where, const std::string& compat) {
  leave();
  std::lock_guard<std::mutex> lock(g_mutex);
  g_url = "ws://" + where.address + ":" + std::to_string(where.port);
  g_room = where.room; g_compat = compat; g_on = true;
}
void leave() {
  std::unique_ptr<Server> server;
  std::unique_ptr<Beacon> beacon;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    server = std::move(g_server); beacon = std::move(g_beacon);
    g_on = false; g_room.clear(); g_url.clear();
  }
  beacon.reset();   // before the server it reads
  if (server) log("lan: this PC's room is closed");
}
bool on() { std::lock_guard<std::mutex> lock(g_mutex); return g_on; }
bool hosting() { std::lock_guard<std::mutex> lock(g_mutex); return g_server != nullptr; }
std::string room() { std::lock_guard<std::mutex> lock(g_mutex); return g_room; }
std::string my_address() {
  std::string host;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_server) return g_server->reached();
    if (!g_on || g_url.size() < 6) return {};
    host = g_url.substr(5, g_url.rfind(':') - 5);
  }
  // The route to the host's PC (nothing is sent).
  const Sock s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == kNone) return {};
  sockaddr_in a{};
  a.sin_family = AF_INET; a.sin_port = htons(9);
  inet_pton(AF_INET, host.c_str(), &a.sin_addr);
  socklen_t len = sizeof a;
  char ip[INET_ADDRSTRLEN] = {};
  if (connect(s, (sockaddr*)&a, sizeof a) == 0 && getsockname(s, (sockaddr*)&a, &len) == 0) inet_ntop(AF_INET, &a.sin_addr, ip, sizeof ip);
  close_sock(s);
  return ip;
}

json answer(const json& q) {
  const auto text = [&](const char* k) {
    return q.is_object() && q.count(k) && q[k].is_string() ? q[k].get<std::string>() : std::string();
  };
  const auto good = [](json r) { return json{{"ok", true}, {"result", std::move(r)}}; };
  const std::string type = text("type");
  std::lock_guard<std::mutex> lock(g_mutex);
  if (type == "hello") return good({{"player", {{"id", g_me.id}, {"name", g_me.name}}}, {"nameShared", true}});
  if (type == "mpCode") return good({{"code", g_me.code}, {"account", g_me.id}});
  if (type == "mpRank") return good({{"rank", "Unranked"}, {"rating", 1500}});
  if (type == "mpRoom" || type == "matchState" || type == "gameState") return good(json::object());
  if (type == "muResolve") return good({{"code", ""}, {"lobby", false}});
  const bool hold = type == "mpFriend" && q.count("hold") && q["hold"].is_boolean() && q["hold"].get<bool>();
  if (hold || type == "mpTicket") {
    // Every code asked for on a LAN means the one room there is: the one hosted here, or the one picked on the page.
    if (g_url.empty()) return {{"ok", false}, {"error", "The LAN room is closed"}, {"code", "no_room"}};
    // The version this game asks with (a mod view changes it), else the one the room was picked with.
    std::string compat = text("compatibility");
    if (compat.empty() && q.count("lobby") && q["lobby"].is_object()) compat = q["lobby"].value("compatibility", std::string());
    return good({{"url", g_url}, {"ticket", make_ticket(g_me, compat.empty() ? g_compat : compat)}, {"room", g_room}, {"queue", "private"},
                 {"player", {{"id", g_me.id}, {"name", g_me.name}}}, {"rank", "Unranked"}});
  }
  if (type == "liveWatch") {
    if (g_url.empty()) return {{"ok", false}, {"error", "The LAN room is closed"}, {"code", "no_room"}};
    return good({{"url", g_url}, {"watch", "/watch/" + g_room}, {"ticket", make_ticket(g_me, g_compat)}});
  }
  return {{"ok", false}, {"error", "Not on a LAN"}, {"code", "unsupported"}};
}
}  // namespace yougame::lan
