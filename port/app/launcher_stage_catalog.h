// The launchers' Custom stages page: the curated Stage Builder stages this repository ships (stages-catalog.json at
// its root, the files in stages/, tools/check_stages_catalog.py). A stage is installed as
// Mods/StageBuilder/imports/<id>.sbstage, where the game's Custom stage tile (VS stage select) lists it.
// Header only (Windows launcher.cpp and the Linux core both include it). No network: the launchers fetch.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "launcher_mod_catalog.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace launcher::stage_catalog {
// Where the newer list and the stage files are served from: this repository's main branch, metadata and stages only.
inline constexpr char kHost[] = "raw.githubusercontent.com";
inline constexpr char kBasePath[] = "/Hero88go/melee-unlocked/main/";
inline constexpr char kCatalogFile[] = "stages-catalog.json";
inline constexpr uint64_t kMaxSize = 8ull << 20;

struct Stage {
  std::string id, name, author, host, description, file, sha256;
  uint64_t size = 0;
};
enum class State { Missing, Current, Different };   // Different: the installed file is not the listed version

namespace detail {
inline bool line(const nlohmann::json& j, const char* key, size_t limit, bool required, std::string* out) {
  const auto it = j.find(key);
  if (it == j.end()) return !required;
  if (!it->is_string()) return false;
  *out = it->get<std::string>();
  if (out->empty()) return !required;
  return out->size() <= limit && out->find_first_of("\r\n", 0) == std::string::npos && out->find('\0') == std::string::npos;
}
}  // namespace detail

// The whole list, or nothing: one bad entry refuses it (as the mod catalog does).
inline bool parse(const std::string& text, std::vector<Stage>* stages, std::string* error) {
  stages->clear();
  const nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
  if (!root.is_object() || root.value("version", 0) != 1 || root.find("stages") == root.end() || !root["stages"].is_array()) {
    *error = "The stage list could not be read.";
    return false;
  }
  std::vector<Stage> out;
  for (const auto& row : root["stages"]) {
    Stage s;
    const bool ok = row.is_object() && detail::line(row, "id", 64, true, &s.id) && launcher::mod_catalog::valid_id(s.id) &&
                    detail::line(row, "name", 64, true, &s.name) && detail::line(row, "author", 64, true, &s.author) &&
                    detail::line(row, "host", 64, true, &s.host) && launcher::mod_catalog::valid_id(s.host) &&
                    detail::line(row, "description", 300, false, &s.description) &&
                    detail::line(row, "file", 128, true, &s.file) && s.file == "stages/" + s.id + ".sbstage" &&
                    detail::line(row, "sha256", 64, true, &s.sha256) && launcher::mod_catalog::valid_sha256(s.sha256) &&
                    row.find("size") != row.end() && row["size"].is_number_unsigned();
    if (!ok) { *error = "The stage list has an invalid entry."; return false; }
    s.size = row["size"].get<uint64_t>();
    if (s.size == 0 || s.size > kMaxSize) { *error = "The stage list has an invalid entry."; return false; }
    for (auto& c : s.sha256) c = (char)std::tolower((unsigned char)c);
    for (const auto& o : out) if (o.id == s.id) { *error = "The stage list names a stage twice."; return false; }
    out.push_back(std::move(s));
  }
  *stages = std::move(out);
  return true;
}

// The packaged copy (StageBuilder/stages-catalog.json beside the game), when there is one.
inline std::vector<Stage> read_file(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  std::vector<Stage> stages;
  std::string error;
  if (in) parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), &stages, &error);
  return stages;
}

// "Battlefield" from "battlefield", "Final Destination" from "final_destination".
inline std::string host_name(const std::string& host) {
  std::string out;
  bool start = true;
  for (char c : host) {
    if (c == '_' || c == '-') { out += ' '; start = true; continue; }
    out += start ? (char)std::toupper((unsigned char)c) : c;
    start = false;
  }
  return out;
}

inline std::filesystem::path imports_dir(const std::filesystem::path& game_dir) {
  return game_dir / "Mods" / "StageBuilder" / "imports";
}
inline std::filesystem::path installed_path(const std::filesystem::path& game_dir, const Stage& s) {
  return imports_dir(game_dir) / std::filesystem::u8path(s.id + ".sbstage");
}
inline std::string url_path(const Stage& s) { return std::string(kBasePath) + s.file; }
inline std::string url(const Stage& s) { return std::string("https://") + kHost + url_path(s); }

inline State state(const std::filesystem::path& game_dir, const Stage& s) {
  std::error_code ec;
  const auto file = installed_path(game_dir, s);
  if (!std::filesystem::is_regular_file(file, ec)) return State::Missing;
  return std::filesystem::file_size(file, ec) == s.size && !ec && launcher::mod_catalog::sha256_file(file) == s.sha256
             ? State::Current
             : State::Different;
}

// Where a download is written first (beside the stage, so the move into place stays on one volume).
inline std::filesystem::path staging_path(const std::filesystem::path& game_dir, const Stage& s) {
  auto staged = installed_path(game_dir, s);
  staged += ".download";
  return staged;
}
// The download becomes the installed stage only when it is the listed file (size and SHA-256); it is removed either way.
inline bool install_downloaded(const std::filesystem::path& game_dir, const Stage& s, std::string* error) {
  std::error_code ec;
  const auto staged = staging_path(game_dir, s), target = installed_path(game_dir, s);
  if (std::filesystem::file_size(staged, ec) != s.size || ec || launcher::mod_catalog::sha256_file(staged) != s.sha256) {
    std::filesystem::remove(staged, ec);
    *error = "The download was not the listed stage. Nothing was installed.";
    return false;
  }
  std::filesystem::rename(staged, target, ec);
  if (ec) {   // an older file in the way on a system whose rename does not replace
    std::filesystem::remove(target, ec);
    std::filesystem::rename(staged, target, ec);
  }
  if (ec) {
    std::filesystem::remove(staged, ec);
    *error = "Could not save the stage in Mods/StageBuilder/imports.";
    return false;
  }
  return true;
}
// The same from bytes already in memory (tests, a body fetched whole).
inline bool install(const std::filesystem::path& game_dir, const Stage& s, const std::string& bytes, std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(imports_dir(game_dir), ec);
  {
    std::ofstream out(staging_path(game_dir, s), std::ios::binary | std::ios::trunc);
    if (!out || !out.write(bytes.data(), (std::streamsize)bytes.size()) || !out.flush()) {
      out.close();
      std::filesystem::remove(staging_path(game_dir, s), ec);
      *error = "Could not write to Mods/StageBuilder/imports.";
      return false;
    }
  }
  return install_downloaded(game_dir, s, error);
}

inline bool remove(const std::filesystem::path& game_dir, const Stage& s, std::string* error) {
  std::error_code ec;
  std::filesystem::remove(installed_path(game_dir, s), ec);
  if (ec) { *error = "Could not remove the stage."; return false; }
  return true;
}
}  // namespace launcher::stage_catalog
