// Main Stage skin for the host overlays: see host_skin.h. SPDX-License-Identifier: GPL-2.0-or-later
#include "host_skin.h"

#include "ui_sources/redesigned/theme.h"
#include "ui_sources/redesigned/toasts.inl"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>

namespace gx::host_skin {
namespace {

namespace tok = gx::redesigned::theme::tok;
namespace th = gx::redesigned::theme;

std::atomic<bool> g_active{false};
std::mutex g_fonts_mutex;
th::Fonts g_fonts{};
std::atomic<bool> g_have_picture{false};
ImVec2 g_pic_min, g_pic_max;   // UI thread
std::atomic<int64_t> g_toasts_drawn_ms{0};
thread_local int t_recolor_depth = 0;

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

ImFont* pick(ImFont* f) { return f ? f : ImGui::GetFont(); }

}  // namespace

void set_active(bool on) { g_active.store(on, std::memory_order_relaxed); }
bool active() { return g_active.load(std::memory_order_relaxed); }

void set_fonts(const gx::redesigned::theme::Fonts& fonts) {
  std::lock_guard<std::mutex> lock(g_fonts_mutex);
  g_fonts = fonts;
}

void set_picture(ImVec2 min, ImVec2 max) {
  g_pic_min = min;
  g_pic_max = max;
  g_have_picture.store(max.x > min.x && max.y > min.y, std::memory_order_relaxed);
}

bool picture(ImVec2* min, ImVec2* max) {
  if (!g_have_picture.load(std::memory_order_relaxed)) return false;
  if (min) *min = g_pic_min;
  if (max) *max = g_pic_max;
  return true;
}

ImFont* font(Face face) {
  std::lock_guard<std::mutex> lock(g_fonts_mutex);
  switch (face) {
    case Face::Body: return pick(g_fonts.b500 ? g_fonts.b500 : g_fonts.body);
    case Face::BodyBold: return pick(g_fonts.b700 ? g_fonts.b700 : g_fonts.body);
    case Face::Title: return pick(g_fonts.bc700 ? g_fonts.bc700 : g_fonts.heading);
    case Face::Display: return pick(g_fonts.bc800 ? g_fonts.bc800 : g_fonts.display);
    case Face::Mono: return pick(g_fonts.jb500 ? g_fonts.jb500 : g_fonts.mono);
    case Face::MonoBold: return pick(g_fonts.jb700 ? g_fonts.jb700 : g_fonts.mono);
  }
  return ImGui::GetFont();
}

ImVec2 text_size(Face face, float px, const char* s) {
  if (!s || !*s) return ImVec2(0, px);
  return font(face)->CalcTextSizeA(px, FLT_MAX, 0.0f, s);
}

float text(ImDrawList* dl, Face face, float px, ImVec2 pos, ImU32 c, const char* s) {
  if (!dl || !s || !*s) return 0.0f;
  ImFont* f = font(face);
  dl->AddText(f, px, ImVec2(std::round(pos.x), std::round(pos.y)), c, s);
  return f->CalcTextSizeA(px, FLT_MAX, 0.0f, s).x;
}

void outlined_text(ImDrawList* dl, Face face, float px, ImVec2 pos, ImU32 c, const char* s, float outline) {
  if (!dl || !s || !*s) return;
  ImFont* f = font(face);
  const float a = th::alpha_of(c);
  const float o = std::max(1.0f, outline);
  pos = ImVec2(std::round(pos.x), std::round(pos.y));
  dl->AddText(f, px, ImVec2(pos.x + o + 1.0f, pos.y + o + 1.0f), tok::void_(tok::kHardShadow * a), s);
  static constexpr float kDirs[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-0.707f, -0.707f}, {0.707f, -0.707f},
                                        {-0.707f, 0.707f}, {0.707f, 0.707f}};
  for (const auto& d : kDirs) dl->AddText(f, px, ImVec2(pos.x + d[0] * o, pos.y + d[1] * o), tok::void_(a), s);
  dl->AddText(f, px, pos, c, s);
}

namespace col {
ImU32 void_(float a) { return tok::void_(a); }
ImU32 ink900(float a) { return tok::ink900(a); }
ImU32 ink800(float a) { return tok::ink800(a); }
ImU32 ink700(float a) { return tok::ink700(a); }
ImU32 ink600(float a) { return tok::ink600(a); }
ImU32 ink500(float a) { return tok::ink500(a); }
ImU32 blueprint(float a) { return tok::blueprint(a); }
ImU32 haze(float a) { return tok::haze(a); }
ImU32 mist(float a) { return tok::mist(a); }
ImU32 paper(float a) { return tok::paper(a); }
ImU32 signal(float a) { return tok::signal(a); }
ImU32 signal_deep(float a) { return tok::signal_deep(a); }
ImU32 signal_ink(float a) { return tok::signal_ink(a); }
ImU32 ok(float a) { return tok::ok(a); }
ImU32 warn(float a) { return tok::warn(a); }
ImU32 danger(float a) { return tok::danger(a); }
ImU32 frost(float a) { return tok::frost(a); }
ImU32 port(int p, float a) { return th::port_bright(std::clamp(p, 0, 3), -1, false, a); }
}  // namespace col

void plate(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, float shadow, ImU32 edge) {
  if (!dl || alpha <= 0.005f) return;
  if (shadow > 0.0f)
    th::plate(dl, ImVec2(a.x + shadow, a.y + shadow), ImVec2(b.x + shadow, b.y + shadow), tok::void_(tok::kHardShadow * alpha));
  th::plate(dl, a, b, tok::ink900(0.96f * alpha));
  th::plate(dl, ImVec2(a.x + 1.0f, a.y + 1.0f), ImVec2(b.x - 1.0f, a.y + 2.0f), tok::paper(0.10f * alpha));
  dl->AddRect(a, b, tok::ink500(alpha), 0.0f, 0, 1.0f);
  if (edge != 0) th::plate(dl, a, ImVec2(a.x + 4.0f, b.y), th::mul_alpha(edge, alpha));
}

void blade(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, float shadow, ImU32 shadow_col) {
  if (!dl) return;
  if (shadow > 0.0f) {
    const ImU32 sc = shadow_col ? shadow_col : tok::void_(tok::kHardShadow * th::alpha_of(fill));
    th::blade(dl, ImVec2(a.x + shadow, a.y + shadow), ImVec2(b.x + shadow, b.y + shadow), sc, b.y + shadow);
  }
  th::blade(dl, a, b, fill, b.y);
}

void blade_outline(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 c, float w) {
  if (dl) th::blade_outline(dl, a, b, c, std::max(1.0f, w), b.y);
}

float port_chip(ImDrawList* dl, ImVec2 top_left, float h, int port, const char* label, float alpha) {
  if (!dl || alpha <= 0.005f) return 0.0f;
  char fallback[4] = {'P', (char)('1' + std::clamp(port, 0, 3)), 0, 0};
  const char* l = label ? label : fallback;
  const float px = std::max(12.0f, std::round(h * 0.78f));
  ImFont* f = font(Face::Display);
  const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0.0f, l);
  const float pad = std::max(5.0f, h * 0.32f);
  const float w = ts.x + 2.0f * pad;
  const ImVec2 b(top_left.x + w, top_left.y + h);
  th::blade_outlined(dl, top_left, b, col::port(port, alpha), std::max(1.0f, h * 0.08f), b.y);
  dl->AddText(f, px, ImVec2(std::round(top_left.x + pad), std::round(top_left.y + (h - ts.y) * 0.5f)), tok::void_(alpha), l);
  return w;
}

// ---- the palette pass ----
ImU32 recolor(ImU32 c) {
  const int ai = (int)((c >> IM_COL32_A_SHIFT) & 0xFF);
  if (ai == 0) return c;
  const float a = ai / 255.0f;
  const float r = ((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, g = ((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
              b = ((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f;
  const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), chroma = mx - mn;
  const float y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
  if (chroma < 0.36f) {
    // Neutral and navy: the ink ramp, then haze, mist and paper for text (midpoints between tokens).
    if (y < 0.037f) return tok::void_(a);
    if (y < 0.064f) return tok::ink900(a);
    if (y < 0.097f) return tok::ink800(a);
    if (y < 0.144f) return tok::ink700(a);
    if (y < 0.216f) return tok::ink600(a);
    if (y < 0.43f) return tok::ink500(a);
    if (y < 0.70f) return tok::haze(a);
    if (y < 0.88f) return tok::mist(a);
    return tok::paper(a);
  }
  float h = 0.0f;
  if (mx == r) h = 60.0f * std::fmod((g - b) / chroma, 6.0f);
  else if (mx == g) h = 60.0f * ((b - r) / chroma + 2.0f);
  else h = 60.0f * ((r - g) / chroma + 4.0f);
  if (h < 0.0f) h += 360.0f;
  ImU32 out;
  if (h >= 35.0f && h < 70.0f) out = y >= 0.70f ? tok::signal(a) : tok::signal_deep(a);
  else if (h >= 15.0f && h < 35.0f) out = tok::warn(a);
  else if (h < 15.0f || h >= 330.0f) out = tok::danger(a);
  else if (h < 165.0f) out = tok::ok(a);
  else if (h < 200.0f) out = tok::frost(a);
  else out = tok::blueprint(a);   // blue, violet and purple
  // A deep shade of a voice (a gradient's dark end) stays deep: halfway to ink-900.
  if (y < 0.18f && !(h >= 35.0f && h < 70.0f)) out = th::lerp_color(out, tok::ink900(a), 0.5f);
  return out;
}

Recolor::Recolor(ImDrawList* dl) {
  if (!dl || !active()) return;
  dl_ = dl;
  start_ = dl->VtxBuffer.Size;
  on_ = t_recolor_depth++ == 0;
}

Recolor::~Recolor() {
  if (!dl_) return;
  --t_recolor_depth;
  if (!on_) return;
  for (int i = start_; i < dl_->VtxBuffer.Size; ++i) dl_->VtxBuffer[i].col = recolor(dl_->VtxBuffer[i].col);
}

// ---- ImGui windows ----
WindowStyle::WindowStyle(bool on) {
  if (!on) return;
  auto v4 = [](ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); };
  const struct { ImGuiCol id; ImU32 c; } colors[] = {
      {ImGuiCol_WindowBg, tok::ink900(0.97f)},     {ImGuiCol_ChildBg, tok::ink900(0.0f)},
      {ImGuiCol_PopupBg, tok::ink900(0.98f)},      {ImGuiCol_Border, tok::ink500()},
      {ImGuiCol_Text, tok::paper()},               {ImGuiCol_TextDisabled, tok::haze()},
      {ImGuiCol_FrameBg, tok::ink800()},           {ImGuiCol_FrameBgHovered, tok::ink700()},
      {ImGuiCol_FrameBgActive, tok::ink600()},     {ImGuiCol_Button, tok::ink700()},
      {ImGuiCol_ButtonHovered, tok::ink600()},     {ImGuiCol_ButtonActive, tok::signal_deep()},
      {ImGuiCol_Header, tok::ink700()},            {ImGuiCol_HeaderHovered, tok::ink600()},
      {ImGuiCol_HeaderActive, tok::signal_deep()}, {ImGuiCol_CheckMark, tok::signal()},
      {ImGuiCol_SliderGrab, tok::paper()},         {ImGuiCol_SliderGrabActive, tok::signal()},
      {ImGuiCol_Separator, tok::ink500()},         {ImGuiCol_NavCursor, tok::signal()},
      {ImGuiCol_TextLink, tok::signal()},          {ImGuiCol_TextSelectedBg, tok::signal(0.35f)},
  };
  for (const auto& c : colors) ImGui::PushStyleColor(c.id, v4(c.c));
  colors_ = (int)(sizeof colors / sizeof colors[0]);
  const ImGuiStyleVar zero[] = {ImGuiStyleVar_WindowRounding, ImGuiStyleVar_ChildRounding, ImGuiStyleVar_FrameRounding,
                                ImGuiStyleVar_PopupRounding, ImGuiStyleVar_GrabRounding, ImGuiStyleVar_ScrollbarRounding,
                                ImGuiStyleVar_TabRounding};
  for (ImGuiStyleVar v : zero) ImGui::PushStyleVar(v, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
  vars_ = (int)(sizeof zero / sizeof zero[0]) + 2;
  ImFont* body = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_fonts_mutex);
    body = g_fonts.b500;
  }
  if (body) { ImGui::PushFont(body, 0.0f); font_ = true; }
}

WindowStyle::~WindowStyle() {
  if (font_) ImGui::PopFont();
  if (vars_) ImGui::PopStyleVar(vars_);
  if (colors_) ImGui::PopStyleColor(colors_);
}

// ---- toasts ----
void note_toasts_drawn() { g_toasts_drawn_ms.store(now_ms(), std::memory_order_relaxed); }

bool toasts_live() {
  return active() && now_ms() - g_toasts_drawn_ms.load(std::memory_order_relaxed) < 500;
}

bool toast(const Toast& t) {
  if (!toasts_live()) return false;
  gx::redesigned::toasts::ToastSpec s;
  s.tone = (gx::redesigned::toasts::Tone)t.tone;
  s.port = t.port;
  s.chip = t.chip;
  s.title = t.title;
  s.body = t.body;
  s.prompt_label = t.prompt;
  s.has_prompt = t.prompt && *t.prompt;
  s.duration_sec = t.seconds;
  s.dedup_id = t.dedup;
  s.body_first = t.body_first;
  gx::redesigned::toasts::push_global(s);
  return true;
}

void dismiss_toast(uint32_t dedup) {
  if (dedup) gx::redesigned::toasts::dismiss_global_by_dedup(dedup);
}

bool toast_showing(uint32_t dedup) {
  return toasts_live() && gx::redesigned::toasts::alive_global_by_dedup(dedup);
}

}  // namespace gx::host_skin
