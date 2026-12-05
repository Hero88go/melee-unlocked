// The online menu's player identity (DIRECTION 6.4): name, connect code, tier and rating parsed
// from the strings the game publishes. Kept apart from menus.inl so the tests can reach it.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace gx::redesigned::online_identity {

struct OnlineIdentity {
  char name[40] = {};
  char code[32] = {};
  char tier[32] = {};
  char rating[24] = {};
};

namespace detail {
inline void trim_copy(char* dst, size_t cap, const char* start, const char* end) {
  if (!dst || cap == 0) return;
  while (start < end && (*start == ' ' || *start == '\t')) ++start;
  while (end > start && (*(end - 1) == ' ' || *(end - 1) == '\t')) --end;
  const size_t n = std::min<size_t>((size_t)(end - start), cap - 1);
  if (n > 0) std::memcpy(dst, start, n);
  dst[n] = '\0';
}
inline void upper_in_place(char* s) {
  for (; *s; ++s) {
    const unsigned char c = (unsigned char)*s;
    if (c < 0x80u) *s = (char)std::toupper(c);
  }
}
}  // namespace detail

// tag: menu_online_tag. Formats: "PD (PD#711)" (name and connect code, as the game writes it),
// "KITE (1200 RP)" (a bracket that starts with a digit and has no '#' is a rating),
// "PLAYER | PLYR#123", "PLYR#123". local: css_online_local_tag. rank: css_online_rank, "TIER | RATING".
// Nothing is invented: no code without one, and the name falls back to "PLAYER".
inline OnlineIdentity parse(const char* tag, const char* local, const char* rank) {
  using detail::trim_copy;
  OnlineIdentity id{};
  if (!tag) tag = "";
  if (!local) local = "";
  if (!rank) rank = "";
  if (tag[0]) {
    const char* lp = std::strchr(tag, '(');
    const char* rp = lp ? std::strchr(lp + 1, ')') : nullptr;
    const char* pipe = std::strchr(tag, '|');
    if (lp && rp && rp > lp + 1) {
      trim_copy(id.name, sizeof id.name, tag, lp);
      const bool has_hash = std::memchr(lp + 1, '#', (size_t)(rp - lp - 1)) != nullptr;
      const bool is_rating = !has_hash && lp[1] >= '0' && lp[1] <= '9';
      if (is_rating) trim_copy(id.rating, sizeof id.rating, lp + 1, rp);
      else trim_copy(id.code, sizeof id.code, lp + 1, rp);
    } else if (pipe) {
      trim_copy(id.name, sizeof id.name, tag, pipe);
      trim_copy(id.code, sizeof id.code, pipe + 1, tag + std::strlen(tag));
    } else {
      trim_copy(id.name, sizeof id.name, tag, tag + std::strlen(tag));
      if (std::strchr(tag, '#')) std::snprintf(id.code, sizeof id.code, "%s", id.name);
    }
  }
  if (local[0]) {
    if (!id.name[0]) std::snprintf(id.name, sizeof id.name, "%s", local);
    else if (!id.code[0]) std::snprintf(id.code, sizeof id.code, "%s", local);
  }
  if (rank[0]) {
    const char* sep = std::strchr(rank, '|');
    if (!sep) sep = std::strchr(rank, '/');
    if (sep) {
      trim_copy(id.tier, sizeof id.tier, rank, sep);
      if (!id.rating[0]) trim_copy(id.rating, sizeof id.rating, sep + 1, rank + std::strlen(rank));
    } else {
      trim_copy(id.tier, sizeof id.tier, rank, rank + std::strlen(rank));
    }
  }
  if (!id.name[0]) std::snprintf(id.name, sizeof id.name, "PLAYER");
  detail::upper_in_place(id.name);
  detail::upper_in_place(id.code);
  detail::upper_in_place(id.tier);
  detail::upper_in_place(id.rating);
  return id;
}

}  // namespace gx::redesigned::online_identity
