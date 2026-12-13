// Updates for a copy that the fork's one-file exe installed (MeleeUnlocked-<release>-win64.exe, Hero88go/melee-unlocked;
// port/windows/onefile/MeleeUnlocked.nsi). That exe writes .fork-release beside the launcher, and such a copy is
// updated by the next fork release's exe: downloaded, checked against the SHA-256 GitHub lists for it, then started
// with --reinstall once the launcher has closed (it puts the files in place and starts the launcher again). It is not
// offered upstream's zips, which would replace the fork's programs. Any other copy (a zip, upstream's own package)
// has no .fork-release and keeps the usual updater. The Windows launcher wires it (launcher.cpp, fork_*); the choice
// of release is here, portable, so port/tests/launcher_fork_update_test.cpp can check it anywhere.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <nlohmann/json.hpp>
#include <cstddef>
#include <fstream>
#include <string>

namespace launcher::fork_update {
constexpr const char* kApi = "https://api.github.com/repos/Hero88go/melee-unlocked/releases?per_page=30";
constexpr const char* kDownloadPrefix = "https://github.com/Hero88go/melee-unlocked/releases/download/";
constexpr const char* kStamp = ".fork-release";

// "1.0.78": three or more numbers and dots, nothing else (the fork's Linux-only tags such as 1.0.75-linuxfork are not).
inline bool plain_version(const std::string& v) {
  if (v.empty() || v.size() > 20 || v.front() == '.' || v.back() == '.') return false;
  int dots = 0;
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] == '.') { if (v[i + 1] == '.') return false; ++dots; }
    else if (v[i] < '0' || v[i] > '9') return false;
  }
  return dots >= 2;
}
// a newer than b, number by number (both plain_version).
inline bool newer(const std::string& a, const std::string& b) {
  size_t i = 0, j = 0;
  while (i < a.size() || j < b.size()) {
    unsigned long x = 0, y = 0;
    while (i < a.size() && a[i] != '.') x = x * 10 + (unsigned long)(a[i++] - '0');
    while (j < b.size() && b[j] != '.') y = y * 10 + (unsigned long)(b[j++] - '0');
    if (x != y) return x > y;
    ++i; ++j;
  }
  return false;
}

// The fork release the exe installed into `dir` ("1.0.78"), or "" when the exe did not install this copy.
inline std::string installed_release(const std::string& dir) {
  std::ifstream f(dir + "\\" + kStamp);
  if (!f) f.open(dir + "/" + kStamp);
  std::string line;
  std::getline(f, line);
  while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
  return plain_version(line) ? line : std::string();
}

struct Offer {
  std::string release, name, url, sha256;   // name: MeleeUnlocked-<release>-win64.exe
  size_t size = 0;
  bool found() const { return !release.empty(); }
};
// The newest published fork release newer than `current` (or the same one, with `same_too`: a repair) that carries
// its one-file exe with a SHA-256. Drafts and pre-releases are passed over; a release without the exe (a Linux-only
// one) too. `json_text`: GitHub's /releases list.
inline Offer pick(const std::string& json_text, const std::string& current, bool same_too = false) {
  Offer best;
  const auto list = nlohmann::json::parse(json_text, nullptr, false);
  if (!list.is_array()) return best;
  for (const auto& r : list) {
    if (!r.is_object() || r.value("draft", false) || r.value("prerelease", false)) continue;
    std::string tag = r.value("tag_name", std::string());
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
    if (!plain_version(tag)) continue;
    if (!(newer(tag, current) || (same_too && tag == current))) continue;
    if (best.found() && !newer(tag, best.release)) continue;
    const auto assets = r.find("assets");
    if (assets == r.end() || !assets->is_array()) continue;
    const std::string name = "MeleeUnlocked-" + tag + "-win64.exe";
    for (const auto& a : *assets) {
      if (!a.is_object() || a.value("name", std::string()) != name) continue;
      const std::string url = a.value("browser_download_url", std::string());
      const std::string digest = a.value("digest", std::string());
      if (url != std::string(kDownloadPrefix) + r.value("tag_name", std::string()) + "/" + name) break;
      if (digest.size() != 71 || digest.rfind("sha256:", 0) != 0) break;   // nothing to check the download against
      Offer o;
      o.release = tag; o.name = name; o.url = url; o.sha256 = digest.substr(7);
      for (char& c : o.sha256) if (c >= 'A' && c <= 'F') c = char(c - 'A' + 'a');
      o.size = a.value("size", size_t(0));
      best = o;
      break;
    }
  }
  return best;
}
}  // namespace launcher::fork_update
