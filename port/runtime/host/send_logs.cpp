// SPDX-License-Identifier: GPL-2.0-or-later
// The game's own Send logs (send_logs.h). The zip, its privacy scrub and the relay POST are the launcher's
// (app/launcher_crash_zip.h, app/crash_relay_post.h): nothing of them is written twice.
#include "send_logs.h"
#include "host.h"
#include "window.h"
#include "lobby_beta.h"
#include "net_trace.h"
#include "../gx/render_options.h"
#include "../../app/launcher_crash_zip.h"
#include "../../app/crash_relay_post.h"
#include "../../third_party/stb/stb_image_write.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#ifndef MELEE_PORT_VERSION
#define MELEE_PORT_VERSION "dev"
#endif

namespace host::send_logs {
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::system_clock;

struct Line { Clock::time_point at; std::string text; };
std::mutex g_ring_mx;
std::deque<Line> g_ring;
std::string g_partial;          // a log write without its line end yet
constexpr auto kKeep = std::chrono::seconds(90);
constexpr size_t kMaxLines = 8000;

void push_locked(std::string text) {
  const auto now = Clock::now();
  g_ring.push_back({now, std::move(text)});
  while (g_ring.size() > kMaxLines || (!g_ring.empty() && now - g_ring.front().at > kKeep)) g_ring.pop_front();
}

std::atomic<bool> g_request{false};
std::atomic<int> g_last_a{0};
std::mutex g_mx;                // the snapshot and the send
std::string g_settings_path;
bool g_frozen = false;
Clock::time_point g_frozen_at;
double g_frozen_seconds = 0;
std::vector<launcher::crash::File> g_files;   // what was frozen: the live log, game_session.txt
std::string g_session_text;
std::vector<uint8_t> g_picture;               // PNG of the frame on screen when it opened
bool g_picture_done = false;
std::atomic<int> g_state{0};
std::string g_result;

std::string stamp(Clock::time_point t) {
  const std::time_t s = Clock::to_time_t(t);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &s);
#else
  localtime_r(&s, &tm);
#endif
  char buf[40];
  const int ms = (int)(std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count() % 1000);
  std::snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d", tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
  return buf;
}
std::string narrow(const std::wstring& w) { std::string s; for (wchar_t c : w) s += c < 128 ? (char)c : '?'; return s; }
std::string pad_names(uint16_t b) {
  static const struct { uint16_t bit; const char* name; } kB[] = {
    {0x0100, "A"}, {0x0200, "B"}, {0x0400, "X"}, {0x0800, "Y"}, {0x1000, "START"}, {0x0010, "Z"}, {0x0020, "R"},
    {0x0040, "L"}, {0x0008, "Up"}, {0x0004, "Down"}, {0x0001, "Left"}, {0x0002, "Right"}};
  std::string s;
  for (const auto& k : kB) if (b & k.bit) { if (!s.empty()) s += '+'; s += k.name; }
  return s;
}
std::vector<uint8_t> read_all(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// The renderer's F2 capture (capture/blink_<n>.ppm beside the game) of the next presented frame: made a PNG,
// at most 1280 wide, so it is small.
fs::path g_capture_dir = "capture";
fs::file_time_type g_capture_after;
bool take_picture() {
  std::error_code ec;
  fs::path newest; fs::file_time_type when{};
  for (fs::directory_iterator it(g_capture_dir, ec), end; !ec && it != end; it.increment(ec)) {
    const auto name = it->path().filename().string();
    if (name.rfind("blink_", 0) != 0 || it->path().extension() != ".ppm") continue;
    const auto t = it->last_write_time(ec);
    if (!ec && t >= g_capture_after && (newest.empty() || t > when)) { newest = it->path(); when = t; }
  }
  if (newest.empty()) return false;
  const auto ppm = read_all(newest);
  // P6 <w> <h> 255 then RGB
  int w = 0, h = 0, maxv = 0, consumed = 0;
  if (ppm.size() < 16 || std::sscanf((const char*)ppm.data(), "P6 %d %d %d%n", &w, &h, &maxv, &consumed) != 3 || w <= 0 || h <= 0) return false;
  const size_t at = (size_t)consumed + 1;
  if (ppm.size() < at + (size_t)w * h * 3) return false;   // still being written: next frame
  const int step = std::max(1, (w + 1279) / 1280);
  const int ow = w / step, oh = h / step;
  std::vector<uint8_t> rgb((size_t)ow * oh * 3);
  for (int y = 0; y < oh; ++y)
    for (int x = 0; x < ow; ++x)
      for (int c = 0; c < 3; ++c) rgb[((size_t)y * ow + x) * 3 + c] = ppm[at + ((size_t)(y * step) * w + (size_t)x * step) * 3 + c];
  g_picture.clear();
  stbi_write_png_to_func([](void* ctx, void* data, int size) {
    auto* out = static_cast<std::vector<uint8_t>*>(ctx);
    out->insert(out->end(), (uint8_t*)data, (uint8_t*)data + size);
  }, &g_picture, ow, oh, 3, rgb.data(), ow * 3);
  fs::remove(newest, ec);
  return !g_picture.empty();
}

std::string build_session_text(Clock::time_point at) {
  std::ostringstream o;
  uint32_t major = 0, minor = 0, match_frame = 0;
  current_scene(&major, &minor, &match_frame);
  o << "Melee Unlocked: Send logs from inside the game\n"
    << "Opened at " << stamp(at) << " (the lines below end there)\n"
    << "Version " << MELEE_PORT_VERSION << " | " << narrow(window_title_debug()) << "\n"
    << "Beta lobby: " << (lobby_beta() ? "on" : "off") << "\n"
    << "Custom stages: " << ([] {
         const auto on = [](const char* name) { const char* v = std::getenv(name); return v && v[0] == '1' && v[1] == 0; };
         return on("MELEE_SB_REPLAYS") ? "Matches + Replays" : on("MELEE_SB_DOWNLOADS") ? "Matches" : "Disabled";
       }()) << "\n";
  char sc[96]; std::snprintf(sc, sizeof sc, "Scene: major 0x%X minor 0x%X, match frame %u\n", major, minor, match_frame);
  o << sc;
  // The last 12 s of online frames (empty offline): ping, rollbacks, waits, the local inputs as sent.
  static net_trace::Record rows[net_trace::kCapacity];
  const size_t n = net_trace::snapshot(rows, net_trace::kCapacity);
  o << "\n=== Online frames (newest last): " << n << " ===\n";
  if (n) {
    o << net_trace::csv_header();
    char line[512];
    for (size_t i = 0; i < n; ++i) { net_trace::csv_row(rows[i], line, sizeof line); o << line; }
  }
  o << "\n=== Settings (" << (g_settings_path.empty() ? "not known" : fs::path(g_settings_path).filename().string()) << ") ===\n";
  if (!g_settings_path.empty()) { const auto s = read_all(fs::u8path(g_settings_path)); o.write((const char*)s.data(), (std::streamsize)s.size()); }
  o << "\n=== The last 90 seconds: log lines and controller presses (time, seconds before opening) ===\n";
  {
    std::lock_guard<std::mutex> lk(g_ring_mx);
    for (const auto& l : g_ring) {
      const double before = std::chrono::duration<double>(at - l.at).count();
      char head[48]; std::snprintf(head, sizeof head, "%s  -%6.2fs  ", stamp(l.at).c_str(), before);
      o << head << l.text << "\n";
    }
  }
  return o.str();
}

}  // namespace

void ring_text(const char* data, size_t len) {
  std::lock_guard<std::mutex> lk(g_ring_mx);
  g_partial.append(data, len);
  size_t start = 0;
  for (size_t nl; (nl = g_partial.find('\n', start)) != std::string::npos; start = nl + 1)
    push_locked(g_partial.substr(start, nl - start));
  g_partial.erase(0, start);
  if (g_partial.size() > 4096) { push_locked(g_partial); g_partial.clear(); }
}
void note(const char* text) { std::lock_guard<std::mutex> lk(g_ring_mx); push_locked(std::string("[event] ") + text); }
void note_pad(int port, uint16_t buttons, bool connected) {
  static uint16_t last[4] = {};
  if (port < 0 || port > 3) return;
  if (!connected) buttons = 0;
  const uint16_t now = buttons & 0x1F7F;
  if (now == last[port]) return;
  const uint16_t down = now & ~last[port], up = last[port] & ~now;
  if (down & 0x0100) g_last_a = port;
  last[port] = now;
  std::string t = "[pad " + std::to_string(port + 1) + "]";
  if (down) t += " down " + pad_names(down);
  if (up) t += " up " + pad_names(up);
  t += " (held " + (now ? pad_names(now) : std::string("nothing")) + ")";
  std::lock_guard<std::mutex> lk(g_ring_mx);
  push_locked(std::move(t));
}

int last_a_port() { return g_last_a.load(); }
void request() { g_request.store(true); }
bool take_request() { return g_request.exchange(false); }
void set_settings_path(const std::string& path) { std::lock_guard<std::mutex> lk(g_mx); g_settings_path = path; }

void freeze() {
  note("Send logs opened: the report holds everything up to here");
  log("send logs: opened, snapshot frozen");
  log_flush();
  std::lock_guard<std::mutex> lk(g_mx);
  g_frozen = true; g_frozen_at = Clock::now(); g_frozen_seconds = now_seconds();
  g_files.clear(); g_picture.clear(); g_picture_done = false; g_state = 0; g_result.clear();
  const std::string log_file = log_path();
  if (!log_file.empty()) {
    auto data = launcher::crash::read_tail(log_file, 2u * 1024 * 1024);
    if (!data.empty()) g_files.emplace_back("melee_port.log", std::move(data));
  }
  g_session_text = build_session_text(g_frozen_at);
  std::error_code ec;
  fs::create_directories(g_capture_dir, ec);
  g_capture_after = fs::file_time_type::clock::now() - std::chrono::seconds(1);
  gx::gx_capture_request_set(1);
}
bool frozen() { std::lock_guard<std::mutex> lk(g_mx); return g_frozen; }
bool picture_ready() {
  std::lock_guard<std::mutex> lk(g_mx);
  if (!g_frozen || g_picture_done) return true;
  if (take_picture() || now_seconds() - g_frozen_seconds > 1.0) {
    g_picture_done = true;
    host::log("send logs: picture of the screen %s (%zu bytes)", g_picture.empty() ? "not taken" : "taken", g_picture.size());
  }
  return g_picture_done;
}
void discard() {
  std::lock_guard<std::mutex> lk(g_mx);
  g_frozen = false; g_files.clear(); g_picture.clear(); g_session_text.clear();
  host::log("send logs: closed without sending");
}

std::string snapshot_text_for_tests() { std::lock_guard<std::mutex> lk(g_mx); return g_session_text; }

void send(const std::string& player_note) {
  if (g_state == 1) return;
  g_state = 1;
  std::thread([player_note] {
    std::vector<launcher::crash::File> files;
    std::string session;
    std::vector<uint8_t> picture;
    std::string settings;
    {
      std::lock_guard<std::mutex> lk(g_mx);
      files = g_files; session = g_session_text; picture = g_picture;
    }
    // The launcher's own collection (the previous sessions, the lobby and launcher logs, the marked
    // match traces), with the live log replaced by the copy frozen when the dialog opened.
    const std::string log_file = log_path();
    const std::string dir = log_file.empty() ? std::string(".") : fs::path(log_file).parent_path().string();
    std::vector<std::string> replays{options.replay_dir};
    auto all = launcher::crash::collect_logs(dir.empty() ? "." : dir, dir.empty() ? "." : dir, replays, false);
    all.erase(std::remove_if(all.begin(), all.end(), [](const auto& f) { return f.first == "melee_port.log"; }), all.end());
    for (auto& f : files) all.insert(all.begin(), f);
    all.emplace_back("game_session.txt", std::vector<uint8_t>(session.begin(), session.end()));
    if (!picture.empty()) all.emplace_back("screenshot.png", picture);
    const auto zip = launcher::crash::capped_zip(all);
    unsigned status = 0; std::string answer;
    const std::string engine = narrow(window_title_debug()).find("Static Recomp") != std::string::npos ? "Static Recomp" : "Source Port";
    const bool ok = launcher::crash::relay_post(zip, MELEE_PORT_VERSION, engine, std::string(), "logs", "[Sent from the game] " + player_note, lobby_beta(), &status, &answer);
    std::lock_guard<std::mutex> lk(g_mx);
    if (ok) {
      const size_t sp = answer.find(' ');
      g_result = "Sent. Report " + (sp != std::string::npos ? answer.substr(sp + 1) : answer) + ". Thank you!";
      g_frozen = false;
    } else if (status == 429) g_result = answer.find("daily") != std::string::npos ? "Not sent: the report service is full for today. Try tomorrow." : "Not sent: one report every 2 minutes. Try again shortly.";
    else if (status == 0) g_result = "Not sent: no connection. Check the internet and try again.";
    else g_result = "Not sent (" + std::to_string(status) + "): " + answer.substr(0, 80);
    host::log("send logs: %s (status %u, %zu bytes, %zu files)", ok ? "sent" : "not sent", status, zip.size(), all.size());
    g_state = ok ? 2 : 3;
  }).detach();
}
int state() { return g_state.load(); }
std::string result() { std::lock_guard<std::mutex> lk(g_mx); return g_result; }

}  // namespace host::send_logs
