// "Main Stage" shared toast & notification system (docs/redesigned-ui/DIRECTION.md 6.14).
// Top-right 520u stack (max 3 active, newest on top, 6u owner edge, (8,8) hard shadow, optional
// chip, 26u title, 1-2 lines body-s, optional right prompt, 3u linear drain bar).
// During matches: compact 1-line 360u plate centred beneath the timer so HUD plates & timer stay clear.
// HUD size Compact (compact-HUD spec 5): in a match, one-line blades in the top-right corner that hug
// their text (150-340u), at most two, shorter durations, waiting while a match banner shows.
// Never takes focus; never touches game state. Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <mutex>
#include "motion.h"
#include "theme.h"

namespace gx::redesigned::toasts {

namespace mo = gx::redesigned::motion;
namespace tok = theme::tok;
using theme::Role;
using theme::TextOpts;
using theme::Type;

enum class Tone : uint8_t {
  Signal = 0,  // system voice (signal yellow)
  Ok     = 1,  // connected / success
  Warn   = 2,  // warning / unstable
  Danger = 3,  // error / destructive
  Frost  = 4,  // neutral info / frozen
  Port   = 5,  // player voice (port 0..3 / team -1..2)
};

struct ToastSpec {
  Tone tone = Tone::Signal;
  int port = -1;                         // 0..3 when tone == Tone::Port
  int team = -1;                         // -1 or 0..2 when tone == Tone::Port
  const char* chip = nullptr;            // optional short slanted chip (e.g. "P1", "ONLINE", "ERROR")
  const char* title = nullptr;           // primary heading (title 26u)
  const char* body = nullptr;            // 1-2 lines of body-s (16u)
  const char* prompt_label = nullptr;    // optional right-side action hint (e.g. "JOIN")
  theme::Glyph prompt_glyph = theme::Glyph::A;
  bool has_prompt = false;
  float duration_sec = 5.0f;             // <= 0.0f stays until dismissed (errors)
  uint32_t dedup_id = 0;                 // non-zero replaces an existing toast with the same key
  bool body_first = false;               // the title is generic ("NOTICE"): one-line layouts show the body
};

constexpr int kMaxActive = 3;
constexpr int kMaxSlots = 6;             // active + leaving animations
constexpr float kLeaveDuration = 0.110f; // 6.14: 40u right and fade, 110 ms
constexpr int kMaxActiveCompact = 2;     // compact-HUD spec 5: at most two in a match
constexpr float kCompactEnter = 0.150f;  // 24u from the right with a fade
constexpr float kCompactReflow = 0.120f; // the stack closing up when one leaves
constexpr float kCompactCollapseAt = 4.0f;   // a persistent toast shrinks to its tab after 4 s

// Where the stack is drawn: menus (the 520u stack), a match with the Standard HUD (360u plates under
// the timer) or a match with the Compact HUD (one-line blades in the top-right corner).
enum class Mode : uint8_t { Menu = 0, Match = 1, MatchCompact = 2 };
struct Frame {
  Mode mode = Mode::Menu;
  bool hold_new = false;            // MatchCompact: toasts not yet shown wait (a match banner is up)
  bool expand_persistent = true;    // MatchCompact: false collapses a persistent toast to its tab after 4 s
};

struct ToastItem {
  bool alive = false;
  bool leaving = false;
  uint32_t id = 0;
  uint32_t dedup_id = 0;
  Tone tone = Tone::Signal;
  int port = -1;
  int team = -1;
  char chip[16] = {};
  char title[64] = {};
  char body[160] = {};
  char prompt_label[24] = {};
  theme::Glyph prompt_glyph = theme::Glyph::A;
  bool has_prompt = false;
  bool body_first = false;
  float duration = 5.0f;
  float age = 0.0f;
  float leave_age = 0.0f;
  bool shown = false;         // has been on screen (MatchCompact holds new ones during a banner)
  float shown_age = 0.0f;     // since it first showed; a dedup replacement does not restart it
  float flash_age = 10.0f;    // since a dedup replacement (MatchCompact: an 80 ms flash of the tab)
  float slot = -1.0f;         // MatchCompact: animated stack position (0 = top), -1 until placed
};

struct ToastStack {
  ToastItem items[kMaxSlots]{};
  int count = 0;                         // items[0] is newest
  uint32_t next_id = 1;
};

inline ImU32 tone_color(Tone tone, int port, int team, float alpha = 1.0f) {
  switch (tone) {
    case Tone::Signal: return tok::signal(alpha);
    case Tone::Ok:     return tok::ok(alpha);
    case Tone::Warn:   return tok::warn(alpha);
    case Tone::Danger: return tok::danger(alpha);
    case Tone::Frost:  return tok::frost(alpha);
    case Tone::Port:   return theme::port_bright_for(port, team, false, alpha);
  }
  return tok::signal(alpha);
}

inline ImU32 chip_text_color(Tone tone, float alpha = 1.0f) {
  return (tone == Tone::Signal) ? tok::signal_ink(alpha) : tok::void_(alpha);
}

inline void copy_str(char* dst, size_t n, const char* src) {
  if (!dst || n == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  std::snprintf(dst, n, "%s", src);
}

// Push a toast onto `stack` (newest on top). Returns its unique id (> 0).
inline uint32_t push(ToastStack& stack, const ToastSpec& spec) {
  // Replace in-place when dedup_id matches an active toast.
  if (spec.dedup_id != 0) {
    for (int i = 0; i < stack.count; ++i) {
      if (stack.items[i].alive && !stack.items[i].leaving && stack.items[i].dedup_id == spec.dedup_id) {
        ToastItem& it = stack.items[i];
        it.tone = spec.tone;
        it.port = spec.port;
        it.team = spec.team;
        copy_str(it.chip, sizeof it.chip, spec.chip);
        copy_str(it.title, sizeof it.title, spec.title);
        copy_str(it.body, sizeof it.body, spec.body);
        copy_str(it.prompt_label, sizeof it.prompt_label, spec.prompt_label);
        it.prompt_glyph = spec.prompt_glyph;
        it.has_prompt = spec.has_prompt;
        it.body_first = spec.body_first;
        it.duration = spec.duration_sec;
        it.age = 0.0f;
        it.leaving = false;
        it.leave_age = 0.0f;
        it.flash_age = 0.0f;
        return it.id;
      }
    }
  }

  // Drop the oldest entry if the backing array is full.
  if (stack.count >= kMaxSlots) {
    stack.count = kMaxSlots - 1;
  }
  for (int i = stack.count; i > 0; --i) {
    stack.items[i] = stack.items[i - 1];
  }
  ++stack.count;

  ToastItem& it = stack.items[0];
  it = ToastItem{};
  it.alive = true;
  it.id = stack.next_id++;
  if (stack.next_id == 0) stack.next_id = 1;
  it.dedup_id = spec.dedup_id;
  it.tone = spec.tone;
  it.port = spec.port;
  it.team = spec.team;
  copy_str(it.chip, sizeof it.chip, spec.chip);
  copy_str(it.title, sizeof it.title, spec.title);
  copy_str(it.body, sizeof it.body, spec.body);
  copy_str(it.prompt_label, sizeof it.prompt_label, spec.prompt_label);
  it.prompt_glyph = spec.prompt_glyph;
  it.has_prompt = spec.has_prompt;
  it.body_first = spec.body_first;
  it.duration = spec.duration_sec;

  // Enforce max 3 active toasts: any active toast beyond index 2 starts leaving early (6.14).
  int active_seen = 0;
  for (int i = 0; i < stack.count; ++i) {
    if (stack.items[i].alive && !stack.items[i].leaving) {
      ++active_seen;
      if (active_seen > kMaxActive) {
        stack.items[i].leaving = true;
        stack.items[i].leave_age = 0.0f;
      }
    }
  }
  return it.id;
}

inline void dismiss(ToastStack& stack, uint32_t id) {
  if (id == 0) return;
  for (int i = 0; i < stack.count; ++i) {
    if (stack.items[i].alive && stack.items[i].id == id && !stack.items[i].leaving) {
      stack.items[i].leaving = true;
      stack.items[i].leave_age = 0.0f;
    }
  }
}

inline void dismiss_by_dedup(ToastStack& stack, uint32_t dedup_id) {
  if (dedup_id == 0) return;
  for (int i = 0; i < stack.count; ++i) {
    if (stack.items[i].alive && stack.items[i].dedup_id == dedup_id && !stack.items[i].leaving) {
      stack.items[i].leaving = true;
      stack.items[i].leave_age = 0.0f;
    }
  }
}

// One line of `src` for the single-line (in-match) layouts: each run of line breaks becomes " \xC2\xB7 ",
// since a '\n' there would draw the font's fallback glyph.
inline void one_line(char* dst, size_t n, const char* src) {
  if (!dst || n == 0) return;
  size_t o = 0;
  for (const char* p = src ? src : ""; *p && o + 1 < n;) {
    if (*p == '\n' || *p == '\r') {
      while (*p == '\n' || *p == '\r') ++p;
      if (!*p) break;
      static const char sep[] = " \xC2\xB7 ";
      if (o + sizeof sep - 1 >= n) break;
      std::memcpy(dst + o, sep, sizeof sep - 1);
      o += sizeof sep - 1;
      continue;
    }
    dst[o++] = *p++;
  }
  dst[o] = '\0';
}

// The (title, body) a single-line layout shows: the body alone when the title is generic or empty,
// line breaks flattened either way.
struct OneLineText {
  char title[72] = {};
  char body[168] = {};
};
inline OneLineText one_line_text(const ToastItem& it) {
  OneLineText t;
  const bool body_only = !it.title[0] || (it.body_first && it.body[0]);
  one_line(t.title, sizeof t.title, body_only ? it.body : it.title);
  if (!body_only) one_line(t.body, sizeof t.body, it.body);
  return t;
}

inline void clear(ToastStack& stack) {
  stack.count = 0;
}

// MatchCompact durations (spec 5): 2 s plus 0.05 s a character, within 2.5-4 s and never longer
// than asked; 5 s with a prompt; 0 (until dismissed) stays 0.
inline float compact_duration(const ToastItem& it) {
  if (it.duration <= 0.0f) return 0.0f;
  if (it.has_prompt) return std::min(it.duration, 5.0f);
  const float chars = (float)(std::strlen(it.title) + std::strlen(it.body));
  return std::min(it.duration, std::clamp(2.0f + 0.05f * chars, 2.5f, 4.0f));
}
inline float effective_duration(const ToastItem& it, Mode mode) {
  return mode == Mode::MatchCompact ? compact_duration(it) : it.duration;
}

inline void update(ToastStack& stack, float dt, const Frame& fr) {
  dt = mo::clamp_dt(dt);
  const bool compact = fr.mode == Mode::MatchCompact;
  int dst = 0;
  for (int i = 0; i < stack.count; ++i) {
    ToastItem& it = stack.items[i];
    if (!it.alive) continue;
    const bool held = compact && fr.hold_new && !it.shown && !it.leaving;
    if (!held) {
      it.shown = true;
      it.age += dt;
      it.shown_age += dt;
    }
    it.flash_age += dt;
    const float dur = effective_duration(it, fr.mode);
    if (!it.leaving && dur > 0.0f && it.age >= dur) {
      it.leaving = true;
      it.leave_age = 0.0f;
    }
    if (it.leaving) {
      it.leave_age += dt;
      const float leave_len = mo::off() ? 0.0f : (mo::reduced() ? mo::kReducedFade : kLeaveDuration);
      if (it.leave_age >= leave_len) continue;
    }
    if (dst != i) stack.items[dst] = it;
    ++dst;
  }
  stack.count = dst;
  if (!compact) {
    for (int i = 0; i < stack.count; ++i) stack.items[i].slot = -1.0f;
    return;
  }
  // At most two on screen: a third (once shown) makes the oldest leave early.
  int active = 0;
  for (int i = 0; i < stack.count; ++i) {
    ToastItem& it = stack.items[i];
    if (!it.shown || it.leaving) continue;
    if (++active > kMaxActiveCompact) {
      it.leaving = true;
      it.leave_age = 0.0f;
    }
  }
  // Stack positions, newest on top: a leaving toast keeps its place until it has gone, then the
  // ones under it close up over 120 ms (at once with Motion Reduced or Off).
  int target = 0;
  for (int i = 0; i < stack.count; ++i) {
    ToastItem& it = stack.items[i];
    if (!it.shown) continue;
    const float t = (float)target++;
    if (it.slot < 0.0f || !mo::full()) it.slot = t;
    else if (it.slot < t) it.slot = std::min(t, it.slot + dt / kCompactReflow);
    else if (it.slot > t) it.slot = std::max(t, it.slot - dt / kCompactReflow);
  }
}
inline void update(ToastStack& stack, float dt) { update(stack, dt, Frame{}); }

// Wraps `src` into at most two lines fitting `max_w` (px) with ellipsis only on the second line.
inline int wrap_two_lines(const Type& t, const char* src, float max_w,
                          char out1[96], char out2[96]) {
  out1[0] = '\0';
  out2[0] = '\0';
  if (!src || !*src || max_w <= 16.0f) return 0;
  TextOpts o;
  o.tracking = t.tracking;
  if (theme::text_width(t.font, t.px, src, o) <= max_w) {
    std::snprintf(out1, 96, "%s", src);
    return 1;
  }
  const size_t len = std::strlen(src);
  size_t split = 0;
  size_t last_space = 0;
  char probe[96];
  for (size_t i = 1; i <= len && i < 94; ++i) {
    if (src[i - 1] == '\n') { split = i - 1; break; }
    std::memcpy(probe, src, i);
    probe[i] = '\0';
    if (theme::text_width(t.font, t.px, probe, o) > max_w) {
      split = (last_space > 0) ? last_space : (i > 1 ? i - 1 : 1);
      break;
    }
    if (src[i - 1] == ' ') last_space = i - 1;
    split = i;
  }
  const size_t n1 = std::min<size_t>(split, 95);
  std::memcpy(out1, src, n1);
  out1[n1] = '\0';
  while (split < len && (src[split] == ' ' || src[split] == '\n')) ++split;
  if (split >= len) return 1;

  // Second line: fit or truncate with "...".
  std::snprintf(out2, 96, "%s", src + split);
  if (theme::text_width(t.font, t.px, out2, o) > max_w) {
    size_t n2 = std::strlen(out2);
    while (n2 > 1) {
      --n2;
      while (n2 > 0 && ((unsigned char)out2[n2] & 0xC0u) == 0x80u) --n2;
      std::snprintf(out2 + n2, 96 - n2, "...");
      if (theme::text_width(t.font, t.px, out2, o) <= max_w) break;
    }
  }
  return 2;
}

inline void draw(ImDrawList* dl, const theme::Fonts& f, const ToastStack& stack,
                 const theme::SwissGrid& g, bool in_match_compact = false) {
  if (!dl || stack.count <= 0) return;
  const float u = g.u;

  if (in_match_compact) {
    // 6.14 match mode: 1-line compact plate, 360u wide, centred under the timer (y >= 140u): the online net line (6.15) sits between.
    const float w = 360.0f * u;
    const float h = 42.0f * u;
    const float gap = 8.0f * u;
    const float edge_w = 6.0f * u;
    const float bar_h = 3.0f * u;
    float y = std::round(g.uy(140.0f));
    int active_drawn = 0;
    for (int i = 0; i < stack.count; ++i) {
      const ToastItem& it = stack.items[i];
      if (!it.alive) continue;
      if (!it.leaving && active_drawn >= kMaxActive) continue;
      float alpha = 1.0f;
      float slide_x = 0.0f;
      if (it.leaving) {
        const float t = mo::off() ? 1.0f : mo::clamp01(it.leave_age / (mo::reduced() ? mo::kReducedFade : kLeaveDuration));
        alpha = 1.0f - t;
        if (mo::full()) slide_x = 40.0f * u * mo::exit(t);
      } else {
        const mo::Entrance e = mo::enter(it.age, mo::kBase, mo::kSnap);
        alpha = e.alpha;
        slide_x = 48.0f * u * e.travel;
      }
      if (alpha <= 0.01f) continue;

      const ImU32 owner = tone_color(it.tone, it.port, it.team, alpha);
      const float x0 = std::round(g.cx - w * 0.5f + slide_x);
      const float x1 = x0 + w;
      const float y0 = std::round(y);
      const float y1 = y0 + h;

      // Hard (6, 6)u shadow + ink-800 96% plate + 6u owner edge + 1u inner top highlight.
      theme::plate(dl, ImVec2(x0 + 6.0f * u, y0 + 6.0f * u), ImVec2(x1 + 6.0f * u, y1 + 6.0f * u),
                   tok::void_(tok::kHardShadow * alpha));
      theme::plate(dl, ImVec2(x0, y0), ImVec2(x1, y1), tok::ink800(0.96f * alpha));
      theme::plate(dl, ImVec2(x0, y0), ImVec2(x1, y0 + std::max(1.0f, u)), tok::paper(0.10f * alpha));
      theme::plate(dl, ImVec2(x0, y0), ImVec2(x0 + edge_w, y1), owner);

      float tx = x0 + edge_w + 12.0f * u;
      const float mid_y = (y0 + y1 - bar_h) * 0.5f;
      if (it.chip[0]) {
        const float cw = theme::draw_chip(dl, f, it.chip, ImVec2(tx, std::round(mid_y + 11.0f * u)), u,
                                          owner, chip_text_color(it.tone, alpha), 22.0f, 15.0f);
        tx += cw + 10.0f * u;
      }
      // The title, then the body after it on the same line (cut with an ellipsis, never shrunk);
      // a generic title gives its place to the body.
      const OneLineText txt = one_line_text(it);
      if (txt.title[0]) {
        Type tt = theme::role(f, Role::Title, u, 22.0f);
        tt.slant = false;
        char fitted[72];
        const float max_tw = std::max(40.0f, (x1 - 12.0f * u) - tx);
        Type tf = tt;
        tf.px = theme::fit_text(tt, txt.title, TextOpts{}, max_tw, fitted, sizeof fitted);
        const float cap = theme::cap_height(tf.font, tf.px);
        theme::draw_text(dl, tf, ImVec2(std::round(tx), std::round(mid_y + cap * 0.5f)),
                         tok::paper(alpha), fitted);
        TextOpts two;
        two.tracking = tf.tracking;
        const float title_w = theme::text_width(tf.font, tf.px, fitted, two);
        const Type bt = theme::role(f, Role::BodyS, u, 15.0f);
        const float body_room = (x1 - 12.0f * u) - (tx + title_w + 9.0f * u);
        if (txt.body[0] && body_room > 24.0f * u) {
          char body[96];
          theme::fit_text(bt, txt.body, TextOpts{}, body_room, body, sizeof body, 1.0f);
          const float bcap = theme::cap_height(bt.font, bt.px);
          theme::draw_text(dl, bt, ImVec2(std::round(tx + title_w + 9.0f * u), std::round(mid_y + bcap * 0.5f)),
                           tok::mist(alpha), body);
        }
      }

      if (it.duration > 0.0f) {
        const float rem = mo::clamp01(1.0f - it.age / it.duration);
        theme::plate(dl, ImVec2(x0 + edge_w, y1 - bar_h), ImVec2(x1, y1), tok::ink600(0.55f * alpha));
        theme::plate(dl, ImVec2(x0 + edge_w, y1 - bar_h),
                     ImVec2(x0 + edge_w + (w - edge_w) * rem, y1), owner);
      }
      y += h + gap;
      if (!it.leaving) ++active_drawn;
    }
    return;
  }

  // 6.14 menu / standard mode: top-right stack, 64u from edges, 520u wide, newest on top.
  const float w = std::min(520.0f * u, g.safe_w - 128.0f * u);
  const float edge_w = 6.0f * u;
  const float bar_h = 3.0f * u;
  const float pad_x = 18.0f * u;
  const float pad_y = 14.0f * u;
  const float gap = 12.0f * u;
  float y = std::round(g.uy(64.0f));
  int active_drawn = 0;

  for (int i = 0; i < stack.count; ++i) {
    const ToastItem& it = stack.items[i];
    if (!it.alive) continue;
    if (!it.leaving && active_drawn >= kMaxActive) continue;

    float alpha = 1.0f;
    float slide_x = 0.0f;
    if (it.leaving) {
      const float t = mo::off() ? 1.0f : mo::clamp01(it.leave_age / (mo::reduced() ? mo::kReducedFade : kLeaveDuration));
      alpha = 1.0f - t;
      if (mo::full()) slide_x = 40.0f * u * mo::exit(t);
    } else {
      const mo::Entrance e = mo::enter(it.age, mo::kBase, mo::kSnap);
      alpha = e.alpha;
      slide_x = 64.0f * u * e.travel;
    }
    if (alpha <= 0.01f) continue;

    const ImU32 owner = tone_color(it.tone, it.port, it.team, alpha);
    const Type title_t = theme::role(f, Role::Title, u, 26.0f);
    const Type body_t = theme::role(f, Role::BodyS, u, 16.0f);
    const Type prompt_t = theme::role(f, Role::Label, u, 14.0f);

    float prompt_w = 0.0f;
    if (it.has_prompt) {
      prompt_w = theme::glyph_width(f, it.prompt_glyph, u);
      if (it.prompt_label[0]) {
        TextOpts po;
        po.tracking = prompt_t.tracking;
        prompt_w += 8.0f * u + theme::text_width(prompt_t.font, prompt_t.px, it.prompt_label, po);
      }
      prompt_w += 16.0f * u;
    }

    const float content_w = std::max(120.0f * u, w - edge_w - 2.0f * pad_x - prompt_w);
    char body1[96], body2[96];
    const int body_lines = wrap_two_lines(body_t, it.body, content_w, body1, body2);

    const float title_h = 28.0f * u;
    const float body_line_h = 22.0f * u;
    const float h = pad_y * 2.0f + title_h + (body_lines > 0 ? (6.0f * u + body_line_h * (float)body_lines) : 0.0f) + bar_h;

    const float x1 = std::round(g.safe_x1 - 64.0f * u + slide_x);
    const float x0 = x1 - w;
    const float y0 = std::round(y);
    const float y1 = std::round(y0 + h);

    // (8, 8)u hard shadow + ink-800 96% plate + 1u top paper hairline + 6u owner left edge.
    theme::plate(dl, ImVec2(x0 + 8.0f * u, y0 + 8.0f * u), ImVec2(x1 + 8.0f * u, y1 + 8.0f * u),
                 tok::void_(tok::kHardShadow * alpha));
    theme::plate(dl, ImVec2(x0, y0), ImVec2(x1, y1), tok::ink800(0.96f * alpha));
    theme::plate(dl, ImVec2(x0, y0), ImVec2(x1, y0 + std::max(1.0f, u)), tok::paper(0.10f * alpha));
    theme::plate(dl, ImVec2(x0, y0), ImVec2(x0 + edge_w, y1), owner);

    // Header row: optional chip + 26u title.
    float tx = x0 + edge_w + pad_x;
    const float header_mid = y0 + pad_y + title_h * 0.5f;
    if (it.chip[0]) {
      const float cw = theme::draw_chip(dl, f, it.chip, ImVec2(tx, std::round(header_mid + 12.0f * u)), u,
                                        owner, chip_text_color(it.tone, alpha), 24.0f, 16.0f);
      tx += cw + 12.0f * u;
    }
    if (it.title[0]) {
      char fitted[68];
      const float avail = std::max(40.0f, (x1 - pad_x - prompt_w) - tx);
      Type tf = title_t;
      tf.px = theme::fit_text(title_t, it.title, TextOpts{}, avail, fitted, sizeof fitted);
      const float cap = theme::cap_height(tf.font, tf.px);
      theme::draw_text(dl, tf, ImVec2(std::round(tx), std::round(header_mid + cap * 0.5f)),
                       tok::paper(alpha), fitted);
    }

    // Body lines (1-2 lines of body-s).
    if (body_lines > 0) {
      const float bx = std::round(x0 + edge_w + pad_x);
      const float bcap = theme::cap_height(body_t.font, body_t.px);
      float by = y0 + pad_y + title_h + 6.0f * u;
      theme::draw_text(dl, body_t, ImVec2(bx, std::round(by + (body_line_h + bcap) * 0.5f)),
                       tok::mist(alpha), body1);
      if (body_lines > 1) {
        by += body_line_h;
        theme::draw_text(dl, body_t, ImVec2(bx, std::round(by + (body_line_h + bcap) * 0.5f)),
                         tok::mist(alpha), body2);
      }
    }

    // Optional prompt at the right.
    if (it.has_prompt) {
      const float pmid = (y0 + y1 - bar_h) * 0.5f;
      float px = std::round(x1 - pad_x - prompt_w + 16.0f * u);
      px += theme::draw_glyph(dl, f, it.prompt_glyph, ImVec2(px, pmid), u, alpha) + 8.0f * u;
      if (it.prompt_label[0]) {
        const float pcap = theme::cap_height(prompt_t.font, prompt_t.px);
        theme::draw_text(dl, prompt_t, ImVec2(std::round(px), std::round(pmid + pcap * 0.5f)),
                         tok::haze(alpha), it.prompt_label);
      }
    }

    // 3u linear drain bar along the bottom edge (omitted for persistent errors).
    if (it.duration > 0.0f) {
      const float rem = mo::clamp01(1.0f - it.age / it.duration);
      theme::plate(dl, ImVec2(x0 + edge_w, y1 - bar_h), ImVec2(x1, y1), tok::ink600(0.55f * alpha));
      theme::plate(dl, ImVec2(x0 + edge_w, y1 - bar_h),
                   ImVec2(x0 + edge_w + (w - edge_w) * rem, y1), owner);
    }

    y += h + gap;
    if (!it.leaving) ++active_drawn;
  }
}

// The tone's mark in a compact toast's tab (never colour alone): warn a triangle with "!", ok a
// tick, danger a cross, signal and frost a diamond. Layout space, through `m`.
inline void draw_tone_mark(ImDrawList* dl, Tone tone, ImVec2 c, float u, ImU32 ink, ImU32 bg, const theme::Affine& m) {
  auto P = [&](float x, float y) { return m(ImVec2(c.x + x * u, c.y + y * u)); };
  switch (tone) {
    case Tone::Warn: {
      dl->AddTriangleFilled(P(0.0f, -8.0f), P(8.5f, 6.5f), P(-8.5f, 6.5f), ink);
      theme::rect_m(dl, m, ImVec2(c.x - 1.2f * u, c.y - 3.0f * u), ImVec2(c.x + 1.2f * u, c.y + 2.0f * u), bg);
      theme::rect_m(dl, m, ImVec2(c.x - 1.2f * u, c.y + 3.2f * u), ImVec2(c.x + 1.2f * u, c.y + 5.2f * u), bg);
      break;
    }
    case Tone::Ok: {
      const ImVec2 pts[3] = {P(-6.5f, 0.5f), P(-2.0f, 5.0f), P(7.0f, -5.0f)};
      dl->AddPolyline(pts, 3, ink, ImDrawFlags_None, std::max(1.5f, 3.2f * u));
      break;
    }
    case Tone::Danger: {
      const float w = std::max(1.5f, 3.2f * u);
      dl->AddLine(P(-5.5f, -5.5f), P(5.5f, 5.5f), ink, w);
      dl->AddLine(P(5.5f, -5.5f), P(-5.5f, 5.5f), ink, w);
      break;
    }
    default: {
      const ImVec2 pts[4] = {P(0.0f, -7.0f), P(7.0f, 0.0f), P(0.0f, 7.0f), P(-7.0f, 0.0f)};
      dl->AddConvexPolyFilled(pts, 4, ink);
      break;
    }
  }
}

// A compact toast's width (its blade, without the ring and shadow) and the texts it shows.
struct CompactLayout {
  float w = 0.0f;
  bool collapsed = false;
  Type title_t, body_t;
  char title[72] = {};
  char body[96] = {};
  float title_w = 0.0f;
};
inline CompactLayout compact_layout(const theme::Fonts& f, const ToastItem& it, float u, bool collapsed) {
  CompactLayout L;
  const float tab = 30.0f * u, pad = 10.0f * u;
  L.collapsed = collapsed;
  if (collapsed) { L.w = tab; return L; }
  L.title_t = theme::role(f, Role::Title, u, 20.0f);
  L.title_t.slant = false;
  L.title_t.tracking = 0.03f * L.title_t.em;
  L.body_t = theme::role(f, Role::BodyS, u, 15.0f);
  // Only a body (or a generic title): the body is drawn as the title. Line breaks are flattened.
  const OneLineText txt = one_line_text(it);
  const char* title = txt.title;
  const char* body = txt.body;
  const float prompt_w = it.has_prompt ? 28.0f * u : 0.0f;
  const float room = 340.0f * u - tab - 2.0f * pad - prompt_w;   // for the title and the body
  Type tf = L.title_t;
  tf.px = theme::fit_text(L.title_t, title, TextOpts{}, room, L.title, sizeof L.title);
  tf.tracking = L.title_t.tracking * tf.px / L.title_t.px;
  L.title_t = tf;
  TextOpts to;
  to.tracking = L.title_t.tracking;
  L.title_w = theme::text_width(L.title_t.font, L.title_t.px, L.title, to);
  float body_w = 0.0f;
  const float body_room = room - L.title_w - 9.0f * u;
  if (body[0] && body_room > 24.0f * u) {
    // Cut with an ellipsis, never shrunk.
    theme::fit_text(L.body_t, body, TextOpts{}, body_room, L.body, sizeof L.body, 1.0f);
    TextOpts bo;
    bo.tracking = L.body_t.tracking;
    body_w = 9.0f * u + theme::text_width(L.body_t.font, L.body_t.px, L.body, bo);
  }
  L.w = std::clamp(tab + pad + L.title_w + body_w + prompt_w + pad, 150.0f * u, 340.0f * u);
  return L;
}

// Where a compact toast at stack position `slot` sits: its blade's top-right corner, 24u in from
// the safe frame's right edge and 24u down, 30u blades 6u apart.
inline ImVec2 compact_anchor(const theme::SwissGrid& g, float slot) {
  return ImVec2(std::round(g.safe_x1 - 24.0f * g.u), std::round(g.pic_min.y + 24.0f * g.u + slot * 36.0f * g.u));
}

inline void draw_compact(ImDrawList* dl, const theme::Fonts& f, const ToastStack& stack, const theme::SwissGrid& g,
                         const Frame& fr) {
  const float u = g.u;
  const float h = 30.0f * u, tab = 30.0f * u, pad = 10.0f * u, ring = 2.0f * u, shadow = 4.0f * u, bar = 2.0f * u;
  int active_drawn = 0;
  for (int i = 0; i < stack.count; ++i) {
    const ToastItem& it = stack.items[i];
    if (!it.alive || !it.shown) continue;
    if (!it.leaving && active_drawn >= kMaxActiveCompact) continue;
    float alpha = 1.0f, slide_x = 0.0f;
    if (it.leaving) {
      // 16u to the right with a fade, 110 ms.
      const float t = mo::off() ? 1.0f : mo::clamp01(it.leave_age / (mo::reduced() ? mo::kReducedFade : kLeaveDuration));
      alpha = 1.0f - t;
      if (mo::full()) slide_x = 16.0f * u * mo::exit(t);
    } else {
      const mo::Entrance e = mo::enter(it.shown_age, kCompactEnter, mo::kSnap);
      alpha = e.alpha;
      slide_x = 24.0f * u * e.travel;
      ++active_drawn;
    }
    if (alpha <= 0.01f) continue;
    const bool collapsed = it.duration <= 0.0f && !fr.expand_persistent && it.shown_age >= kCompactCollapseAt;
    const CompactLayout L = compact_layout(f, it, u, collapsed);
    const ImVec2 tr = compact_anchor(g, it.slot >= 0.0f ? it.slot : (float)i);
    const float x1 = std::round(tr.x + slide_x), x0 = x1 - std::round(L.w);
    const float y0 = tr.y, y1 = y0 + h;
    const theme::Affine M = theme::Affine::shear_about(y1);
    ImU32 owner = tone_color(it.tone, it.port, it.team, alpha);
    // A dedup replacement: the tab flashes paper for 80 ms; the text changes in place.
    if (it.flash_age < mo::kMicro && !mo::off()) owner = tok::paper(alpha);
    // (4, 4)u hard shadow of the ringed blade, the 2u void ring, ink-800 94%, the tone tab.
    theme::rect_m(dl, M, ImVec2(x0 - ring + shadow, y0 - ring + shadow), ImVec2(x1 + ring + shadow, y1 + ring + shadow),
                  tok::void_(tok::kHardShadow * alpha));
    theme::rect_m(dl, M, ImVec2(x0 - ring, y0 - ring), ImVec2(x1 + ring, y1 + ring), tok::void_(alpha));
    if (!collapsed) theme::rect_m(dl, M, ImVec2(x0 + tab, y0), ImVec2(x1, y1), tok::ink800(0.94f * alpha));
    theme::rect_m(dl, M, ImVec2(x0, y0), ImVec2(x0 + tab, y1), owner);
    const ImU32 mark = chip_text_color(it.tone, alpha);
    const ImVec2 tc(x0 + tab * 0.5f, y0 + h * 0.5f);
    if (it.tone == Tone::Port) {
      // The port label instead of a shape ("P2").
      Type lt = theme::role(f, Role::Title, u, 17.0f);
      lt.font = theme::pick_font(f.bc800);
      lt.tracking = 0.03f * lt.em;
      char label[8];
      std::snprintf(label, sizeof label, "%s", it.port >= 0 && it.port < 4 ? theme::port_label(it.port, false) : "P");
      TextOpts lo;
      lo.tracking = lt.tracking;
      const float lw = theme::text_width(lt.font, lt.px, label, lo);
      const float cap = theme::cap_height(lt.font, lt.px);
      theme::draw_text(dl, lt, ImVec2(std::round(tc.x - lw * 0.5f), std::round(tc.y + cap * 0.5f)), mark, label, TextOpts{}, M,
                       nullptr, true, false);
    } else {
      draw_tone_mark(dl, it.tone, tc, u, mark, owner, M);
    }
    if (collapsed) continue;
    // Title 20u, then the body 9u after it on the same line, centred above the drain bar.
    const float mid = (y0 + y1 - bar) * 0.5f;
    const float tx = x0 + tab + pad;
    const float tcap = theme::cap_height(L.title_t.font, L.title_t.px);
    theme::draw_text(dl, L.title_t, ImVec2(std::round(tx), std::round(mid + tcap * 0.5f)), tok::paper(alpha), L.title, TextOpts{}, M,
                     nullptr, true, false);
    if (L.body[0]) {
      const float bcap = theme::cap_height(L.body_t.font, L.body_t.px);
      theme::draw_text(dl, L.body_t, ImVec2(std::round(tx + L.title_w + 9.0f * u), std::round(mid + bcap * 0.5f)), tok::mist(alpha),
                       L.body, TextOpts{}, M, nullptr, true, false);
    }
    // The prompt: its button glyph only, 18u, at the right (its label is dropped).
    if (it.has_prompt) {
      const float gu = u * 0.6f;
      const float gw = theme::glyph_width(f, it.prompt_glyph, gu);
      const ImVec2 at = M(ImVec2(x1 - pad - gw, mid));
      theme::draw_glyph(dl, f, it.prompt_glyph, ImVec2(std::round(at.x), std::round(at.y)), gu, alpha);
    }
    // 2u drain bar along the bottom: tone colour on ink-600.
    const float dur = compact_duration(it);
    if (dur > 0.0f) {
      const float rem = mo::clamp01(1.0f - it.age / dur);
      theme::rect_m(dl, M, ImVec2(x0 + tab, y1 - bar), ImVec2(x1, y1), tok::ink600(0.7f * alpha));
      theme::rect_m(dl, M, ImVec2(x0 + tab, y1 - bar), ImVec2(x0 + tab + (x1 - x0 - tab) * rem, y1), owner);
    }
  }
}

inline void draw(ImDrawList* dl, const theme::Fonts& f, const ToastStack& stack, const theme::SwissGrid& g,
                 const Frame& fr) {
  if (!dl || stack.count <= 0) return;
  if (fr.mode == Mode::MatchCompact) { draw_compact(dl, f, stack, g, fr); return; }
  draw(dl, f, stack, g, fr.mode == Mode::Match);
}

// ---- Thread-safe global toast stack for host/overlay callers ----
struct GlobalToastState {
  std::mutex mutex;
  ToastStack stack;
};

inline GlobalToastState& global_state() {
  static GlobalToastState s;
  return s;
}

inline uint32_t push_global(const ToastSpec& spec) {
  std::lock_guard<std::mutex> lock(global_state().mutex);
  return push(global_state().stack, spec);
}

inline void dismiss_global(uint32_t id) {
  std::lock_guard<std::mutex> lock(global_state().mutex);
  dismiss(global_state().stack, id);
}

inline void dismiss_global_by_dedup(uint32_t dedup_id) {
  std::lock_guard<std::mutex> lock(global_state().mutex);
  dismiss_by_dedup(global_state().stack, dedup_id);
}

// A toast with this key is on the stack and not leaving (it may wait behind a banner).
inline bool alive_global_by_dedup(uint32_t dedup_id) {
  if (dedup_id == 0) return false;
  std::lock_guard<std::mutex> lock(global_state().mutex);
  const ToastStack& st = global_state().stack;
  for (int i = 0; i < st.count; ++i)
    if (st.items[i].alive && !st.items[i].leaving && st.items[i].dedup_id == dedup_id) return true;
  return false;
}

inline void clear_global() {
  std::lock_guard<std::mutex> lock(global_state().mutex);
  clear(global_state().stack);
}

inline void update_and_draw_global(ImDrawList* dl, const theme::Fonts& f,
                                   const theme::SwissGrid& g, float dt, const Frame& fr) {
  ToastStack snap;
  {
    std::lock_guard<std::mutex> lock(global_state().mutex);
    update(global_state().stack, dt, fr);
    snap = global_state().stack;
  }
  draw(dl, f, snap, g, fr);
}

inline void update_and_draw_global(ImDrawList* dl, const theme::Fonts& f,
                                   const theme::SwissGrid& g, float dt,
                                   bool in_match_compact = false) {
  Frame fr;
  fr.mode = in_match_compact ? Mode::Match : Mode::Menu;
  update_and_draw_global(dl, f, g, dt, fr);
}

}  // namespace gx::redesigned::toasts
