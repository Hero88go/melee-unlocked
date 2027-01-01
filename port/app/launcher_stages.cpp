// The Stages page's data (launcher_stages.h). One worker talks to the stage world, one more fetches pictures' game run.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "launcher_stages.h"
#include "launcher_yougame.h"
#include "launcher_stage_check.h"
#include "../runtime/host/updater.h"
#ifdef _WIN32
#include <windows.h>
#endif
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <nlohmann/json.hpp>

namespace launcher::stages {
namespace fs = std::filesystem;
using nlohmann::json;
namespace {
constexpr size_t kPart = 12000;                 // characters in one message (a message holds 16 KB)
constexpr size_t kMaxJson = 32000, kMaxPic = 44000;   // as the server's checkStage and MAX_PIC (base64)
constexpr int kMostInstalled = 32;              // the game lists this many from its library folder (SB_IMPORT_MAX)
const char* kHosts[5] = {"battlefield", "finaldestination", "dreamland", "yoshistory", "fountain"};
// The base files of Stage Builder kit 56ae9ba9: a kit change needs its own release tag and digests here.
constexpr const char* kBasesUrl = "https://github.com/Hero88go/melee-unlocked/releases/download/parts-1.1.17/";
struct Base { const char* host; const char* sha; };
const Base kBases[3] = {{"dreamland", "332d9b891fbe227e3429ab8ab87d31d593f31795b5408148866410361b3c6243"},
                        {"yoshistory", "815d225ef0e1deb2e6a6aace67ea172ba615ec0fe6d664fb4f83e4b159055b35"},
                        {"fountain", "0ab04af5f0b62a9a4f05a005a73aa9101562fd17f416af74152ca19b2c864737"}};

struct Problem { std::wstring why; };

std::mutex g_mx;                                // everything below up to the queue
Hooks g_hooks;
View g_view;
std::map<std::string, std::string> g_pics;      // id -> JPEG
std::set<std::string> g_pics_asked;
std::map<std::string, int> g_progress;
json g_index;                                   // Mods/StageBuilder/library/index.json: id -> {file, name}
bool g_index_read = false;
unsigned g_list_turn = 0, g_open_turn = 0, g_upload_turn = 0;

std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
  return w;
}
std::string narrow(const std::wstring& w) {
  if (w.empty()) return {};
  std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
  return s;
}
std::string text_of(const json& j, const char* key) { return j.is_object() && j.count(key) && j[key].is_string() ? j[key].get<std::string>() : std::string(); }
double number_of(const json& j, const char* key) { return j.is_object() && j.count(key) && j[key].is_number() ? j[key].get<double>() : 0; }
bool flag_of(const json& j, const char* key) { return j.is_object() && j.count(key) && j[key].is_boolean() && j[key].get<bool>(); }
void changed() { std::function<void()> f; { std::lock_guard<std::mutex> lock(g_mx); f = g_hooks.changed; } if (f) f(); }
void say(const std::wstring& s) { std::function<void(const std::wstring&)> f; { std::lock_guard<std::mutex> lock(g_mx); f = g_hooks.say; } if (f) f(s); }
void note(const std::string& s) { std::function<void(const std::string&)> f; { std::lock_guard<std::mutex> lock(g_mx); f = g_hooks.log; } if (f) f(s); }
fs::path game_dir() { std::function<fs::path()> f; { std::lock_guard<std::mutex> lock(g_mx); f = g_hooks.game_dir; } return f ? f() : fs::path(); }
fs::path library() { return game_dir() / "Mods" / "StageBuilder" / "library"; }
std::string read_file(const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); }
bool write_file(const fs::path& p, const std::string& bytes) {   // beside it first, so a half-written file is never read
  std::error_code ec; fs::create_directories(p.parent_path(), ec);
  fs::path tmp = p; tmp += ".part";
  { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); if (!f || !f.write(bytes.data(), (std::streamsize)bytes.size()) || !f.flush()) { f.close(); fs::remove(tmp, ec); return false; } }
  fs::rename(tmp, p, ec);
  if (ec) { fs::remove(p, ec); fs::rename(tmp, p, ec); }
  if (ec) { std::error_code gone; fs::remove(tmp, gone); return false; }
  return true;
}

// ---------------------------------------------------------------- the world
const std::string& listing() {
  static const std::string s = [] {
    const char* t = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_STAGES") : nullptr;   // test runs: a private listing
    if (!t && std::getenv("MELEE_LAUNCHER_TEST")) t = std::getenv("MELEE_LAUNCHER_TEST_STAGES_LISTING");          // or another public one, to see the page open by itself
    return std::string(t ? t : "melee-unlocked-stages");
  }();
  return s;
}
std::string url_part(const std::string& s) {
  std::string o; char b[4];
  for (unsigned char c : s) { if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; } }
  return o;
}
std::string random_id() {   // the seat's id for this run (YouGame asks every player for one)
  std::random_device rd; std::string s; const char* d = "0123456789abcdef";
  for (int i = 0; i < 36; ++i) s += i == 8 || i == 13 || i == 18 || i == 23 ? '-' : i == 14 ? '4' : i == 19 ? d[8 + rd() % 4] : d[rd() % 16];
  return s;
}
// A request of its own: without a sign-in (looking and downloading need none), or with the Stages approval's token.
int http(const wchar_t* method, const std::string& path, const std::string& type, const std::string& token, const std::string& body, std::string* out) {
  std::string site = launcher::yougame::site_url();
  if (site.rfind("https://", 0) != 0) return 0;
  std::string host = site.substr(8); if (const size_t sl = host.find('/'); sl != std::string::npos) host.resize(sl);
  int status = 0;
  HINTERNET s = WinHttpOpen(L"MeleeUnlocked launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) return 0;
  WinHttpSetTimeouts(s, 5000, 5000, 10000, 10000);
  HINTERNET c = WinHttpConnect(s, wide(host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET r = c ? WinHttpOpenRequest(c, method, wide(path).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
  std::wstring head = L"Accept: application/json\r\n"; if (!type.empty()) head += L"Content-Type: " + wide(type) + L"\r\n"; if (!token.empty()) head += L"Authorization: Bearer " + wide(token) + L"\r\n";
  if (r && WinHttpSendRequest(r, head.c_str(), (DWORD)-1, (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0) && WinHttpReceiveResponse(r, nullptr)) {
    DWORD code = 0, len = sizeof code;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
    status = (int)code;
    char buf[8192]; DWORD n = 0;
    while (out->size() < 256 * 1024 && WinHttpReadData(r, buf, sizeof buf, &n) && n) out->append(buf, n);
  }
  if (r) WinHttpCloseHandle(r); if (c) WinHttpCloseHandle(c); WinHttpCloseHandle(s);
  return status;
}

// ---------------------------------------------------------------- the approval (OAuth device code for the Stages listing)
struct Approval { std::string refresh, access; std::chrono::steady_clock::time_point until{}; bool loaded = false; } g_approval;   // g_approval_mx
std::mutex g_approval_mx; std::atomic<bool> g_approving{false};
int form_post(const std::string& path, const std::string& form, json* answer) {
  std::string body; const int st = http(L"POST", path, "application/x-www-form-urlencoded", {}, form, &body);
  *answer = json::parse(body, nullptr, false); if (!answer->is_object()) *answer = json::object();
  return st;
}
std::string client_id() {
  static std::string id;   // g_approval_mx
  if (const char* t = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_STAGES_CLIENT") : nullptr) return t;   // test runs: a private listing has no public id
  if (id.empty()) { std::string body; if (http(L"GET", "/oauth/game-client?game=" + listing(), {}, {}, {}, &body) == 200) id = text_of(json::parse(body, nullptr, false), "client_id"); }
  return id;
}
// Kept with the account it was given beside, so another player on this computer never uploads as the first one.
void take_locked(const json& t) {
  const std::string refresh = text_of(t, "refresh_token");
  if (!refresh.empty()) {
    g_approval.refresh = refresh;
    std::function<void(const std::string&)> save; { std::lock_guard<std::mutex> lock(g_mx); save = g_hooks.save_secret; }
    if (save) save(launcher::yougame::account().code + "\n" + refresh);
  }
  g_approval.access = text_of(t, "access_token"); g_approval.until = std::chrono::steady_clock::now() + std::chrono::seconds(std::max(60, (int)number_of(t, "expires_in")) - 45);
}
std::string approval_token() {   // "" when there is none for this account
  std::lock_guard<std::mutex> lock(g_approval_mx);
  const std::string who = launcher::yougame::account().code;
  if (!g_approval.loaded) {
    g_approval.loaded = true;
    std::function<std::string()> load; { std::lock_guard<std::mutex> l(g_mx); load = g_hooks.load_secret; }
    const std::string kept = load ? load() : std::string(); const size_t cut = kept.find('\n');
    if (cut != std::string::npos && kept.substr(0, cut) == who) g_approval.refresh = kept.substr(cut + 1);
  }
  if (g_approval.refresh.empty()) return {};
  if (!g_approval.access.empty() && std::chrono::steady_clock::now() < g_approval.until) return g_approval.access;
  const std::string id = client_id(); if (id.empty()) return {};
  json t; const int st = form_post("/oauth/token", "grant_type=refresh_token&refresh_token=" + url_part(g_approval.refresh) + "&client_id=" + url_part(id), &t);
  if (st == 200 && t.count("access_token")) { take_locked(t); return g_approval.access; }
  note("the Stages approval was not renewed: " + std::to_string(st) + " " + text_of(t, "error"));
  if (st == 400 && text_of(t, "error") == "invalid_grant") g_approval = {{}, {}, {}, true};   // ended: asked for once more
  return {};
}

bool yougame_link(const std::string& url) {   // a link or a server YouGame names: its own, or nothing
  if (url.rfind("https://", 0) != 0) return false;
  const std::string host = url.substr(8, url.find_first_of("/?#", 8) == std::string::npos ? std::string::npos : url.find_first_of("/?#", 8) - 8), site = launcher::yougame::site_url();
  std::string home = site.rfind("https://", 0) == 0 ? site.substr(8) : std::string("yougame.co"); if (const size_t sl = home.find('/'); sl != std::string::npos) home.resize(sl);
  if (host.empty() || host.find_first_of("@\\:") != std::string::npos) return false;
  return host == home || (host.size() > home.size() + 1 && host.compare(host.size() - home.size() - 1, std::string::npos, "." + home) == 0);
}

class World {
 public:
  ~World() { close(); }
  bool is_open() const { return ws_ != nullptr; }
  bool guest() const { return guest_; }
  void close() {
    if (ws_) { WinHttpWebSocketClose(ws_, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0); WinHttpCloseHandle(ws_); }
    if (c_) WinHttpCloseHandle(c_); if (s_) WinHttpCloseHandle(s_);
    ws_ = c_ = s_ = nullptr;
  }
  json ask(json q) {
    const bool signed_in = launcher::yougame::account().signed_in && !launcher::yougame::account().app;
    if (ws_ && signed_in != tried_) close();   // signed in or out since: come back as that player
    for (int turn = 0; turn < 2; ++turn) {   // a link the server let go of while idle: once more on a new one
      const bool fresh = !ws_;
      if (!ws_) open(signed_in);
      q["rid"] = ++rid_;
      json answer;
      if (exchange(q, &answer)) {
        if (!flag_of(answer, "ok")) {
          const std::string why = text_of(answer, "why");
          if (guest_ && signed_in && turn == 0 && why.rfind("Sign in", 0) == 0) { close(); continue; }   // it came in as a guest: once more by name
          if (guest_ && signed_in && why.rfind("Sign in", 0) == 0) { approve(); throw Problem{L""}; }
          throw Problem{wide(why)};
        }
        return answer;
      }
      close();
      if (fresh) break;
    }
    throw Problem{L"The connection to YouGame was lost. Try again."};
  }

 private:
  HINTERNET s_ = nullptr, c_ = nullptr, ws_ = nullptr;
  bool guest_ = true, tried_ = false;
  long long rid_ = 0;
  std::chrono::steady_clock::time_point last_{};

  bool receive(std::string& msg) {
    msg.clear(); std::vector<char> buf(32 * 1024);
    for (;;) {
      DWORD n = 0; WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
      if (WinHttpWebSocketReceive(ws_, buf.data(), (DWORD)buf.size(), &n, &type) != NO_ERROR || type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) return false;
      msg.append(buf.data(), n);
      if (msg.size() > 1024 * 1024) return false;
      if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) return true;
    }
  }
  bool send(const std::string& text) { return WinHttpWebSocketSend(ws_, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (void*)text.data(), (DWORD)text.size()) == NO_ERROR; }
  bool exchange(const json& q, json* answer) {
    if (!send(json{{"t", "msg"}, {"d", q}}.dump())) return false;
    std::string msg;
    for (int i = 0; i < 200 && receive(msg); ++i) {
      const json m = json::parse(msg, nullptr, false);
      if (!m.is_object() || text_of(m, "t") != "msg" || !m.count("d") || !m["d"].is_object()) continue;
      if (m["d"].count("rid") && m["d"]["rid"] == q["rid"]) { *answer = m["d"]; last_ = std::chrono::steady_clock::now(); return true; }
    }
    return false;
  }
  void open(bool signed_in) {
    static const std::string seat = random_id();
    tried_ = signed_in;
    json ask{{"slug", listing()}, {"world", "stages"}, {"players", 2}, {"mode", "world"}, {"player_id", seat}, {"name", "Player"}};
    if (signed_in) if (const auto name = launcher::yougame::account().name; !name.empty()) ask["name"] = name;
    std::string body; int status = 0; guest_ = true;
    if (signed_in) {
      static std::string refused_for;   // the account whose own sign-in this listing does not take: not asked every time
      const std::string who = launcher::yougame::account().code;
      for (int turn = 0; turn < 3 && guest_ && (refused_for.empty() || refused_for != who); ++turn) {   // a slow answer is not a refusal: this player's name is needed to rate and upload
        if (turn) std::this_thread::sleep_for(std::chrono::seconds(turn * 2));
        std::string why; body.clear(); status = 0;
        if (launcher::yougame::site_call("POST", "/api/multiplayer/ticket", ask.dump(), &status, &body, &why) && status == 200) guest_ = false;
        else { note("the signed-in ticket was not given: " + std::to_string(status) + " " + (why.empty() ? body.substr(0, 120) : why)); if (status >= 400 && status < 500 && status != 408 && status != 429) { refused_for = who; break; } }
      }
      if (guest_) { body.clear(); status = 0; }
    }
    if (guest_ && signed_in) if (const std::string token = approval_token(); !token.empty()) {
      status = http(L"POST", "/api/multiplayer/ticket", "application/json", token, ask.dump(), &body);
      if (status == 200) guest_ = false; else { note("the approved ticket was not given: " + std::to_string(status)); body.clear(); status = 0; }
    }
    { std::lock_guard<std::mutex> lock(g_mx); g_view.needs_approval = guest_ && signed_in; }
    if (guest_) status = http(L"POST", "/api/multiplayer/ticket", "application/json", {}, ask.dump(), &body);
    const json t = json::parse(body, nullptr, false);
    const std::string url = text_of(t, "url"), ticket = text_of(t, "ticket");
    if (status == 404) throw Problem{L"Stages aren't open on YouGame yet."};
    if (status == 0) throw Problem{L"Can't reach YouGame. Check your internet and try again."};
    if (status != 200 || !yougame_link(url) || ticket.empty()) throw Problem{L"YouGame had a problem. Try again in a moment."};
    std::string host = url.substr(8), base; if (const size_t sl = host.find('/'); sl != std::string::npos) { base = host.substr(sl); host.resize(sl); }
    while (!base.empty() && base.back() == '/') base.pop_back();
    s_ = WinHttpOpen(L"MeleeUnlocked launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s_) WinHttpSetTimeouts(s_, 5000, 5000, 12000, 12000);
    c_ = s_ ? WinHttpConnect(s_, wide(host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
    HINTERNET r = c_ ? WinHttpOpenRequest(c_, L"GET", wide(base + "/world/stages?ticket=" + url_part(ticket)).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (r && WinHttpSetOption(r, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) &&
        WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr))
      ws_ = WinHttpWebSocketCompleteUpgrade(r, 0);
    if (r) WinHttpCloseHandle(r);
    std::string msg; bool in = false;
    for (int i = 0; ws_ && i < 20 && receive(msg); ++i) if (text_of(json::parse(msg, nullptr, false), "t") == "welcome") { in = true; break; }
    if (!in) { close(); throw Problem{L"Can't reach YouGame. Check your internet and try again."}; }
  }
};

// ---------------------------------------------------------------- the worker
using Job = std::function<void(World&)>;
std::mutex g_queue_mx; std::condition_variable g_queue_cv; std::deque<Job> g_queue, g_later;   // g_later: pictures, after what was asked for
std::once_flag g_worker_once;
void worker() {
  World world;
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(g_queue_mx);
      if (!g_queue_cv.wait_for(lock, std::chrono::seconds(12), [] { return !g_queue.empty() || !g_later.empty(); })) { lock.unlock(); world.close(); continue; }
      auto& from = g_queue.empty() ? g_later : g_queue; job = std::move(from.front()); from.pop_front();
    }
    try { job(world); } catch (const Problem& p) { note("refused: " + narrow(p.why)); if (!p.why.empty()) say(p.why); } catch (const std::exception&) {}
    changed();
  }
}
void run(Job job, bool later = false) {
  std::call_once(g_worker_once, [] { std::thread(worker).detach(); });
  { std::lock_guard<std::mutex> lock(g_queue_mx); (later ? g_later : g_queue).push_back(std::move(job)); }
  g_queue_cv.notify_one();
}

Card card_of(const json& j) {
  Card c; c.id = text_of(j, "id"); c.host = text_of(j, "host"); c.name = wide(text_of(j, "name")); c.by = wide(text_of(j, "by"));
  c.stars = std::clamp(number_of(j, "stars"), 0.0, 5.0); c.votes = (int)number_of(j, "votes"); c.gets = (int)number_of(j, "gets"); c.reports = (int)number_of(j, "reports");
  c.pic = flag_of(j, "pic");
  return c;
}
bool safe_id(const std::string& id) { return !id.empty() && id.size() <= 40 && std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; }); }
Detail detail_of(const json& j) {
  Detail d; d.card = card_of(j); d.about = wide(text_of(j, "about")); d.mine = flag_of(j, "mine"); d.can_remove = flag_of(j, "canRemove");
  d.got = flag_of(j, "got"); d.my_rating = std::clamp((int)number_of(j, "myRating"), 0, 5);
  return d;
}
// A download in parts, each counted: "get" (the stage) or "pic".
std::string fetch(World& w, const char* op, const std::string& id, size_t most, const std::function<void(int)>& moved = {}) {
  std::string out;
  for (int i = 0, n = 1; i < n; ++i) {
    const json a = w.ask({{"op", op}, {"id", id}, {"part", i}});
    n = (int)number_of(a, "parts"); out += text_of(a, "data");
    if (n < 1 || n > 12 || out.size() > most) throw Problem{L"The download was damaged. Try again."};
    if (moved) moved((i + 1) * 100 / n);
  }
  return out;
}
const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string b64(const std::string& in) {
  std::string o; unsigned v = 0; int bits = 0;
  for (unsigned char c : in) { v = v << 8 | c; bits += 8; while (bits >= 6) { bits -= 6; o += kB64[v >> bits & 63]; } }
  if (bits) o += kB64[v << (6 - bits) & 63];
  while (o.size() % 4) o += '=';
  return o;
}
std::string unb64(const std::string& in) {
  std::string o; unsigned v = 0; int bits = 0;
  for (char c : in) { const char* p = c ? std::strchr(kB64, c) : nullptr; if (!p) break; v = v << 6 | (unsigned)(p - kB64); bits += 6; if (bits >= 8) { bits -= 8; o += (char)(v >> bits & 255); } }
  return o;
}

// ---------------------------------------------------------------- what is on this computer
json& index_locked() {
  if (!g_index_read) {
    g_index_read = true;
    std::function<fs::path()> dir = g_hooks.game_dir;
    g_index = dir ? json::parse(read_file(dir() / "Mods" / "StageBuilder" / "library" / "index.json"), nullptr, false) : json::object();
    if (!g_index.is_object()) g_index = json::object();
  }
  return g_index;
}
// What an index entry's file may be: a plain name in the library folder.
std::string file_of(const json& entry) {
  const std::string f = text_of(entry, "file");
  return f.empty() || f.find_first_of("/\\:") != std::string::npos || f.find("..") != std::string::npos ? std::string() : f;
}
bool have_base(const std::string& host) { std::error_code ec; return host == kHosts[0] || host == kHosts[1] || fs::is_regular_file(library() / "bases" / ("base_" + host + ".overlay.dat"), ec); }
bool fetch_base(const std::string& host, std::string* why) {
  if (have_base(host)) return true;
  for (const Base& b : kBases) if (host == b.host) {
    const std::string name = "base_" + host + ".overlay.dat";
    std::error_code ec; fs::create_directories(library() / "bases", ec);
    const char* at = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_STAGE_BASES") : nullptr;   // test runs, before the release has them
    if (at) return fs::copy_file(fs::path(at) / name, library() / "bases" / name, fs::copy_options::overwrite_existing, ec);
    return host::updater::fetch_verified(kBasesUrl + name, b.sha, (library() / "bases" / name).u8string(), why);
  }
  return false;
}
// The stage, checked to the letter (launcher_stage_check.h, the server's own rules): what comes down is not trusted for
// having come from there. "" or why not, for the player.
std::wstring check_stage(const std::string& text, std::string* host, std::string* name) {
  stage_check::Stage s; const std::string why = stage_check::check(text, &s);
  if (why.empty()) { *host = s.host; if (name) *name = s.name; return {}; }
  if (why == "floor") return L"There is nothing to stand on in this stage.";
  if (why == "letters" || why == "name") return L"Give the stage another name in the Stage Builder, with plain letters.";
  if (why == "many" || why == "size" || why == "long") return L"This stage has more in it than can be shared.";
  if (why == "unknown") return L"This stage needs a newer Melee Unlocked.";
  return L"This file is damaged. Export the stage again.";
}
void forget_locked(const std::string& id) {
  auto& ix = index_locked();
  if (!ix.count(id)) return;
  ix.erase(id);
}
}  // namespace

const wchar_t* host_name(const std::string& h) {
  const wchar_t* names[5] = {L"Battlefield", L"Final Destination", L"Dream Land", L"Yoshi's Story", L"Fountain of Dreams"};
  for (int i = 0; i < 5; ++i) if (h == kHosts[i]) return names[i];
  return L"";
}
std::string slug(const std::wstring& name) {   // as the game's sb_slug, at most 28 so its list can name the file back
  std::string o; bool dash = false;
  for (wchar_t c : name) {
    if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9')) { if (dash && !o.empty()) o += '-'; o += (char)c; dash = false; } else dash = true;
    if (o.size() >= 28) break;
  }
  return o.empty() ? "stage" : o;
}
// The shareable file, as sb_editor_export_sbstage writes it: a stored zip of stage.json and meta.json.
std::string sbstage(const std::string& stage_json, const std::string& name, const std::string& host) {
  std::string plain; for (unsigned char c : name) if (c >= 0x20 && c != '"' && c != '\\') plain += (char)c;
  if (plain.size() > 60) plain.resize(60);
  const std::string meta = "{\n  \"format\": \"sbstage\",\n  \"format_version\": 1,\n  \"name\": \"" + plain + "\",\n  \"host\": \"" + host +
                           "\",\n  \"needs_native\": true,\n  \"made_with\": \"Melee Unlocked Stages\"\n}\n";
  auto le = [](std::string& o, uint32_t v, int n) { for (int i = 0; i < n; ++i) o += (char)(v >> (8 * i) & 255); };
  auto crc = [](const std::string& s) { uint32_t c = 0xFFFFFFFFu; for (unsigned char b : s) { c ^= b; for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); } return ~c; };
  std::string out, dir; const std::pair<const char*, const std::string*> files[2] = {{"stage.json", &stage_json}, {"meta.json", &meta}};
  for (const auto& [n, data] : files) {
    const uint32_t at = (uint32_t)out.size(), size = (uint32_t)data->size(), sum = crc(*data), len = (uint32_t)std::strlen(n);
    le(out, 0x04034B50u, 4); le(out, 20, 2); le(out, 0, 8); le(out, sum, 4); le(out, size, 4); le(out, size, 4); le(out, len, 2); le(out, 0, 2); out += n; out += *data;
    le(dir, 0x02014B50u, 4); le(dir, 20, 2); le(dir, 20, 2); le(dir, 0, 8); le(dir, sum, 4); le(dir, size, 4); le(dir, size, 4); le(dir, len, 2); le(dir, 0, 12); le(dir, at, 4); dir += n;
  }
  const uint32_t at = (uint32_t)out.size(), size = (uint32_t)dir.size();
  out += dir; le(out, 0x06054B50u, 4); le(out, 0, 4); le(out, 2, 2); le(out, 2, 2); le(out, size, 4); le(out, at, 4); le(out, 0, 2);
  return out;
}
bool read_sbstage(const std::string& b, std::string* stage_json) {   // the game's own exports are stored, never compressed
  auto u = [&](size_t p, int n) -> size_t { size_t v = 0; if (p + n > b.size()) return (size_t)-1; for (int i = 0; i < n; ++i) v |= (size_t)(unsigned char)b[p + i] << (8 * i); return v; };
  for (size_t p = 0; p + 30 <= b.size() && u(p, 4) == 0x04034B50u;) {
    const size_t method = u(p + 8, 2), size = u(p + 18, 4), full = u(p + 22, 4), nlen = u(p + 26, 2), xlen = u(p + 28, 2), data = p + 30 + nlen + xlen;
    if (data > b.size() || size > b.size() - data) return false;
    if (b.compare(p + 30, nlen, "stage.json") == 0 && nlen == 10) { if (method != 0 || size != full) return false; *stage_json = b.substr(data, size); return true; }
    p = data + size;
  }
  return false;
}

namespace {
std::atomic<bool> g_listed{false};              // the listing is public (or was, when YouGame last answered)
fs::path listed_file() { return library() / "listing.txt"; }
// Only a clear yes or no changes what is known: no internet, or a problem at YouGame's side, leaves the page as it was.
void look_for_listing() {
  for (int turn = 0;; ++turn) {
    std::string body;
    const int st = http(L"GET", "/oauth/game-client?game=" + listing(), {}, {}, {}, &body);
    const bool yes = st == 200 && !text_of(json::parse(body, nullptr, false), "client_id").empty();
    if ((yes || st == 404) && yes != g_listed.exchange(yes)) {
      note(yes ? "the listing is public: the page is shown" : "the listing is not public: the page is hidden");
      std::error_code ec;
      if (yes) write_file(listed_file(), listing() + "\n"); else fs::remove(listed_file(), ec);
      std::function<void()> opened; { std::lock_guard<std::mutex> lock(g_mx); opened = g_hooks.opened; }
      if (yes && opened) opened();
      changed();
    }
    if (yes) return;
    std::this_thread::sleep_for(st == 404 ? std::chrono::minutes(30) : std::chrono::seconds(std::min(30 << std::min(turn, 6), 1800)));
  }
}
}  // namespace
bool offered() {
  static const bool test = std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_STAGES");
  return test || g_listed;
}
void start(Hooks hooks) {
  { std::lock_guard<std::mutex> lock(g_mx); g_hooks = std::move(hooks); g_index_read = false; }
  if (offered()) return;
  std::error_code ec;
  g_listed = fs::is_regular_file(listed_file(), ec);
  static std::once_flag once;
  std::call_once(once, [] { std::thread(look_for_listing).detach(); });
}
View view() {
  const auto a = launcher::yougame::account();
  std::lock_guard<std::mutex> lock(g_mx); View v = g_view; v.signed_in = a.signed_in && !a.app; return v;
}

namespace {
void load(bool first) {
  json q{{"op", "list"}}; unsigned turn;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    if (!first && (g_view.loading || (int)g_view.cards.size() >= g_view.total)) return;
    const char* sorts[] = {"popular", "new", "top", "mine", "reported"};
    q["sort"] = sorts[(int)g_view.tab]; q["q"] = narrow(g_view.query); q["at"] = first ? 0 : (int)g_view.cards.size();
    g_view.loading = true; g_view.problem.clear(); turn = first ? ++g_list_turn : g_list_turn;
  }
  changed();
  run([=](World& w) {
    std::wstring problem; json a;
    { std::lock_guard<std::mutex> lock(g_mx); if (turn != g_list_turn) return; }   // another list was asked for since
    try { a = w.ask(q); } catch (const Problem& p) { problem = p.why; }
    std::lock_guard<std::mutex> lock(g_mx);
    if (turn != g_list_turn) return;
    g_view.loading = false; g_view.problem = problem; if (!problem.empty() && g_hooks.log) g_hooks.log("the list did not load: " + narrow(problem));
    if (first) g_view.cards.clear();
    if (!problem.empty()) return;
    g_view.total = (int)number_of(a, "total"); g_view.moderator = flag_of(a, "mod");
    if (a.count("stages") && a["stages"].is_array()) for (const auto& s : a["stages"]) {
      Card c = card_of(s);
      if (safe_id(c.id) && std::none_of(g_view.cards.begin(), g_view.cards.end(), [&](const Card& x) { return x.id == c.id; })) g_view.cards.push_back(std::move(c));
    }
    if (!first && a.count("stages") && a["stages"].empty()) g_view.total = (int)g_view.cards.size();   // stages went meanwhile: no endless asking
  });
}
void put_card(const Card& c) { for (auto& x : g_view.cards) if (x.id == c.id) { const int reports = x.reports; x = c; x.reports = reports; } }   // g_mx held
void get_now(World& w, const std::string& id, const std::string& name_hint) {
  auto moved = [&](int percent) { { std::lock_guard<std::mutex> lock(g_mx); g_progress[id] = std::min(percent, 95); } changed(); };
  const std::string text = fetch(w, "get", id, kMaxJson * 2, moved);
  std::string host, name;
  if (const std::wstring bad = check_stage(text, &host, &name); !bad.empty()) { note("a stage was refused: " + id); throw Problem{bad == L"This stage needs a newer Melee Unlocked." ? bad : std::wstring(L"The download was damaged. Try again.")}; }
  if (!name_hint.empty()) name = name_hint;
  if (std::string why; !fetch_base(host, &why)) throw Problem{L"The stage's base couldn't be downloaded. Try again."};
  std::string file;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    auto& ix = index_locked();
    if (ix.count(id)) file = file_of(ix[id]);
    std::error_code ec; const fs::path dir = g_hooks.game_dir() / "Mods" / "StageBuilder" / "library";
    if (file.empty()) { const std::string s = slug(wide(name)); file = s + ".sbstage"; for (int n = 2; fs::exists(dir / file, ec); ++n) file = s + "-" + std::to_string(n) + ".sbstage"; }
  }
  if (!write_file(library() / file, sbstage(text, name, host))) throw Problem{L"The stage couldn't be saved in the game folder."};
  std::string ix;
  { std::lock_guard<std::mutex> lock(g_mx); index_locked()[id] = {{"file", file}, {"name", name}, {"host", host}}; ix = g_index.dump(1); }
  write_file(library() / "index.json", ix);
}
}  // namespace

void show(Tab tab, const std::wstring& query) {
  { std::lock_guard<std::mutex> lock(g_mx); if (g_view.tab != tab || g_view.query != query) g_view.cards.clear(), g_view.total = 0; g_view.tab = tab; g_view.query = query; }
  load(true);
}
void more() { load(false); }
void open(const std::string& id) {
  unsigned turn;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    g_view.open = true; g_view.open_loading = true; g_view.open_problem.clear(); g_view.detail = {}; g_view.detail.card.id = id; turn = ++g_open_turn;
    for (const auto& c : g_view.cards) if (c.id == id) g_view.detail.card = c;
  }
  changed();
  run([=](World& w) {
    json a; std::wstring problem;
    try { a = w.ask({{"op", "stage"}, {"id", id}}); } catch (const Problem& p) { problem = p.why; }
    std::lock_guard<std::mutex> lock(g_mx);
    if (turn != g_open_turn) return;
    g_view.open_loading = false; g_view.open_problem = problem;
    if (problem.empty()) { g_view.detail = detail_of(a); put_card(g_view.detail.card); }
  });
}
void close() { { std::lock_guard<std::mutex> lock(g_mx); g_view.open = false; ++g_open_turn; } changed(); }
bool installed(const std::string& id) {
  std::lock_guard<std::mutex> lock(g_mx);
  const auto& ix = index_locked(); if (!ix.count(id) || !g_hooks.game_dir) return false;
  const std::string f = file_of(ix[id]); std::error_code ec;
  return !f.empty() && fs::is_regular_file(g_hooks.game_dir() / "Mods" / "StageBuilder" / "library" / f, ec);
}
int progress(const std::string& id) { std::lock_guard<std::mutex> lock(g_mx); const auto it = g_progress.find(id); return it == g_progress.end() ? -1 : it->second; }
void get(const std::string& id) {
  std::string name; int have = 0;
  std::vector<std::string> ids;
  { std::lock_guard<std::mutex> lock(g_mx); if (g_progress.count(id)) return; for (const auto& e : index_locked().items()) ids.push_back(e.key()); }
  for (const auto& i : ids) have += installed(i);
  if (!installed(id) && have >= kMostInstalled) { say(L"You have 32 stages, the most the game can list. Remove one first."); return; }
  {
    std::lock_guard<std::mutex> lock(g_mx); g_progress[id] = 0;
    for (const auto& c : g_view.cards) if (c.id == id) name = narrow(c.name);
    if (g_view.detail.card.id == id) name = narrow(g_view.detail.card.name);
  }
  changed();
  run([=](World& w) {
    struct Clear { const std::string& id; ~Clear() { std::lock_guard<std::mutex> lock(g_mx); g_progress.erase(id); } } clear{id};
    get_now(w, id, name);
    json a; try { a = w.ask({{"op", "stage"}, {"id", id}}); } catch (const Problem&) { return; }   // its new download count
    std::lock_guard<std::mutex> lock(g_mx);
    const Detail d = detail_of(a); put_card(d.card); if (g_view.detail.card.id == id) g_view.detail = d;
  });
}
void uninstall(const std::string& id) {
  std::string file, ix;
  { std::lock_guard<std::mutex> lock(g_mx); auto& all = index_locked(); if (all.count(id)) file = file_of(all[id]); forget_locked(id); ix = all.dump(1); }
  std::error_code ec; if (!file.empty()) fs::remove(library() / file, ec);
  write_file(library() / "index.json", ix); changed();
}
void rate(const std::string& id, int stars) {
  run([=](World& w) {
    json a;
    try { a = w.ask({{"op", "rate"}, {"id", id}, {"stars", stars}}); }
    catch (const Problem&) {   // downloaded before signing in: the download is counted for this account now, then the rating
      if (w.guest() || !installed(id)) throw;
      fetch(w, "get", id, kMaxJson * 2); a = w.ask({{"op", "rate"}, {"id", id}, {"stars", stars}});
    }
    std::lock_guard<std::mutex> lock(g_mx);
    const Card c = card_of(a); put_card(c);
    if (g_view.detail.card.id == id) { g_view.detail.card = c; g_view.detail.my_rating = (int)number_of(a, "myRating"); g_view.detail.got = true; }
  });
}
void report(const std::string& id) { run([=](World& w) { w.ask({{"op", "report"}, {"id", id}, {"why", ""}}); say(L"Reported. Thank you."); }); }
void take_down(const std::string& id) {
  run([=](World& w) {
    w.ask({{"op", "remove"}, {"id", id}});
    { std::lock_guard<std::mutex> lock(g_mx); auto& c = g_view.cards; const size_t n = c.size();
      c.erase(std::remove_if(c.begin(), c.end(), [&](const Card& x) { return x.id == id; }), c.end()); g_view.total -= (int)(n - c.size()); g_view.open = false; }
    say(L"The stage is gone for everyone.");
  });
}
std::string picture(const std::string& id) {
  {
    std::lock_guard<std::mutex> lock(g_mx);
    const auto it = g_pics.find(id); if (it != g_pics.end()) return it->second;
    if (!safe_id(id) || !g_pics_asked.insert(id).second) return {};
  }
  run([=](World& w) {
    std::string jpeg;
    try { jpeg = unb64(fetch(w, "pic", id, 80000)); } catch (const Problem&) { std::lock_guard<std::mutex> lock(g_mx); g_pics_asked.erase(id); g_pics[id]; return; }
    if (!stage_check::picture(jpeg)) { note("a picture was refused: " + id); jpeg.clear(); }   // nothing opens it
    std::lock_guard<std::mutex> lock(g_mx); g_pics[id] = std::move(jpeg);
  }, true);
  return {};
}

constexpr const wchar_t* kOwnStage = L"Your latest stage";
std::vector<Local> exported() {
  std::vector<std::pair<fs::file_time_type, Local>> found; std::error_code ec;
  for (const auto& e : fs::directory_iterator(game_dir() / "Mods" / "StageBuilder" / "exports", ec)) {
    std::error_code fe; std::string ext = e.path().extension().u8string(); for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
    if (ext != ".sbstage" || !e.is_regular_file(fe) || e.file_size(fe) > 2 * 1024 * 1024 || found.size() >= 200) continue;
    Local l; l.file = e.path(); std::string name;
    if (!read_sbstage(read_file(e.path()), &l.json)) l.problem = L"This file is damaged. Export the stage again.";
    else l.problem = check_stage(l.json, &l.host, &name);
    if (name.empty() || name == "Stage Builder" || name == "Custom stage") name = e.path().stem().u8string();
    l.name = wide(name); found.emplace_back(e.last_write_time(fe), std::move(l));
  }
  // The stage in the builder, which the game saves by itself while it is built (the same text an export holds): nobody
  // found Export, and no stage was up five days after this page opened (owner 01-01). An older export of it is left out.
  const fs::path own = game_dir() / "Mods" / "StageBuilder" / "ingame_stage.json"; std::error_code oe;
  if (fs::is_regular_file(own, oe) && fs::file_size(own, oe) <= 2 * 1024 * 1024) {
    Local l; l.file = own; l.json = read_file(own); std::string name; const auto at = fs::last_write_time(own, oe);
    if (check_stage(l.json, &l.host, &name).empty()) {   // an empty stage, or one not finished, is not offered
      const bool named = !name.empty() && name != "Stage Builder" && name != "Custom stage";
      l.name = named ? wide(name) : std::wstring(kOwnStage); l.unnamed = !named;
      bool same = false;
      for (auto i = found.begin(); i != found.end();) {
        if (i->second.json == l.json) same = true;
        if (named && i->second.name == l.name && i->second.json != l.json && i->first <= at) i = found.erase(i); else ++i;
      }
      if (!same) found.emplace_back(at, std::move(l));
    }
  }
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::vector<Local> out; for (auto& f : found) out.push_back(std::move(f.second)); return out;
}

// The picture: the game plays the stage hidden and silent for a few seconds (the Custom stage tile lists only this
// file: MELEE_SB_ONLY) and writes one frame. The same run proves that the stage loads.
namespace {
const char kScript[] =
    "1\n1 p=2\n120 sy=-127\n126\n160 A\n166\n240 A\n246\n@scene 2:0\n100 A\n106\n100 p=2 A\n106 p=2\n170 START\n176\n"
    "330 sx=-127 sy=-127\n400\n420 sx=100\n422\n440 sy=80\n453\n480 A\n486\n560 A\n566\n";
constexpr int kLastFrame = 1230, kEvery = 60;   // the match starts near frame 900
}  // namespace
void prepare(const Local& stage) {
  unsigned turn;
  { std::lock_guard<std::mutex> lock(g_mx); g_view.upload = {}; g_view.upload.step = Upload::Step::Picture; turn = ++g_upload_turn; }
  changed();
  std::thread([stage, turn] {
    Upload u; u.step = Upload::Step::Ready;
    static std::mutex one; std::lock_guard<std::mutex> only(one);   // never two hidden games
    { std::lock_guard<std::mutex> lock(g_mx); if (turn != g_upload_turn) return; }
    Hooks h; { std::lock_guard<std::mutex> lock(g_mx); h = g_hooks; }
    std::string why;
    if (!fetch_base(stage.host, &why)) u.note = L"The stage's base couldn't be downloaded. Try again.";
    else if (h.run_game && h.to_jpeg) {
      // The stage goes under the game (its path must be short), what the run writes outside it, as the game requires.
      const fs::path in = h.game_dir() / "Mods" / "StageBuilder" / "picture"; std::error_code ec;
      const fs::path dir = fs::temp_directory_path(ec) / "MeleeUnlockedStage";
      for (const char* n : {"card", "replays", "game.log"}) fs::remove_all(dir / n, ec);
      fs::create_directories(in, ec); fs::create_directories(dir, ec);
      for (const auto& e : fs::directory_iterator(dir, ec)) if (e.path().extension() == ".ppm") { std::error_code gone; fs::remove(e.path(), gone); }
      write_file(dir / "input.txt", kScript);
      if (stage.file.extension() == ".json") write_file(in / "stage.sbstage", sbstage(stage.json, narrow(stage.name), stage.host));   // the builder's own save
      else fs::copy_file(stage.file, in / "stage.sbstage", fs::copy_options::overwrite_existing, ec);
      auto at = [&](const char* n) { return (dir / n).u8string(); };
      const int code = h.run_game({"--hidden", "--volume", "0", "--fast", "--dlss", "off", "--time-base", "1", "--window", "1280x720", "--widescreen", "--card-dir", at("card"), "--replay-dir", at("replays"),
                                   "--log-file", at("game.log"), "--settings-path", at("settings.ini"), "--user-dir", at("user"), "--script", at("input.txt"),
                                   "--capture", at("p.ppm"), "--capture-every", std::to_string(kEvery), "--frames", std::to_string(kLastFrame)},
                                  {{"MELEE_SB_ONLY", "Mods/StageBuilder/picture/stage.sbstage"}, {"MELEE_TEST_CSS_CHAR", "2,20"}, {"MELEE_NO_GC_ADAPTER", "1"}}, 90);
      const std::string log = read_file(dir / "game.log");
      u.checked = code == 0 && log.find("picture/stage.sbstage on stage") != std::string::npos && log.find("FATAL") == std::string::npos;
      std::vector<fs::path> frames;   // the last whole frame: the match, a few seconds in
      for (const auto& e : fs::directory_iterator(dir, ec)) if (e.path().extension() == ".ppm") frames.push_back(e.path());
      std::sort(frames.rbegin(), frames.rend());
      for (size_t i = 0; u.checked && u.jpeg.empty() && i < frames.size() && i < 3; ++i) { u.jpeg = h.to_jpeg(frames[i], kMaxPic); if (!u.jpeg.empty() && !stage_check::picture(u.jpeg)) { note("this launcher's own picture is not one the server takes"); u.jpeg.clear(); } }
      u.blocked = !u.checked && code != -1;
      if (u.blocked) u.note = L"The game couldn't play this stage. Open it in the Stage Builder and export it again.";
      else if (u.jpeg.empty()) u.note = L"No picture this time. You can still upload it.";
      fs::remove_all(in, ec);
      if (!std::getenv("MELEE_LAUNCHER_TEST")) for (const auto& e : fs::directory_iterator(dir, ec)) if (e.path().extension() == ".ppm") { std::error_code gone; fs::remove(e.path(), gone); }
    } else u.note = L"No picture this time. You can still upload it.";
    { std::lock_guard<std::mutex> lock(g_mx); if (turn != g_upload_turn) return; g_view.upload = u; }
    changed();
  }).detach();
}
void send(const Local& stage, const std::wstring& name, const std::wstring& about) {
  unsigned turn; std::string jpeg;
  { std::lock_guard<std::mutex> lock(g_mx); if (g_view.upload.step == Upload::Step::Sending) return; g_view.upload.step = Upload::Step::Sending; g_view.upload.percent = 0; g_view.upload.note.clear(); jpeg = g_view.upload.jpeg; turn = g_upload_turn; }
  changed();
  run([=](World& w) {
    std::wstring problem;
    try {
      // The parts are cut in characters, as the server counts them, and never inside one.
      std::vector<std::pair<std::string, std::string>> parts; size_t counts[2] = {};
      const std::string pic = jpeg.empty() ? std::string() : b64(jpeg);
      for (int k = 0; k < 2; ++k) {
        const std::string& all = k ? pic : stage.json;
        for (size_t at = 0; at < all.size();) { size_t end = std::min(all.size(), at + kPart); while (end < all.size() && ((unsigned char)all[end] & 0xC0) == 0x80) --end; parts.push_back({k ? "pic" : "json", all.substr(at, end - at)}); ++counts[k]; at = end; }
      }
      size_t done = 0, i = 0; std::string last;
      for (const auto& [kind, data] : parts) {
        if (kind != last) i = 0, last = kind;
        w.ask({{"op", "part"}, {"kind", kind}, {"part", i++}, {"parts", counts[kind == "pic"]}, {"data", data}});
        { std::lock_guard<std::mutex> lock(g_mx); if (turn == g_upload_turn) g_view.upload.percent = (int)(++done * 100 / (parts.size() + 1)); }
        changed();
      }
      w.ask({{"op", "publish"}, {"name", narrow(name)}, {"about", narrow(about)}});
    } catch (const Problem& p) { problem = p.why; }
    {
      std::lock_guard<std::mutex> lock(g_mx);
      if (turn == g_upload_turn) { g_view.upload.step = problem.empty() ? Upload::Step::Done : Upload::Step::Failed; g_view.upload.note = problem; }
    }
    if (problem.empty()) { say(L"Your stage is up. Everyone can get it now."); show(Tab::Mine, L""); }
  });
}
void approve() {
  if (g_approving.exchange(true)) return;
  std::thread([] {
    struct Done { ~Done() { g_approving = false; { std::lock_guard<std::mutex> lock(g_mx); g_view.approving = false; } changed(); } } done;
    json a; std::string id; { std::lock_guard<std::mutex> lock(g_approval_mx); id = client_id(); }
    const int st = id.empty() ? 0 : form_post("/oauth/device_authorization", "client_id=" + url_part(id) + "&scope=player&device_label=" + url_part("Melee Unlocked: Stages"), &a);
    const std::string device = text_of(a, "device_code"), link = text_of(a, "verification_uri_complete");
    if (st != 200 || device.empty() || !yougame_link(link)) { note("the approval did not start: " + std::to_string(st)); say(L"YouGame had a problem. Try again in a moment."); return; }
    std::function<void(const std::string&)> open; { std::lock_guard<std::mutex> lock(g_mx); g_view.approving = true; open = g_hooks.open_url; }
    changed(); say(L"YouGame asks once for Stages: press Approve in your browser."); if (open) open(link);
    int wait = std::max(1, (int)number_of(a, "interval"));
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(std::max(60, (int)number_of(a, "expires_in")));
    while (std::chrono::steady_clock::now() < until) {
      std::this_thread::sleep_for(std::chrono::seconds(wait));
      json t; const int ts = form_post("/oauth/token", "grant_type=" + url_part("urn:ietf:params:oauth:grant-type:device_code") + "&device_code=" + url_part(device) + "&client_id=" + url_part(id), &t);
      if (ts == 200 && t.count("access_token")) {
        { std::lock_guard<std::mutex> lock(g_approval_mx); g_approval.loaded = true; take_locked(t); }
        say(L"Stages is connected. You can upload and rate now.");
        run([](World& w) { w.close(); });   // back in by name
        std::string open_now; Tab tab; std::wstring query;
        { std::lock_guard<std::mutex> lock(g_mx); tab = g_view.tab; query = g_view.query; if (g_view.open) open_now = g_view.detail.card.id; }
        show(tab, query); if (!open_now.empty()) launcher::stages::open(open_now);
        return;
      }
      const std::string error = text_of(t, "error");
      if (error == "slow_down") wait = std::max(wait + 5, (int)number_of(t, "interval"));
      else if (error != "authorization_pending" && ts != 503 && ts != 0 && ts != 429) { note("the approval ended: " + error); say(error == "access_denied" ? L"Stages wasn't approved. You can still look and download." : L"The code ran out. Try again."); return; }
    }
    say(L"The code ran out. Try again.");
  }).detach();
}
void upload_close() { { std::lock_guard<std::mutex> lock(g_mx); g_view.upload = {}; ++g_upload_turn; } changed(); }
void fetch_bases(bool want_all) {
  if (!want_all) return;
  static std::atomic<bool> busy{false};
  if (busy.exchange(true)) return;
  std::thread([] { for (const Base& b : kBases) { std::string why; fetch_base(b.host, &why); } busy = false; }).detach();
}
}  // namespace launcher::stages
