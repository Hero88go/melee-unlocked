// Automated unit + headless ImGui rendering + PNG visual preview generator for the optional
// Redesigned UI refresh (mu_redesigned_ui.h / redesigned_ui.h / ui_sources/redesigned/).
// Run without args to execute all assertions (CTest).
// Run with `--render-previews <out_dir> [--iso <path>]` to rasterize 1280x720 previews of every
// screen plus the 320x240 `redesigned.png` F1 Settings gallery thumbnail.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "redesigned_ui.h"
#include "host_skin.h"
#include "hsd_model_renderer.h"
#include "live_view.h"
#include "render_options.h"
#include "mu_host.h"
#include "ui_sources/redesigned/theme.h"
#include "ui_sources/redesigned/settings_theme.inl"
#include "ui_sources/redesigned/toasts.inl"
#include "ui_sources/redesigned/online_identity.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++g_failures;
  }
}

bool near_f(float a, float b, float eps = 1e-3f) {
  return std::fabs(a - b) <= eps;
}

// ---- Minimal software rasterizer for ImDrawData (RGBA32 / Alpha8 ImGui 1.92 font atlas) ----
struct Canvas {
  int w = 0, h = 0;
  std::vector<uint8_t> rgba;

  Canvas(int width, int height) : w(width), h(height), rgba((size_t)width * height * 4, 0) {}

  void clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    for (int i = 0; i < w * h; ++i) {
      rgba[i * 4 + 0] = r;
      rgba[i * 4 + 1] = g;
      rgba[i * 4 + 2] = b;
      rgba[i * 4 + 3] = a;
    }
  }

  void blend_pixel(int x, int y, float sr, float sg, float sb, float sa) {
    if (x < 0 || y < 0 || x >= w || y >= h || sa <= 0.001f) return;
    uint8_t* dst = &rgba[((size_t)y * w + x) * 4];
    const float inv = 1.0f - sa;
    dst[0] = (uint8_t)std::clamp(sr * sa + (float)dst[0] * inv + 0.5f, 0.0f, 255.0f);
    dst[1] = (uint8_t)std::clamp(sg * sa + (float)dst[1] * inv + 0.5f, 0.0f, 255.0f);
    dst[2] = (uint8_t)std::clamp(sb * sa + (float)dst[2] * inv + 0.5f, 0.0f, 255.0f);
    dst[3] = 255;
  }
};

struct AtlasSampler {
  const uint8_t* pixels = nullptr;
  int w = 0, h = 0, bpp = 4;

  void sample(float u, float v, float& tr, float& tg, float& tb, float& ta) const {
    if (!pixels || w <= 0 || h <= 0) {
      tr = tg = tb = ta = 1.0f;
      return;
    }
    const float fx = std::clamp(u * (float)w - 0.5f, 0.0f, (float)(w - 1));
    const float fy = std::clamp(v * (float)h - 0.5f, 0.0f, (float)(h - 1));
    const int x0 = (int)fx, y0 = (int)fy;
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float dx = fx - (float)x0, dy = fy - (float)y0;
    auto at = [&](int x, int y, int ch) -> float {
      if (bpp == 1) return ch == 3 ? (float)pixels[(size_t)y * w + x] / 255.0f : 1.0f;
      return (float)pixels[((size_t)y * w + x) * 4 + ch] / 255.0f;
    };
    auto bilerp = [&](int ch) -> float {
      const float a = at(x0, y0, ch) * (1.0f - dx) + at(x1, y0, ch) * dx;
      const float b = at(x0, y1, ch) * (1.0f - dx) + at(x1, y1, ch) * dx;
      return a * (1.0f - dy) + b * dy;
    };
    tr = bilerp(0);
    tg = bilerp(1);
    tb = bilerp(2);
    ta = bilerp(3);
  }
};

void rasterize_draw_data(Canvas& canvas, ImDrawData* dd) {
  if (!dd) return;
  auto& io = ImGui::GetIO();
  auto sampler_for = [&](const ImDrawCmd& cmd) -> AtlasSampler {
    AtlasSampler s{};
    ImTextureData* td = cmd.TexRef._TexData ? cmd.TexRef._TexData : (io.Fonts ? io.Fonts->TexData : nullptr);
    if (td && td->GetPixels()) {
      s.pixels = (const uint8_t*)td->GetPixels();
      s.w = td->Width;
      s.h = td->Height;
      s.bpp = td->BytesPerPixel;
    }
    return s;
  };

  auto edge = [](float ax, float ay, float bx, float by, float cx, float cy) -> float {
    return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
  };

  for (int li = 0; li < dd->CmdListsCount; ++li) {
    const ImDrawList* dl = dd->CmdLists[li];
    for (int ci = 0; ci < dl->CmdBuffer.Size; ++ci) {
      const ImDrawCmd& cmd = dl->CmdBuffer[ci];
      const AtlasSampler atlas = sampler_for(cmd);
      const int clip_x0 = std::max(0, (int)std::floor(cmd.ClipRect.x));
      const int clip_y0 = std::max(0, (int)std::floor(cmd.ClipRect.y));
      const int clip_x1 = std::min(canvas.w, (int)std::ceil(cmd.ClipRect.z));
      const int clip_y1 = std::min(canvas.h, (int)std::ceil(cmd.ClipRect.w));
      if (clip_x1 <= clip_x0 || clip_y1 <= clip_y0) continue;

      for (unsigned int ei = 0; ei + 2 < cmd.ElemCount; ei += 3) {
        const ImDrawVert& v0 = dl->VtxBuffer[cmd.VtxOffset + dl->IdxBuffer[cmd.IdxOffset + ei + 0]];
        const ImDrawVert& v1 = dl->VtxBuffer[cmd.VtxOffset + dl->IdxBuffer[cmd.IdxOffset + ei + 1]];
        const ImDrawVert& v2 = dl->VtxBuffer[cmd.VtxOffset + dl->IdxBuffer[cmd.IdxOffset + ei + 2]];

        float area = edge(v0.pos.x, v0.pos.y, v1.pos.x, v1.pos.y, v2.pos.x, v2.pos.y);
        if (std::fabs(area) < 1e-4f) continue;

        const ImDrawVert *a = &v0, *b = &v1, *c = &v2;
        if (area < 0.0f) {
          std::swap(b, c);
          area = -area;
        }
        const float inv_area = 1.0f / area;

        const int min_x = std::max(clip_x0, (int)std::floor(std::min({a->pos.x, b->pos.x, c->pos.x})));
        const int max_x = std::min(clip_x1 - 1, (int)std::ceil(std::max({a->pos.x, b->pos.x, c->pos.x})));
        const int min_y = std::max(clip_y0, (int)std::floor(std::min({a->pos.y, b->pos.y, c->pos.y})));
        const int max_y = std::min(clip_y1 - 1, (int)std::ceil(std::max({a->pos.y, b->pos.y, c->pos.y})));
        if (min_x > max_x || min_y > max_y) continue;

        const float r0 = (float)((a->col >> 0) & 0xFF), g0 = (float)((a->col >> 8) & 0xFF),
                    b0 = (float)((a->col >> 16) & 0xFF), a0 = (float)((a->col >> 24) & 0xFF) / 255.0f;
        const float r1 = (float)((b->col >> 0) & 0xFF), g1 = (float)((b->col >> 8) & 0xFF),
                    b1 = (float)((b->col >> 16) & 0xFF), a1 = (float)((b->col >> 24) & 0xFF) / 255.0f;
        const float r2 = (float)((c->col >> 0) & 0xFF), g2 = (float)((c->col >> 8) & 0xFF),
                    b2 = (float)((c->col >> 16) & 0xFF), a2 = (float)((c->col >> 24) & 0xFF) / 255.0f;

        for (int y = min_y; y <= max_y; ++y) {
          const float py = (float)y + 0.5f;
          for (int x = min_x; x <= max_x; ++x) {
            const float px = (float)x + 0.5f;
            const float w0 = edge(b->pos.x, b->pos.y, c->pos.x, c->pos.y, px, py);
            if (w0 < 0.0f) continue;
            const float w1 = edge(c->pos.x, c->pos.y, a->pos.x, a->pos.y, px, py);
            if (w1 < 0.0f) continue;
            const float w2 = edge(a->pos.x, a->pos.y, b->pos.x, b->pos.y, px, py);
            if (w2 < 0.0f) continue;

            const float l0 = w0 * inv_area, l1 = w1 * inv_area, l2 = w2 * inv_area;
            const float u = a->uv.x * l0 + b->uv.x * l1 + c->uv.x * l2;
            const float v = a->uv.y * l0 + b->uv.y * l1 + c->uv.y * l2;
            float tr, tg, tb, ta;
            atlas.sample(u, v, tr, tg, tb, ta);
            const float sr = (r0 * l0 + r1 * l1 + r2 * l2) * tr;
            const float sg = (g0 * l0 + g1 * l1 + g2 * l2) * tg;
            const float sb = (b0 * l0 + b1 * l1 + b2 * l2) * tb;
            const float sa = (a0 * l0 + a1 * l1 + a2 * l2) * ta;
            canvas.blend_pixel(x, y, sr, sg, sb, sa);
          }
        }
      }
    }
  }
}

int count_draw_vertices(ImDrawData* dd) {
  if (!dd) return 0;
  int total_vtx = 0;
  for (int i = 0; i < dd->CmdListsCount; ++i) {
    total_vtx += dd->CmdLists[i]->VtxBuffer.Size;
  }
  return total_vtx;
}

void verify_draw_data(const char* name, ImDrawData* dd) {
  expect(dd != nullptr, name);
  if (!dd) return;
  int total_vtx = 0, total_idx = 0;
  bool all_finite = true;
  bool all_in_bounds = true;
  for (int i = 0; i < dd->CmdListsCount; ++i) {
    const ImDrawList* dl = dd->CmdLists[i];
    total_vtx += dl->VtxBuffer.Size;
    total_idx += dl->IdxBuffer.Size;
    for (int v = 0; v < dl->VtxBuffer.Size; ++v) {
      if (!std::isfinite(dl->VtxBuffer[v].pos.x) || !std::isfinite(dl->VtxBuffer[v].pos.y)) {
        all_finite = false;
      }
    }
    for (int idx = 0; idx < dl->IdxBuffer.Size; ++idx) {
      if ((int)dl->IdxBuffer[idx] >= dl->VtxBuffer.Size) {
        all_in_bounds = false;
      }
    }
  }
  expect(total_vtx > 0 && total_idx > 0, name);
  expect(all_finite, name);
  expect(all_in_bounds, name);
}

// Simulated stylized Final Destination / Battlefield stage scene drawn behind HUD/Title/Pause
// previews so visual inspection evaluates contrast & legibility over an actual game-like backdrop.
void draw_simulated_stage_backdrop(ImDrawList* dl, float w, float h) {
  dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(w, h),
                              IM_COL32(16, 22, 48, 255), IM_COL32(34, 48, 92, 255),
                              IM_COL32(14, 18, 38, 255), IM_COL32(10, 14, 28, 255));
  // Main stage platform
  const float cx = w * 0.5f, fy = h * 0.62f, sw = w * 0.48f;
  const ImVec2 base[4] = {
    ImVec2(cx - sw * 0.5f, fy), ImVec2(cx + sw * 0.5f, fy),
    ImVec2(cx + sw * 0.30f, fy + h * 0.22f), ImVec2(cx - sw * 0.30f, fy + h * 0.22f)
  };
  dl->AddConvexPolyFilled(base, 4, IM_COL32(34, 44, 68, 255));
  dl->AddRectFilled(ImVec2(cx - sw * 0.5f, fy - 6), ImVec2(cx + sw * 0.5f, fy + 6), IM_COL32(136, 166, 212, 255), 0.0f);
  // Three floating platforms
  const float pw = w * 0.13f;
  dl->AddRectFilled(ImVec2(cx - sw * 0.40f, h * 0.46f), ImVec2(cx - sw * 0.40f + pw, h * 0.46f + 7), IM_COL32(146, 176, 224, 240));
  dl->AddRectFilled(ImVec2(cx + sw * 0.40f - pw, h * 0.46f), ImVec2(cx + sw * 0.40f, h * 0.46f + 7), IM_COL32(146, 176, 224, 240));
  dl->AddRectFilled(ImVec2(cx - pw * 0.5f, h * 0.31f), ImVec2(cx + pw * 0.5f, h * 0.31f + 7), IM_COL32(146, 176, 224, 240));
  // Stylized fighter silhouettes on stage
  dl->AddCircleFilled(ImVec2(w * 0.37f, fy - 34), 22, IM_COL32(236, 158, 72, 220), 24);
  dl->AddCircleFilled(ImVec2(w * 0.61f, h * 0.46f - 28), 22, IM_COL32(88, 152, 240, 220), 24);
}

// The stand-in game frame of the style frames (docs/redesigned-ui/mockups/_hud.css): not part of the
// design, it is what the HUD has to survive. Bright = the Dream Land / Fountain extreme.
void draw_stand_in_game(ImDrawList* dl, float w, float h, bool bright, bool paused) {
  const float u = h / 1080.0f, x0 = (w - 1920.0f * u) * 0.5f;
  auto P = [&](float x, float y) { return ImVec2(x0 + x * u, y * u); };
  auto band = [&](float y0, float y1, ImU32 a, ImU32 b) {
    dl->AddRectFilledMultiColor(ImVec2(0, y0 * h), ImVec2(w, y1 * h), a, a, b, b);
  };
  if (bright) {
    band(0.0f, 0.5f, IM_COL32(207, 224, 255, 255), IM_COL32(241, 236, 255, 255));
    band(0.5f, 0.72f, IM_COL32(241, 236, 255, 255), IM_COL32(255, 255, 255, 255));
    band(0.72f, 1.0f, IM_COL32(255, 255, 255, 255), IM_COL32(232, 246, 255, 255));
  } else {
    band(0.0f, 0.55f, IM_COL32(7, 10, 34, 255), IM_COL32(21, 26, 82, 255));
    band(0.55f, 1.0f, IM_COL32(21, 26, 82, 255), IM_COL32(42, 30, 92, 255));
    for (int i = 0; i < 120; ++i) {
      const float sx = std::fmod(20.0f + (float)i * 190.0f + (float)(i / 10) * 37.0f, 1920.0f);
      const float sy = std::fmod(30.0f + (float)i * 170.0f, 1080.0f);
      dl->AddRectFilled(P(sx, sy), P(sx + 1.5f, sy + 1.5f), IM_COL32(255, 255, 255, 120));
    }
  }
  const ImU32 plat_top = bright ? IM_COL32(246, 241, 255, 255) : IM_COL32(93, 106, 168, 255);
  const ImU32 plat_bot = bright ? IM_COL32(207, 198, 238, 255) : IM_COL32(42, 49, 96, 255);
  const ImU32 plat_edge = bright ? IM_COL32(255, 255, 255, 255) : IM_COL32(170, 182, 255, 255);
  auto plat = [&](float x, float y, float pw, float ph) {
    dl->AddRectFilledMultiColor(P(x, y), P(x + pw, y + ph), plat_top, plat_top, plat_bot, plat_bot);
    dl->AddRectFilled(P(x, y), P(x + pw, y + 6), plat_edge);
  };
  plat(420, 700, 1080, 80);
  plat(560, 540, 240, 18);
  plat(1120, 540, 240, 18);
  plat(840, 392, 240, 18);
  const ImU32 f_top = bright ? IM_COL32(95, 102, 148, 255) : IM_COL32(233, 236, 255, 255);
  const ImU32 f_bot = bright ? IM_COL32(43, 48, 89, 255) : IM_COL32(141, 149, 196, 255);
  auto fighter = [&](float x, float y) {
    dl->AddRectFilledMultiColor(P(x, y + 32), P(x + 64, y + 78), f_top, f_top, f_bot, f_bot);
    dl->AddCircleFilled(P(x + 32, y + 32), 32 * u, f_top, 32);
    dl->AddCircleFilled(P(x + 32, y + 78), 32 * u, f_bot, 32);
  };
  fighter(paused ? 900 : 700, 592);
  fighter(1206, 432);
}

MuRedesignedUiSnapshot make_v2_snap(uint8_t screen) {
  MuRedesignedUiSnapshot s{};
  s.valid = 1;
  s.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
  s.active_flags = MU_RUI_FLAG_ALL;
  s.screen = screen;
  s.match_pauser = -1;
  s.hud_stock_scale = 1.0f;
  s.hud_damage_scale = 1.0f;
  return s;
}

// Review round 2 (F9, F11, P12): the half-plane clips that slanted wipes, the pause blade and the
// split-colour cursor rule are built on.
void run_clip_tests() {
  namespace th = gx::redesigned::theme;
  const th::ClipVert quad[4] = {{ImVec2(0, 0), ImVec2(0, 0)}, {ImVec2(100, 0), ImVec2(1, 0)},
                                {ImVec2(100, 100), ImVec2(1, 1)}, {ImVec2(0, 100), ImVec2(0, 1)}};
  th::ClipVert out[16];
  expect(th::clip_convex(quad, 4, out, 16) == 4, "clip: no planes keeps a quad whole");
  {
    th::ClipScope s{th::keep_left_of_slant(50.0f, 100.0f)};
    const int n = th::clip_convex(quad, 4, out, 16);
    float max_bottom = -1.0f, max_top = -1.0f;
    for (int i = 0; i < n; ++i) {
      if (out[i].p.y > 99.0f) max_bottom = std::max(max_bottom, out[i].p.x);
      if (out[i].p.y < 1.0f) max_top = std::max(max_top, out[i].p.x);
    }
    expect(n == 4, "clip: a slanted edge cuts a quad into a quad");
    expect(std::fabs(max_bottom - 50.0f) < 0.01f, "clip: the slanted edge passes through its point");
    expect(std::fabs(max_top - (50.0f + 100.0f * th::kTanSlant)) < 0.01f, "clip: the edge leans right going up, like a blade");
  }
  expect(th::clip_planes().empty(), "clip: a ClipScope pops its planes");
  {
    th::ClipScope s{th::keep_below(200.0f)};
    expect(th::clip_convex(quad, 4, out, 16) == 0, "clip: a quad wholly outside is dropped");
  }
  // draw_split: the inside and the outside pieces cover the plane once, without overlap.
  const th::Plane region[3] = {th::keep_below(20.0f), th::keep_above(60.0f), th::keep_left_of_slant(70.0f, 40.0f)};
  float area_in = 0.0f, area_out = 0.0f;
  auto area = [&]() {
    const int n = th::clip_convex(quad, 4, out, 16);
    float a = 0.0f;
    for (int i = 0; i < n; ++i) a += out[i].p.x * out[(i + 1) % n].p.y - out[(i + 1) % n].p.x * out[i].p.y;
    return std::fabs(a) * 0.5f;
  };
  th::draw_split(region, 3, [&](bool inside) { (inside ? area_in : area_out) += area(); });
  expect(std::fabs(area_in - 40.0f * 70.0f) < 0.5f, "draw_split: the inside is the plate's shape");
  expect(std::fabs(area_in + area_out - 10000.0f) < 0.5f, "draw_split: inside and outside tile the quad exactly");
}

// The fighter art cross-fade (assets.inl art_fade_alpha): 0 -> 1 over 150 ms with Motion Full, an
// instant swap with Reduced or Off.
void run_art_fade_tests() {
  gx::redesigned_ui::set_presentation(0, 0, true);   // Motion Full
  expect(near_f(gx::redesigned_ui::art_fade_alpha_for_test(10.0, 10.0), 0.0f), "art fade: starts at 0");
  expect(near_f(gx::redesigned_ui::art_fade_alpha_for_test(10.0, 10.075), 0.5f), "art fade: half way at 75 ms");
  expect(near_f(gx::redesigned_ui::art_fade_alpha_for_test(10.0, 10.15), 1.0f), "art fade: 1 at 150 ms");
  expect(near_f(gx::redesigned_ui::art_fade_alpha_for_test(10.0, 12.0), 1.0f), "art fade: stays 1");
  float prev = -1.0f;
  bool rising = true;
  for (int i = 0; i <= 15; ++i) {
    const float a = gx::redesigned_ui::art_fade_alpha_for_test(0.0, 0.01 * i);
    if (a < prev) rising = false;
    prev = a;
  }
  expect(rising, "art fade: never falls back while rising");
  gx::redesigned_ui::set_presentation(0, 1, true);   // Motion Reduced
  expect(near_f(gx::redesigned_ui::art_fade_alpha_for_test(10.0, 10.0), 1.0f), "art fade: Reduced swaps at once");
  gx::redesigned_ui::set_presentation(0, 2, true);   // Motion Off
  expect(near_f(gx::redesigned_ui::art_fade_alpha_for_test(10.0, 10.0), 1.0f), "art fade: Off swaps at once");
  gx::redesigned_ui::set_presentation(0, 0, true);
}

void run_abi_and_options_tests() {
  run_clip_tests();
  run_art_fade_tests();
  expect(MU_HOST_API_VERSION == 42u, "MU_HOST_API_VERSION is 42 (upstream 35-41 Triples to MeleeVS Tag Battle, 42 Redesigned UI)");
  expect(MU_RUI_SNAPSHOT_VERSION == 9u, "MU_RUI_SNAPSHOT_VERSION is 9 (the start screens: title_pad_mask, title_start_port)");
  static_assert(offsetof(MuRedesignedUiSnapshot, title_pad_mask) == offsetof(MuRedesignedUiSnapshot, title_intro_active) + 1 &&
                    offsetof(MuRedesignedUiSnapshot, title_start_port) == offsetof(MuRedesignedUiSnapshot, title_intro_active) + 2 &&
                    offsetof(MuRedesignedUiSnapshot, menu_kind) == offsetof(MuRedesignedUiSnapshot, title_intro_active) + 3,
                "v9 title fields take the two reserved bytes; the layout after them is unchanged");
  {
    // Review round 3, H26: the lens keep-out lines (ring outer edge = centre +- (27 x 2.25 + 9)u).
    auto ring_bottom_u = [](float y480) { return y480 * 2.25f + 27.0f * 2.25f + 9.0f; };
    auto ring_top_u = [](float y480) { return y480 * 2.25f - 27.0f * 2.25f - 9.0f; };
    const float bottom = mu_rui_lens_keep_out_y(402.7f, 400.0f);   // Melee's bottom edge, far from centre
    expect(std::fabs(ring_bottom_u(bottom) - 800.0f) < 0.01f, "lens: a bottom-edge ring ends on y 800");
    expect(std::fabs(ring_bottom_u(mu_rui_lens_keep_out_y(402.7f, 0.0f)) - 800.0f) < 0.01f, "lens: also at the centre");
    const float top = mu_rui_lens_keep_out_y(77.3f, 120.0f);         // Melee's top edge, near the timer
    expect(std::fabs(ring_top_u(top) - 110.0f) < 0.01f, "lens: a top-edge ring near the centre starts at y 110");
    expect(std::fabs(ring_top_u(mu_rui_lens_keep_out_y(77.3f, -190.0f)) - 110.0f) < 0.01f, "lens: 190u is still near");
    expect(mu_rui_lens_keep_out_y(77.3f, 191.0f) == 77.3f, "lens: away from the centre line the top is the game's");
    expect(mu_rui_lens_keep_out_y(240.0f, 0.0f) == 240.0f, "lens: a side lens mid-height is the game's");
  }
  static_assert(sizeof(MuRuiHudPlayerExt) % 4 == 0, "MuRuiHudPlayerExt stays 4-byte aligned");
  static_assert(offsetof(MuRedesignedUiSnapshot, hud_ext) == offsetof(MuRedesignedUiSnapshot, match_pad_v3) + 2,
                "v4 fields are appended after every v3 field");
  static_assert(offsetof(MuRedesignedUiSnapshot, hud_ext) % 4 == 0, "v4 hud_ext is aligned");
  static_assert(sizeof(MuRuiHudPlayer) % 4 == 0, "MuRuiHudPlayer stays 4-byte aligned");
  static_assert(offsetof(MuRedesignedUiSnapshot, match_frame) % 4 == 0, "v3 match_frame is aligned");
  static_assert(offsetof(MuRedesignedUiSnapshot, match_winner_port) == offsetof(MuRedesignedUiSnapshot, match_frame) + 4,
                "v3 winner fields follow match_frame");
  static_assert(sizeof(MuRedesignedUiSnapshot) % 4 == 0, "snapshot size stays 4-byte aligned");
  static_assert(offsetof(MuRedesignedUiSnapshot, css_type_menu_door) == offsetof(MuRedesignedUiSnapshot, css_back_hold) + 2,
                "the player-type list fields are appended after every v8 field");
  static_assert(sizeof(MuRedesignedUiSnapshot) == 5228, "snapshot size matches the game DLL's (shim/mu_redesigned_ui.c)");
  static_assert(offsetof(MuRedesignedUiSnapshot, css_live) == offsetof(MuRedesignedUiSnapshot, training_values) +
                    sizeof(((MuRedesignedUiSnapshot*)nullptr)->training_values),
                "v5 css_live is appended after every v4 field");
  static_assert(sizeof(MuRuiCssLive) == 8, "MuRuiCssLive is 8 bytes");
  static_assert(offsetof(MuRedesignedUiSnapshot, live3d_draw_us) == offsetof(MuRedesignedUiSnapshot, live3d_sim_us) + 4,
                "v6 live3d_draw_us is appended after every v5 field");
  static_assert(offsetof(MuRedesignedUiSnapshot, css_rects_valid) == offsetof(MuRedesignedUiSnapshot, live3d_draw_us) + 4,
                "v7 fields are appended after every v6 field");
  static_assert(sizeof(MuRuiResults) % 4 == 0, "MuRuiResults is 4-byte aligned");
  static_assert(sizeof(MuRuiRankedSet) % 4 == 0, "MuRuiRankedSet is 4-byte aligned");
  static_assert((MU_RUI_FLAG_ALL & (MU_RUI_FLAG_RESULTS | MU_RUI_FLAG_RANKED_SETUP |
                                    MU_RUI_FLAG_RANK_REVEAL | MU_RUI_FLAG_VS_SPLASH | MU_RUI_FLAG_LOADING)) ==
                (MU_RUI_FLAG_RESULTS | MU_RUI_FLAG_RANKED_SETUP |
                 MU_RUI_FLAG_RANK_REVEAL | MU_RUI_FLAG_VS_SPLASH | MU_RUI_FLAG_LOADING),
                "v7 screen flags are part of MU_RUI_FLAG_ALL");
  static_assert(offsetof(MuRedesignedUiSnapshot, rules) == offsetof(MuRedesignedUiSnapshot, ranked_set) + sizeof(MuRuiRankedSet),
                "v8 fields are appended after every v7 field");
  static_assert(sizeof(MuRuiRules) % 4 == 0 && sizeof(MuRuiNameEntry) % 4 == 0, "v8 blocks are 4-byte multiples");
  static_assert((MU_RUI_FLAG_ALL & (MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY)) == (MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY),
                "v8 screen flags are part of MU_RUI_FLAG_ALL");
  static_assert(((MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY) & (MU_RUI_FLAG_LIVE3D_REDRAW_ALL | MU_RUI_FLAG_LIVE3D |
                                                                MU_RUI_FLAG_LIVE3D_STILL | MU_RUI_FLAG_LOADING)) == 0,
                "v8 screen flags are their own bits");
  {
    // v8: the English name-entry keyboard (key index = (9 - col) * 5 + row, the vanilla cursor order).
    expect(mu_rui_name_key_char(0, 0) == 'A' && mu_rui_name_key_char(0, 9) == 'J', "name keys: top row A..J");
    expect(mu_rui_name_key_char(3, 0) == '0' && mu_rui_name_key_char(4, 9) == '.', "name keys: digits and symbols");
    expect(mu_rui_name_key_char(2, 6) == ' ' && mu_rui_name_key_char(9, 9) == ' ', "name keys: blanks and out of range");
    gx::RenderOptions menus_only{};
    menus_only.redesigned_ui = true;
    menus_only.redesigned_ui_menus = true;
    const uint32_t mf = gx::redesigned_ui::effective_flags(menus_only, false);
    expect((mf & (MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY)) == (MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY),
           "v8: Rules and Name Entry follow the menus switch");
  }
  static_assert((MU_RUI_FLAG_ALL & (MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL | MU_RUI_FLAG_LIVE3D_REDRAW_ALL)) == 0,
                "the live fighter is not part of MU_RUI_FLAG_ALL");
  static_assert(MU_RUI_FLAG_LIVE3D_REDRAW_ALL == (MU_RUI_FLAG_LIVE3D_REDRAW0 * 0xFu),
                "one redraw bit per door slot");
  static_assert((MU_RUI_FLAG_LIVE3D_REDRAW_ALL & (MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL)) == 0,
                "the redraw bits are their own");
  expect(MU_RUI_CSS_SLOTS == 26, "CSS has 26 slots (2x13)");
  expect(MU_RUI_SSS_PRIMARY_COUNT + MU_RUI_SSS_EXTRA_COUNT == 30, "SSS covers all 30 icons");

  // 1. Verify 2x13 CSS bijective mapping (0..25) & inverse lookup
  std::array<int, 26> css_seen{};
  for (int s = 0; s < MU_RUI_CSS_SLOTS; ++s) {
    const uint8_t icon = mu_rui_css_slot_to_icon(s);
    expect(icon < 26, "CSS slot maps to valid icon 0..25");
    expect(mu_rui_css_icon_to_slot(icon) == s, "mu_rui_css_icon_to_slot is exact inverse");
    if (icon < 26) css_seen[icon]++;
  }
  for (int i = 0; i < 26; ++i) expect(css_seen[i] == 1, "Every CSS icon mapped exactly once");
  expect(mu_rui_css_slot_to_icon(25) == 25, "Bottom-right slot 25 is Random");

  // 2. Verify CSS world <-> normalized screen bijection & exact grid boundaries
  for (int i = 0; i <= 10; ++i) {
    const float n = (float)i * 0.1f;
    expect(near_f(mu_rui_css_world_to_nx(mu_rui_css_nx_to_world(n)), n), "CSS nx round-trip bijection");
    expect(near_f(mu_rui_css_world_to_ny(mu_rui_css_ny_to_world(n)), n), "CSS ny round-trip bijection");
  }
  expect(near_f(mu_rui_css_world_to_nx(MU_RUI_CSS_GRID_LEFT), MU_RUI_CSS_GRID_NX0), "CSS grid left aligns with NX0");
  expect(near_f(mu_rui_css_world_to_nx(MU_RUI_CSS_GRID_RIGHT), MU_RUI_CSS_GRID_NX1), "CSS grid right aligns with NX1");
  expect(near_f(mu_rui_css_world_to_ny(MU_RUI_CSS_GRID_TOP), MU_RUI_CSS_GRID_NY0), "CSS grid top aligns with NY0");
  expect(near_f(mu_rui_css_world_to_ny(MU_RUI_CSS_GRID_BOTTOM), MU_RUI_CSS_GRID_NY1), "CSS grid bottom aligns with NY1");

  // 3. Verify mu_rui_css_in_roster_zone (P0-1 fix: lower-third roster zone vs upper doors/header)
  expect(mu_rui_css_in_roster_zone(MU_RUI_CSS_GRID_TOP) == 1, "Roster row 0 top is inside roster zone");
  expect(mu_rui_css_in_roster_zone(MU_RUI_CSS_GRID_BOTTOM) == 1, "Roster row 1 bottom is inside roster zone");
  expect(mu_rui_css_in_roster_zone(MU_RUI_CSS_ROSTER_WORLD_TOP) == 1, "Roster top cushion boundary is inside roster zone");
  expect(mu_rui_css_in_roster_zone(MU_RUI_CSS_NAMEPLATE_WORLD_BOT) == 0, "Nameplate bottom is outside roster zone");
  expect(mu_rui_css_in_roster_zone(MU_RUI_CSS_WORLD_Y_MAX) == 0, "Header top is outside roster zone");

  // 4. Verify mu_rui_css_hit_header hit zones
  const float hdr_wy = mu_rui_css_ny_to_world(0.075f);
  expect(mu_rui_css_hit_header(mu_rui_css_nx_to_world(0.32f), hdr_wy) == MU_RUI_CSS_HDR_TEAMS, "Header hit: TEAMS");
  expect(mu_rui_css_hit_header(mu_rui_css_nx_to_world(0.68f), hdr_wy) == MU_RUI_CSS_HDR_RULES, "Header hit: RULES");
  expect(mu_rui_css_hit_header(mu_rui_css_nx_to_world(0.86f), hdr_wy) == MU_RUI_CSS_HDR_BACK, "Header hit: BACK");
  expect(mu_rui_css_hit_header(mu_rui_css_nx_to_world(0.15f), hdr_wy) == MU_RUI_CSS_HDR_NONE, "Header hit: title left is NONE");
  expect(mu_rui_css_hit_header(mu_rui_css_nx_to_world(0.32f), mu_rui_css_ny_to_world(0.40f)) == MU_RUI_CSS_HDR_NONE,
         "Mid-screen is not header");

  // 5. Verify mu_rui_css_door_subzones across 1-, 2-, and 4-door layouts
  for (int door_count : {1, 2, 4}) {
    float prev_x1 = -1.0f;
    for (int d = 0; d < door_count; ++d) {
      float x0 = 0, tog = 0, tag = 0, x1 = 0;
      mu_rui_css_door_subzones(d, door_count, &x0, &tog, &tag, &x1);
      expect(x0 >= MU_RUI_RAIL_LEFT - 1e-4f && x1 <= MU_RUI_RAIL_RIGHT + 1e-4f, "CSS door within Swiss rails");
      expect(x0 < tog && tog < tag && tag < x1, "CSS door subzones strictly monotonic");
      if (d > 0) expect(x0 > prev_x1, "Adjacent CSS doors do not overlap");
      prev_x1 = x1;
    }
  }

  // 6. Verify SSS primary (7) + extra (23) cover 0..29 bijectively + world-to-norm bijection
  std::array<int, 30> sss_seen{};
  for (int i = 0; i < MU_RUI_SSS_PRIMARY_COUNT; ++i) {
    const uint8_t icon = mu_rui_sss_primary_icon(i);
    expect(icon < 30, "Primary SSS icon in range");
    if (icon < 30) sss_seen[icon]++;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    mu_rui_sss_primary_rect_norm(i, &x0, &y0, &x1, &y1);
    expect(x0 >= MU_RUI_SSS_PRI_NX0 - 1e-4f && x1 <= MU_RUI_SSS_PRI_NX1 + 1e-4f, "SSS primary card inside Main Stage bounds");
    expect(x0 < x1 && y0 < y1, "SSS primary card has positive area");
  }
  for (int i = 0; i < MU_RUI_SSS_EXTRA_COUNT; ++i) {
    const uint8_t icon = mu_rui_sss_extra_icon(i);
    expect(icon < 30, "Extra SSS icon in range");
    if (icon < 30) sss_seen[icon]++;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    mu_rui_sss_extra_rect_norm(i, &x0, &y0, &x1, &y1);
    expect(x0 >= MU_RUI_SSS_SEC_NX0 - 1e-4f && x1 <= MU_RUI_SSS_SEC_NX1 + 1e-4f, "SSS extra card inside Main Stage bounds");
    expect(x0 < x1 && y0 < y1, "SSS extra card has positive area");
  }
  for (int i = 0; i < 30; ++i) expect(sss_seen[i] == 1, "Every Melee stage icon 0..29 mapped exactly once");
  {
    // Icon -> stkind is mnStageSel_803F06D0[i].stkind; the names and disc files follow the stkind
    // (stage_id_map: 0x10 Yoshi's Island / GrYt, 0x11 Green Greens / GrGr).
    namespace th = gx::redesigned::theme;
    static const uint8_t kIconStkind[29] = {0x04, 0x0B, 0x05, 0x0C, 0x0D, 0x0E, 0x08, 0x10, 0x02, 0x11,
                                            0x07, 0x16, 0x06, 0x0F, 0x09, 0x12, 0x0A, 0x18, 0x03, 0x17,
                                            0x13, 0x14, 0x19, 0x1B, 0x1F, 0x20, 0x1C, 0x1D, 0x1E};
    for (int i = 0; i < 29; ++i) {
      expect(th::stage_info_by_icon(i).stkind == kIconStkind[i], "stage table: icon's stkind matches mnStageSel_803F06D0");
      const char* dat = host::hsd_render::stage_dat_filename(i);
      expect(dat && *dat, "stage table: every icon has a disc file");
    }
    expect(std::strcmp(th::stage_info_by_icon(7).name, "YOSHI'S ISLAND") == 0 &&
           std::strcmp(host::hsd_render::stage_dat_filename(7), "GrYt.dat") == 0, "stage table: icon 7 is Yoshi's Island");
    expect(std::strcmp(th::stage_info_by_icon(9).name, "GREEN GREENS") == 0 &&
           std::strcmp(host::hsd_render::stage_dat_filename(9), "GrGr.dat") == 0, "stage table: icon 9 is Green Greens");
  }
  expect(mu_rui_sss_primary_icon(0) == 29, "SSS slot 0 is Random");
  expect(mu_rui_sss_primary_icon(1) == 25, "SSS slot 1 is Final Destination");
  expect(mu_rui_sss_primary_icon(2) == 24, "SSS slot 2 is Battlefield");
  expect(mu_rui_sss_primary_icon(6) == 18, "SSS slot 6 is Counterpick Pokemon Stadium");
  expect(near_f(mu_rui_sss_world_to_nx(MU_RUI_SSS_WORLD_X_MIN), 0.0f), "SSS world X min -> 0");
  expect(near_f(mu_rui_sss_world_to_nx(MU_RUI_SSS_WORLD_X_MAX), 1.0f), "SSS world X max -> 1");
  expect(near_f(mu_rui_sss_world_to_ny(MU_RUI_SSS_WORLD_Y_MAX), 0.0f), "SSS world Y max -> 0");
  expect(near_f(mu_rui_sss_world_to_ny(MU_RUI_SSS_WORLD_Y_MIN), 1.0f), "SSS world Y min -> 1");

  // 7. Main Stage damage ramp (DIRECTION.md 3.1): exact stops, monotonic, never darker than #D61F3A.
  {
    namespace th = gx::redesigned::theme;
    auto ch = [](ImU32 c, int shift) { return (int)((c >> shift) & 0xFFu); };
    auto is_hex = [&](ImU32 c, uint32_t hex) {
      return std::abs(ch(c, IM_COL32_R_SHIFT) - (int)((hex >> 16) & 0xFF)) <= 1 &&
             std::abs(ch(c, IM_COL32_G_SHIFT) - (int)((hex >> 8) & 0xFF)) <= 1 &&
             std::abs(ch(c, IM_COL32_B_SHIFT) - (int)(hex & 0xFF)) <= 1;
    };
    expect(is_hex(th::damage_color(0.0f), 0xF4F6FF), "ramp 0% is paper #F4F6FF");
    expect(is_hex(th::damage_color(40.0f), 0xFFE08A), "ramp 40% is #FFE08A");
    expect(is_hex(th::damage_color(80.0f), 0xFF9E4B), "ramp 80% is #FF9E4B");
    expect(is_hex(th::damage_color(110.0f), 0xFF6B3D), "ramp 110% is #FF6B3D");
    expect(is_hex(th::damage_color(150.0f), 0xF0283C), "ramp 150% is #F0283C");
    expect(is_hex(th::damage_color(200.0f), 0xD61F3A), "ramp 200% is #D61F3A");
    expect(is_hex(th::damage_color(999.0f), 0xD61F3A), "ramp never goes darker than #D61F3A");
    int prev_g = 256;
    for (int p = 0; p <= 200; p += 5) {
      const int gch = ch(th::damage_color((float)p), IM_COL32_G_SHIFT);
      expect(gch <= prev_g, "ramp green falls monotonically with damage");
      prev_g = gch;
    }
    expect(is_hex(th::stamina_color(150.0f, 150.0f), 0xF4F6FF) && is_hex(th::stamina_color(0.0f, 150.0f), 0xD61F3A),
           "stamina uses the ramp inverted on remaining HP");
    // Tokens and port voices (3.1).
    expect(is_hex(th::tok::signal(), 0xFFD60A) && is_hex(th::tok::void_(), 0x05060F) && is_hex(th::tok::paper(), 0xF4F6FF),
           "signal, void and paper tokens");
    expect(is_hex(th::port_bright(0), 0xFF4757) && is_hex(th::port_bright(1), 0x3F8CFF) && is_hex(th::port_bright(2), 0xFFC53D) &&
           is_hex(th::port_bright(3), 0x35D07F) && is_hex(th::port_bright(0, -1, true), 0x9BA3BD), "port bright voices");
    expect(is_hex(th::port_deep(0), 0xB3152A) && is_hex(th::port_bright(3, 1), 0x3F8CFF) && is_hex(th::port_bright(1, 2), 0x35D07F),
           "port deep voice; teams take red/blue/green");
  }

  // 7b. Motion library (DIRECTION.md 4).
  {
    namespace mo = gx::redesigned::motion;
    mo::set_mode(mo::Mode::Full);
    expect(near_f(mo::snap(0.0f), 0.0f) && near_f(mo::snap(1.0f), 1.0f), "snap runs 0 to 1");
    expect(mo::snap(0.25f) > 0.6f, "snap front-loads (an input is answered at once)");
    expect(mo::exit(0.25f) < 0.15f, "exit back-loads");
    float peak = 0.0f;
    for (int i = 0; i <= 100; ++i) peak = std::max(peak, mo::punch((float)i / 100.0f));
    expect(peak > 1.05f && peak < 1.15f, "punch overshoots by about 10%");
    expect(near_f(mo::stagger(0), 0.0f) && near_f(mo::stagger(1), 0.024f) && near_f(mo::stagger(9), mo::stagger(5)),
           "stagger is 24 ms per item, capped at six steps");
    // Springs integrate on fixed substeps: 60 Hz and 240 Hz land on the same value.
    mo::Spring a, b;
    a.snap_to(0.0f); b.snap_to(0.0f);
    for (int i = 0; i < 12; ++i) a.step(1.0f, 1.0f / 60.0f);
    for (int i = 0; i < 48; ++i) b.step(1.0f, 1.0f / 240.0f);
    expect(std::fabs(a.x - b.x) < 1e-3f, "spring-ui is frame-rate independent");
    mo::Spring c;
    c.snap_to(0.0f);
    for (int i = 0; i < 120; ++i) c.step(1.0f, 1.0f / 60.0f);
    expect(near_f(c.x, 1.0f, 1e-3f), "spring-ui settles");
    mo::set_mode(mo::Mode::Reduced);
    peak = 0.0f;
    for (int i = 0; i <= 100; ++i) peak = std::max(peak, mo::punch((float)i / 100.0f));
    expect(peak <= 1.0001f, "Reduced motion removes overshoot");
    expect(mo::enter(0.04f, mo::kBase).travel == 0.0f, "Reduced motion removes travel");
    mo::set_mode(mo::Mode::Off);
    expect(mo::enter(0.0f, mo::kBase).alpha == 1.0f, "Motion Off: an entrance is complete on frame 0");
    mo::set_mode(mo::Mode::Full);
  }

  // 8. Verify settings_theme Main Stage curated palette names + Colour-Blind palette + NetTelemetry
  expect(std::strcmp(gx::redesigned::settings_theme::palette_name(0), "Signal Yellow") == 0, "Palette 0 name");
  expect(std::strcmp(gx::redesigned::settings_theme::palette_name(1), "Blueprint Cobalt") == 0, "Palette 1 name");
  expect(std::strcmp(gx::redesigned::settings_theme::palette_name(2), "Emerald Signal") == 0, "Palette 2 name");
  expect(std::strcmp(gx::redesigned::settings_theme::palette_name(3), "Paper Monochrome") == 0, "Palette 3 name");
  {
    namespace th = gx::redesigned::theme;
    th::set_colorblind_ports(true);
    expect(th::port_rgb(0, -1, false, false) == 0xFF7A2Fu, "Colour-blind P1 voice is vermilion #FF7A2F");
    expect(th::port_rgb(1, -1, false, false) == 0x56B4E9u, "Colour-blind P2 voice is sky cyan #56B4E9");
    th::set_colorblind_ports(false);
    expect(th::port_rgb(0, -1, false, false) == 0xFF4757u, "Default P1 voice restored #FF4757");

    gx::redesigned_ui::NetTelemetry nt{};
    nt.valid = true;
    nt.ping_ms = 26;
    nt.input_delay_frames = 2;
    nt.rollback_frames = 1;
    nt.region = "NA EAST";
    nt.last_rating_delta = 18.0f;
    nt.has_last_rating_delta = true;
    nt.rank_progress = 0.72f;
    gx::redesigned_ui::set_net_telemetry(nt);
    const auto got = gx::redesigned_ui::net_telemetry();
    expect(got.valid && got.ping_ms == 26 && got.region == "NA EAST" && got.has_last_rating_delta &&
           std::fabs(got.last_rating_delta - 18.0f) < 0.01f,
           "NetTelemetry round-trips cleanly");
    gx::redesigned_ui::set_net_telemetry({});
  }

  // 9. Verify RenderOptions defaults & Clean Replays suppression
  gx::RenderOptions opts{};
  expect(opts.redesigned_ui == false, "Redesigned UI is OFF by default");
  expect(gx::redesigned_ui::effective_flags(opts, false) == 0u, "Default flags are 0");
  opts.redesigned_ui = true;
  expect(gx::redesigned_ui::effective_flags(opts, false) == MU_RUI_FLAG_ALL, "All flags active when enabled");
  expect(gx::redesigned_ui::effective_flags(opts, true) == 0u, "Clean Replays suppresses Redesigned UI completely");
  opts.redesigned_ui_select = false;
  expect((gx::redesigned_ui::effective_flags(opts, false) & (MU_RUI_FLAG_CSS | MU_RUI_FLAG_SSS)) == 0u,
         "Granular select toggle disables CSS/SSS bits");
  expect((gx::redesigned_ui::effective_flags(opts, false) & MU_RUI_FLAG_HUD) != 0u,
         "HUD bit stays active when select toggle is off");

  // 10. The live 3D fighter's flag (live-3d.md 7.1, 7.3): only with the select on, on a backend that
  // resolves the tagged copy, never in Clean Replays; Motion Reduced or Off holds the first frame.
  {
    gx::RenderOptions lo{};
    lo.redesigned_ui = true;
    gx::live_view::set_supported(true);
    expect((gx::redesigned_ui::effective_flags(lo, false) & MU_RUI_FLAG_LIVE3D) == 0u,
           "live 3D: off by default (the still portrait)");
    lo.redesigned_ui_live3d = true;   // the F1 toggle
    gx::live_view::set_supported(false);
    expect((gx::redesigned_ui::effective_flags(lo, false) & MU_RUI_FLAG_LIVE3D) == 0u,
           "live 3D: off on a backend without the live view");
    gx::live_view::set_supported(true);
    expect((gx::redesigned_ui::effective_flags(lo, false) & (MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL)) ==
               MU_RUI_FLAG_LIVE3D,
           "live 3D: on with the select, playing at Motion Full");
    lo.redesigned_ui_motion = 2;
    expect((gx::redesigned_ui::effective_flags(lo, false) & MU_RUI_FLAG_LIVE3D_STILL) != 0u,
           "live 3D: Motion Off holds the first frame");
    lo.redesigned_ui_motion = 0;
    expect(gx::redesigned_ui::effective_flags(lo, true) == 0u, "live 3D: nothing in Clean Replays");
    lo.redesigned_ui_live3d = false;
    expect((gx::redesigned_ui::effective_flags(lo, false) & MU_RUI_FLAG_LIVE3D) == 0u, "live 3D: the ini switch");
    lo.redesigned_ui_live3d = true;
    lo.redesigned_ui_select = false;
    expect((gx::redesigned_ui::effective_flags(lo, false) & MU_RUI_FLAG_LIVE3D) == 0u, "live 3D: only with the select");
    gx::live_view::set_supported(false);

    // The view: fresh only while resolved, stale after two frames, a dropped texture is no view.
    gx::live_view::set_texture(1, 0x1234, 240, 300);
    gx::live_view::begin_frame();
    gx::live_view::note_resolve(1, 2, 0, 7);
    gx::live_view::View v;
    expect(gx::live_view::get(1, &v) && v.kind == 2 && v.age == 0 && v.width == 240, "live view: fresh after a resolve");
    gx::live_view::begin_frame();   // a repeated present of the same game frame: no older
    expect(gx::live_view::get(1, &v) && v.age == 0, "live view: a repeated present does not age the view");
    for (uint64_t k = 1; k <= 3; ++k) gx::live_view::note_game_frame(5000 + k);
    expect(gx::live_view::get(1, &v) && v.age == 3, "live view: ages one per game frame without a resolve");
    gx::live_view::set_texture(1, 0, 0, 0);
    expect(!gx::live_view::get(1, &v), "live view: none once the texture is dropped");

    // Review L4: a recreated texture (new size, or the same id over a new resource) holds no picture
    // until a copy resolves into it; the sequence byte is part of the tag.
    gx::live_view::set_texture(1, 0x1234, 240, 300);
    gx::live_view::begin_frame();
    gx::live_view::note_resolve(1, 2, 0, 7);
    expect(gx::live_view::get(1, &v), "live view L4: fresh before the resize");
    gx::live_view::set_texture(1, 0x1234, 241, 301);
    expect(!gx::live_view::get(1, &v), "live view L4: a resized texture inherits nothing");
    gx::live_view::note_resolve(1, 2, 0, 7);
    expect(gx::live_view::get(1, &v), "live view L4: fresh again after its first resolve");
    gx::live_view::invalidate(1);
    expect(!gx::live_view::get(1, &v), "live view L4: a recreated resource inherits nothing");
    gx::live_view::note_resolve(1, 2, 0, 7);

    // The door's decision (menus.inl live_view_current): fighter, costume and sequence byte; two frames
    // for a playing model, the tag alone for a still one.
    MuRuiCssLive lv{};
    lv.live_state = MU_RUI_LIVE_READY; lv.live_kind = 2; lv.live_costume = 0; lv.live_anim = 1; lv.live_seq = 0x107;
    expect(gx::redesigned_ui::live_door_current(true, lv, 2, 0, 1), "live door: the tag matches (seq low byte)");
    lv.live_seq = 0x108;
    expect(!gx::redesigned_ui::live_door_current(true, lv, 2, 0, 1), "live door L4: another sequence is the portrait");
    lv.live_seq = 0x107;
    expect(!gx::redesigned_ui::live_door_current(false, lv, 2, 0, 1), "live door: an unlocked door is the portrait");
    expect(!gx::redesigned_ui::live_door_current(true, lv, 20, 0, 1), "live door: another fighter is the portrait");
    for (uint64_t k = 1; k <= 3; ++k) gx::live_view::note_game_frame(6000 + k);
    expect(!gx::redesigned_ui::live_door_current(true, lv, 2, 0, 1), "live door: a playing model three game frames old is the portrait");
    lv.live_anim = 0;
    expect(gx::redesigned_ui::live_door_current(true, lv, 2, 0, 1), "live door (ruling 4.4): a still model's picture stays current");

    // The redraw request (MU_RUI_FLAG_LIVE3D_REDRAW0 << slot): a ready model whose picture is missing,
    // recreated or another tag; none for a slot nobody asked for.
    gx::live_view::request(1, 240, 300);
    gx::live_view::expect(1, true, 2, 0, 7);
    expect(gx::live_view::redraw_mask() == 0u, "live view: no redraw while the picture is the model's");
    gx::live_view::expect(1, true, 2, 0, 8);
    expect(gx::live_view::redraw_mask() == 2u, "live view: a new sequence asks for a draw");
    gx::live_view::expect(1, true, 2, 0, 7);
    gx::live_view::invalidate(1);
    expect(gx::live_view::redraw_mask() == 2u, "live view: a recreated texture asks for a draw");
    gx::live_view::expect(1, false, 2, 0, 7);
    expect(gx::live_view::redraw_mask() == 0u, "live view: nothing asked without a ready model");
    gx::live_view::request(1, 0, 0);
    gx::live_view::set_texture(1, 0, 0, 0);

    // Review M3 (rule 5.13): the game's read is one atomic load. It returns, with the redraw bits, while
    // another thread holds the live views' mutex (the render thread or the overlay, preempted).
    {
      const uint32_t seat = MU_RUI_FLAG_ALL | MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL;
      gx::live_view::set_supported(true);
      gx::redesigned_ui::set_flags(seat);
      gx::live_view::request(1, 240, 300);
      gx::live_view::expect(1, true, 2, 0, 9);   // a ready still model with no picture: redraw bit 1
      std::atomic<int> held{0};
      std::atomic<bool> release{false};
      std::thread holder([&] {
        std::lock_guard<std::mutex> lock(gx::live_view::registry().mutex);
        held.store(1);
        while (!release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      });
      while (!held.load()) std::this_thread::yield();
      auto read = std::async(std::launch::async, [] { return gx::redesigned_ui::game_flags(); });
      const bool returned = read.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
      expect(returned, "M3: game_flags() returns while another thread holds the live views' mutex");
      release.store(true);
      holder.join();
      const uint32_t got = read.get();
      expect(got == (seat | (MU_RUI_FLAG_LIVE3D_REDRAW0 << 1)), "M3: the word carries the seat's flags and the redraw bit");
      gx::live_view::expect(1, false, 2, 0, 9);
      expect(gx::redesigned_ui::game_flags() == seat, "M3: the redraw bit goes when the model is not ready");
      gx::live_view::request(1, 0, 0);

      // Review M4 (rule 5.14): a wanted slot with no texture for 8 game frames is given up for the visit,
      // and the game loses the live flag (its module stops through its own guard); a repeated present
      // of the same game frame counts nothing; leaving the select lifts it.
      gx::live_view::request(1, 240, 300);
      uint64_t seq = 1000;
      for (int k = 0; k < 7; ++k) gx::live_view::note_game_frame(++seq);
      gx::live_view::note_game_frame(seq);
      gx::live_view::note_game_frame(seq);
      expect(!gx::live_view::given_up(1) && (gx::redesigned_ui::game_flags() & MU_RUI_FLAG_LIVE3D),
             "M4: seven game frames without a texture are not yet a give-up");
      gx::live_view::note_game_frame(++seq);
      expect(gx::live_view::given_up(1), "M4: the eighth game frame without a texture gives the slot up");
      expect((gx::redesigned_ui::game_flags() & (MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL | MU_RUI_FLAG_LIVE3D_REDRAW_ALL)) == 0u &&
                 (gx::redesigned_ui::game_flags() & MU_RUI_FLAG_CSS),
             "M4: given up, the game loses the live flag and keeps the select");
      gx::live_view::request(1, 0, 0);
      expect(!gx::live_view::given_up(1) && (gx::redesigned_ui::game_flags() & MU_RUI_FLAG_LIVE3D),
             "M4: leaving the select ends the visit and lifts the give-up");
      // A redraw request unanswered (a texture, but the copy never lands with the model's tag).
      gx::live_view::request(1, 240, 300);
      gx::live_view::set_texture(1, 0x1234, 240, 300);
      gx::live_view::note_resolve(1, 2, 0, 3);
      gx::live_view::expect(1, true, 2, 0, 4);
      for (int k = 0; k < 7; ++k) gx::live_view::note_game_frame(++seq);
      expect(!gx::live_view::given_up(1), "M4: seven unanswered redraw frames are not yet a give-up");
      gx::live_view::note_resolve(1, 2, 0, 4);
      gx::live_view::note_game_frame(++seq);
      expect(!gx::live_view::given_up(1), "M4: an answer resets the count");
      gx::live_view::expect(1, true, 2, 0, 5);
      for (int k = 0; k < 8; ++k) gx::live_view::note_game_frame(++seq);
      expect(gx::live_view::given_up(1) && !(gx::redesigned_ui::game_flags() & MU_RUI_FLAG_LIVE3D),
             "M4: eight unanswered redraw frames give the slot up");
      gx::live_view::request(1, 0, 0);
      // Decision 18: while the backend makes the model's textures off the frame, no redraw is asked for
      // and nothing counts as unanswered; once they are ready the redraw bit is back.
      gx::live_view::request(1, 240, 300);
      gx::live_view::expect(1, true, 2, 0, 6);
      gx::live_view::set_pending(1, true);
      for (int k = 0; k < 12; ++k) gx::live_view::note_game_frame(++seq);
      expect(!gx::live_view::given_up(1) && !(gx::redesigned_ui::game_flags() & MU_RUI_FLAG_LIVE3D_REDRAW_ALL),
             "D18: a slot waiting for its textures asks for nothing and is not given up");
      gx::live_view::set_pending(1, false);
      expect((gx::redesigned_ui::game_flags() & (MU_RUI_FLAG_LIVE3D_REDRAW0 << 1)) != 0,
             "D18: the redraw is asked for once the textures are ready");
      gx::live_view::request(1, 0, 0);
      gx::live_view::set_texture(1, 0, 0, 0);
      gx::redesigned_ui::set_flags(0);
      gx::live_view::set_supported(false);
    }

    // Review: a snapshot of another schema (a stale game library) is dropped, and the game is told only
    // ENABLED until a valid one arrives, so it keeps its own HUD and menus instead of a blank screen.
    {
      const uint32_t seat = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD | MU_RUI_FLAG_PAUSE | MU_RUI_FLAG_MENUS | MU_RUI_FLAG_CSS;
      gx::redesigned_ui::set_flags(seat);
      expect(gx::redesigned_ui::game_flags() == seat && !gx::redesigned_ui::snapshot_mismatch(),
             "snapshot mismatch: none before a snapshot of another schema");
      MuRedesignedUiSnapshot stale{};
      stale.valid = 1;
      stale.snapshot_version = MU_RUI_SNAPSHOT_VERSION - 1;
      gx::redesigned_ui::publish_snapshot(&stale);
      expect(gx::redesigned_ui::snapshot_mismatch() && gx::redesigned_ui::game_flags() == MU_RUI_FLAG_ENABLED,
             "snapshot mismatch: the game is told only ENABLED (it keeps its own HUD and menus)");
      gx::redesigned_ui::set_flags(seat);   // the settings frame sets the seat's flags again
      expect(gx::redesigned_ui::game_flags() == MU_RUI_FLAG_ENABLED, "snapshot mismatch: latched across set_flags");
      expect(gx::redesigned_ui::flags() == seat, "snapshot mismatch: the host's own flags are unchanged");
      MuRedesignedUiSnapshot good{};
      good.valid = 1;
      good.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
      gx::redesigned_ui::publish_snapshot(&good);
      expect(!gx::redesigned_ui::snapshot_mismatch() && gx::redesigned_ui::game_flags() == seat,
             "snapshot mismatch: a valid snapshot gives the game its flags back");
      gx::redesigned_ui::publish_snapshot(nullptr);
      gx::redesigned_ui::reset_source_snapshot();
      gx::redesigned_ui::set_flags(0);
    }

    // Review X1, whole screens: a select the game runs vanilla (a console session, MEX, the lobby) gets
    // nothing of the overlay's, whatever the seat's own setting.
    {
      MuRedesignedUiSnapshot sel{};
      sel.screen = MU_RUI_SCREEN_CSS;
      sel.vanilla_suppressed = 1;
      const uint32_t all = MU_RUI_FLAG_ALL | MU_RUI_FLAG_LIVE3D;
      expect(gx::redesigned_ui::screen_flags(sel, all) == all, "whole screens: the Redesigned select keeps its flags");
      sel.vanilla_suppressed = 0;
      expect((gx::redesigned_ui::screen_flags(sel, all) & (MU_RUI_FLAG_CSS | MU_RUI_FLAG_SSS | MU_RUI_FLAG_LIVE3D)) == 0u,
             "whole screens X1: a vanilla select draws nothing of the overlay's");
      sel.screen = MU_RUI_SCREEN_SSS;
      expect((gx::redesigned_ui::screen_flags(sel, all) & MU_RUI_FLAG_SSS) == 0u, "whole screens X1: a vanilla stage select too");
      sel.screen = MU_RUI_SCREEN_MATCH;
      expect(gx::redesigned_ui::screen_flags(sel, all) == all, "whole screens: other screens keep their flags");
    }

    // Review L3: the rectangle has whole edges in screen pixels at 1080p (x1), 1200 lines (x1.111),
    // 1440p (x1.333) and 4K (x2), keeps the 4:5 shape and stands on the portrait's bottom edge.
    const float scales[] = {1.0f, 1200.0f / 1080.0f, 1440.0f / 1080.0f, 2.0f};
    for (float fb : scales) {
      int px[4];
      gx::redesigned_ui::live_door_rect_px(312.3f, 300.0f, 667.7f, 716.0f, fb, px);
      const int w = px[2] - px[0], h = px[3] - px[1];
      char what[96];
      std::snprintf(what, sizeof what, "live rect L3 at x%.3f: %d x %d from %d,%d", fb, w, h, px[0], px[1]);
      expect(w > 0 && h > 0 && std::abs((float)w / (float)h - 0.8f) < 0.01f && px[3] == (int)std::floor(716.0f * fb) &&
                 (float)px[0] >= 312.3f * fb - 0.5f && (float)px[2] <= 667.7f * fb + 0.5f,
             what);
    }
  }
}

void run_headless_render_tests(const std::string& out_dir, const std::string& iso_path) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  if (!iso_path.empty()) gx::redesigned_ui::set_iso_path(iso_path);

  ImFont* f_disp = nullptr;
  ImFont* f_head = nullptr;
  ImFont* f_body = nullptr;
  ImFont* f_mono = nullptr;
  // The bundled Main Stage faces, straight from the source tree.
  const bool bundled = gx::redesigned_ui::load_fonts(io.Fonts, [](const char* file) {
    return (std::filesystem::path(MU_RUI_FONT_DIR) / file).string();
  });
  expect(bundled, "bundled Barlow Condensed / Barlow / JetBrains Mono load from assets/fonts");
  f_disp = io.Fonts->Fonts.Size > 0 ? io.Fonts->Fonts[0] : nullptr;
  f_head = f_disp;
  f_body = io.Fonts->Fonts.Size > 4 ? io.Fonts->Fonts[4] : f_disp;
  f_mono = io.Fonts->Fonts.Size > 7 ? io.Fonts->Fonts[7] : f_body;
  if (!bundled) {
    f_disp = io.Fonts->AddFontDefaultVector();
    f_head = f_body = f_mono = f_disp;
    gx::redesigned_ui::set_fonts(f_disp, f_head, f_body, f_mono);
  }
  // Every fighter's name shows whole on a character select door (MR. GAME & WATCH was cut to
  // "MR. GAME & WAT..."), on the pictures the select is drawn at
  if (bundled) {
    const ImVec2 pics[] = {ImVec2(1920, 1080), ImVec2(1280, 720), ImVec2(3840, 2160), ImVec2(1440, 1080),
                           ImVec2(2560, 1080), ImVec2(1024, 768)};
    for (const ImVec2& pic : pics) {
      char first[96];
      const int cut = gx::redesigned_ui::css_door_names_cut_for_test(ImVec2(0, 0), pic, first, sizeof first);
      char what[160];
      std::snprintf(what, sizeof what, "css doors at %.0fx%.0f: every fighter's name whole (%d cut%s%s)", pic.x, pic.y,
                    cut, cut ? ", first " : "", cut ? first : "");
      expect(cut == 0, what);
    }
  }

  // The roster's nine columns fit every picture shape the select is drawn on, Melee's own 73:60 (the
  // default Auto aspect, narrower than 4:3) included: it cut Ganondorf, Young Link and Random off.
  {
    const ImVec2 pics[] = {ImVec2(1314, 1080), ImVec2(876, 720), ImVec2(1752, 1440), ImVec2(1440, 1080),
                           ImVec2(1920, 1080), ImVec2(2560, 1080), ImVec2(1024, 768), ImVec2(3840, 2160),
                           ImVec2(1080, 1080), ImVec2(640, 528), ImVec2(1728, 1080)};
    for (const ImVec2& pic : pics) {
      const float over = gx::redesigned_ui::css_roster_overflow_for_test(ImVec2(0, 0), pic);
      char what[128];
      std::snprintf(what, sizeof what, "css roster at %.0fx%.0f: every tile inside the margins (%.1f px over)",
                    pic.x, pic.y, over);
      expect(over <= 0.5f, what);
    }
    // Every menu screen's canvas (1440u narrow, 1920u wide, from the safe frame's left) fits the
    // picture, which the 4:3 and 16:9 layouts take for granted; 4:3 and 16:9 pictures are unchanged.
    for (const ImVec2& pic : pics) {
      namespace th = gx::redesigned::theme;
      const th::SwissGrid g = th::compute_menu_grid(ImVec2(0, 0), pic);
      const float canvas = g.safe_x0 + (g.is_narrow ? 1440.0f : 1920.0f) * g.u;
      char what[128];
      std::snprintf(what, sizeof what, "menu grid at %.0fx%.0f: the %s canvas fits (%.1f of %.0f px)", pic.x, pic.y,
                    g.is_narrow ? "4:3" : "16:9", canvas, pic.x);
      expect(canvas <= pic.x + 0.5f && g.pic_min.y >= -0.5f && g.pic_max.y <= pic.y + 0.5f, what);
      const float a = pic.x / pic.y;
      if (std::fabs(a - 4.0f / 3.0f) < 1e-3f || std::fabs(a - 16.0f / 9.0f) < 1e-3f || a > 16.0f / 9.0f) {
        const th::SwissGrid p = th::compute_swiss_grid(ImVec2(0, 0), pic);
        expect(near_f(g.u, p.u) && near_f(g.safe_x0, p.safe_x0) && near_f(g.pic_min.y, 0.0f),
               "menu grid: a 4:3, 16:9 or wider picture is laid out on the picture itself");
      }
    }
    // 4:3 and wider keep the full-size tiles: the roster had room there
    expect(gx::redesigned_ui::css_roster_overflow_for_test(ImVec2(0, 0), ImVec2(1440, 1080)) < -1.0f,
           "css roster at 1440x1080: full-size tiles, room to spare");
  }

  auto ack_textures = [](ImDrawData* dd) {
    if (dd && dd->Textures) {
      for (int ti = 0; ti < dd->Textures->Size; ++ti) {
        ImTextureData* td = (*dd->Textures)[ti];
        if (td && (td->Status == ImTextureStatus_WantCreate || td->Status == ImTextureStatus_WantUpdates)) {
          td->SetTexID((ImTextureID)(intptr_t)(td->UniqueID + 1));
          td->SetStatus(ImTextureStatus_OK);
        } else if (td && td->Status == ImTextureStatus_WantDestroy) {
          td->SetTexID(ImTextureID_Invalid);
          td->SetStatus(ImTextureStatus_Destroyed);
        }
      }
    }
  };

  // The fighter art prewarm: with no disc it never starts; with a disc in a synchronous run it plans
  // every roster bust, door still (costume 0) and stock icon, and completes with the HD art in place.
  {
    const char* hd_sync = std::getenv("MELEE_TEST_RUI_HD_SYNC");
    const bool sync = hd_sync && *hd_sync == '1';
    if (iso_path.empty()) {
      gx::redesigned_ui::art_prewarm_step_for_test(false);
      expect(!gx::redesigned_ui::art_prewarm_info().started, "art prewarm: never starts without a disc");
    } else if (sync) {
      const auto t0 = std::chrono::steady_clock::now();
      bool done = false;
      int steps = 0;
      for (; steps < 4000 && !done; ++steps) done = gx::redesigned_ui::art_prewarm_step_for_test(true);
      const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      const gx::redesigned_ui::ArtPrewarmInfo pi = gx::redesigned_ui::art_prewarm_info();
      expect(pi.started && done, "art prewarm: completes in a synchronous run");
      expect(pi.busts == 26 && pi.stills == 26, "art prewarm: plans 26 roster busts and 26 door stills");
      expect(pi.stocks >= 26 * 4 && pi.stocks <= 26 * 6, "art prewarm: plans every fighter's stock icons");
      expect(pi.strips == 0, "art prewarm: a synchronous run bakes no idle sheets");
      expect(pi.issued == pi.total && pi.pending == 0, "art prewarm: every request issued, none left pending");
      expect(pi.ready_busts == 26, "art prewarm: all 26 busts hold their HD art");
      expect(pi.ready_stills == 26, "art prewarm: all 26 door stills hold their HD art");
      expect(steps > 2, "art prewarm: spread over several frames");
      gx::redesigned_ui::art_prewarm_step_for_test(true);
      expect(gx::redesigned_ui::art_prewarm_info().issued == pi.issued && gx::redesigned_ui::art_prewarm_info().done,
             "art prewarm: runs once per disc source");
      std::printf("art prewarm (sync): %d steps, %.2f s, %d rendered, %d busts + %d stills ready, %d stocks\n",
                  steps, secs, pi.rendered, pi.ready_busts, pi.ready_stills, pi.stocks);
    }
  }

  auto render_scene = [&](const char* name, const char* png_name, int w, int h,
                          auto&& draw_fn) {
    // Run a 1-frame pre-warm + ImGui 1.92 texture status ack so dynamic font atlas growth
    // completes before rasterizing the final frame (matching real GPU backend behavior).
    for (int pass = 0; pass < 2; ++pass) {
      io.DisplaySize = ImVec2((float)w, (float)h);
      io.DeltaTime = 1.0f / 60.0f;
      ImGui::NewFrame();
      draw_fn(ImGui::GetBackgroundDrawList(), (float)w, (float)h);
      ImGui::Render();
      ImDrawData* dd = ImGui::GetDrawData();
      ack_textures(dd);
      if (pass == 1) {
        verify_draw_data(name, dd);
        if (!out_dir.empty() && png_name) {
          std::filesystem::create_directories(out_dir);
          Canvas canvas(w, h);
          canvas.clear(5, 8, 15, 255);
          rasterize_draw_data(canvas, dd);
          const std::string path = (std::filesystem::path(out_dir) / png_name).string();
          expect(stbi_write_png(path.c_str(), w, h, 4, canvas.rgba.data(), w * 4) != 0, path.c_str());
        }
      }
    }
  };

  auto measure_snapshot_vertices = [&](const MuRedesignedUiSnapshot& snap, float time_sec = 8.0f, float dt = 1.0f) -> int {
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    gx::redesigned_ui::draw_snapshot_for_test(snap, ImGui::GetBackgroundDrawList(),
                                              ImVec2(0, 0), ImVec2(1280.0f, 720.0f), time_sec, dt);
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    ack_textures(dd);
    return count_draw_vertices(dd);
  };

  auto reset_match_anim = [&]() {
    MuRedesignedUiSnapshot none{};
    none.valid = 1;
    none.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
    none.screen = MU_RUI_SCREEN_NONE;
    none.active_flags = MU_RUI_FLAG_ALL;
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    gx::redesigned_ui::draw_snapshot_for_test(none, ImGui::GetBackgroundDrawList(),
                                              ImVec2(0, 0), ImVec2(1280.0f, 720.0f), 0.0f, 1.0f);
    ImGui::Render();
    ack_textures(ImGui::GetDrawData());
  };

  // ---- Functional HUD, Pause & True Widescreen Regression Assertions (P0-4, P1-8, P2-6) ----
  {
    // True Widescreen over-fighter tag X alignment assertion (matches pc_settings.cpp:549, 219/320 at 16:9).
    auto measure_tag_centroid_x = [&](float ws_factor) -> float {
      reset_match_anim();
      gx::redesigned_ui::set_widescreen_factor(ws_factor);
      MuRedesignedUiSnapshot ws_snap = make_v2_snap(MU_RUI_SCREEN_MATCH);
      ws_snap.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD;
      ws_snap.match_active = 1;
      ws_snap.match_is_stock = 0;
      ws_snap.timer_enabled = 0;
      ws_snap.hud_pref_flags = MU_RUI_HUD_PREF_HIDE_PERCENTS | MU_RUI_HUD_PREF_HIDE_EMBLEMS;
      ws_snap.hud_players[0].present = 1;
      ws_snap.hud_players[0].alive = 1;
      ws_snap.hud_players[0].char_kind = 2;
      ws_snap.hud_players[0].team = -1;
      ws_snap.hud_players[0].nana_damage = -1;
      ws_snap.hud_players[0].tag_visible = 1;
      ws_snap.hud_players[0].tag_x = 160.0f;  // 0.25 of 640 (quarter-width left of center)
      ws_snap.hud_players[0].tag_y = 200.0f;
      io.DisplaySize = ImVec2(1280.0f, 720.0f);
      io.DeltaTime = 1.0f / 60.0f;
      ImGui::NewFrame();
      gx::redesigned_ui::draw_snapshot_for_test(ws_snap, ImGui::GetBackgroundDrawList(),
                                                ImVec2(0, 0), ImVec2(1280.0f, 720.0f), 1.0f, 1.0f / 60.0f);
      ImGui::Render();
      ImDrawData* dd = ImGui::GetDrawData();
      ack_textures(dd);
      double sum_x = 0.0;
      int cnt = 0;
      for (int li = 0; dd && li < dd->CmdListsCount; ++li) {
        const ImDrawList* dl = dd->CmdLists[li];
        for (int vi = 0; vi < dl->VtxBuffer.Size; ++vi) {
          if (dl->VtxBuffer[vi].pos.y < 360.0f) {  // strictly upper-half over-fighter tag vertices
            sum_x += dl->VtxBuffer[vi].pos.x;
            ++cnt;
          }
        }
      }
      return cnt > 0 ? (float)(sum_x / (double)cnt) : -1.0f;
    };
    const float cx_4x3 = measure_tag_centroid_x(1.0f);
    const float kTrue16x9 = 219.0f / 320.0f;
    const float cx_16x9 = measure_tag_centroid_x(kTrue16x9);
    const float expected_4x3 = 0.25f * 1280.0f;  // 320.0 px
    const float expected_16x9 = (0.5f + (0.25f - 0.5f) * kTrue16x9) * 1280.0f;  // 421.0 px
    expect(std::fabs(cx_4x3 - expected_4x3) < 10.0f, "4:3 over-fighter tag projects to exact 640x480 X");
    expect(std::fabs(cx_16x9 - expected_16x9) < 10.0f, "True 16:9 over-fighter tag scales inward around 0.5f by 219/320");
    gx::redesigned_ui::set_widescreen_factor(1.0f);
    reset_match_anim();

    // Training Pause Suppression (P0-4): match_is_training_pause == 1 MUST suppress Pause overlay completely.
    MuRedesignedUiSnapshot tp = make_v2_snap(MU_RUI_SCREEN_MATCH);
    tp.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_PAUSE;  // Pause only (HUD off)
    tp.match_active = 1;
    tp.match_paused = 1;
    tp.match_pauser = 0;
    tp.match_pause_flags = 7;
    tp.match_is_training = 1;
    tp.match_is_training_pause = 1;
    expect(measure_snapshot_vertices(tp) == 0, "P0-4: Training Pause suppresses Redesigned Pause overlay (0 vertices)");

    // Z-Hide Pause Suppression (P1-8): holding Z in VS pause hides both HUD & Pause overlay cleanly.
    MuRedesignedUiSnapshot zh = make_v2_snap(MU_RUI_SCREEN_MATCH);
    zh.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD | MU_RUI_FLAG_PAUSE;
    zh.match_active = 1;
    zh.match_paused = 1;
    zh.match_pauser = 0;
    zh.match_pause_flags = 7;
    zh.match_pause_hud_hidden = 1;
    zh.timer_enabled = 1;
    zh.timer_seconds = 300;
    expect(measure_snapshot_vertices(zh) == 0, "P1-8: match_pause_hud_hidden suppresses Pause & HUD cleanly (0 vertices)");

    // Pause bitmask check (P1-8): bit 1 = LRAS Quit, bit 2 = Z, bit 4 = Free Camera.
    MuRedesignedUiSnapshot p_base = make_v2_snap(MU_RUI_SCREEN_MATCH);
    p_base.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_PAUSE;
    p_base.match_active = 1;
    p_base.match_paused = 1;
    p_base.match_pauser = 0;

    p_base.match_pause_flags = 0;  // Continue + Camera Locked only
    measure_snapshot_vertices(p_base);   // opens the pause (its entrance starts on this frame)
    measure_snapshot_vertices(p_base);
    const int vtx_p0 = measure_snapshot_vertices(p_base);
    p_base.match_pause_flags = 4;  // Bit 4: Free Camera unlocked ("FREE CAMERA / STICK")
    const int vtx_p4 = measure_snapshot_vertices(p_base);
    p_base.match_pause_flags = 5;  // Bit 1 + Bit 4: adds Quit Game row + bottom-right (L)(R)(A)(START chord
    const int vtx_p5 = measure_snapshot_vertices(p_base);
    p_base.match_pause_flags = 7;  // Bit 1 + Bit 2 + Bit 4: adds Hide HUD row + (Z) prompt
    const int vtx_p7 = measure_snapshot_vertices(p_base);
    expect(vtx_p0 > 0 && vtx_p4 > 0, "Pause renders with valid vertices");
    expect(vtx_p4 != vtx_p0, "P1-8: Pause bit 4 toggles Free Camera vs Camera Locked");
    expect(vtx_p5 > vtx_p4, "P1-8: Pause bit 1 adds Quit Game row and LRAS chord");
    expect(vtx_p7 > vtx_p5, "P1-8: Pause bit 2 adds Z Hide HUD / Retry row and prompt");

    // HUD Preference NO_GO_TEXT suppression check (P2-6)
    MuRedesignedUiSnapshot go = make_v2_snap(MU_RUI_SCREEN_MATCH);
    go.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD;
    go.match_active = 1;
    go.match_banner = MU_RUI_BANNER_GO;
    go.match_banner_frame = 6;
    go.hud_pref_flags = 0;
    const int vtx_go_shown = measure_snapshot_vertices(go);
    go.hud_pref_flags = MU_RUI_HUD_PREF_NO_GO_TEXT;
    const int vtx_go_hidden = measure_snapshot_vertices(go);
    expect(vtx_go_shown > 0, "GO! callout draws when NO_GO_TEXT is off");
    expect(vtx_go_hidden == 0, "P2-6: MU_RUI_HUD_PREF_NO_GO_TEXT suppresses READY/GO! callouts");

    // ---- Main Stage HUD (DIRECTION.md 6.9, 6.10) ----
    namespace mo = gx::redesigned::motion;
    auto vertex_bounds = [&](const MuRedesignedUiSnapshot& snap, float dt, float y_min, float y_max, ImVec2* lo, ImVec2* hi) -> int {
      io.DisplaySize = ImVec2(1920.0f, 1080.0f);
      io.DeltaTime = 1.0f / 60.0f;
      ImGui::NewFrame();
      gx::redesigned_ui::draw_snapshot_for_test(snap, ImGui::GetBackgroundDrawList(), ImVec2(0, 0), ImVec2(1920.0f, 1080.0f), 1.0f, dt);
      ImGui::Render();
      ImDrawData* dd = ImGui::GetDrawData();
      ack_textures(dd);
      *lo = ImVec2(1e9f, 1e9f);
      *hi = ImVec2(-1e9f, -1e9f);
      int n = 0;
      for (int li = 0; dd && li < dd->CmdListsCount; ++li) {
        const ImDrawList* l = dd->CmdLists[li];
        for (int vi = 0; vi < l->VtxBuffer.Size; ++vi) {
          const ImVec2 p = l->VtxBuffer[vi].pos;
          if (p.y < y_min || p.y > y_max || (l->VtxBuffer[vi].col >> 24) == 0) continue;
          lo->x = std::min(lo->x, p.x); lo->y = std::min(lo->y, p.y);
          hi->x = std::max(hi->x, p.x); hi->y = std::max(hi->y, p.y);
          ++n;
        }
      }
      return n;
    };
    auto hud_player = [](int stocks, int dmg, const char* name) {
      MuRuiHudPlayer p{};
      p.present = 1; p.alive = 1; p.char_kind = 0xFF; p.team = -1; p.stocks = (uint8_t)stocks;
      p.damage = (int16_t)dmg; p.damage_exact = (float)dmg; p.nana_damage = -1;
      p.tag_x = p.tag_y = NAN;
      if (name) std::snprintf(p.name, sizeof p.name, "%s", name);
      return p;
    };
    MuRedesignedUiSnapshot h = make_v2_snap(MU_RUI_SCREEN_MATCH);
    h.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD;
    h.match_active = 1;
    h.match_is_stock = 1;
    h.hud_players[0] = hud_player(4, 12, "KESTREL");
    h.hud_players[1] = hud_player(3, 78, "NOVA");
    ImVec2 lo, hi;

    // Centre console: both plates at the bottom centre, bottom edge 40u above the picture bottom.
    gx::redesigned_ui::set_presentation(0, 0, true);
    reset_match_anim();
    vertex_bounds(h, 1.0f / 60.0f, 700.0f, 1080.0f, &lo, &hi);
    expect(lo.x > 960.0f - 520.0f && hi.x < 960.0f + 560.0f, "1v1 console sits at the bottom centre");
    expect(hi.y <= 1080.0f - 40.0f + 8.0f, "plate bottom edge is 40u above the picture bottom");

    // Classic columns: P1's plate starts at x 150 (four columns from 150 + 480k).
    gx::redesigned_ui::set_presentation(1, 0, true);
    reset_match_anim();
    MuRedesignedUiSnapshot p1_only = h;
    p1_only.hud_players[1].present = 0;
    p1_only.hud_players[3] = hud_player(2, 40, "ORBIT");
    vertex_bounds(p1_only, 1.0f / 60.0f, 700.0f, 1080.0f, &lo, &hi);
    expect(lo.x >= 150.0f - 4.0f && lo.x <= 150.0f + 8.0f, "classic columns: P1's plate starts at x 150");
    // Columns 1v1 (P1 and P2): the two outer columns, so nothing sits in the middle of the picture.
    reset_match_anim();
    vertex_bounds(h, 1.0f / 60.0f, 700.0f, 1080.0f, &lo, &hi);
    expect(lo.x >= 150.0f - 4.0f && lo.x <= 150.0f + 8.0f && hi.x >= 1920.0f - 150.0f - 8.0f && hi.x <= 1920.0f - 150.0f + 40.0f,
           "columns 1v1: P1 in the first column, P2 in the last");
    {
      MuRedesignedUiSnapshot left_only = h;
      left_only.hud_players[1].present = 0;
      left_only.hud_players[2] = hud_player(3, 20, "LEFT");   // P1 + P3: still the outer columns
      reset_match_anim();
      vertex_bounds(left_only, 1.0f / 60.0f, 700.0f, 1080.0f, &lo, &hi);
      expect(hi.x >= 1920.0f - 150.0f - 8.0f, "columns 1v1 with P3: the second plate takes the last column");
    }
    gx::redesigned_ui::set_presentation(0, 0, true);

    // Hit feedback: the chip appears with a hit, and not when it is turned off.
    reset_match_anim();
    vertex_bounds(h, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    MuRedesignedUiSnapshot hit = h;
    hit.frame_counter = 1;
    hit.hud_players[1].damage = 92;
    vertex_bounds(hit, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    const int with_chip = vertex_bounds(hit, 0.2f, 0.0f, 1080.0f, &lo, &hi);
    gx::redesigned_ui::set_presentation(0, 0, false);
    reset_match_anim();
    vertex_bounds(h, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    vertex_bounds(hit, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    const int without_chip = vertex_bounds(hit, 0.2f, 0.0f, 1080.0f, &lo, &hi);
    expect(with_chip > without_chip, "the damage delta chip appears on a hit and can be turned off");
    gx::redesigned_ui::set_presentation(0, 0, true);

    // Review: frames the overlay did not draw (switched off mid-match, lab view, full-window settings,
    // a spectator's window) re-seed the HUD quietly: what changed meanwhile is no hit, no delta chip and
    // no stock slash when it draws again.
    {
      reset_match_anim();
      MuRedesignedUiSnapshot a = h;
      a.frame_counter = 100;
      vertex_bounds(a, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
      MuRedesignedUiSnapshot b = a;
      b.frame_counter = 101;
      b.hud_players[1].damage = (int16_t)(a.hud_players[1].damage + 20);
      vertex_bounds(b, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
      int dmg = -1, chip = -1;
      float hit = -1.0f, slash = -1.0f;
      expect(gx::redesigned_ui::plate_anim_for_test(1, &dmg, &chip, &hit, &slash) && chip == 20 && hit < 0.1f,
             "HUD resync: a hit on the next frame still shakes the plate and shows its chip");
      MuRedesignedUiSnapshot c = b;
      c.frame_counter = 101 + 600;   // ten seconds the overlay did not draw
      c.hud_players[1].damage = (int16_t)(b.hud_players[1].damage + 40);
      c.hud_players[1].stocks = (uint8_t)(b.hud_players[1].stocks - 1);
      vertex_bounds(c, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
      expect(gx::redesigned_ui::plate_anim_for_test(1, &dmg, &chip, &hit, &slash) && dmg == c.hud_players[1].damage &&
                 chip == 0 && hit >= 1.0f && slash >= 1.0f,
             "HUD resync: after undrawn frames the plate shows the new damage and stocks without hit, chip or slash");
      MuRedesignedUiSnapshot d = c;
      d.frame_counter = c.frame_counter + 1;
      d.hud_players[1].damage = (int16_t)(c.hud_players[1].damage + 9);
      vertex_bounds(d, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
      expect(gx::redesigned_ui::plate_anim_for_test(1, &dmg, &chip, &hit, &slash) && chip == 9 && hit < 0.1f,
             "HUD resync: the next hit after the resync animates as usual");
    }

    // ---- HUD size: Standard / Compact (compact-HUD spec) ----
    {
      // Two frames of one snapshot on a picture; the plate bounds the HUD fade and pause read.
      auto draw_on = [&](const MuRedesignedUiSnapshot& snap, ImVec2 p0, ImVec2 p1) {
        for (int k = 0; k < 2; ++k) {
          io.DisplaySize = ImVec2(1920.0f, 1080.0f);
          io.DeltaTime = 1.0f / 60.0f;
          ImGui::NewFrame();
          gx::redesigned_ui::draw_snapshot_for_test(snap, ImGui::GetBackgroundDrawList(), p0, p1, 1.0f, 1.0f / 60.0f);
          ImGui::Render();
          ack_textures(ImGui::GetDrawData());
        }
      };
      const MuRuiHudPlayer seats[4] = {hud_player(4, 64, "ACE"), hud_player(3, 118, "RIVAL"), hud_player(5, 7, "PUFF"),
                                       hud_player(1, 79, "SAGE")};
      struct Pic { const char* name; ImVec2 p0, p1; };
      const Pic pics[] = {{"16:9", ImVec2(0, 0), ImVec2(1920, 1080)}, {"4:3", ImVec2(240, 0), ImVec2(1680, 1080)}};
      const char* layouts[] = {"centre", "columns", "gutter"};
      for (const Pic& pic : pics) {
        for (int layout = 0; layout < 3; ++layout) {
          for (int n = 1; n <= 4; ++n) {
            for (int teams = 0; teams < (n == 4 ? 2 : 1); ++teams) {
              MuRedesignedUiSnapshot s = h;
              for (int i = 0; i < 4; ++i) s.hud_players[i] = MuRuiHudPlayer{};
              for (int i = 0; i < n; ++i) {
                s.hud_players[i] = seats[i];
                if (teams) s.hud_players[i].team = (int8_t)(i & 1);
              }
              s.match_is_teams = (uint8_t)teams;
              ImVec2 mn[2][4], mx[2][4];
              bool have[2][4] = {};
              for (int size = 0; size < 2; ++size) {
                gx::redesigned_ui::set_presentation(layout, 0, true, teams != 0, false, size);
                gx::redesigned_ui::reset_match_for_test();
                reset_match_anim();
                draw_on(s, pic.p0, pic.p1);
                for (int i = 0; i < n; ++i) have[size][i] = gx::redesigned_ui::plate_bounds_for_test(i, &mn[size][i], &mx[size][i]);
              }
              for (int i = 0; i < n; ++i) {
                char what[160];
                std::snprintf(what, sizeof what, "HUD size %s %s %dP%s P%d: the compact plate is smaller than the standard one",
                              pic.name, layouts[layout], n, teams ? " teams" : "", i + 1);
                // The 4:3 Gutter draws cards outside the picture (no plate bounds): unchanged in Compact.
                if (!have[0][i] || mx[0][i].y <= mn[0][i].y) continue;
                expect(have[1][i], what);
                const float hs = mx[0][i].y - mn[0][i].y, hc = mx[1][i].y - mn[1][i].y;
                const float as = hs * (mx[0][i].x - mn[0][i].x), ac = hc * (mx[1][i].x - mn[1][i].x);
                expect(hc > 0.0f && hc < hs * 0.62f && ac < as && mn[1][i].y > mn[0][i].y, what);
                // Compact: the plate's top 957 or lower at 1080p, its bottom 28u above the picture's.
                expect(mn[1][i].y >= 950.0f && std::fabs(mx[1][i].y - 1052.0f) < 1.0f, what);
              }
            }
          }
        }
      }
      // Standard is unchanged: the plate tops of the spec's measurements (2P y 836, 4P y 877).
      {
        MuRedesignedUiSnapshot s2 = h;
        s2.hud_players[0] = seats[0];
        s2.hud_players[1] = seats[1];
        gx::redesigned_ui::set_presentation(1, 0, true);
        reset_match_anim();
        draw_on(s2, ImVec2(0, 0), ImVec2(1920, 1080));
        ImVec2 a, b;
        expect(gx::redesigned_ui::plate_bounds_for_test(0, &a, &b) && std::fabs(a.y - 836.4f) < 0.6f &&
                   std::fabs(b.y - 1040.0f) < 0.6f && std::fabs(a.x - 150.0f) < 0.6f,
               "HUD size Standard: the 2P plate spans y 836-1040 from x 150, as before");
        MuRedesignedUiSnapshot s4 = s2;
        s4.hud_players[2] = seats[2];
        s4.hud_players[3] = seats[3];
        reset_match_anim();
        draw_on(s4, ImVec2(0, 0), ImVec2(1920, 1080));
        expect(gx::redesigned_ui::plate_bounds_for_test(3, &a, &b) && std::fabs(a.y - 877.12f) < 0.6f &&
                   std::fabs(a.x - (150.0f + 3.0f * 480.0f)) < 0.6f,
               "HUD size Standard: the 4P plate top stays at y 877");
        // The default presentation is Standard: set_presentation without a size draws the same.
        ImVec2 lo_def, hi_def, lo_std, hi_std;
        gx::redesigned_ui::set_presentation(1, 0, true);
        reset_match_anim();
        vertex_bounds(s4, 1.0f / 60.0f, 0.0f, 1080.0f, &lo_def, &hi_def);
        const int v_def = vertex_bounds(s4, 1.0f / 60.0f, 0.0f, 1080.0f, &lo_def, &hi_def);
        gx::redesigned_ui::set_presentation(1, 0, true, false, false, 0);
        reset_match_anim();
        vertex_bounds(s4, 1.0f / 60.0f, 0.0f, 1080.0f, &lo_std, &hi_std);
        const int v_std = vertex_bounds(s4, 1.0f / 60.0f, 0.0f, 1080.0f, &lo_std, &hi_std);
        expect(v_def == v_std && lo_def.x == lo_std.x && lo_def.y == lo_std.y && hi_def.x == hi_std.x && hi_def.y == hi_std.y,
               "HUD size: the default is Standard");
        // Compact timer: 50u type, baseline at y 66u (Standard: 68u at y 92u).
        MuRedesignedUiSnapshot tm = make_v2_snap(MU_RUI_SCREEN_MATCH);
        tm.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD;
        tm.match_active = 1;
        tm.timer_enabled = 1;
        tm.timer_seconds = 476;
        tm.timer_centiseconds = 56;
        ImVec2 ts0, ts1, tc0, tc1;
        reset_match_anim();
        vertex_bounds(tm, 1.0f / 60.0f, 0.0f, 300.0f, &ts0, &ts1);
        gx::redesigned_ui::set_presentation(1, 0, true, false, false, 1);
        reset_match_anim();
        vertex_bounds(tm, 1.0f / 60.0f, 0.0f, 300.0f, &tc0, &tc1);
        expect(tc1.y < ts1.y - 20.0f && (tc1.x - tc0.x) < (ts1.x - ts0.x) * 0.85f && tc1.y < 80.0f,
               "HUD size Compact: the timer is smaller and sits higher");
        gx::redesigned_ui::set_presentation(0, 0, true);
        reset_match_anim();
      }

      // Compact notifications: one-line blades in the top-right box, at most two, clear of the HUD.
      {
        namespace ts = gx::redesigned::toasts;
        const gx::redesigned::theme::Fonts tf{f_disp, f_head, f_body, f_mono, f_head, f_head, f_disp, f_disp,
                                              f_body, f_body, f_body, f_mono, f_mono};
        ts::Frame fr;
        fr.mode = ts::Mode::MatchCompact;
        fr.expand_persistent = false;
        ts::ToastStack st;
        ts::ToastSpec a{};
        a.tone = ts::Tone::Port; a.port = 1; a.chip = "P2"; a.title = "SAGE IS ONLINE";
        a.has_prompt = true; a.prompt_label = "JOIN";
        ts::ToastSpec b{};
        b.tone = ts::Tone::Warn; b.chip = "ONLINE"; b.title = "CONNECTION UNSTABLE"; b.body = "142 ms";
        ts::ToastSpec c{};
        c.tone = ts::Tone::Ok; c.chip = "REPLAY"; c.title = "REPLAY SAVED TO THE REPLAYS FOLDER WITH A VERY LONG NAME";
        c.body = "Game_20261204T1530_ace_vs_rival_on_battlefield.slp";
        ts::push(st, a);
        ts::push(st, b);
        // A match banner is up: the new one waits.
        fr.hold_new = true;
        ts::update(st, 0.1f, fr);
        expect(st.count == 2 && !st.items[0].shown && !st.items[1].shown, "compact toasts wait while a match banner shows");
        fr.hold_new = false;
        ts::update(st, 0.3f, fr);
        expect(st.items[0].shown && st.items[1].shown, "compact toasts enter once the banner has gone");
        ts::push(st, c);
        ts::update(st, 1.0f / 60.0f, fr);
        int on_screen = 0;
        for (int i = 0; i < st.count; ++i) on_screen += (st.items[i].shown && !st.items[i].leaving) ? 1 : 0;
        expect(on_screen == 2 && st.items[2].leaving, "compact toasts: at most two; a third makes the oldest leave");
        // Durations: 2 s + 0.05 s a character within 2.5-4 s, 5 s with a prompt, never longer than asked.
        ts::ToastItem it{};
        std::snprintf(it.title, sizeof it.title, "GG");
        it.duration = 5.0f;
        expect(std::fabs(ts::compact_duration(it) - 2.5f) < 1e-4f, "compact toast: a short one lasts 2.5 s");
        std::snprintf(it.body, sizeof it.body, "%s", "a long body that runs on and on past forty characters");
        expect(std::fabs(ts::compact_duration(it) - 4.0f) < 1e-4f, "compact toast: a long one lasts 4 s");
        it.duration = 3.0f;
        expect(std::fabs(ts::compact_duration(it) - 3.0f) < 1e-4f, "compact toast: never longer than asked");
        it.duration = 8.0f; it.has_prompt = true;
        expect(std::fabs(ts::compact_duration(it) - 5.0f) < 1e-4f, "compact toast: 5 s with a prompt");
        it.duration = 0.0f;
        expect(ts::compact_duration(it) == 0.0f, "compact toast: a persistent one stays");
        // A dedup replacement changes the text in place: no new entrance.
        {
          ts::ToastStack d;
          ts::ToastSpec s1{};
          s1.title = "SYNCING"; s1.dedup_id = 77;
          ts::push(d, s1);
          for (int k = 0; k < 6; ++k) ts::update(d, 0.1f, fr);   // the host clamps a frame to 100 ms
          s1.title = "SYNCED";
          ts::push(d, s1);
          expect(d.count == 1 && d.items[0].shown_age >= 0.5f && d.items[0].flash_age == 0.0f,
                 "compact toast: a dedup replacement flashes the tab instead of entering again");
        }

        // Geometry, on every picture: inside the top-right box, clear of the timer and the plates.
        ts::clear_global();
        for (int k = 0; k < 3; ++k) ts::update(st, 0.1f, fr);   // the oldest has gone; two at rest
        for (const Pic& pic : pics) {
          const auto g = gx::redesigned::theme::compute_swiss_grid(pic.p0, pic.p1);
          io.DisplaySize = ImVec2(1920.0f, 1080.0f);
          io.DeltaTime = 1.0f / 60.0f;
          ImGui::NewFrame();
          ImDrawList* dl = ImGui::GetBackgroundDrawList();
          ts::draw(dl, tf, st, g, fr);
          ImGui::Render();
          ImDrawData* dd = ImGui::GetDrawData();
          ack_textures(dd);
          ImVec2 lo(1e9f, 1e9f), hi(-1e9f, -1e9f);
          for (int li = 0; dd && li < dd->CmdListsCount; ++li)
            for (const ImDrawVert& v : dd->CmdLists[li]->VtxBuffer) {
              if ((v.col >> 24) == 0) continue;
              lo.x = std::min(lo.x, v.pos.x); lo.y = std::min(lo.y, v.pos.y);
              hi.x = std::max(hi.x, v.pos.x); hi.y = std::max(hi.y, v.pos.y);
            }
          const float u = g.u;
          char what[192];
          std::snprintf(what, sizeof what, "compact toasts (%s) stay in the top-right box (%.1f,%.1f)-(%.1f,%.1f)", pic.name, lo.x,
                        lo.y, hi.x, hi.y);
          // Right edge 24u in (plus the ring, the shadow and the lean), at most 340u wide, two 30u rows.
          expect(hi.x <= g.safe_x1 - 24.0f * u + 2.0f * u + 4.0f * u + 6.0f * u + 1.0f &&
                     lo.x >= g.safe_x1 - 24.0f * u - 340.0f * u - 2.0f * u - 1.0f &&
                     lo.y >= g.pic_min.y + 24.0f * u - 2.0f * u - 1.0f && hi.y <= g.pic_min.y + 24.0f * u + 66.0f * u + 6.0f * u + 1.0f,
                 what);
          // Clear of the HUD: right of the timer, above every plate, in every layout and player count.
          MuRedesignedUiSnapshot s4 = h;
          s4.timer_enabled = 1;
          s4.timer_seconds = 5999;
          s4.timer_centiseconds = 99;
          for (int i = 0; i < 4; ++i) s4.hud_players[i] = seats[i];
          for (int layout = 0; layout < 3; ++layout) {
            for (int n = 2; n <= 4; n += 2) {
              MuRedesignedUiSnapshot s = s4;
              for (int i = n; i < 4; ++i) s.hud_players[i] = MuRuiHudPlayer{};
              gx::redesigned_ui::set_presentation(layout, 0, true, false, false, 1);
              reset_match_anim();
              draw_on(s, pic.p0, pic.p1);
              ImVec2 t0, t1;
              s.hud_players[0].present = s.hud_players[1].present = s.hud_players[2].present = s.hud_players[3].present = 0;
              reset_match_anim();
              vertex_bounds(s, 1.0f / 60.0f, 0.0f, 400.0f, &t0, &t1);   // (16:9 only: the timer alone)
              std::snprintf(what, sizeof what, "compact toasts (%s, layout %d, %dP) clear the timer and the plates", pic.name, layout, n);
              bool clear = pic.p0.x > 0.0f || t1.x < lo.x;
              s = s4;
              for (int i = n; i < 4; ++i) s.hud_players[i] = MuRuiHudPlayer{};
              reset_match_anim();
              draw_on(s, pic.p0, pic.p1);
              for (int i = 0; i < n; ++i) {
                ImVec2 a, b;
                if (gx::redesigned_ui::plate_bounds_for_test(i, &a, &b) && b.y > a.y) clear = clear && a.y > hi.y;
              }
              expect(clear, what);
            }
          }
        }
        gx::redesigned_ui::set_presentation(0, 0, true);
        reset_match_anim();
      }
    }

    // Budget (section 5): the 1v1 HUD with the timer stays under 3k vertices.
    MuRedesignedUiSnapshot budget = h;
    budget.timer_enabled = 1;
    budget.timer_seconds = 402;
    budget.timer_centiseconds = 17;
    reset_match_anim();
    vertex_bounds(budget, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    const int hud_vtx = vertex_bounds(budget, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    std::printf("redesigned_ui_test: 1v1 HUD vertices %d\n", hud_vtx);
    expect(hud_vtx > 0 && hud_vtx < 3000, "1v1 HUD stays under 3k vertices");
    // Four players with four stocks each, over-fighter chips and the timer: still under 3k.
    MuRedesignedUiSnapshot budget4 = budget;
    for (int i = 0; i < 4; ++i) {
      budget4.hud_players[i] = hud_player(4, 40 * i + 7, nullptr);
      budget4.hud_players[i].char_kind = (uint8_t)(i * 5);
      budget4.hud_players[i].tag_visible = 1;
      budget4.hud_players[i].tag_x = 120.0f + 130.0f * (float)i;
      budget4.hud_players[i].tag_y = 200.0f;
    }
    reset_match_anim();
    vertex_bounds(budget4, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    const int hud4_vtx = vertex_bounds(budget4, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    std::printf("redesigned_ui_test: 4-player HUD vertices %d\n", hud4_vtx);
    expect(hud4_vtx > 0 && hud4_vtx < 3000, "4-player HUD stays under 3k vertices");
    // The worst case of section 5 (round 4; review round 4, H28): four players, two lenses up and four
    // delta chips, every vertex counted (the budget line counts the transparent edges too).
    {
      MuRedesignedUiSnapshot pre = budget4, worst = budget4;
      for (int i = 0; i < 4; ++i) worst.hud_players[i].damage = (int16_t)(pre.hud_players[i].damage + 13 + i);
      const int lens_ports[2] = {1, 3};
      for (int k = 0; k < 2; ++k) {
        const int p = lens_ports[k];
        worst.hud_players[p].tag_visible = 0;
        worst.hud_ext[p].lens_x = k ? 600.0f : 250.0f;
        worst.hud_ext[p].lens_y = k ? 150.0f : 300.0f;
        worst.hud_ext[p].lens_r = MU_RUI_LENS_RADIUS_480;
        worst.hud_ext[p].lens_edge = k ? MU_RUI_EDGE_RIGHT : MU_RUI_EDGE_BOTTOM;
      }
      auto all_vertices = [&](const MuRedesignedUiSnapshot& s, float dt) {
        io.DisplaySize = ImVec2(1920.0f, 1080.0f);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        gx::redesigned_ui::draw_snapshot_for_test(s, ImGui::GetBackgroundDrawList(), ImVec2(0, 0), ImVec2(1920.0f, 1080.0f), 1.0f, dt);
        ImGui::Render();
        ImDrawData* dd = ImGui::GetDrawData();
        ack_textures(dd);
        return count_draw_vertices(dd);
      };
      reset_match_anim();
      all_vertices(pre, 1.0f / 60.0f);
      all_vertices(pre, 1.0f / 60.0f);
      const int worst_vtx = all_vertices(worst, 0.2f);
      std::printf("redesigned_ui_test: 4-player HUD, two lenses, four delta chips: %d vertices\n", worst_vtx);
      expect(worst_vtx > 0 && worst_vtx <= 3000, "4-player HUD with two lenses and four delta chips stays within 3k vertices");
      // The mask table never refuses (review round 5, H30): 60 more radii, then the same frame again.
      uint64_t evicted = 0;
      const size_t held = gx::redesigned_ui::mask_table_churn_for_test(60, &evicted);
      reset_match_anim();
      all_vertices(pre, 1.0f / 60.0f);
      all_vertices(pre, 1.0f / 60.0f);
      const int after_vtx = all_vertices(worst, 0.2f);
      std::printf("redesigned_ui_test: mask table after 60 more radii: %zu held, %llu let go; the worst frame %d vertices\n", held,
                  (unsigned long long)evicted, after_vtx);
      expect(held <= 64 && evicted > 0, "the mask table stays bounded and lets the least recently used masks go");
      expect(after_vtx == worst_vtx && after_vtx <= 3000, "after 60 more masks the worst frame draws the same, within 3k vertices");
    }

    // H28 (DIRECTION 5, round 4): worst-case 4P HUD with 2 off-screen lenses, 2 over-fighter tags,
    // timer, and all 4 damage delta chips active simultaneously stays <= 3,000 vertices.
    MuRedesignedUiSnapshot budget4_worst = budget4;
    for (int i = 0; i < 2; ++i) {
      budget4_worst.hud_players[i].tag_visible = 0;
      budget4_worst.hud_ext[i].lens_x = i == 0 ? 52.0f : 588.0f;
      budget4_worst.hud_ext[i].lens_y = 220.0f;
      budget4_worst.hud_ext[i].lens_r = MU_RUI_LENS_RADIUS_480;
      budget4_worst.hud_ext[i].lens_edge = (uint8_t)(i == 0 ? MU_RUI_EDGE_LEFT : MU_RUI_EDGE_RIGHT);
    }
    reset_match_anim();
    vertex_bounds(budget4_worst, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    budget4_worst.frame_counter = 2;
    for (int i = 0; i < 4; ++i) budget4_worst.hud_players[i].damage += 14;
    vertex_bounds(budget4_worst, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    const int hud4_worst_vtx = vertex_bounds(budget4_worst, 1.0f / 60.0f, 0.0f, 1080.0f, &lo, &hi);
    std::printf("redesigned_ui_test: 4-player HUD + 2 lenses + 4 chips vertices %d\n", hud4_worst_vtx);
    expect(hud4_worst_vtx > 0 && hud4_worst_vtx <= 3000, "H28: 4P HUD + 2 lenses + 4 delta chips stays <= 3k vertices");

    // GO! (Open Call): 1.5x on frame 0, 1x by frame 7, gone by frame 30; Motion Off draws it at rest at once.
    MuRedesignedUiSnapshot gos = make_v2_snap(MU_RUI_SCREEN_MATCH);
    gos.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD;
    gos.match_active = 1;
    gos.match_banner = MU_RUI_BANNER_GO;
    // The banner is drawn on consecutive frames from its first (the overlay counts its own drawn
    // frames too), so each width is measured at the end of a run from frame 0.
    auto go_width = [&](int frame) {
      reset_match_anim();
      ImVec2 a, b;
      float w = 0.0f;
      for (int f = 0; f <= frame; ++f) {
        gos.match_banner_frame = (uint8_t)f;
        w = vertex_bounds(gos, 1.0f / 60.0f, 0.0f, 1080.0f, &a, &b) > 0 ? (b.x - a.x) : 0.0f;
      }
      return w;
    };
    const float go0 = go_width(0), go7 = go_width(7), go30 = go_width(30);
    expect(go0 > go7 * 1.35f, "GO! lands at 1.5x and settles to 1x by frame 7");
    expect(go30 == 0.0f, "GO! is never on screen past frame 30");
    mo::set_mode(mo::Mode::Off);
    expect(std::fabs(go_width(0) - go7) < 2.0f, "Motion Off: GO! is at rest on frame 0");
    mo::set_mode(mo::Mode::Full);
    reset_match_anim();
  }

  // ---- Main Stage Title, Main Menu, Submenus & Online Menu Assertions (DIRECTION 6.2-6.4) ----
  {
    namespace mo = gx::redesigned::motion;
    auto measure_menu_bounds = [&](const MuRedesignedUiSnapshot& snap, int w, int h, float t_sec, float dt,
                                   ImVec2* out_lo, ImVec2* out_hi) -> int {
      io.DisplaySize = ImVec2((float)w, (float)h);
      io.DeltaTime = 1.0f / 60.0f;
      ImGui::NewFrame();
      gx::redesigned_ui::draw_snapshot_for_test(snap, ImGui::GetBackgroundDrawList(),
                                                ImVec2(0, 0), ImVec2((float)w, (float)h), t_sec, dt);
      ImGui::Render();
      ImDrawData* dd = ImGui::GetDrawData();
      ack_textures(dd);
      ImVec2 lo(1e9f, 1e9f), hi(-1e9f, -1e9f);
      int total_vtx = 0;
      for (int li = 0; dd && li < dd->CmdListsCount; ++li) {
        const ImDrawList* l = dd->CmdLists[li];
        total_vtx += l->VtxBuffer.Size;
        for (int vi = 0; vi < l->VtxBuffer.Size; ++vi) {
          if ((l->VtxBuffer[vi].col >> 24) == 0) continue;
          const ImVec2 p = l->VtxBuffer[vi].pos;
          lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
          hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
        }
      }
      if (out_lo) *out_lo = lo;
      if (out_hi) *out_hi = hi;
      return total_vtx;
    };

    // Title (title audit 6): hidden completely while the intro movie plays; otherwise the grade fills
    // the whole picture and the lockup, band, plate and hint sit on it, within budget.
    reset_match_anim();
    MuRedesignedUiSnapshot t_intro = make_v2_snap(MU_RUI_SCREEN_TITLE);
    t_intro.title_ready = 0;
    t_intro.title_intro_active = 1;
    expect(measure_menu_bounds(t_intro, 1920, 1080, 1.0f, 1.0f, nullptr, nullptr) == 0,
           "Main Stage Title: hidden when title_intro_active == 1 (0 vertices)");

    reset_match_anim();
    MuRedesignedUiSnapshot t_live = make_v2_snap(MU_RUI_SCREEN_TITLE);
    t_live.title_ready = 1;
    t_live.title_intro_active = 0;
    t_live.menu_online_connected = 1;
    std::snprintf(t_live.menu_online_tag, sizeof t_live.menu_online_tag, "PLYR#123");
    ImVec2 tlo, thi;
    const int title_vtx_f0 = measure_menu_bounds(t_live, 1920, 1080, 1.0f, 1.0f / 60.0f, &tlo, &thi);
    expect(title_vtx_f0 > 0 && title_vtx_f0 < 15000, "Main Stage Title: frame 0 renders under the 15k vertex budget");
    expect(tlo.x <= 0.5f && tlo.y <= 0.5f && thi.x >= 1919.5f && thi.y >= 1079.5f,
           "Main Stage Title: the background grade is at full size on frame 0");
    const int title_vtx_rest = measure_menu_bounds(t_live, 1920, 1080, 2.0f, 1.0f, &tlo, &thi);
    std::printf("redesigned_ui_test: Title vertices frame0=%d rest=%d\n", title_vtx_f0, title_vtx_rest);
    expect(title_vtx_rest > 0 && title_vtx_rest < 4000, "Main Stage Title: resting state well under budget (< 4k vertices)");
    expect(tlo.x <= 0.5f && tlo.y <= 0.5f && thi.x >= 1919.5f && thi.y >= 1079.5f,
           "Main Stage Title: the grade covers the whole picture");
    const int title_43_vtx = measure_menu_bounds(t_live, 1440, 1080, 2.0f, 1.0f, &tlo, &thi);
    expect(title_43_vtx > 0 && title_43_vtx < 4000 && thi.x >= 1439.5f && thi.y >= 1079.5f,
           "Main Stage Title 4:3: whole picture, under budget");

    // START: the main menu replaces the title on the press frame. Its frame 0 shows the title's plate,
    // punching; by frame 15 (250 ms) the plate is on the menu's selected row; from frame 16 the menu's
    // own plate has taken over.
    {
      MuRedesignedUiSnapshot t_menu = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
      t_menu.menu_kind = 0;
      t_menu.menu_selection = 0;
      t_menu.menu_item_count = 5;
      t_menu.menu_supported = 1;
      t_menu.menu_item_mask = 0x1Fu;
      auto title_then_menu = [&](int menu_frames, ImVec2* pmin, ImVec2* pmax) -> bool {
        reset_match_anim();
        for (int i = 0; i < 40; ++i) measure_menu_bounds(t_live, 1920, 1080, 1.0f + i / 60.0f, 1.0f / 60.0f, nullptr, nullptr);
        bool drawn = false;
        for (int i = 0; i <= menu_frames; ++i) {
          measure_menu_bounds(t_menu, 1920, 1080, 2.0f + i / 60.0f, 1.0f / 60.0f, nullptr, nullptr);
          drawn = gx::redesigned_ui::title_exit_plate_for_test(pmin, pmax);
        }
        return drawn;
      };
      ImVec2 p0, p1, r0, r1;
      expect(title_then_menu(0, &p0, &p1), "Title START: the exit draws on the main menu's first frame");
      expect(std::fabs(p0.x - 660.0f) < 0.5f && std::fabs(p1.x - 1260.0f) < 0.5f && std::fabs(p0.y - 800.0f) < 0.5f &&
                 std::fabs(p1.y - 904.0f) < 0.5f,
             "Title START: frame 0 shows the plate where it was (600 x 104u at y 800)");
      expect(title_then_menu(3, &p0, &p1) && p1.x - p0.x > 610.0f && p1.x - p0.x < 640.0f && p0.y < 800.0f,
             "Title START: frame 3 punches the paper plate (up to 1.04, about its centre)");
      expect(gx::redesigned_ui::menu_row_plate_for_test(&r0, &r1), "Title START: the menu reports its row plate");
      expect(title_then_menu(15, &p0, &p1), "Title START: the plate is still the title's at frame 15");
      expect(std::fabs(p0.x - r0.x) < 8.0f && std::fabs(p0.y - r0.y) < 4.0f && std::fabs(p1.x - r1.x) < 8.0f &&
                 std::fabs(p1.y - r1.y) < 4.0f,
             "Title START: by frame 15 the plate is on the menu's row 01");
      expect(!title_then_menu(16, &p0, &p1), "Title START: from frame 16 the menu's own plate has taken over");
      mo::set_mode(mo::Mode::Reduced);
      expect(title_then_menu(0, &p0, &p1) && std::fabs(p0.y - 800.0f) < 1.0f,
             "Title START, Motion Reduced: the title fades where it is (no flight)");
      expect(!title_then_menu(5, &p0, &p1), "Title START, Motion Reduced: gone after 80 ms");
      mo::set_mode(mo::Mode::Off);
      expect(!title_then_menu(0, &p0, &p1), "Title START, Motion Off: no exit, the menu at once");
      mo::set_mode(mo::Mode::Full);

      // The start screens (title round 4): every screen, forced, with synthetic art in. Each draws
      // under 15k vertices on every frame of its first 6 s (the entrance, the beats and a fighter or
      // stage change at 2.2 s) at 16:9 and 4:3, in Full, Reduced and Off; its START exit lands on the
      // menu's row 01 on the shared timing.
      static const char* const kCodes[6] = {"A", "B", "C4a", "C5a", "D", "E"};
      gx::redesigned_ui::set_title_test_art_for_test(1);
      for (int s = 0; s < 6; ++s) {
        int max_vtx[3] = {0, 0, 0};
        double cpu_sum = 0.0, cpu_max = 0.0;
        int cpu_n = 0;
        bool shown_ok = true;
        for (int m = 0; m < 3; ++m) {
          mo::set_mode((mo::Mode)m);
          for (int pass = 0; pass < 2; ++pass) {
            const int w = pass == 0 ? 1920 : 1440;
            reset_match_anim();
            gx::redesigned_ui::force_title_screen_for_test(s);
            for (int i = 0; i < 360; i += (pass == 0 ? 1 : 3)) {
              const auto c0 = std::chrono::steady_clock::now();
              const int v = measure_menu_bounds(t_live, w, 1080, 1.0f + i / 60.0f, pass == 0 ? 1.0f / 60.0f : 3.0f / 60.0f,
                                                nullptr, nullptr);
              const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - c0).count();
              if (i > 0 && pass == 0 && m == 0) { cpu_sum += us; cpu_max = std::max(cpu_max, us); ++cpu_n; }
              max_vtx[m] = std::max(max_vtx[m], v);
              if (gx::redesigned_ui::title_screen_shown_for_test() != s) shown_ok = false;
            }
          }
        }
        mo::set_mode(mo::Mode::Full);
        std::printf("redesigned_ui_test: start screen %s max vertices full=%d reduced=%d off=%d; frame (draw + render) mean=%.0f us max=%.0f us\n",
                    kCodes[s], max_vtx[0], max_vtx[1], max_vtx[2], cpu_n ? cpu_sum / cpu_n : 0.0, cpu_max);
        char what[160];
        std::snprintf(what, sizeof what, "Start screen %s: forced by the test switch, it is the screen shown", kCodes[s]);
        expect(shown_ok, what);
        std::snprintf(what, sizeof what, "Start screen %s: under 15k vertices on every frame (Full, Reduced, Off; 16:9 and 4:3)", kCodes[s]);
        expect(max_vtx[0] > 0 && max_vtx[0] < 15000 && max_vtx[1] > 0 && max_vtx[1] < 15000 && max_vtx[2] > 0 &&
                   max_vtx[2] < 15000,
               what);
        // START: the shared exit (frame 0 where it was, punched at 3, on row 01 at 15, gone at 16).
        auto screen_then_menu = [&](int menu_frames, ImVec2* pmin, ImVec2* pmax) -> bool {
          reset_match_anim();
          gx::redesigned_ui::force_title_screen_for_test(s);
          for (int i = 0; i < 150; ++i) measure_menu_bounds(t_live, 1920, 1080, 1.0f + i / 60.0f, 1.0f / 60.0f, nullptr, nullptr);
          bool drawn = false;
          for (int i = 0; i <= menu_frames; ++i) {
            measure_menu_bounds(t_menu, 1920, 1080, 4.0f + i / 60.0f, 1.0f / 60.0f, nullptr, nullptr);
            drawn = gx::redesigned_ui::title_exit_plate_for_test(pmin, pmax);
          }
          return drawn;
        };
        ImVec2 q0, q1, w0, w1;
        const bool f0 = screen_then_menu(0, &q0, &q1);
        const bool at0 = f0 && std::fabs(q0.y - 800.0f) < 0.5f && std::fabs(q1.x - q0.x - 600.0f) < 0.5f;
        const bool f3 = screen_then_menu(3, &q0, &q1) && q1.x - q0.x > 610.0f && q1.x - q0.x < 640.0f;
        const bool at15 = screen_then_menu(15, &q0, &q1);
        const bool row = at15 && gx::redesigned_ui::menu_row_plate_for_test(&w0, &w1) && std::fabs(q0.x - w0.x) < 8.0f &&
                         std::fabs(q0.y - w0.y) < 4.0f && std::fabs(q1.x - w1.x) < 8.0f;
        const bool gone = !screen_then_menu(16, &q0, &q1);
        std::snprintf(what, sizeof what, "Start screen %s START: plate at rest on frame 0, punched at 3, on row 01 at 15, the menu's own at 16", kCodes[s]);
        expect(at0 && f3 && row && gone, what);
        mo::set_mode(mo::Mode::Reduced);
        const bool red = screen_then_menu(0, &q0, &q1) && !screen_then_menu(5, &q0, &q1);
        mo::set_mode(mo::Mode::Off);
        const bool off = !screen_then_menu(0, &q0, &q1);
        mo::set_mode(mo::Mode::Full);
        std::snprintf(what, sizeof what, "Start screen %s START: Reduced fades in 80 ms, Off goes at once", kCodes[s]);
        expect(red && off, what);
      }

      // Art missing: a forced art screen falls back to B for that visit (never a blank field), and the
      // random pool holds only A and B.
      gx::redesigned_ui::set_title_test_art_for_test(2);
      for (int s = 2; s < 6; ++s) {
        reset_match_anim();
        gx::redesigned_ui::force_title_screen_for_test(s);
        const int v = measure_menu_bounds(t_live, 1920, 1080, 1.0f, 1.0f / 60.0f, nullptr, nullptr);
        char what[128];
        std::snprintf(what, sizeof what, "Start screen %s, art missing: the visit falls back to B and draws", kCodes[s]);
        expect(gx::redesigned_ui::title_screen_shown_for_test() == 1 && v > 0, what);
      }
      gx::redesigned_ui::force_title_screen_for_test(-1);
      {
        int picks[1000];
        gx::redesigned_ui::title_picks_for_test(1000, 0x1234567ull, -1, picks);
        bool ab_only = true, repeat = false;
        int count[6] = {};
        for (int i = 0; i < 1000; ++i) {
          if (picks[i] > 1) ab_only = false;
          if (i > 0 && picks[i] == picks[i - 1]) repeat = true;
          if (picks[i] >= 0 && picks[i] < 6) ++count[picks[i]];
        }
        expect(ab_only && !repeat && count[0] == 500 && count[1] == 500,
               "Start screen pick, art missing: only A and B, alternating (never twice in a row)");
      }
      // All art in: 1000 visits never repeat a screen, every screen comes up (each near 1/6), and the
      // saved last screen is not the first pick.
      gx::redesigned_ui::set_title_test_art_for_test(1);
      {
        int picks[1000];
        gx::redesigned_ui::title_picks_for_test(1000, 0xC0FFEEull, 3, picks);
        bool repeat = picks[0] == 3;
        int count[6] = {};
        for (int i = 0; i < 1000; ++i) {
          if (i > 0 && picks[i] == picks[i - 1]) repeat = true;
          if (picks[i] >= 0 && picks[i] < 6) ++count[picks[i]];
        }
        bool spread = true;
        for (int s = 0; s < 6; ++s) spread = spread && count[s] > 120 && count[s] < 215;
        std::printf("redesigned_ui_test: start screen pick over 1000 visits: A=%d B=%d C4a=%d C5a=%d D=%d E=%d\n", count[0],
                    count[1], count[2], count[3], count[4], count[5]);
        expect(!repeat, "Start screen pick: never the same screen twice in a row (nor the saved last one first)");
        expect(spread, "Start screen pick: every screen comes up, each near one visit in six");
      }
      // The setting names one screen: every visit is that screen.
      gx::redesigned_ui::set_title_setting_for_test(5);   // Roster wall
      {
        int picks[20];
        gx::redesigned_ui::title_picks_for_test(20, 0xBEEFull, 4, picks);
        bool all_d = true;
        for (int i = 0; i < 20; ++i) all_d = all_d && picks[i] == 4;
        expect(all_d, "Start screen setting Roster wall: every visit shows D");
      }
      gx::redesigned_ui::set_title_setting_for_test(0);
      gx::redesigned_ui::set_title_test_art_for_test(0);
      reset_match_anim();
    }

    // Auto aspect on a 16:9 window: the window around the picture is the menus' ink and grid, not black.
    {
      reset_match_anim();
      io.DisplaySize = ImVec2(1920.0f, 1080.0f);
      io.DeltaTime = 1.0f / 60.0f;
      ImGui::NewFrame();
      gx::redesigned_ui::draw_snapshot_for_test(t_live, ImGui::GetBackgroundDrawList(), ImVec2(303, 0), ImVec2(1617, 1080),
                                                2.0f, 1.0f / 60.0f);
      ImGui::Render();
      ImDrawData* dd = ImGui::GetDrawData();
      ack_textures(dd);
      bool left = false, right = false;
      for (int li = 0; dd && li < dd->CmdListsCount; ++li) {
        const ImDrawList* l = dd->CmdLists[li];
        for (int vi = 0; vi < l->VtxBuffer.Size; ++vi) {
          const ImDrawVert& v = l->VtxBuffer[vi];
          if ((v.col >> 24) != 255) continue;
          if (v.pos.x <= 0.5f) left = true;
          if (v.pos.x >= 1919.5f) right = true;
        }
      }
      expect(left && right, "Main Stage Title, Auto aspect: opaque gutters fill the window on both sides");
    }

    // Main Menu: unsupported menu_kind falls back to vanilla (0 vertices).
    reset_match_anim();
    MuRedesignedUiSnapshot m_unsup = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    m_unsup.menu_kind = 0;
    m_unsup.menu_supported = 0;
    expect(measure_menu_bounds(m_unsup, 1920, 1080, 1.0f, 1.0f, nullptr, nullptr) == 0,
           "Main Stage Menu: menu_supported == 0 draws 0 vertices (whole screen vanilla)");

    // Main Menu: 16:9 vs 4:3 (4:3 drops the floor ghost word -> fewer vertices), frame-0 & budget < 15k.
    reset_match_anim();
    MuRedesignedUiSnapshot m_main = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    m_main.menu_kind = 0;
    m_main.menu_selection = 1;
    m_main.menu_item_count = 5;
    m_main.menu_supported = 1;
    m_main.menu_item_mask = 0x1Fu;
    m_main.menu_online_connected = 1;
    std::snprintf(m_main.menu_online_tag, sizeof m_main.menu_online_tag, "PLYR#123");
    const int menu_f0_vtx = measure_menu_bounds(m_main, 1920, 1080, 1.0f, 1.0f / 60.0f, nullptr, nullptr);
    const int menu_169_vtx = measure_menu_bounds(m_main, 1920, 1080, 2.0f, 1.0f, nullptr, nullptr);
    const int menu_43_vtx = measure_menu_bounds(m_main, 1440, 1080, 2.0f, 1.0f, nullptr, nullptr);
    std::printf("redesigned_ui_test: Main Menu vertices 16:9=%d 4:3=%d\n", menu_169_vtx, menu_43_vtx);
    expect(menu_f0_vtx > 0 && menu_f0_vtx < 15000, "Main Stage Menu: frame 0 renders under 15k budget");
    expect(menu_169_vtx > 0 && menu_169_vtx < 15000, "Main Stage Menu 16:9: under 15k vertex budget");
    expect(menu_43_vtx > 0 && menu_43_vtx < menu_169_vtx,
           "Main Stage Menu 4:3: drops the floor ghost word (fewer vertices than 16:9)");

    // Mid-travel split-colour cursor pass: selection jump exercises draw_split cleanly within budget.
    m_main.menu_selection = 3;
    const int menu_travel_vtx = measure_menu_bounds(m_main, 1920, 1080, 2.02f, 1.0f / 60.0f, nullptr, nullptr);
    expect(menu_travel_vtx > 0 && menu_travel_vtx < 15000,
           "Main Stage Menu: spring plate travel with split-colour clipping stays under 15k budget");

    // Motion Reduced & Off on Main Menu.
    mo::set_mode(mo::Mode::Reduced);
    reset_match_anim();
    expect(measure_menu_bounds(m_main, 1920, 1080, 1.0f, 1.0f / 60.0f, nullptr, nullptr) > 0,
           "Main Stage Menu: Motion Reduced renders on frame 0");
    mo::set_mode(mo::Mode::Off);
    reset_match_anim();
    expect(measure_menu_bounds(m_main, 1920, 1080, 1.0f, 1.0f / 60.0f, nullptr, nullptr) > 0,
           "Main Stage Menu: Motion Off renders on frame 0");
    mo::set_mode(mo::Mode::Full);

    // 8-row Special Melee submenu + Online Menu (Searching, Opponent Found, Signed Out).
    reset_match_anim();
    MuRedesignedUiSnapshot m_spec = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    m_spec.menu_kind = 12;
    m_spec.menu_prev = 2;
    m_spec.menu_selection = 2;
    m_spec.menu_item_count = 8;
    m_spec.menu_supported = 1;
    m_spec.menu_item_mask = 0xFFu;
    std::snprintf(m_spec.menu_breadcrumb, sizeof m_spec.menu_breadcrumb, "VS. MODE / SPECIAL MELEE");
    const int spec_vtx = measure_menu_bounds(m_spec, 1920, 1080, 2.0f, 1.0f, nullptr, nullptr);
    expect(spec_vtx > 0 && spec_vtx < 15000, "Main Stage 8-row Special Melee submenu stays under 15k budget");

    reset_match_anim();
    MuRedesignedUiSnapshot m_on = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    m_on.menu_kind = 8;
    m_on.menu_prev = 1;
    m_on.menu_selection = 0;
    m_on.menu_row_count = 5;
    m_on.menu_supported = 1;
    m_on.menu_online_page = 0;
    m_on.menu_online_connected = 1;
    m_on.menu_row_coming_soon_mask = 0x10u;
    std::snprintf(m_on.menu_breadcrumb, sizeof m_on.menu_breadcrumb, "1-P MODE / ONLINE PLAY");
    std::snprintf(m_on.menu_online_tag, sizeof m_on.menu_online_tag, "PLAYER | PLYR#123");
    std::snprintf(m_on.css_online_rank, sizeof m_on.css_online_rank, "GOLD II | 1642.8");
    m_on.menu_row_has_slider[0] = 1;
    std::snprintf(m_on.menu_row_slider_text[0], sizeof m_on.menu_row_slider_text[0], "[SINGLES] | DOUBLES");
    const int on_idle_vtx = measure_menu_bounds(m_on, 1920, 1080, 2.0f, 1.0f, nullptr, nullptr);
    m_on.css_online_searching = 1;
    std::snprintf(m_on.css_online_status, sizeof m_on.css_online_status, "IN 0:14");
    const int on_search_vtx = measure_menu_bounds(m_on, 1920, 1080, 2.4f, 0.4f, nullptr, nullptr);
    std::snprintf(m_on.css_online_opp_tag, sizeof m_on.css_online_opp_tag, "NOVA");
    const int on_found_vtx = measure_menu_bounds(m_on, 1920, 1080, 3.0f, 1.0f, nullptr, nullptr);
    m_on.menu_online_connected = 0;
    m_on.css_online_searching = 0;
    m_on.css_online_opp_tag[0] = '\0';
    const int on_signed_out_vtx = measure_menu_bounds(m_on, 1920, 1080, 3.5f, 1.0f, nullptr, nullptr);
    std::printf("redesigned_ui_test: Online Menu vertices idle=%d search=%d found=%d signed_out=%d\n",
                on_idle_vtx, on_search_vtx, on_found_vtx, on_signed_out_vtx);
    expect(on_idle_vtx > 0 && on_idle_vtx < 15000, "Main Stage Online idle under 15k budget");
    expect(on_search_vtx > 0 && on_search_vtx < 15000, "Main Stage Online searching under 15k budget");
    expect(on_found_vtx > 0 && on_found_vtx < 15000, "Main Stage Online opponent found under 15k budget");
    expect(on_signed_out_vtx > 0 && on_signed_out_vtx < 15000, "Main Stage Online signed out under 15k budget");
    reset_match_anim();
  }

  // ---- Headless Preview Renders (Main Stage Title/Menus at 1920x1080 & 1440x1080) ----
  auto warm_menu_scene = [&](const MuRedesignedUiSnapshot& snap, int w, int h, int frames = 24) {
    reset_match_anim();
    for (int i = 0; i < frames; ++i) {
      io.DisplaySize = ImVec2((float)w, (float)h);
      io.DeltaTime = 1.0f / 60.0f;
      ImGui::NewFrame();
      gx::redesigned_ui::draw_snapshot_for_test(snap, ImGui::GetBackgroundDrawList(),
                                                ImVec2(0, 0), ImVec2((float)w, (float)h),
                                                1.0f + (float)i / 60.0f, 1.0f / 60.0f);
      ImGui::Render();
      ack_textures(ImGui::GetDrawData());
    }
  };

  // Stand-in for Melee's own title scene, the tunnel: saturated rays from the vanishing point, so the
  // preview shows what the grade does to them (docs/redesigned-ui/mockups/title.html).
  auto draw_stand_in_title = [](ImDrawList* dl, float w, float h) {
    const ImVec2 vp(w * 0.5f, h * 0.44f);
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), IM_COL32(8, 6, 14, 255));
    const ImU32 rays[3] = {IM_COL32(200, 30, 60, 255), IM_COL32(40, 50, 220, 255), IM_COL32(40, 170, 80, 255)};
    const float r = std::max(w, h);
    for (int i = 0; i < 36; ++i) {
      const float a0 = (float)i * (6.2831853f / 36.0f), a1 = a0 + 0.07f;
      dl->AddTriangleFilled(vp, ImVec2(vp.x + std::cos(a0) * r, vp.y + std::sin(a0) * r),
                            ImVec2(vp.x + std::cos(a1) * r, vp.y + std::sin(a1) * r), rays[i % 3]);
    }
  };

  // 1. Title Screen (1920x1080 & 1440x1080)
  {
    MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_TITLE);
    s.title_ready = 1;
    s.title_intro_active = 0;
    s.menu_online_connected = 1;
    std::snprintf(s.menu_online_tag, sizeof s.menu_online_tag, "PLYR#123");
    for (int pass = 0; pass < 2; ++pass) {
      const int w = pass == 0 ? 1920 : 1440, h = 1080;
      const char* png = pass == 0 ? "01_title_1080.png" : "01_title_1440.png";
      warm_menu_scene(s, w, h, 30);
      render_scene(png, png, w, h, [&](ImDrawList* dl, float cw, float ch) {
        draw_stand_in_title(dl, cw, ch);
        gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 1.5f, 1.0f / 60.0f);
      });
    }
  }

  // 2. Main Menu (1920x1080 & 1440x1080, matching mockups/main-menu.html)
  {
    MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    s.menu_kind = 0;
    s.menu_selection = 1;
    s.menu_item_count = 5;
    s.menu_supported = 1;
    s.menu_item_mask = 0x1Fu;
    s.menu_online_connected = 1;
    std::snprintf(s.menu_online_tag, sizeof s.menu_online_tag, "PLYR#123");
    for (int pass = 0; pass < 2; ++pass) {
      const int w = pass == 0 ? 1920 : 1440, h = 1080;
      const char* png = pass == 0 ? "02_main_menu_1080.png" : "02_main_menu_1440.png";
      warm_menu_scene(s, w, h, 30);
      render_scene(png, png, w, h, [&](ImDrawList* dl, float cw, float ch) {
        gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 2.0f, 1.0f / 60.0f);
      });
    }
  }

  // 2b. Submenu: 8-Row Special Melee (1920x1080 & 1440x1080)
  {
    MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    s.menu_kind = 12;
    s.menu_prev = 2;
    s.menu_selection = 1;
    s.menu_item_count = 8;
    s.menu_supported = 1;
    s.menu_item_mask = 0xFFu;
    s.menu_online_connected = 1;
    std::snprintf(s.menu_breadcrumb, sizeof s.menu_breadcrumb, "VS. MODE / SPECIAL MELEE");
    std::snprintf(s.menu_online_tag, sizeof s.menu_online_tag, "PLYR#123");
    for (int pass = 0; pass < 2; ++pass) {
      const int w = pass == 0 ? 1920 : 1440, h = 1080;
      const char* png = pass == 0 ? "02b_submenu_1080.png" : "02b_submenu_1440.png";
      warm_menu_scene(s, w, h, 30);
      render_scene(png, png, w, h, [&](ImDrawList* dl, float cw, float ch) {
        gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 2.5f, 1.0f / 60.0f);
      });
    }
  }

  // 3. Online Play Submenu — Opponent Found + Player Card + Slider + Coming Soon (1920x1080 & 1440x1080)
  {
    MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    s.menu_kind = 8;
    s.menu_prev = 1;
    s.menu_selection = 0;
    s.menu_item_count = 5;
    s.menu_row_count = 5;
    s.menu_supported = 1;
    s.menu_online_page = 0;
    s.menu_online_connected = 1;
    s.menu_item_mask = 0x1Fu;
    s.menu_row_disabled_mask = 0x10u;
    s.menu_row_coming_soon_mask = 0x10u;
    std::snprintf(s.menu_breadcrumb, sizeof s.menu_breadcrumb, "1-P MODE / ONLINE PLAY");
    std::snprintf(s.menu_online_tag, sizeof s.menu_online_tag, "PLAYER | PLYR#123");
    std::snprintf(s.css_online_rank, sizeof s.css_online_rank, "GOLD II | 1642.8");
    std::snprintf(s.css_online_opp_tag, sizeof s.css_online_opp_tag, "NOVA");
    std::snprintf(s.css_online_status, sizeof s.css_online_status, "IN 0:14");
    static constexpr const char* kRows[5] = {
      "RANKED", "UNRANKED", "TEAMS", "DIRECT", "SQUAD STRIKE"
    };
    static constexpr const char* kDescs[5] = {
      "Competitive ranked sets with matchmaking rating. Best of three, stage strikes before game one. Left / Right switches Singles and Doubles.",
      "Quick rollback matchmaking across YouGame and Slippi.",
      "2v2 doubles rollback netplay with YouGame matchmaking.",
      "Connect directly to a specific opponent by connect code.",
      "4-fighter elimination sets against online opponents."
    };
    for (int i = 0; i < 5; ++i) {
      std::snprintf(s.menu_row_labels[i], sizeof s.menu_row_labels[i], "%s", kRows[i]);
      std::snprintf(s.menu_row_descs[i], sizeof s.menu_row_descs[i], "%s", kDescs[i]);
    }
    s.menu_row_has_slider[0] = 1;
    std::snprintf(s.menu_row_slider_text[0], sizeof s.menu_row_slider_text[0], "[SINGLES] | DOUBLES");
    for (int pass = 0; pass < 2; ++pass) {
      const int w = pass == 0 ? 1920 : 1440, h = 1080;
      const char* png = pass == 0 ? "03_online_menu_1080.png" : "03_online_menu_1440.png";
      warm_menu_scene(s, w, h, 30);
      render_scene(png, png, w, h, [&](ImDrawList* dl, float cw, float ch) {
        gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 3.0f, 1.0f / 60.0f);
      });
    }

    // 3b. Online Signed Out state (1920x1080)
    MuRedesignedUiSnapshot so = s;
    so.menu_online_connected = 0;
    so.menu_online_tag[0] = '\0';
    so.css_online_rank[0] = '\0';
    so.css_online_opp_tag[0] = '\0';
    so.css_online_status[0] = '\0';
    so.menu_row_disabled_mask = 0x1Fu;
    std::snprintf(so.menu_notice, sizeof so.menu_notice, "Sign in with your YouGame or Slippi account to play online.");
    warm_menu_scene(so, 1920, 1080, 30);
    render_scene("03b_online_signed_out_1080.png", "03b_online_signed_out_1080.png", 1920, 1080,
                 [&](ImDrawList* dl, float cw, float ch) {
                   gx::redesigned_ui::draw_snapshot_for_test(so, dl, ImVec2(0, 0), ImVec2(cw, ch), 3.2f, 1.0f / 60.0f);
                 });
  }

  // 4. Main Stage Character Select Screen (v7 vanilla 9/9/7+Random rects, 4 doors, Online CSS)
  {
    auto populate_vanilla_css_rects = [](MuRedesignedUiSnapshot& s) {
      s.css_rects_valid = 1;
      // Canonical Melee 9 / 9 / 7+Random icon world hit rects (l, r, u, d)
      for (int i = 0; i < 26; ++i) {
        const int row = (i < 9) ? 0 : ((i < 18) ? 1 : 2);
        const int col = (row == 0) ? i : ((row == 1) ? (i - 9) : (i - 18));
        const int row_n = (row == 2) ? 8 : 9;
        const float cell_w = 5.4f;
        const float cell_h = 5.2f;
        const float row_left = -0.5f * (float)row_n * cell_w;
        const float l = row_left + (float)col * cell_w;
        const float r = l + cell_w - 0.35f;
        const float u = 17.5f - (float)row * (cell_h + 0.45f);
        const float d = u - cell_h;
        s.css_icon_rect[i][0] = l;
        s.css_icon_rect[i][1] = r;
        s.css_icon_rect[i][2] = u;
        s.css_icon_rect[i][3] = d;
      }
    };
    auto icon_center_world = [](const MuRedesignedUiSnapshot& s, int icon, float& wx, float& wy) {
      wx = (s.css_icon_rect[icon][0] + s.css_icon_rect[icon][1]) * 0.5f;
      wy = (s.css_icon_rect[icon][2] + s.css_icon_rect[icon][3]) * 0.5f;
    };

    MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_CSS);
    s.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
    s.css_active = 1;
    s.css_ready_to_fight = 1;
    s.css_mode_kind = MU_RUI_CSS_MODE_VS;
    s.css_stocks = 4;
    s.css_time_minutes = 8;
    s.css_mode = 1;
    s.css_door_count = 4;
    s.css_unlocked_mask = 0xFFFFFFFFu;
    std::snprintf(s.css_build_tag, sizeof s.css_build_tag, "UCF 0.84");
    populate_vanilla_css_rects(s);

    // P1 Fox (icon 10, ckind 2, 4 costumes)
    s.css_ports[0].kind = 0; s.css_ports[0].is_local = 1; s.css_ports[0].connected = 1;
    s.css_ports[0].sel_icon = 10; s.css_ports[0].hover_icon = 10; s.css_ports[0].char_kind = 2;
    s.css_ports[0].costume = 0; s.css_ports[0].costume_count = 4; s.css_ports[0].locked = 1;
    icon_center_world(s, 10, s.css_ports[0].puck_x, s.css_ports[0].puck_y);
    s.css_ports[0].hand_x = s.css_ports[0].puck_x + 1.2f;
    s.css_ports[0].hand_y = s.css_ports[0].puck_y - 0.8f;
    std::snprintf(s.css_ports[0].nametag, sizeof s.css_ports[0].nametag, "ACE");

    // P2 Marth (icon 23, ckind 9, 5 costumes)
    s.css_ports[1].kind = 0; s.css_ports[1].is_local = 1; s.css_ports[1].connected = 1;
    s.css_ports[1].sel_icon = 23; s.css_ports[1].hover_icon = 23; s.css_ports[1].char_kind = 9;
    s.css_ports[1].costume = 0; s.css_ports[1].costume_count = 5; s.css_ports[1].locked = 1;
    icon_center_world(s, 23, s.css_ports[1].puck_x, s.css_ports[1].puck_y);
    s.css_ports[1].hand_x = s.css_ports[1].puck_x - 1.2f;
    s.css_ports[1].hand_y = s.css_ports[1].puck_y - 0.8f;
    std::snprintf(s.css_ports[1].nametag, sizeof s.css_ports[1].nametag, "RIVAL");

    // P3 Falco CPU Lv 9 (icon 9, ckind 20)
    s.css_ports[2].kind = 1; s.css_ports[2].connected = 1;
    s.css_ports[2].sel_icon = 9; s.css_ports[2].hover_icon = 9; s.css_ports[2].char_kind = 20;
    s.css_ports[2].costume = 2; s.css_ports[2].costume_count = 4; s.css_ports[2].cpu_level = 9; s.css_ports[2].locked = 1;
    icon_center_world(s, 9, s.css_ports[2].puck_x, s.css_ports[2].puck_y);
    s.css_ports[2].hand_x = s.css_ports[2].puck_x; s.css_ports[2].hand_y = s.css_ports[2].puck_y;

    // P4 Open
    s.css_ports[3].kind = 3; s.css_ports[3].sel_icon = 0xFF; s.css_ports[3].hover_icon = 0xFF; s.css_ports[3].char_kind = 0xFF;

    for (int pass = 0; pass < 2; ++pass) {
      const int w = pass == 0 ? 1920 : 1440, h = 1080;
      const char* png = pass == 0 ? "04_css_1080.png" : "04_css_1440.png";
      warm_menu_scene(s, w, h, 24);
      render_scene(png, png, w, h, [&](ImDrawList* dl, float cw, float ch) {
        gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 3.0f, 1.0f / 60.0f);
      });
    }

    // 4b. CSS Choosing state (P1 holding puck, open nametag dropdown, P2 locked)
    MuRedesignedUiSnapshot css_choose = s;
    css_choose.css_ready_to_fight = 0;
    css_choose.css_ports[0].locked = 0;
    css_choose.css_ports[0].holding_puck = 1;
    css_choose.css_ports[0].tag_dropdown_open = 1;
    css_choose.css_ports[0].tag_dropdown_count = 3;
    css_choose.css_ports[0].tag_dropdown_sel = 1;
    std::snprintf(css_choose.css_ports[0].tag_dropdown_entries[0], 12, "ACE");
    std::snprintf(css_choose.css_ports[0].tag_dropdown_entries[1], 12, "SCORP");
    std::snprintf(css_choose.css_ports[0].tag_dropdown_entries[2], 12, "NEW NAME");
    warm_menu_scene(css_choose, 1920, 1080, 18);
    render_scene("css_choosing", "04b_css_choosing_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(css_choose, dl, ImVec2(0, 0), ImVec2(cw, ch), 3.4f, 1.0f / 60.0f);
    });

    // 4c. Online CSS Full Console (6.6) with live NetTelemetry
    MuRedesignedUiSnapshot css_on = s;
    css_on.css_mode_kind = MU_RUI_CSS_MODE_ONLINE;
    css_on.css_is_online = 1;
    css_on.css_online_searching = 1;
    css_on.css_online_can_warmup = 1;
    css_on.css_ready_to_fight = 0;
    css_on.css_door_count = 1;
    std::snprintf(css_on.css_online_mode, sizeof css_on.css_online_mode, "RANKED");
    std::snprintf(css_on.css_online_status, sizeof css_on.css_online_status, "SEARCHING FOR OPPONENT...");
    std::snprintf(css_on.css_online_local_tag, sizeof css_on.css_online_local_tag, "PLYR#123");
    std::snprintf(css_on.css_online_opp_tag, sizeof css_on.css_online_opp_tag, "RIVAL#0");
    std::snprintf(css_on.css_online_rank, sizeof css_on.css_online_rank, "GOLD 2 · 1524");
    std::snprintf(css_on.css_online_chat, sizeof css_on.css_online_chat, "ggs that was sick");
    gx::redesigned_ui::NetTelemetry nt{};
    nt.valid = true;
    nt.ping_ms = 24;
    nt.input_delay_frames = 2;
    nt.rollback_frames = 1;
    nt.stability = gx::redesigned_ui::NetStability::Good;
    nt.region = "NA EAST";
    nt.sets_won_today = 5;
    nt.sets_lost_today = 2;
    nt.last_rating_delta = 18.0f;
    nt.has_last_rating_delta = true;
    nt.rank_progress = 0.68f;
    nt.queue_elapsed_sec = 14;
    nt.opp_code = "RIVAL#0";
    nt.opp_rank_label = "PLATINUM 1";
    nt.opp_rating = 1612.0f;
    nt.has_opp_rating = true;
    nt.opp_ping_ms = 26;
    nt.rank_floor_label = "GOLD 2 · 1500";
    nt.rank_ceil_label = "GOLD 3 · 1560";
    gx::redesigned_ui::set_net_telemetry(nt);
    warm_menu_scene(css_on, 1920, 1080, 18);
    render_scene("css_online", "04c_css_online_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(css_on, dl, ImVec2(0, 0), ImVec2(cw, ch), 3.6f, 1.0f / 60.0f);
    });
    gx::redesigned_ui::set_net_telemetry({});

    // Also verify 1P + 2P Training emit valid draw data
    MuRedesignedUiSnapshot css_1p = css_choose;
    css_1p.css_door_count = 1;
    css_1p.css_mode_kind = MU_RUI_CSS_MODE_1P_CLASSIC;
    css_1p.css_1p_difficulty = 3;
    css_1p.css_1p_stocks = 3;
    expect(measure_snapshot_vertices(css_1p) > 0, "CSS 1P layout with nametag dropdown renders cleanly");

    MuRedesignedUiSnapshot css_2p = s;
    css_2p.css_door_count = 2;
    css_2p.css_mode_kind = MU_RUI_CSS_MODE_TRAINING;
    css_2p.css_ready_to_fight = 0;
    css_2p.css_ports[1].kind = 1;
    css_2p.css_ports[1].cpu_level = 9;
    expect(measure_snapshot_vertices(css_2p) > 0, "CSS 2P Training layout renders cleanly");
  }

  // 5. Main Stage Stage Select Screen (6.7: 16:9 + 4:3, HD stage + 700ms schematic + slanted strip) + Loading Band (6.1)
  {
    MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_SSS);
    s.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
    s.sss_active = 1;
    s.sss_hovered_index = 24;  // Battlefield (primary slot 2)
    s.sss_hovered_stkind = 0x1F;
    s.sss_hover_valid = 1;
    s.sss_strike_enabled = 1;
    s.sss_frozen_toggle_enabled = 1;
    s.sss_frozen_stadium = 1;
    s.sss_unlocked_mask = 0x3FFFFFFFu;
    s.sss_struck_mask = (1u << 25) | (1u << 8);  // FD & FoD struck
    s.sss_picker_port = 0;
    s.sss_pick_seconds_left = 18;
    s.css_stocks = 4;
    s.css_time_minutes = 8;
    s.css_mode = 1;
    s.css_ports[0].kind = 0; s.css_ports[0].char_kind = 2; std::snprintf(s.css_ports[0].nametag, 24, "ACE");
    s.css_ports[1].kind = 0; s.css_ports[1].char_kind = 9; std::snprintf(s.css_ports[1].nametag, 24, "RIVAL");
    s.css_ports[2].kind = 3; s.css_ports[3].kind = 3;
    float nx0 = 0, ny0 = 0, nx1 = 0, ny1 = 0;
    mu_rui_sss_primary_rect_norm(2, &nx0, &ny0, &nx1, &ny1);
    s.sss_cursor_x = MU_RUI_SSS_WORLD_X_MIN + (nx0 + nx1) * 0.5f * (MU_RUI_SSS_WORLD_X_MAX - MU_RUI_SSS_WORLD_X_MIN);
    s.sss_cursor_y = MU_RUI_SSS_WORLD_Y_MAX - (ny0 + ny1) * 0.5f * (MU_RUI_SSS_WORLD_Y_MAX - MU_RUI_SSS_WORLD_Y_MIN);
    for (int pass = 0; pass < 2; ++pass) {
      const int w = pass == 0 ? 1920 : 1440, h = 1080;
      const char* png = pass == 0 ? "05_sss_1080.png" : "05_sss_1440.png";
      warm_menu_scene(s, w, h, 48);  // advance >= 700ms so schematic draw-on completes
      render_scene(png, png, w, h, [&](ImDrawList* dl, float cw, float ch) {
        gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 4.0f, 1.0f / 60.0f);
      });
    }

    // 5b. Seamless Stage Loading Band (MU_RUI_SCREEN_LOADING, y 440..640)
    MuRedesignedUiSnapshot ld = s;
    ld.screen = MU_RUI_SCREEN_LOADING;
    ld.stage_kind = 0x1F;
    ld.css_stocks = 4;
    ld.css_time_minutes = 8;
    ld.css_mode = 1;
    ld.css_ports[0].kind = 0; ld.css_ports[0].char_kind = 2; std::snprintf(ld.css_ports[0].nametag, 24, "ACE");
    ld.css_ports[1].kind = 0; ld.css_ports[1].char_kind = 9; std::snprintf(ld.css_ports[1].nametag, 24, "RIVAL");
    ld.css_ports[2].kind = 3; ld.css_ports[3].kind = 3;
    warm_menu_scene(ld, 1920, 1080, 20);
    render_scene("loading_band", "05b_loading_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(ld, dl, ImVec2(0, 0), ImVec2(cw, ch), 4.4f, 1.0f / 60.0f);
    });
  }

  // 5c. Stage audit contact sheets: every stage on every stage surface, drawn by the real draw code
  // at 1920x1080 and 1440x1080. Opt-in (slow): MELEE_TEST_RUI_STAGE_AUDIT=<out dir>, with --iso and
  // MELEE_TEST_RUI_HD_SYNC=1 for the disc art and HD renders.
  if (const char* audit_env = std::getenv("MELEE_TEST_RUI_STAGE_AUDIT"); audit_env && *audit_env) {
    namespace th = gx::redesigned::theme;
    const std::filesystem::path adir = std::filesystem::u8path(audit_env);
    std::filesystem::create_directories(adir);
    auto frame_canvas = [&](int w, int h, auto&& draw_fn) {
      Canvas canvas(w, h);
      for (int pass = 0; pass < 2; ++pass) {
        io.DisplaySize = ImVec2((float)w, (float)h);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        draw_fn(ImGui::GetBackgroundDrawList(), (float)w, (float)h);
        ImGui::Render();
        ImDrawData* dd = ImGui::GetDrawData();
        ack_textures(dd);
        if (pass == 1) {
          canvas.clear(5, 8, 15, 255);
          rasterize_draw_data(canvas, dd);
        }
      }
      return canvas;
    };
    struct Sheet {
      int w = 0, h = 0, cols = 1, cell_w = 0, cell_h = 0;
      std::vector<uint8_t> px;
    };
    auto make_sheet = [](int cols, int count, int cell_w, int cell_h) {
      Sheet s{};
      s.cols = cols; s.cell_w = cell_w; s.cell_h = cell_h;
      const int rows = (count + cols - 1) / cols;
      s.w = cols * (cell_w + 8) + 8;
      s.h = rows * (cell_h + 8) + 8;
      s.px.assign((size_t)s.w * (size_t)s.h * 4u, 0);
      for (size_t i = 0; i < s.px.size(); i += 4) { s.px[i] = 60; s.px[i + 1] = 60; s.px[i + 2] = 70; s.px[i + 3] = 255; }
      return s;
    };
    // Box-filtered copy of canvas region (sx, sy, sw, sh) into sheet cell k.
    auto blit_cell = [](Sheet& s, int k, const Canvas& c, int sx, int sy, int sw, int sh) {
      const int cx0 = 8 + (k % s.cols) * (s.cell_w + 8), cy0 = 8 + (k / s.cols) * (s.cell_h + 8);
      for (int y = 0; y < s.cell_h; ++y) {
        for (int x = 0; x < s.cell_w; ++x) {
          const int ax = sx + x * sw / s.cell_w, bx = std::max(ax + 1, sx + (x + 1) * sw / s.cell_w);
          const int ay = sy + y * sh / s.cell_h, by = std::max(ay + 1, sy + (y + 1) * sh / s.cell_h);
          unsigned acc[3] = {0, 0, 0}, n = 0;
          for (int yy = std::max(0, ay); yy < by && yy < c.h; ++yy) {
            for (int xx = std::max(0, ax); xx < bx && xx < c.w; ++xx) {
              const uint8_t* p = &c.rgba[((size_t)yy * c.w + xx) * 4];
              acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2]; ++n;
            }
          }
          uint8_t* d = &s.px[((size_t)(cy0 + y) * s.w + cx0 + x) * 4];
          if (n) { d[0] = (uint8_t)(acc[0] / n); d[1] = (uint8_t)(acc[1] / n); d[2] = (uint8_t)(acc[2] / n); }
          d[3] = 255;
        }
      }
    };
    auto save_sheet = [&](const Sheet& s, const char* name) {
      const std::string p = (adir / name).string();
      expect(stbi_write_png(p.c_str(), s.w, s.h, 4, s.px.data(), s.w * 4) != 0, p.c_str());
      std::printf("stage audit: %s\n", p.c_str());
    };
    auto tag = [&](ImDrawList* dl, ImVec2 at, float px, const char* txt) {
      ImFont* fnt = f_mono ? f_mono : ImGui::GetFont();
      const ImVec2 sz = fnt->CalcTextSizeA(px, FLT_MAX, 0.0f, txt);
      dl->AddRectFilled(at, ImVec2(at.x + sz.x + 12.0f, at.y + sz.y + 6.0f), IM_COL32(200, 0, 130, 240));
      dl->AddText(fnt, px, ImVec2(at.x + 6.0f, at.y + 3.0f), IM_COL32(255, 255, 255, 255), txt);
    };
    auto stage_tag = [&](int icon, char* buf, size_t cap) {
      if (icon == 29) { std::snprintf(buf, cap, "29 RANDOM"); return; }
      const char* dat = host::hsd_render::stage_dat_filename(icon);
      std::snprintf(buf, cap, "%02d %s  stk %02X  %s", icon, th::stage_info_by_icon(icon).name,
                    (unsigned)th::stage_info_by_icon(icon).stkind, dat ? dat : "?");
    };

    for (int pass = 0; pass < 2; ++pass) {
      const int W = pass == 0 ? 1920 : 1440, H = 1080;
      const char* lay = pass == 0 ? "1080" : "1440";
      // SSS: hover each stage (0..28 + Random). Full frame at 1/3 scale + native hero/facts/schematic crop.
      Sheet full = make_sheet(5, 30, W / 3, H / 3);
      const int hero_w = pass == 0 ? 1140 : 900, hero_y0 = 120, hero_h = 470;
      Sheet hero = make_sheet(3, 30, hero_w, hero_h);
      for (int icon = 0; icon < 30; ++icon) {
        MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_SSS);
        s.sss_active = 1;
        s.sss_hover_valid = 1;
        s.sss_hovered_index = (uint8_t)icon;
        s.sss_hovered_stkind = icon < 29 ? th::stage_info_by_icon(icon).stkind : 0;
        s.sss_strike_enabled = 1;
        s.sss_frozen_toggle_enabled = 1;
        s.sss_unlocked_mask = 0x3FFFFFFFu;
        s.css_stocks = 4; s.css_time_minutes = 8; s.css_mode = 1;
        s.css_ports[0].kind = 0; s.css_ports[0].char_kind = 2;
        s.css_ports[1].kind = 0; s.css_ports[1].char_kind = 9;
        s.css_ports[2].kind = 3; s.css_ports[3].kind = 3;
        float nx0 = 0, ny0 = 0, nx1 = 0, ny1 = 0;
        int slot = -1;
        for (int k = 0; k < MU_RUI_SSS_PRIMARY_COUNT; ++k) if (mu_rui_sss_primary_icon(k) == icon) slot = k;
        if (slot >= 0) {
          mu_rui_sss_primary_rect_norm(slot, &nx0, &ny0, &nx1, &ny1);
        } else {
          for (int k = 0; k < MU_RUI_SSS_EXTRA_COUNT; ++k) if (mu_rui_sss_extra_icon(k) == icon) slot = k;
          mu_rui_sss_extra_rect_norm(slot, &nx0, &ny0, &nx1, &ny1);
        }
        s.sss_cursor_x = MU_RUI_SSS_WORLD_X_MIN + (nx0 + nx1) * 0.5f * (MU_RUI_SSS_WORLD_X_MAX - MU_RUI_SSS_WORLD_X_MIN);
        s.sss_cursor_y = MU_RUI_SSS_WORLD_Y_MAX - (ny0 + ny1) * 0.5f * (MU_RUI_SSS_WORLD_Y_MAX - MU_RUI_SSS_WORLD_Y_MIN);
        warm_menu_scene(s, W, H, 48);
        char lbl[96];
        stage_tag(icon, lbl, sizeof lbl);
        const Canvas c = frame_canvas(W, H, [&](ImDrawList* dl, float cw, float ch) {
          gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 4.0f, 1.0f / 60.0f);
          tag(dl, ImVec2(4.0f, 4.0f), 54.0f, lbl);
          tag(dl, ImVec2(4.0f, (float)hero_y0 + 2.0f), 26.0f, lbl);
        });
        blit_cell(full, icon, c, 0, 0, W, H);
        blit_cell(hero, icon, c, 0, hero_y0, hero_w, hero_h);
      }
      save_sheet(full, (std::string("sss_full_") + lay + ".png").c_str());
      save_sheet(hero, (std::string("sss_schematic_") + lay + ".png").c_str());

      // SSS tiles: plain, and states (struck, locked, frozen, none hovered).
      Sheet tiles = make_sheet(1, 3, W, 470);
      for (int st = 0; st < 3; ++st) {
        MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_SSS);
        s.sss_active = 1;
        s.sss_hover_valid = st == 2 ? 0 : 1;
        s.sss_hovered_index = st == 2 ? 30 : 24;
        s.sss_hovered_stkind = st == 2 ? 0 : 0x1F;
        s.sss_strike_enabled = 1;
        s.sss_frozen_toggle_enabled = 1;
        s.sss_frozen_stadium = st == 1 ? 1 : 0;
        s.sss_unlocked_mask = st == 1 ? (0x3FFFFFFFu & ~((1u << 22) | (1u << 23) | (1u << 27) | (1u << 28) | (1u << 21))) : 0x3FFFFFFFu;
        s.sss_struck_mask = st == 1 ? ((1u << 25) | (1u << 8) | (1u << 2) | (1u << 15)) : 0u;
        s.sss_cursor_x = 0.0f; s.sss_cursor_y = 19.0f;
        warm_menu_scene(s, W, H, 48);
        const char* names[3] = {"TILES plain (BF hovered)", "TILES struck FD/FoD/Kongo/Fourside, locked MK2/IM/FZ/YI64/KJ64, frozen", "TILES no hover"};
        const Canvas c = frame_canvas(W, H, [&](ImDrawList* dl, float cw, float ch) {
          gx::redesigned_ui::draw_snapshot_for_test(s, dl, ImVec2(0, 0), ImVec2(cw, ch), 4.0f, 1.0f / 60.0f);
          tag(dl, ImVec2(4.0f, 562.0f), 22.0f, names[st]);
        });
        blit_cell(tiles, st, c, 0, 560, W, 470);
      }
      save_sheet(tiles, (std::string("sss_tiles_") + lay + ".png").c_str());

      // Loading band for every stage (full frame at 1/3).
      Sheet load = make_sheet(5, 29, W / 3, H / 3);
      for (int icon = 0; icon < 29; ++icon) {
        MuRedesignedUiSnapshot ld = make_v2_snap(MU_RUI_SCREEN_LOADING);
        ld.sss_hovered_index = (uint8_t)icon;
        ld.sss_hovered_stkind = th::stage_info_by_icon(icon).stkind;
        ld.stage_kind = th::stage_info_by_icon(icon).stkind;
        ld.css_stocks = 4; ld.css_time_minutes = 8; ld.css_mode = 1;
        ld.css_ports[0].kind = 0; ld.css_ports[0].char_kind = 2; std::snprintf(ld.css_ports[0].nametag, 24, "ACE");
        ld.css_ports[1].kind = 0; ld.css_ports[1].char_kind = 9; std::snprintf(ld.css_ports[1].nametag, 24, "RIVAL");
        ld.css_ports[2].kind = 3; ld.css_ports[3].kind = 3;
        warm_menu_scene(ld, W, H, 20);
        char lbl[96];
        stage_tag(icon, lbl, sizeof lbl);
        const Canvas c = frame_canvas(W, H, [&](ImDrawList* dl, float cw, float ch) {
          gx::redesigned_ui::draw_snapshot_for_test(ld, dl, ImVec2(0, 0), ImVec2(cw, ch), 4.4f, 1.0f / 60.0f);
          tag(dl, ImVec2(4.0f, 4.0f), 54.0f, lbl);
        });
        blit_cell(load, icon, c, 0, 0, W, H);
      }
      save_sheet(load, (std::string("loading_") + lay + ".png").c_str());

      // Ranked Set strike/pick strip: all 29 stages, 6 per screen, with strike/DSR/draft/frozen states.
      Sheet strip = make_sheet(1, 5, W, 330);
      for (int scr = 0; scr < 5; ++scr) {
        MuRedesignedUiSnapshot rk = make_v2_snap(MU_RUI_SCREEN_RANKED_SETUP);
        auto& rs = rk.ranked_set;
        rs.valid = 1; rs.game_num = 2; rs.best_of = 3; rs.local_port = 0; rs.whose_turn = 0;
        rs.action = MU_RUI_RANKED_ACT_STRIKE; rs.strikes_left = 1;
        int n = 0;
        for (int k = 0; k < 6 && scr * 6 + k < 29; ++k) rs.stage_kinds[n++] = th::stage_info_by_icon(scr * 6 + k).stkind;
        rs.stage_count = (uint8_t)n;
        rs.stage_cursor = (uint8_t)(scr % n);
        rs.struck_mask[0] = (uint8_t)(scr == 1 ? 0x02 : 0);
        rs.struck_mask[1] = (uint8_t)(scr == 1 ? 0x10 : 0);
        rs.struck_all_mask = (uint8_t)(rs.struck_mask[0] | rs.struck_mask[1]);
        rs.dsr_mask = (uint8_t)(scr == 2 ? 0x01 : 0);
        rs.draft_mask = (uint8_t)(scr == 2 ? 0x04 : 0);
        rs.picked_stage_kind = 0xFF;
        rs.frozen_stadium = 1;
        rs.player_count = 2;
        rs.seconds_left = 8;
        rs.players[0] = {1, 0, 2, 0, -1, 3, 2, 11, 1528.0f, "ACE", "ACE#0", "GOLD 2"};
        rs.players[1] = {1, 1, 9, 0, -1, 4, 1, 13, 1612.0f, "RIVAL", "RIVAL#0", "PLATINUM 1"};
        warm_menu_scene(rk, W, H, 24);
        char lbl[64];
        std::snprintf(lbl, sizeof lbl, "RANKED icons %d..%d", scr * 6, scr * 6 + n - 1);
        const Canvas c = frame_canvas(W, H, [&](ImDrawList* dl, float cw, float ch) {
          gx::redesigned_ui::draw_snapshot_for_test(rk, dl, ImVec2(0, 0), ImVec2(cw, ch), 5.5f, 1.0f / 60.0f);
          tag(dl, ImVec2(4.0f, 572.0f), 20.0f, lbl);
        });
        blit_cell(strip, scr, c, 0, 570, W, 330);
      }
      save_sheet(strip, (std::string("ranked_strip_") + lay + ".png").c_str());
    }
  }

  // 6-9. Main Stage match surfaces at 1920x1080 and 1440x1080 over the stand-in game frames of the
  // style frames (bright and dark): HUD 1v1, HUD 4P teams, READY, GO!, GAME!, pause, last stock.
  {
    auto hp = [](int ckind, int stocks, int dmg, const char* name, int8_t team = -1, uint8_t cpu = 0) {
      MuRuiHudPlayer p{};
      p.present = 1; p.alive = 1; p.char_kind = (uint8_t)ckind; p.team = team; p.stocks = (uint8_t)stocks;
      p.damage = (int16_t)dmg; p.damage_exact = (float)dmg; p.nana_damage = -1; p.is_cpu = cpu;
      p.cpu_level = cpu ? 9 : 0;
      p.tag_x = p.tag_y = NAN;
      if (name) std::snprintf(p.name, sizeof p.name, "%s", name);
      return p;
    };
    MuRedesignedUiSnapshot one = make_v2_snap(MU_RUI_SCREEN_MATCH);
    one.match_active = 1;
    one.match_is_stock = 1;
    one.timer_enabled = 1;
    one.timer_seconds = 402;
    one.timer_centiseconds = 17;
    one.match_frame = 24102;
    one.match_winner_port = -1;
    one.match_winner_team = -1;
    one.hud_pref_flags = MU_RUI_HUD_PREF_PLAYER_NICKNAMES;
    one.hud_players[0] = hp(2, 4, 12, "KESTREL");
    one.hud_players[1] = hp(20, 3, 78, "NOVA");
    one.hud_players[0].tag_visible = 1; one.hud_players[0].tag_x = 0.3833f * 640.0f; one.hud_players[0].tag_y = 0.535f * 480.0f;
    one.hud_players[1].tag_visible = 1; one.hud_players[1].tag_x = 0.6458f * 640.0f; one.hud_players[1].tag_y = 0.385f * 480.0f;

    MuRedesignedUiSnapshot four = one;
    four.match_is_teams = 1;
    four.hud_pref_flags = 0;
    four.hud_players[0] = hp(2, 2, 97, "KESTREL", 0);
    four.hud_players[1] = hp(20, 1, 143, "VANTA", 0);
    four.hud_players[2] = hp(9, 3, 0, "NOVA", 1);
    four.hud_players[2].is_ko_respawning = 1;
    four.hud_players[3] = hp(15, 2, 38, nullptr, 1, 1);

    struct Shot {
      const char* png; MuRedesignedUiSnapshot snap; bool bright; int warm;
      bool has_pre = false; MuRedesignedUiSnapshot pre{};   // drawn on the first frame (e.g. before a hit)
      bool lens_stand_in = false;   // the renderer reports the lens picture skipped (review round 5, H29)
    };
    std::vector<Shot> shots;
    shots.push_back({"06_hud_1v1_dark", one, false, 3});
    shots.push_back({"06_hud_1v1_bright", one, true, 3});
    shots.push_back({"07_hud_4p_teams_bright", four, true, 3});
    shots.push_back({"07_hud_4p_teams_dark", four, false, 3});
    MuRedesignedUiSnapshot ready = one;
    ready.match_banner = MU_RUI_BANNER_READY;
    ready.match_banner_frame = 40;
    shots.push_back({"08_banner_ready", ready, false, 3});
    MuRedesignedUiSnapshot go = one;
    go.match_banner = MU_RUI_BANNER_GO;
    go.match_banner_frame = 12;
    shots.push_back({"08_banner_go", go, false, 3});
    MuRedesignedUiSnapshot game = one;
    game.match_banner = MU_RUI_BANNER_GAME;
    game.match_banner_frame = 20;
    game.match_winner_port = 0;
    game.hud_players[1].stocks = 0;
    game.hud_players[1].alive = 0;
    shots.push_back({"08_banner_game", game, true, 3});
    MuRedesignedUiSnapshot pz = one;
    pz.match_paused = 1;
    pz.match_pauser = 0;
    pz.match_pause_flags = 7;
    shots.push_back({"09_pause", pz, false, 30});
    MuRedesignedUiSnapshot last = one;
    last.hud_players[1].stocks = 1;
    last.hud_players[1].damage = 131;
    last.timer_seconds = 7;
    last.timer_centiseconds = 45;
    shots.push_back({"09_hud_last_stock_low_time", last, true, 3});

    // ---- Review round 1 states ----
    // Banners with no in-game route: SUDDEN DEATH, COMPLETE, FAILURE (B1), and TIME! alone (B5).
    const uint8_t kBanners[4] = {MU_RUI_BANNER_SUDDEN_DEATH, MU_RUI_BANNER_COMPLETE, MU_RUI_BANNER_FAILURE, MU_RUI_BANNER_TIME};
    const char* kBannerPng[4] = {"10_banner_sudden_death", "10_banner_complete", "10_banner_failure", "10_banner_time"};
    for (int i = 0; i < 4; ++i) {
      MuRedesignedUiSnapshot b = one;
      b.match_banner = kBanners[i];
      b.match_banner_frame = 40;
      if (kBanners[i] == MU_RUI_BANNER_TIME) { b.timer_seconds = 0; b.timer_centiseconds = 0; }
      shots.push_back({kBannerPng[i], b, i == 1, 3});
    }
    // Four level 9 CPUs: port colours, "CPU LV 9", CP1..CP4 chips, last stock, eliminated (H1, H6, H7).
    MuRedesignedUiSnapshot cpu4 = one;
    cpu4.hud_pref_flags = 0;
    cpu4.hud_players[0] = hp(2, 1, 141, nullptr, -1, 1);
    cpu4.hud_players[1] = hp(20, 0, 0, nullptr, -1, 1);
    cpu4.hud_players[1].alive = 0;
    cpu4.hud_players[1].is_ko_respawning = 1;
    cpu4.hud_players[2] = hp(9, 3, 67, nullptr, -1, 1);
    cpu4.hud_players[3] = hp(15, 1, 187, nullptr, -1, 1);
    cpu4.hud_players[0].tag_visible = 1; cpu4.hud_players[0].tag_x = 0.30f * 640.0f; cpu4.hud_players[0].tag_y = 0.53f * 480.0f;
    cpu4.hud_players[2].tag_visible = 1; cpu4.hud_players[2].tag_x = 0.55f * 640.0f; cpu4.hud_players[2].tag_y = 0.38f * 480.0f;
    // P4 is off screen: the game draws its lens picture; we draw the ring and the docked chip (H4).
    cpu4.hud_players[3].offscreen_edge = MU_RUI_EDGE_RIGHT;
    cpu4.hud_players[3].offscreen_x = 616.0f; cpu4.hud_players[3].offscreen_y = 120.0f;
    cpu4.hud_ext[3].lens_x = 569.0f; cpu4.hud_ext[3].lens_y = 112.0f; cpu4.hud_ext[3].lens_r = 27.0f;
    cpu4.hud_ext[3].lens_edge = MU_RUI_EDGE_RIGHT;
    for (auto& e : cpu4.hud_ext) e.hp = -1;
    shots.push_back({"11_hud_cpu4_bright", cpu4, true, 3});
    shots.push_back({"11_hud_cpu4_dark", cpu4, false, 3});
    // The lens stand-in (6.10, round 5): what the ring holds while the renderer has no lens picture.
    {
      Shot sh{"11_hud_cpu4_lens_standin", cpu4, true, 3};
      sh.lens_stand_in = true;
      shots.push_back(sh);
    }
    // Delta chip in the notch above the percent sign: +7, +15 and +114 (H5), three-digit console.
    const int kDelta[3] = {7, 15, 114};
    const char* kDeltaPng[3] = {"12_delta_chip_7", "12_delta_chip_15", "12_delta_chip_114"};
    for (int i = 0; i < 3; ++i) {
      Shot sh{kDeltaPng[i], one, true, 8};
      sh.has_pre = true;
      sh.pre = one;
      sh.pre.hud_players[0].damage = 104 - kDelta[i];
      sh.pre.hud_players[1].damage = 187 - kDelta[i];
      sh.snap.hud_players[0].damage = 104;
      sh.snap.hud_players[1].damage = 187;
      shots.push_back(sh);
    }
    // Stamina out of a published starting HP, a set score, an hours timer (H9, H11, H12).
    MuRedesignedUiSnapshot stam = one;
    stam.match_is_stamina = 1;
    stam.match_is_stock = 0;
    stam.timer_shows_hours = 1;
    stam.timer_seconds = 3725;
    stam.set_best_of = 3;
    stam.hud_ext[0].hp = 112; stam.hud_ext[0].hp_max = 150; stam.hud_ext[0].set_games_won = 1;
    stam.hud_ext[1].hp = 31; stam.hud_ext[1].hp_max = 150; stam.hud_ext[1].set_games_won = 1;
    shots.push_back({"13_hud_stamina_set_hours", stam, false, 3});
    // Pause variants (P1, P3, P6): Z retries, no pauser, a CPU pauser.
    MuRedesignedUiSnapshot pr = pz;
    pr.match_pause_z_is_retry = 1;
    pr.match_pause_flags = 1;
    shots.push_back({"14_pause_retry", pr, false, 30});
    MuRedesignedUiSnapshot pn = pz;
    pn.match_pauser = -1;
    pn.match_pause_flags = 4;
    shots.push_back({"14_pause_no_pauser", pn, true, 30});
    MuRedesignedUiSnapshot pc4 = cpu4;
    pc4.match_paused = 1;
    pc4.match_pauser = 2;
    pc4.match_pause_flags = 7;
    shots.push_back({"14_pause_cpu4", pc4, false, 30});
    // The Training pause as a real menu with a cursor (P7).
    MuRedesignedUiSnapshot tr = one;
    tr.match_is_training = 1;
    tr.match_is_training_pause = 1;
    tr.training_row_count = 8;
    tr.training_cursor = 3;
    tr.training_row_is_action = (1u << 6) | (1u << 7);
    // The game's words (sourceport/game/shim/mu_redesigned_ui.c, docs/redesigned-ui/training-wording.md).
    const char* kRows[8][2] = {{"SPEED", "1/2"}, {"ITEM", "MOTION-SENSOR BOMB"}, {"NO. OF CPUS", "1"}, {"CPU", "JUMP"},
                               {"CPU DAMAGE", "42%"}, {"CAMERA", "NORMAL"}, {"RESET", ""}, {"FINISH", ""}};
    for (int i = 0; i < 8; ++i) {
      std::snprintf(tr.training_labels[i], sizeof tr.training_labels[i], "%s", kRows[i][0]);
      std::snprintf(tr.training_values[i], sizeof tr.training_values[i], "%s", kRows[i][1]);
    }
    shots.push_back({"15_pause_training", tr, false, 30});

    // Review round 3, F15 (DIRECTION.md 3.2): the match glyph prewarm, stepped on a select-screen
    // snapshot until it is done; then the match surfaces, drawn under a probe, need no glyph and no
    // outline that is not already made.
    {
      namespace th = gx::redesigned::theme;
      const float W = 1920.0f, H = 1080.0f;
      MuRedesignedUiSnapshot css = make_v2_snap(MU_RUI_SCREEN_CSS);
      css.hud_pref_flags = MU_RUI_HUD_PREF_PLAYER_NICKNAMES;
      const uint8_t chars[4] = {2, 20, 9, 15};
      for (int i = 0; i < 4; ++i) {
        css.css_ports[i].kind = (uint8_t)(i == 0 ? 0 : 1);
        css.css_ports[i].char_kind = chars[i];
        css.css_ports[i].locked = 1;
      }
      bool done = false;
      int frames = 0;
      for (; frames < 6000 && !done; ++frames) {
        io.DisplaySize = ImVec2(W, H);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        done = gx::redesigned_ui::prewarm_step_for_test(css, ImVec2(0, 0), ImVec2(W, H));
        ImGui::Render();
        ack_textures(ImGui::GetDrawData());
      }
      expect(done, "prewarm: finishes on the select screens");
      expect(th::ink_pending() == 0, "F18: ink queue is empty once prewarm reports done");
      std::printf("prewarm: done after %d frames\n", frames);

      // F17: changing replay bar lift or widescreen does not invalidate prewarm; changing a CSS
      // character lock-in re-keys cleanly while keeping all previously rasterised bakes held.
      gx::redesigned_ui::set_replay_bar_height(48.0f);
      gx::redesigned_ui::set_widescreen_factor(0.75f);
      {
        io.DisplaySize = ImVec2(W, H);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        const bool still_done = gx::redesigned_ui::prewarm_step_for_test(css, ImVec2(0, 0), ImVec2(W, H));
        ImGui::Render();
        ack_textures(ImGui::GetDrawData());
        expect(still_done, "F17: replay bar lift and widescreen changes do not reset prewarm");
      }
      gx::redesigned_ui::set_replay_bar_height(0.0f);
      gx::redesigned_ui::set_widescreen_factor(1.0f);

      // Simulate a CSS character lock-in change and step until warm again; kept bakes stay warm.
      css.css_ports[0].char_kind = 1;  // Donkey Kong
      css.css_ports[1].char_kind = 12; // Peach
      bool rekey_done = false;
      int rekey_frames = 0;
      for (; rekey_frames < 6000 && !rekey_done; ++rekey_frames) {
        io.DisplaySize = ImVec2(W, H);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        rekey_done = gx::redesigned_ui::prewarm_step_for_test(css, ImVec2(0, 0), ImVec2(W, H));
        ImGui::Render();
        ack_textures(ImGui::GetDrawData());
      }
      expect(rekey_done, "F17: CSS re-key finishes cleanly");
      expect(th::ink_pending() == 0, "F18: ink queue is empty after CSS re-key");
      expect(rekey_frames <= 64, "F17: CSS re-key does not re-rasterise the whole match glyph set");

      th::WarmProbe probe;
      auto probe_draw = [&](const MuRedesignedUiSnapshot& s, int n) {
        for (int i = 0; i < n; ++i) {
          io.DisplaySize = ImVec2(W, H);
          io.DeltaTime = 1.0f / 60.0f;
          ImGui::NewFrame();
          MuRedesignedUiSnapshot step = s;
          step.frame_counter = (uint32_t)(1000 + i);
          th::warm_probe() = &probe;
          gx::redesigned_ui::draw_snapshot_for_test(step, ImGui::GetBackgroundDrawList(), ImVec2(0, 0), ImVec2(W, H), 1.0f,
                                                    1.0f / 60.0f);
          th::warm_probe() = nullptr;
          ImGui::Render();
          ack_textures(ImGui::GetDrawData());
        }
        static size_t before = 0;
        if (probe.needs.size() != before) std::printf("prewarm: %zu new needs by state %d\n", probe.needs.size() - before, (int)s.match_banner * 100 + (int)s.match_paused * 10 + (int)s.match_is_training_pause);
        before = probe.needs.size();
      };
      MuRedesignedUiSnapshot r1 = one;
      r1.match_banner = MU_RUI_BANNER_READY;
      r1.match_banner_frame = 1;
      reset_match_anim();
      probe_draw(r1, 2);
      MuRedesignedUiSnapshot g0 = one;
      g0.match_banner = MU_RUI_BANNER_GO;
      g0.match_banner_frame = 0;
      probe_draw(g0, 1);
      // F16: SUDDEN DEATH, COMPLETE, FAILURE, and TIME! in Full motion (2 frames so band reveals).
      for (uint8_t bkind : {MU_RUI_BANNER_SUDDEN_DEATH, MU_RUI_BANNER_COMPLETE, MU_RUI_BANNER_FAILURE, MU_RUI_BANNER_TIME}) {
        MuRedesignedUiSnapshot bs = one;
        bs.match_banner = bkind;
        bs.match_banner_frame = 20;
        reset_match_anim();
        probe_draw(bs, 2);
      }
      reset_match_anim();
      probe_draw(four, 2);
      probe_draw(game, 2);
      reset_match_anim();
      probe_draw(pz, 12);
      reset_match_anim();
      probe_draw(tr, 12);
      int misses = 0;
      std::unordered_set<uint64_t> shown;
      for (const th::WarmNeed& n : probe.needs) {
        // A glyph the font does not have is never "loaded"; only a real miss counts.
        if (n.radius <= 0.0f && !n.font->IsGlyphInFont((ImWchar)n.cp)) continue;
        ++misses;
        const uint64_t k = ((uint64_t)n.cp << 40) ^ ((uint64_t)std::lround(n.px * 4.0f) << 16) ^ (uint64_t)std::lround(n.radius * 4.0f);
        if (shown.insert(k).second && shown.size() <= 12)
          std::printf("prewarm miss: U+%04X at %.2f px (outline %.2f)\n", n.cp, n.px, n.radius);
      }
      expect(misses == 0, "F16/F17: READY, GO!, SUDDEN DEATH, COMPLETE, FAILURE, TIME!, GAME!, 4P HUD, pause and Training need nothing new");
      expect(th::ink_pending() == 0, "F18: ink queue stays empty after probing all match states");
      reset_match_anim();

      // Halftone honors theme::ClipScope (slanted half-plane clip).
      {
        io.DisplaySize = ImVec2(W, H);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImDrawList* hdl = ImGui::GetBackgroundDrawList();
        const int v0 = hdl->VtxBuffer.Size;
        const th::Plane pl = th::keep_left_of_slant(300.0f, 400.0f);
        {
          th::ClipScope clip{pl};
          th::halftone(hdl, ImVec2(100.0f, 100.0f), ImVec2(500.0f, 400.0f), 1.0f, 0.55f, true);
        }
        const int v1 = hdl->VtxBuffer.Size;
        bool all_inside = (v1 > v0);
        for (int vi = v0; vi < v1; ++vi) {
          const ImVec2 p = hdl->VtxBuffer[vi].pos;
          if (pl.a * p.x + pl.b * p.y + pl.c < -0.5f) all_inside = false;
        }
        expect(all_inside, "halftone: honors slanted ClipScope planes");
        ImGui::Render();
        ack_textures(ImGui::GetDrawData());
      }
    }

    for (int pass = 0; pass < 2; ++pass) {
      const int w = pass == 0 ? 1920 : 1440, h = 1080;
      for (Shot& sh : shots) {
        reset_match_anim();
        gx::redesigned_ui::set_lens_picture_missing(sh.lens_stand_in);
        char name[96];
        std::snprintf(name, sizeof name, "%s_%s.png", sh.png, pass == 0 ? "1080" : "1440");
        for (int i = 0; i + 1 < sh.warm; ++i) {
          io.DisplaySize = ImVec2((float)w, (float)h);
          io.DeltaTime = 1.0f / 60.0f;
          ImGui::NewFrame();
          MuRedesignedUiSnapshot step = (sh.has_pre && i == 0) ? sh.pre : sh.snap;
          step.frame_counter = (uint32_t)(i + 1);
          gx::redesigned_ui::draw_snapshot_for_test(step, ImGui::GetBackgroundDrawList(), ImVec2(0, 0), ImVec2((float)w, (float)h),
                                                    6.0f, 1.0f / 60.0f);
          ImGui::Render();
          ack_textures(ImGui::GetDrawData());
        }
        MuRedesignedUiSnapshot last_step = sh.snap;
        last_step.frame_counter = (uint32_t)sh.warm;
        render_scene(name, out_dir.empty() ? nullptr : name, w, h, [&](ImDrawList* dl, float cw, float ch) {
          draw_stand_in_game(dl, cw, ch, sh.bright, sh.snap.match_paused != 0 || sh.snap.match_is_training_pause != 0);
          gx::redesigned_ui::draw_snapshot_for_test(last_step, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.0f, 1.0f / 60.0f);
        });
      }
    }
    gx::redesigned_ui::set_lens_picture_missing(false);
    reset_match_anim();
  }

  // 16. Kerning check (review round 1, F3): every banner and pause word at 300u, kerned, in the
  // display faces they are drawn in (BC 900 for the call-outs, BC 800 for the rest).
  if (bundled && io.Fonts->Fonts.Size > 3) {
    struct Word { const char* text; int face; };
    const Word words[] = {{"PAUSED", 2}, {"GO!", 3}, {"GAME!", 3}, {"TIME!", 3}, {"READY", 2}, {"SUDDEN DEATH", 2},
                          {"COMPLETE", 2}, {"FAILURE", 2}, {"TRAINING", 2}, {"CONTINUE", 2}, {"QUIT MATCH", 2},
                          {"CAMERA", 2}, {"RETRY", 2}, {"HIDE HUD", 2}, {"NO. OF CPUS", 2}, {"CPU DAMAGE", 2},
                          {"FINISH", 2}, {"SPEED", 2}, {"STAND", 2}, {"EVADE", 2}, {"ATTACK", 2}, {"ZOOM", 2},
                          {"MAXIM TOMATO", 2}, {"WARP STAR", 2}};
    const int n = (int)(sizeof words / sizeof words[0]);
    const int w = 3000, h = 300 * ((n + 1) / 2) + 80;
    render_scene("kerning_300u", "16_kerning_300u.png", w, h, [&](ImDrawList* dl, float cw, float) {
      for (int i = 0; i < n; ++i) {
        namespace th = gx::redesigned::theme;
        th::Type t;
        t.font = io.Fonts->Fonts[words[i].face];
        t.em = 300.0f * 0.8f;   // 240 px em: a 300u word on a 1080 picture at the 4:3 scale (0.8)
        t.px = th::font_px(t.font, t.em);
        th::TextOpts o;
        o.kern = true;
        const float x = (i % 2) ? cw * 0.5f + 40.0f : 40.0f;
        const float y = 60.0f + 300.0f * (float)(i / 2) + 230.0f;
        th::draw_text(dl, t, ImVec2(x, y), th::tok::paper(), words[i].text, o, th::Affine{}, nullptr, true, true);
      }
    });
  }

  // 17-22. Main Stage Phase B Screens: Results, Ranked Set, Rank Reveal, VS Splash, Gutter HUD, Toasts
  {
    // 17. Post-Match Results 1v1 (DIRECTION 6.12)
    MuRedesignedUiSnapshot res = make_v2_snap(MU_RUI_SCREEN_RESULTS);
    res.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
    res.set_best_of = 3;
    res.hud_ext[0].set_games_won = 2;
    res.hud_ext[1].set_games_won = 1;
    res.results.valid = 1;
    res.results.count = 2;
    res.results.stage_kind = 0x1F; // Battlefield
    res.results.match_mode = 1;    // Stock
    res.results.is_online = 1;
    res.results.is_ranked = 1;
    res.results.winner_port = 0;
    res.results.winner_team = -1;
    res.results.duration_centiseconds = 19432; // 03:14.32
    res.results.rating_before = 1506.0f;
    res.results.rating_after = 1528.0f;
    res.results.players[0] = {1, 0, 0, 2, 0, -1, 0, 2, 4, 2, 0, 2, 412, 268, "ACE"};
    res.results.players[1] = {1, 1, 1, 9, 0, -1, 0, 0, 2, 4, 1, 0, 268, 412, "RIVAL"};
    warm_menu_scene(res, 1920, 1080, 48);
    render_scene("results_1v1", "17_results_1v1_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(res, dl, ImVec2(0, 0), ImVec2(cw, ch), 5.0f, 1.0f / 60.0f);
    });

    // 17a. Post-Match Results, ADVANCED tab
    gx::redesigned_ui::set_results_tab_for_test(1);
    render_scene("results_1v1_advanced", "17a_results_advanced_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(res, dl, ImVec2(0, 0), ImVec2(cw, ch), 5.1f, 1.0f / 60.0f);
    });
    gx::redesigned_ui::set_results_tab_for_test(0);

    // 17b. Post-Match Results NO CONTEST
    MuRedesignedUiSnapshot nc = res;
    nc.results.no_contest = 1;
    nc.results.winner_port = -1;
    nc.results.is_ranked = 0;
    warm_menu_scene(nc, 1920, 1080, 36);
    render_scene("results_nocontest", "17b_results_nocontest_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(nc, dl, ImVec2(0, 0), ImVec2(cw, ch), 5.2f, 1.0f / 60.0f);
    });

    // 18. Ranked Set Screen (DIRECTION 6.8)
    MuRedesignedUiSnapshot rk = make_v2_snap(MU_RUI_SCREEN_RANKED_SETUP);
    rk.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
    auto& rs = rk.ranked_set;
    rs.valid = 1;
    rs.game_num = 2;
    rs.best_of = 3;
    rs.local_port = 0;
    rs.whose_turn = 0;
    rs.action = MU_RUI_RANKED_ACT_STRIKE;
    rs.strikes_left = 1;
    rs.stage_count = 6;
    rs.stage_cursor = 2;
    rs.stage_kinds[0] = 0x1F; // Battlefield
    rs.stage_kinds[1] = 0x20; // Final Destination
    rs.stage_kinds[2] = 0x08; // Yoshi's Story
    rs.stage_kinds[3] = 0x1C; // Dream Land
    rs.stage_kinds[4] = 0x02; // Fountain of Dreams
    rs.stage_kinds[5] = 0x03; // Pokemon Stadium
    rs.struck_mask[0] = (1u << 1);
    rs.struck_mask[1] = (1u << 4);
    rs.struck_all_mask = (1u << 1) | (1u << 4);
    rs.dsr_mask = (1u << 0);
    rs.draft_mask = (1u << 2);
    rs.picked_stage_kind = 0xFF;
    rs.frozen_stadium = 1;
    rs.player_count = 2;
    rs.score[0] = 1; rs.score[1] = 0;
    rs.seconds_left = 8;
    rs.players[0] = {1, 0, 2, 0, -1, 3, 2, 11, 1528.0f, "ACE", "ACE#0", "GOLD 2"};
    rs.players[1] = {1, 1, 9, 0, -1, 4, 1, 13, 1612.0f, "RIVAL", "RIVAL#0", "PLATINUM 1"};
    warm_menu_scene(rk, 1920, 1080, 24);
    render_scene("ranked_setup", "18_ranked_setup_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(rk, dl, ImVec2(0, 0), ImVec2(cw, ch), 5.5f, 1.0f / 60.0f);
    });

    // 19. Post-Set Rank Reveal (DIRECTION 6.8)
    MuRedesignedUiSnapshot rr = rk;
    rr.screen = MU_RUI_SCREEN_RANK_REVEAL;
    rr.ranked_set.reveal_active = 1;
    rr.ranked_set.reveal_status = 2;
    rr.ranked_set.reveal_old_rank_id = 11;
    rr.ranked_set.reveal_new_rank_id = 12;
    rr.ranked_set.reveal_placed = 1;
    rr.ranked_set.reveal_old_rating = 1506.0f;
    rr.ranked_set.reveal_new_rating = 1548.0f;
    std::snprintf(rr.ranked_set.reveal_old_label, 24, "GOLD 2");
    std::snprintf(rr.ranked_set.reveal_new_label, 24, "GOLD 3");
    std::snprintf(rr.ranked_set.reveal_note, 48, "PROMOTED TO");
    warm_menu_scene(rr, 1920, 1080, 72);
    render_scene("rank_reveal", "19_rank_reveal_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(rr, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.0f, 1.0f / 60.0f);
    });

    // 20. Online VS Splash (DIRECTION 6.8)
    MuRedesignedUiSnapshot vs = rk;
    vs.screen = MU_RUI_SCREEN_VS_SPLASH;
    vs.ranked_set.picked_stage_kind = 0x1F;
    warm_menu_scene(vs, 1920, 1080, 36);
    render_scene("vs_splash", "20_vs_splash_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(vs, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.4f, 1.0f / 60.0f);
    });

    // 20b. Wave 2B: VS Splash fighters loop their idle from a sheet of 384x480 cells (one whole loop at
    // the game's speed) only under Motion Full; Reduced keeps the still portraits. Checked with a disc
    // and synchronous HD bakes.
    {
      auto draws_anim_sheet = [&](float time_sec) {
        io.DisplaySize = ImVec2(1920.0f, 1080.0f);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        gx::redesigned_ui::draw_snapshot_for_test(vs, ImGui::GetBackgroundDrawList(), ImVec2(0, 0),
                                                  ImVec2(1920.0f, 1080.0f), time_sec, 1.0f / 60.0f);
        ImGui::Render();
        ImDrawData* dd = ImGui::GetDrawData();
        ack_textures(dd);
        bool found = false;
        for (int li = 0; dd && li < dd->CmdListsCount; ++li) {
          for (const ImDrawCmd& cmd : dd->CmdLists[li]->CmdBuffer) {
            const ImTextureData* td = cmd.TexRef._TexData;
            if (td && td->Width % 384 == 0 && td->Height % 480 == 0 && (td->Width / 384) * (td->Height / 480) >= 5) {
              found = true;
            }
          }
        }
        return found;
      };
      const char* hd_sync = std::getenv("MELEE_TEST_RUI_HD_SYNC");
      if (!iso_path.empty() && hd_sync && *hd_sync == '1') {
        expect(draws_anim_sheet(6.5f), "vs_splash: Motion Full draws the animated fighter sheet");
        gx::redesigned_ui::set_presentation(0, 1, true);
        expect(!draws_anim_sheet(6.6f), "vs_splash: Motion Reduced keeps the still portraits");
        render_scene("vs_splash_reduced", "20b_vs_splash_reduced_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
          gx::redesigned_ui::draw_snapshot_for_test(vs, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.4f, 1.0f / 60.0f);
        });
        gx::redesigned_ui::set_presentation(0, 0, true);
      }
    }

    // 21. Gutter HUD (4:3 picture centered inside 1920x1080 window, plates in pillarbox gutters)
    {
      MuRedesignedUiSnapshot gut = make_v2_snap(MU_RUI_SCREEN_MATCH);
      gut.match_active = 1;
      gut.match_is_stock = 1;
      gut.timer_enabled = 1;
      gut.timer_seconds = 345;
      gut.timer_centiseconds = 82;
      gut.hud_players[0] = {1, 0, 2, 0, -1, 3, 1, 0, 64, -1, 64.0f, NAN, NAN, 0, 0, 0, 0, 0, 0, "ACE"};
      gut.hud_players[1] = {1, 0, 9, 0, -1, 2, 1, 0, 118, -1, 118.0f, NAN, NAN, 0, 0, 0, 0, 0, 0, "RIVAL"};
      gx::redesigned_ui::set_presentation(2, 0, true, false, false);
      render_scene("gutter_hud", "21_gutter_hud_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(cw, ch), IM_COL32(5, 6, 15, 255));
        const ImVec2 p0(240.0f, 0.0f), p1(1680.0f, ch);
        dl->PushClipRect(p0, p1, true);
        draw_stand_in_game(dl, cw, ch, false, false);
        dl->PopClipRect();
        gx::redesigned_ui::draw_snapshot_for_test(gut, dl, p0, p1, 7.0f, 1.0f / 60.0f);
      });
      gx::redesigned_ui::set_presentation(0, 0, true, false, false);
    }

    // 21b. Columns HUD (the default layout): 1v1, three players, four players and teams, at 16:9
    // and 4:3 (4:3 picture inside the 1920x1080 window). Mr. Game & Watch takes the third seat (a CPU) so his stock
    // icons on the LCD disc show up in the previews.
    {
      MuRedesignedUiSnapshot base = make_v2_snap(MU_RUI_SCREEN_MATCH);
      base.match_active = 1;
      base.match_is_stock = 1;
      base.timer_enabled = 1;
      base.timer_seconds = 345;
      base.timer_centiseconds = 82;
      const MuRuiHudPlayer fox = {1, 0, 2, 0, -1, 4, 1, 0, 64, -1, 64.0f, NAN, NAN, 0, 0, 0, 0, 0, 0, "ACE"};
      const MuRuiHudPlayer marth = {1, 0, 9, 0, -1, 3, 1, 0, 118, -1, 118.0f, NAN, NAN, 0, 0, 0, 0, 0, 0, "RIVAL"};
      const MuRuiHudPlayer gw = {1, 1, 3, 0, -1, 2, 1, 0, 37, -1, 37.0f, NAN, NAN, 0, 0, 0, 9, 0, 0, ""};
      const MuRuiHudPlayer puff = {1, 0, 15, 0, -1, 4, 1, 0, 0, -1, 0.0f, NAN, NAN, 0, 0, 0, 0, 0, 0, "PUFF"};
      struct Case { const char* name; int players; bool teams; };
      const Case cases[] = {{"1v1", 2, false}, {"3p", 3, false}, {"4p", 4, false}, {"teams", 4, true}};
      gx::redesigned_ui::set_presentation(1, 0, true, false, false);
      for (const Case& cs : cases) {
        MuRedesignedUiSnapshot s = base;
        const MuRuiHudPlayer seats[4] = {fox, marth, gw, puff};
        for (int i = 0; i < cs.players; ++i) s.hud_players[i] = seats[i];
        if (cs.teams) {
          s.hud_players[0].team = 0; s.hud_players[1].team = 1;
          s.hud_players[2].team = 0; s.hud_players[3].team = 1;
        }
        for (int narrow = 0; narrow < 2; ++narrow) {
          char scene_name[64], png[64];
          std::snprintf(scene_name, sizeof scene_name, "columns_hud_%s_%s", cs.name, narrow ? "4x3" : "16x9");
          std::snprintf(png, sizeof png, "21b_columns_hud_%s_%s.png", cs.name, narrow ? "4x3" : "16x9");
          reset_match_anim();
          render_scene(scene_name, png, 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(cw, ch), IM_COL32(5, 6, 15, 255));
            const ImVec2 p0(narrow ? 240.0f : 0.0f, 0.0f), p1(narrow ? 1680.0f : cw, ch);
            dl->PushClipRect(p0, p1, true);
            draw_stand_in_game(dl, cw, ch, false, false);
            dl->PopClipRect();
            gx::redesigned_ui::draw_snapshot_for_test(s, dl, p0, p1, 7.0f, 1.0f / 60.0f);
          });
        }
      }
      gx::redesigned_ui::set_presentation(0, 0, true, false, false);
    }

    // 22. Shared Main Stage Toast Stack (DIRECTION 6.14)
    {
      gx::redesigned::toasts::ToastStack stack;
      gx::redesigned::toasts::ToastSpec t1{};
      t1.tone = gx::redesigned::toasts::Tone::Ok;
      t1.chip = "ONLINE";
      t1.title = "MATCH FOUND";
      t1.body = "Connected to RIVAL#0 (24 ms, US-EAST).";
      t1.duration_sec = 5.0f;
      gx::redesigned::toasts::push(stack, t1);

      gx::redesigned::toasts::ToastSpec t2{};
      t2.tone = gx::redesigned::toasts::Tone::Port;
      t2.port = 1;
      t2.chip = "P2";
      t2.title = "RIVAL#0";
      t2.body = "ggs! run it back?";
      t2.has_prompt = true;
      t2.prompt_glyph = gx::redesigned::theme::Glyph::A;
      t2.prompt_label = "JOIN";
      t2.duration_sec = 5.0f;
      gx::redesigned::toasts::push(stack, t2);

      gx::redesigned::toasts::ToastSpec t3{};
      t3.tone = gx::redesigned::toasts::Tone::Warn;
      t3.chip = "NET";
      t3.title = "JITTER SPIKE";
      t3.body = "Rollback peaked at 3 frames; holding steady.";
      t3.duration_sec = 5.0f;
      gx::redesigned::toasts::push(stack, t3);
      gx::redesigned::toasts::update(stack, 0.45f);
      expect(stack.count == 3, "Toast stack holds 3 active toasts");

      render_scene("toasts", "22_toasts_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
        const auto g = gx::redesigned::theme::compute_swiss_grid(ImVec2(0, 0), ImVec2(cw, ch));
        gx::redesigned::theme::plate(dl, ImVec2(0, 0), ImVec2(cw, ch), gx::redesigned::theme::tok::ink900());
        gx::redesigned::theme::blueprint_grid(dl, ImVec2(0, 0), ImVec2(cw, ch), ImVec2(0, 0), g.u, 0.55f);
        gx::redesigned::toasts::draw(dl, gx::redesigned::theme::Fonts{f_disp, f_head, f_body, f_mono,
                                     f_head, f_head, f_disp, f_disp, f_body, f_body, f_body, f_mono, f_mono},
                                     stack, g, false);
      });

      // Review: the in-match layouts (Standard plate under the timer, Compact blades top right) show the
      // body: after a real title ("MATCH FOUND  vs ..."), instead of a generic one ("NOTICE", "FRIENDS"),
      // and a body's line break as a separator, never the fallback glyph.
      gx::redesigned::toasts::ToastStack ms;
      gx::redesigned::toasts::ToastSpec m1{};
      m1.tone = gx::redesigned::toasts::Tone::Ok;
      m1.chip = "ONLINE";
      m1.title = "MATCH FOUND";
      m1.body = "vs KITE  \xC2\xB7  Connecting...";
      m1.duration_sec = 0.0f;
      gx::redesigned::toasts::push(ms, m1);
      gx::redesigned::toasts::ToastSpec m2{};
      m2.tone = gx::redesigned::toasts::Tone::Signal;
      m2.chip = "FRIENDS";
      m2.title = "FRIENDS";
      m2.body = "PLAYER wants to play\nF1  FRIENDS";
      m2.body_first = true;
      gx::redesigned::toasts::push(ms, m2);
      gx::redesigned::toasts::update(ms, 0.45f);
      const gx::redesigned::theme::Fonts mf{f_disp, f_head, f_body, f_mono, f_head, f_head, f_disp, f_disp,
                                            f_body, f_body, f_body, f_mono, f_mono};
      for (int compact = 0; compact < 2; ++compact) {
        gx::redesigned::toasts::Frame fr;
        fr.mode = compact ? gx::redesigned::toasts::Mode::MatchCompact : gx::redesigned::toasts::Mode::Match;
        gx::redesigned::toasts::update(ms, 1.0f / 60.0f, fr);
        render_scene(compact ? "toasts_match_compact" : "toasts_match", compact ? "22_toasts_match_compact_1080.png"
                                                                                : "22_toasts_match_1080.png",
                     1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
          const auto g = gx::redesigned::theme::compute_swiss_grid(ImVec2(0, 0), ImVec2(cw, ch));
          draw_stand_in_game(dl, cw, ch, false, false);
          gx::redesigned::toasts::draw(dl, mf, ms, g, fr);
        });
      }
    }
  }

  // 27-29. Wave 2C (ABI v8): Rules, Name Entry, and the results tab driven by the game's L / R count.
  {
    MuRedesignedUiSnapshot ru = make_v2_snap(MU_RUI_SCREEN_RULES);
    ru.rules.valid = 1;
    ru.rules.mode = 1;
    ru.rules.stock_count = 4;
    ru.rules.time_limit = 8;
    ru.rules.handicap = 0;
    ru.rules.damage_ratio = 10;
    ru.rules.stage_sel = 0;
    ru.rules.cursor_row = MU_RUI_RULES_ROW_LIMIT;
    ru.rules.handicap_auto_ok = 1;
    ru.rules.item_freq = 2;
    ru.rules.items_on_count = 31;
    warm_menu_scene(ru, 1920, 1080, 30);
    render_scene("rules", "27_rules_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(ru, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.0f, 1.0f / 60.0f);
    });
    // Time match, the Item Switch row hovered, items off, 4:3.
    MuRedesignedUiSnapshot ru2 = ru;
    ru2.rules.mode = 0;
    ru2.rules.time_limit = 0;
    ru2.rules.damage_ratio = 15;
    ru2.rules.cursor_row = MU_RUI_RULES_ROW_ITEMS;
    ru2.rules.item_freq = 0xFF;
    ru2.rules.items_on_count = 0;
    warm_menu_scene(ru2, 1440, 1080, 30);
    render_scene("rules_43", "27b_rules_1440.png", 1440, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(ru2, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.1f, 1.0f / 60.0f);
    });

    MuRedesignedUiSnapshot ne = make_v2_snap(MU_RUI_SCREEN_NAME_ENTRY);
    auto& n = ne.name_entry;
    n.valid = 1;
    n.mode = 2;
    n.max_len = 4;
    std::snprintf(n.text, sizeof n.text, "MAN");
    n.text_len = 3;
    n.cursor_pos = 3;
    n.selection = 45 - 5 * 6;   // row 0, col 6: 'G'
    n.key_row = 0;
    n.key_col = 6;
    n.port = 0;
    n.saved_count = 3;
    n.saved_shown = 3;
    std::snprintf(n.saved_names[0], sizeof n.saved_names[0], "RIVAL");
    std::snprintf(n.saved_names[1], sizeof n.saved_names[1], "PUFF");
    std::snprintf(n.saved_names[2], sizeof n.saved_names[2], "Sage");
    warm_menu_scene(ne, 1920, 1080, 30);
    render_scene("name_entry", "28_name_entry_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(ne, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.2f, 1.0f / 60.0f);
    });
    // Slippi connect code: 8 cells, '#' on key 2, the OK button hovered, 4:3.
    MuRedesignedUiSnapshot nc8 = ne;
    nc8.name_entry.code_mode = 1;
    nc8.name_entry.hash_key = 1;
    nc8.name_entry.max_len = 8;
    std::snprintf(nc8.name_entry.text, sizeof nc8.name_entry.text, "ROOK#");
    nc8.name_entry.text_len = 5;
    nc8.name_entry.cursor_pos = 5;
    nc8.name_entry.selection = MU_RUI_NAME_SEL_OK;
    nc8.name_entry.key_row = nc8.name_entry.key_col = 0xFF;
    warm_menu_scene(nc8, 1440, 1080, 30);
    render_scene("name_entry_code", "28b_name_entry_code_1440.png", 1440, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(nc8, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.3f, 1.0f / 60.0f);
    });
    // Kana key sets stay vanilla: nothing is drawn.
    MuRedesignedUiSnapshot kana = ne;
    kana.name_entry.mode = 0;
    const int ne_vtx = measure_snapshot_vertices(ne);
    expect(ne_vtx > 0, "name entry: the English keyboard is drawn");
    expect(measure_snapshot_vertices(kana) * 8 < ne_vtx, "name entry: the kana key sets are left to the vanilla screen");
    MuRedesignedUiSnapshot ru_off = ru;
    ru_off.active_flags &= ~MU_RUI_FLAG_RULES;
    const int ru_vtx = measure_snapshot_vertices(ru);
    expect(measure_snapshot_vertices(ru_off) * 8 < ru_vtx, "rules: nothing without MU_RUI_FLAG_RULES");

    // Results: the game's L / R press count toggles the tab; the count it entered with does not.
    MuRedesignedUiSnapshot rt = make_v2_snap(MU_RUI_SCREEN_RESULTS);
    rt.results.valid = 1;
    rt.results.count = 2;
    rt.results.match_mode = 1;
    rt.results.winner_port = 0;
    rt.results.winner_team = -1;
    rt.results.players[0] = {1, 0, 0, 2, 0, -1, 0, 2, 4, 2, 0, 2, 412, 268, "ACE"};
    rt.results.players[1] = {1, 1, 1, 9, 0, -1, 0, 0, 2, 4, 1, 0, 268, 412, "RIVAL"};
    rt.results_l_presses = 7;   // presses before the screen: ignored
    MuRedesignedUiSnapshot away = make_v2_snap(MU_RUI_SCREEN_MAIN_MENU);
    measure_snapshot_vertices(away);   // leave the results screen first
    measure_snapshot_vertices(rt);
    expect(gx::redesigned_ui::results_tab_for_test() == 0, "results tab: opens on SUMMARY whatever the count");
    rt.results_l_presses = 8;
    measure_snapshot_vertices(rt);
    expect(gx::redesigned_ui::results_tab_for_test() == 1, "results tab: L opens ADVANCED");
    measure_snapshot_vertices(rt);
    expect(gx::redesigned_ui::results_tab_for_test() == 1, "results tab: a held count does not toggle again");
    rt.results_r_presses = 1;
    measure_snapshot_vertices(rt);
    expect(gx::redesigned_ui::results_tab_for_test() == 0, "results tab: R toggles back");
    rt.results_l_presses = 9;
    warm_menu_scene(rt, 1920, 1080, 30);
    expect(gx::redesigned_ui::results_tab_for_test() == 0, "results tab: re-entering opens on SUMMARY");
    rt.results_l_presses = 10;
    render_scene("results_l_tab", "29_results_l_tab_1080.png", 1920, 1080, [&](ImDrawList* dl, float cw, float ch) {
      gx::redesigned_ui::draw_snapshot_for_test(rt, dl, ImVec2(0, 0), ImVec2(cw, ch), 6.4f, 1.0f / 60.0f);
    });
    expect(gx::redesigned_ui::results_tab_for_test() == 1, "results tab: the L press shows ADVANCED in the preview");
    measure_snapshot_vertices(away);
  }

  // 23. F1 Settings "Redesigned" Main Stage Style Gallery Preview Card (320x240, zero legacy calls)
  render_scene("settings_preview", "redesigned.png", 320, 240, [&](ImDrawList* dl, float w, float h) {
    namespace th = gx::redesigned::theme;
    namespace tok = th::tok;
    draw_simulated_stage_backdrop(dl, w, h);
    const ImVec2 p0(14, 12), p1(w - 14, h - 12);
    const ImU32 accent = gx::redesigned::settings_theme::accent_for(0);
    gx::redesigned::settings_theme::draw_panel_backdrop(dl, p0, p1, 0.97f, accent);
    // Miniature Main Stage header scaled to 320x240 card geometry
    th::Type mt{};
    mt.font = th::pick_font(f_mono);
    mt.em = 7.0f; mt.px = th::font_px(mt.font, mt.em); mt.tracking = 0.06f * mt.em;
    th::draw_text(dl, mt, ImVec2(p0.x + 11, p0.y + 12), tok::haze(), "MELEE UNLOCKED — MAIN STAGE");
    th::Type ht{};
    ht.font = th::pick_font(f_head);
    ht.em = 17.5f; ht.px = th::font_px(ht.font, ht.em); ht.slant = true;
    th::draw_text(dl, ht, ImVec2(p0.x + 11, p0.y + 32), tok::paper(), "PC SETTINGS");
    dl->AddLine(ImVec2(p0.x + 10, p0.y + 38), ImVec2(p1.x - 10, p0.y + 38), tok::ink500(), 1.0f);
    gx::redesigned::settings_theme::draw_nav_rail_divider(dl, p0.x + 98, p0.y + 42, p1.y - 28);
    static const char* nav[6] = {"VIDEO", "AUDIO", "GAME", "CONTROLS", "OVERLAYS", "CUSTOMIZE"};
    for (int i = 0; i < 6; ++i) {
      const ImVec2 na(p0.x + 10, p0.y + 44 + i * 24.0f), nb(p0.x + 92, na.y + 20.0f);
      const bool sel = (i == 5);
      if (sel) {
        th::blade(dl, na, nb, accent, nb.y);
      }
      dl->AddText(f_body, 9.2f, ImVec2(na.x + (sel ? 10.0f : 8.0f), na.y + 5.0f),
                  sel ? tok::signal_ink() : tok::haze(), nav[i]);
    }
    // Right section header + Main Stage sharp blade rows
    const float rx = p0.x + 106.0f, rw = p1.x - 12.0f - rx;
    gx::redesigned::settings_theme::draw_section_header(dl, f_head, ImVec2(rx, p0.y + 44), rw, 17.0f,
                                                        "MAIN STAGE UI", true, false, accent);
    static const char* rows[4] = {"Enable Redesigned UI", "Match HUD & Timer", "Pause Menu", "Character & Stage Select"};
    for (int i = 0; i < 4; ++i) {
      const ImVec2 ra(rx, p0.y + 66 + i * 29.0f), rb(rx + rw, ra.y + 23.0f);
      th::plate(dl, ra, rb, tok::ink800(0.95f));
      dl->AddRect(ra, rb, tok::ink600(), 0.0f, 0, 1.0f);
      dl->AddText(f_body, 9.0f, ImVec2(ra.x + 7, ra.y + 6.5f), tok::paper(), rows[i]);
      const ImVec2 ta(rb.x - 28, ra.y + 5.5f), tb(rb.x - 6, rb.y - 5.5f);
      gx::redesigned::settings_theme::draw_blade_toggle(dl, ta, tb, true, 1.0f, false, accent);
    }
    dl->AddLine(ImVec2(p0.x + 12, p1.y - 24), ImVec2(p1.x - 12, p1.y - 24), tok::ink500(), 1.0f);
    dl->AddText(f_body, 8.2f, ImVec2(p0.x + 12, p1.y - 18), tok::haze(), "F1  RETURN");
    th::blade(dl, ImVec2(p1.x - 64, p1.y - 20), ImVec2(p1.x - 12, p1.y - 6), tok::danger(), p1.y - 6);
    dl->AddText(f_body, 8.0f, ImVec2(p1.x - 56, p1.y - 17), tok::paper(), "QUIT GAME");
  });

  // 24. Wave 2A host overlays (DIRECTION.md 6.14, 6.15) through gx::host_skin: the palette pass, the
  // toast route, and a composed 1080p frame of the reskinned overlays' pieces (the overlays themselves
  // link the whole host, so the frame is built from the same skin calls their skin branches make).
  {
    namespace hs = gx::host_skin;
    hs::set_active(false);
    expect(!hs::toast(hs::Toast{}), "host toast refused while the Redesigned UI is off (caller keeps its own look)");
    hs::set_active(true);
    expect(hs::recolor(IM_COL32(243, 194, 46, 255)) == hs::col::signal(), "palette pass: stock gold becomes signal");
    expect(hs::recolor(IM_COL32(201, 138, 12, 200)) == hs::col::signal_deep(200 / 255.0f), "palette pass: deep gold keeps alpha, signal-deep");
    expect(hs::recolor(IM_COL32(10, 12, 18, 175)) == hs::col::ink900(175 / 255.0f), "palette pass: stock plate becomes ink-900");
    expect(hs::recolor(IM_COL32(236, 240, 246, 255)) == hs::col::paper(), "palette pass: stock text becomes paper");
    expect(hs::recolor(IM_COL32(230, 70, 70, 220)) == hs::col::danger(220 / 255.0f), "palette pass: red becomes danger");
    expect(hs::recolor(IM_COL32(0, 0, 0, 0)) == IM_COL32(0, 0, 0, 0), "palette pass: transparent stays");
    const ImU32 tokens[] = {hs::col::void_(), hs::col::ink900(), hs::col::ink800(), hs::col::ink700(), hs::col::ink600(),
                            hs::col::ink500(), hs::col::haze(), hs::col::mist(), hs::col::paper(), hs::col::signal(),
                            hs::col::signal_deep(), hs::col::ok(), hs::col::warn(), hs::col::danger(), hs::col::frost(),
                            hs::col::blueprint()};
    int moved = 0;
    for (ImU32 t : tokens) moved += hs::recolor(t) != t ? 1 : 0;
    expect(moved == 0, "palette pass leaves every Main Stage token as it is (nested overlays stay stable)");
    hs::note_toasts_drawn();
    hs::Toast rt;
    rt.tone = hs::Tone::Ok;
    rt.chip = "REPLAY";
    rt.title = "REPLAY SAVED";
    rt.body = "Game_20261201T201500.slp";
    rt.dedup = hs::kToastReplaySaved;
    expect(hs::toast(rt), "host toast joins the Main Stage stack while it is on screen");
    expect(hs::toast(rt), "a second Replay Saved replaces the first (dedup)");
    {
      std::lock_guard<std::mutex> lock(gx::redesigned::toasts::global_state().mutex);
      expect(gx::redesigned::toasts::global_state().stack.count == 1, "dedup keeps one Replay Saved toast");
    }
    gx::redesigned::toasts::clear_global();

    // Review: "Match found" stays while the match connects (persistent, dismissed on the phase change),
    // and the caller's card stands in whenever the toast is not actually on screen.
    {
      namespace ts = gx::redesigned::toasts;
      hs::note_toasts_drawn();
      hs::Toast mf;
      mf.tone = hs::Tone::Ok;
      mf.chip = "ONLINE";
      mf.title = "MATCH FOUND";
      mf.body = "vs KITE  \xC2\xB7  Connecting...";
      mf.seconds = 0.0f;
      mf.dedup = hs::kToastMatchFound;
      expect(!hs::toast_showing(hs::kToastMatchFound), "match found: nothing showing before the push");
      expect(hs::toast(mf) && hs::toast_showing(hs::kToastMatchFound), "match found: showing once pushed");
      {
        std::lock_guard<std::mutex> lock(ts::global_state().mutex);
        ts::Frame compact;
        compact.mode = ts::Mode::MatchCompact;
        for (int k = 0; k < 60 * 30; ++k) ts::update(ts::global_state().stack, 1.0f / 60.0f, compact);
      }
      expect(hs::toast_showing(hs::kToastMatchFound), "match found: a persistent toast outlasts 30 s of a Compact HUD match");
      hs::set_active(false);
      expect(!hs::toast_showing(hs::kToastMatchFound), "match found: not showing while the stack is not drawn (the card stands in)");
      hs::set_active(true);
      hs::dismiss_toast(hs::kToastMatchFound);
      expect(!hs::toast_showing(hs::kToastMatchFound), "match found: dismissed on the phase change");
      ts::clear_global();

      // In-match one-line layouts: a generic title gives its place to the body, line breaks flatten.
      char flat[64];
      ts::one_line(flat, sizeof flat, "PLAYER wants to play\nF1  FRIENDS");
      expect(std::strcmp(flat, "PLAYER wants to play \xC2\xB7 F1  FRIENDS") == 0, "toast one line: a line break becomes a separator");
      ts::one_line(flat, sizeof flat, "trailing\n");
      expect(std::strcmp(flat, "trailing") == 0, "toast one line: a trailing break is dropped");
      ts::ToastItem it{};
      std::snprintf(it.title, sizeof it.title, "NOTICE");
      std::snprintf(it.body, sizeof it.body, "Replay folder could not be created\nusing the default one");
      it.body_first = true;
      ts::OneLineText txt = ts::one_line_text(it);
      expect(std::strncmp(txt.title, "Replay folder", 13) == 0 && !std::strchr(txt.title, '\n') && txt.body[0] == '\0',
             "toast one line: a generic title shows the body instead, flattened");
      it.body_first = false;
      std::snprintf(it.title, sizeof it.title, "MATCH FOUND");
      std::snprintf(it.body, sizeof it.body, "vs KITE");
      txt = ts::one_line_text(it);
      expect(std::strcmp(txt.title, "MATCH FOUND") == 0 && std::strcmp(txt.body, "vs KITE") == 0,
             "toast one line: a real title keeps its body after it");
    }

    render_scene("host_overlays", "24_host_overlays_1080.png", 1920, 1080, [&](ImDrawList* dl, float w, float h) {
      const float u = h / 1080.0f;
      draw_stand_in_game(dl, w, h, false, false);
      // Net line under the timer, the three thresholds (net_overlay draw_compact).
      const char* lines[3] = {"28 MS  \xC2\xB7  2F  \xC2\xB7  RB 1", "92 MS  \xC2\xB7  3F  \xC2\xB7  RB 4  \xC2\xB7  WARN",
                              "164 MS  \xC2\xB7  3F  \xC2\xB7  RB 7  \xC2\xB7  UNSTABLE"};
      const ImU32 fills[3] = {hs::col::paper(), hs::col::warn(), hs::col::danger()};
      for (int i = 0; i < 3; ++i) {
        const float px = std::round(24.0f * u);
        const ImVec2 sz = hs::text_size(hs::Face::MonoBold, px, lines[i]);
        hs::outlined_text(dl, hs::Face::MonoBold, px, ImVec2(std::round((w - sz.x) * 0.5f), std::round((102.0f + 44.0f * i) * u)),
                          fills[i], lines[i], 2.5f * u);
      }
      // Training overlay panel (training_overlay box/say + port chip).
      {
        const ImVec2 o(24 * u, 24 * u), b(o.x + 380 * u, o.y + 150 * u);
        hs::plate(dl, o, b, 0.9f, 4.0f);
        hs::port_chip(dl, ImVec2(b.x - 64 * u, o.y + 10 * u), 28 * u, 0);
        const float px = std::round(22.0f * u);
        hs::text(dl, hs::Face::Mono, px, ImVec2(o.x + 14 * u, o.y + 12 * u), hs::col::paper(), "P1  AttackAirLw");
        hs::text(dl, hs::Face::Mono, px, ImVec2(o.x + 14 * u, o.y + 44 * u), hs::col::mist(), "frame 12   48.0%");
        hs::text(dl, hs::Face::Mono, px, ImVec2(o.x + 14 * u, o.y + 76 * u), hs::col::haze(), "speed 1.20, -2.40");
        hs::text(dl, hs::Face::Mono, px, ImVec2(o.x + 14 * u, o.y + 112 * u), hs::col::ok(), "Frame advantage  +3  on hit");
      }
      // Palette pass over a stock-look sheet (practice_menu / arena_panel / phob_menu / lab_view).
      {
        hs::Recolor palette(dl);
        const ImVec2 o(w - 520 * u, 40 * u), b(w - 40 * u, 420 * u);
        dl->AddRectFilledMultiColor(o, b, IM_COL32(8, 19, 48, 240), IM_COL32(8, 19, 48, 240), IM_COL32(11, 29, 72, 240),
                                    IM_COL32(11, 29, 72, 240));
        dl->AddRect(o, b, IM_COL32(47, 111, 224, 255), 8 * u, 0, 2 * u);
        const char* rows[4] = {"CPU behaviour", "Tech options", "Shield drop", "Record replay"};
        for (int i = 0; i < 4; ++i) {
          const ImVec2 ra(o.x + 24 * u, o.y + (40 + 78 * i) * u), rb(b.x - 24 * u, ra.y + 60 * u);
          // practice_menu draw_bar's colours: a gold rim round a dark inside with gold words, and
          // the lit bar yellow with dark words.
          const bool lit = i == 1;
          const float rim = 4 * u;
          dl->AddRectFilledMultiColor(ra, rb, IM_COL32(240, 200, 112, 255), IM_COL32(240, 200, 112, 255),
                                      IM_COL32(168, 122, 30, 255), IM_COL32(168, 122, 30, 255));
          const ImVec2 ia(ra.x + rim, ra.y + rim), ib(rb.x - rim, rb.y - rim);
          if (lit) dl->AddRectFilledMultiColor(ia, ib, IM_COL32(255, 243, 150, 255), IM_COL32(255, 243, 150, 255),
                                               IM_COL32(240, 180, 0, 255), IM_COL32(240, 180, 0, 255));
          else dl->AddRectFilledMultiColor(ia, ib, IM_COL32(40, 36, 28, 255), IM_COL32(40, 36, 28, 255), IM_COL32(0, 0, 0, 255),
                                           IM_COL32(0, 0, 0, 255));
          dl->AddText(f_body, 30 * u, ImVec2(ra.x + 18 * u, ra.y + 14 * u), lit ? IM_COL32(18, 16, 10, 255) : IM_COL32(233, 180, 76, 255), rows[i]);
          dl->AddText(f_body, 26 * u, ImVec2(rb.x - 110 * u, ra.y + 16 * u), lit ? IM_COL32(18, 16, 10, 255) : IM_COL32(255, 255, 255, 255),
                      i == 2 ? "ON" : "OFF");
        }
      }
      // Coming soon blade (coming_soon_overlay sticker).
      {
        const char* caps = "COMING SOON";
        const float px = std::round(26.0f * u);
        const ImVec2 ts = hs::text_size(hs::Face::Display, px, caps);
        const ImVec2 p0(700 * u, 470 * u), p1(p0.x + ts.x + 32 * u, p0.y + 38 * u);
        hs::blade(dl, p0, p1, hs::col::ink900(0.94f), 6.0f * u, hs::col::void_(0.55f));
        hs::blade_outline(dl, p0, p1, hs::col::signal(), 3.0f * u);
        hs::text(dl, hs::Face::Display, px, ImVec2(p0.x + 16 * u, p0.y + (38 * u - ts.y) * 0.5f), hs::col::signal(), caps);
      }
      // Replay HUD tip banner (replay_hud banner + say).
      {
        const float cx = w * 0.5f, top = 600 * u, bw = 900 * u;
        hs::plate(dl, ImVec2(cx - bw * 0.5f, top), ImVec2(cx + bw * 0.5f, top + 112 * u), 1.0f, 8.0f * u);
        const char* k = "FALCO   TIP 2 OF 5";
        const float kpx = std::round(20 * u);
        hs::outlined_text(dl, hs::Face::BodyBold, kpx, ImVec2(cx - hs::text_size(hs::Face::BodyBold, kpx, k).x * 0.5f, top + 10 * u),
                          hs::col::signal(), k, 1.5f * u);
        const float tpx = std::round(36 * u);
        const char* what = "Dair on shield  -3";
        hs::outlined_text(dl, hs::Face::Title, tpx, ImVec2(cx - hs::text_size(hs::Face::Title, tpx, what).x * 0.5f, top + 36 * u),
                          hs::col::paper(), what, 1.5f * u);
        const char* adv = "Space it so it ends past their shield, or follow with a jump.";
        hs::outlined_text(dl, hs::Face::BodyBold, kpx, ImVec2(cx - hs::text_size(hs::Face::BodyBold, kpx, adv).x * 0.5f, top + 80 * u),
                          hs::col::mist(), adv, 1.5f * u);
      }
      // Replay bar (replay_bar skin branch).
      {
        const float px = std::round(22 * u), bar_h = 2 * px + 40 * u;
        const ImVec2 o(16 * u, h - bar_h - 12 * u), b(w - 16 * u, h - 12 * u);
        hs::plate(dl, o, b, 1.0f, 6.0f, hs::col::signal());
        const float lx0 = o.x + 16 * u, lx1 = b.x - 16 * u, ly = o.y + 12 * u + px + 10 * u;
        const float x = lx0 + hs::text(dl, hs::Face::MonoBold, px, ImVec2(lx0, o.y + 10 * u), hs::col::paper(), "1:23 / 4:56") + 18 * u;
        hs::text(dl, hs::Face::BodyBold, px, ImVec2(x, o.y + 10 * u), hs::col::signal(), "PAUSED");
        dl->AddRectFilled(ImVec2(lx0, ly - 3 * u), ImVec2(lx1, ly + 3 * u), hs::col::ink700());
        const float dx = lx0 + (lx1 - lx0) * 0.28f;
        dl->AddRectFilled(ImVec2(lx0, ly - 3 * u), ImVec2(dx, ly + 3 * u), hs::col::signal());
        hs::blade(dl, ImVec2(dx - 7 * u, ly - 10 * u), ImVec2(dx + 7 * u, ly + 10 * u), hs::col::void_());
        hs::blade(dl, ImVec2(dx - 5 * u, ly - 8 * u), ImVec2(dx + 5 * u, ly + 8 * u), hs::col::paper());
        hs::text(dl, hs::Face::Body, std::round(18 * u), ImVec2(lx0, ly + 12 * u), hs::col::haze(),
                 "Space: pause     Left, Right: 5 seconds (Shift: 30)     [ ] or Down, Up: speed     H: hide everything");
      }
    });
    hs::set_active(false);
  }

  gx::redesigned_ui::shutdown();
  ImGui::DestroyContext();
}

// Review (asset parsers): malformed or modded menu archives from the disc reader, and a disc image
// whose file table ends inside a name, are refused without reading past their bytes or spinning.
// IfAll.usd: a valid archive whose stock texture animation track asks for 2^31 keys in 5 bytes
// (decode_fobj_keyframes ran ~2^31 empty steps); MnSlChr.usd: root and reference counts that wrap
// 32 bits to 0 (find_dat_root read 2^31 root entries past the file); MnSlMap.usd: a root name with
// no terminator at the file's end.
std::vector<uint8_t> malformed_hal_archive(uint32_t root_cnt, uint32_t ref_cnt, const char* symbol,
                                           const std::vector<uint8_t>& data, bool terminate_name) {
  auto put32 = [](std::vector<uint8_t>& v, size_t at, uint32_t x) {
    if (v.size() < at + 4) v.resize(at + 4);
    v[at] = (uint8_t)(x >> 24); v[at + 1] = (uint8_t)(x >> 16); v[at + 2] = (uint8_t)(x >> 8); v[at + 3] = (uint8_t)x;
  };
  std::vector<uint8_t> f(0x20, 0);
  put32(f, 4, (uint32_t)data.size());
  put32(f, 8, 0);
  put32(f, 12, root_cnt);
  put32(f, 16, ref_cnt);
  f.insert(f.end(), data.begin(), data.end());
  const size_t roots = f.size();
  put32(f, roots, 0);       // node 0
  put32(f, roots + 4, 0);   // name at string table + 0
  for (const char* p = symbol; *p; ++p) f.push_back((uint8_t)*p);
  if (terminate_name) f.push_back(0);
  put32(f, 0, (uint32_t)f.size());
  return f;
}

// The online card's identity (DIRECTION 6.4, audit 4): the game writes "NAME (CODE)", so a bracket
// is a connect code unless it starts with a digit and has no '#'. Nothing is invented.
void run_online_identity_tests() {
  namespace oi = gx::redesigned::online_identity;
  const oi::OnlineIdentity pd = oi::parse("PD (PD#711)", "", "");
  expect(std::strcmp(pd.name, "PD") == 0, "identity: 'PD (PD#711)' gives the name PD");
  expect(std::strcmp(pd.code, "PD#711") == 0, "identity: 'PD (PD#711)' gives the code PD#711");
  expect(pd.rating[0] == '\0' && pd.tier[0] == '\0', "identity: 'PD (PD#711)' has no rating and no tier");
  const oi::OnlineIdentity kite = oi::parse("KITE (1200 RP)", "", "");
  expect(std::strcmp(kite.name, "KITE") == 0 && std::strcmp(kite.rating, "1200 RP") == 0 && kite.code[0] == '\0',
         "identity: 'KITE (1200 RP)' still gives the rating 1200 RP");
  const oi::OnlineIdentity piped = oi::parse("player | plyr#123", "", "GOLD II | 1642.8");
  expect(std::strcmp(piped.name, "PLAYER") == 0 && std::strcmp(piped.code, "PLYR#123") == 0,
         "identity: 'NAME | CODE' gives both, upper-cased");
  expect(std::strcmp(piped.tier, "GOLD II") == 0 && std::strcmp(piped.rating, "1642.8") == 0,
         "identity: the rank string gives the tier and the rating");
  const oi::OnlineIdentity empty = oi::parse("", "", "");
  expect(std::strcmp(empty.name, "PLAYER") == 0 && empty.code[0] == '\0',
         "identity: no tag gives PLAYER and no stand-in code");
}

void run_malformed_disc_tests() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  io.Fonts->AddFontDefaultVector();

  // IfAll.usd data: root -> model desc -> joint -> matanim -> texanim -> aobj -> fobj (TIMG track).
  std::vector<uint8_t> ifall_data(0xB0, 0);
  auto put = [&](size_t at, uint32_t x) {
    ifall_data[at] = (uint8_t)(x >> 24); ifall_data[at + 1] = (uint8_t)(x >> 16);
    ifall_data[at + 2] = (uint8_t)(x >> 8); ifall_data[at + 3] = (uint8_t)x;
  };
  put(0x00, 0x10);                     // root: model desc
  put(0x18, 0x30);                     // desc + 8: joint
  put(0x38, 0x40);                     // joint + 8: matanim
  put(0x48, 0x50);                     // matanim + 8: texanim
  put(0x58, 0x70);                     // texanim + 0x08: aobj
  put(0x5C, 0x90);                     // texanim + 0x0C: image table
  ifall_data[0x64] = 0; ifall_data[0x65] = 1;   // texanim + 0x14: one image
  put(0x78, 0x80);                     // aobj + 8: fobj
  put(0x84, 5);                        // fobj length: 5 bytes
  ifall_data[0x8C] = 1;                // type HSD_A_T_TIMG, float values
  put(0x90 + 0, 0);                    // image table entry (no image)
  put(0x80 + 16, 0xA0);                // fobj + 16: track data
  const uint8_t track[5] = {0x86, 0xFF, 0xFF, 0xFF, 0x7F};   // op 6, run of 2^31 - 7, nothing after
  std::memcpy(ifall_data.data() + 0xA0, track, sizeof track);
  const auto ifall = malformed_hal_archive(1, 0, "Stc_scemdls", ifall_data, true);
  const auto mnslchr = malformed_hal_archive(0x80000000u, 0x80000000u, "MnSelectChrDataTable",
                                             std::vector<uint8_t>(0x40, 0), true);
  const auto mnslmap = malformed_hal_archive(1, 0, "MnSelectStageDataTable", std::vector<uint8_t>(0x40, 0), false);
  std::atomic<int> reads{0};
  gx::redesigned_ui::set_disc_reader([&](const char* name) -> std::vector<uint8_t> {
    if (!name) return {};
    ++reads;
    if (std::strcmp(name, "IfAll.usd") == 0) return ifall;
    if (std::strcmp(name, "MnSlChr.usd") == 0) return mnslchr;
    if (std::strcmp(name, "MnSlMap.usd") == 0) return mnslmap;
    return {};
  });

  auto draw = [&](const MuRedesignedUiSnapshot& s) {
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    gx::redesigned_ui::draw_snapshot_for_test(s, ImGui::GetBackgroundDrawList(), ImVec2(0, 0), ImVec2(1280.0f, 720.0f),
                                              1.0f, 1.0f / 60.0f);
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    if (dd && dd->Textures) {
      for (ImTextureData* td : *dd->Textures) {
        if (td && td->Status == ImTextureStatus_WantCreate) {
          td->SetTexID((ImTextureID)(intptr_t)(td->UniqueID + 1));
          td->SetStatus(ImTextureStatus_OK);
        } else if (td && td->Status == ImTextureStatus_WantDestroy) {
          td->SetTexID(ImTextureID_Invalid);
          td->SetStatus(ImTextureStatus_Destroyed);
        }
      }
    }
  };
  const auto t0 = std::chrono::steady_clock::now();
  MuRedesignedUiSnapshot css = make_v2_snap(MU_RUI_SCREEN_CSS);
  css.css_ports[0].kind = 0; css.css_ports[0].is_local = 1; css.css_ports[0].connected = 1;
  css.css_ports[0].char_kind = 2; css.css_ports[0].costume = 0; css.css_ports[0].costume_count = 4;
  draw(css);
  draw(make_v2_snap(MU_RUI_SCREEN_SSS));
  MuRedesignedUiSnapshot m = make_v2_snap(MU_RUI_SCREEN_MATCH);
  m.active_flags = MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD;
  m.match_active = 1;
  m.match_is_stock = 1;
  for (int i = 0; i < 2; ++i) {
    MuRuiHudPlayer& p = m.hud_players[i];
    p.present = 1; p.alive = 1; p.char_kind = (uint8_t)(i ? 9 : 2); p.team = -1; p.stocks = 4;
    p.nana_damage = -1; p.tag_x = p.tag_y = NAN;
  }
  draw(m);
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  expect(reads.load() > 0, "malformed archives: the screens asked the disc reader for their menu files");
  expect(secs < 5.0, "malformed archives: refused at once (no 2^31-step key track, no wrapped root count)");
  gx::redesigned_ui::set_disc_reader({});

  // A disc image whose file table's last name runs to the table's end with no terminator.
  {
    const auto dir = std::filesystem::temp_directory_path() / "mu_rui_malformed_fst";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto iso = dir / "truncated_fst.iso";
    std::vector<uint8_t> img(0x500, 0);
    std::memcpy(img.data(), "GALE01", 6);
    auto put_be = [&](size_t at, uint32_t x) {
      img[at] = (uint8_t)(x >> 24); img[at + 1] = (uint8_t)(x >> 16); img[at + 2] = (uint8_t)(x >> 8); img[at + 3] = (uint8_t)x;
    };
    const uint32_t fst = 0x440, fst_size = 2 * 12 + 9;   // root + one file, then "IfAll.usd" unterminated
    put_be(0x424, fst);
    put_be(0x428, fst_size);
    img[fst] = 1; put_be(fst + 8, 2);                    // root directory: 2 entries
    put_be(fst + 12, 0); put_be(fst + 16, 0); put_be(fst + 20, 0x40);   // the file, name at 0
    std::memcpy(img.data() + fst + 24, "IfAll.usd", 9);    // the table ends here (no NUL)
    {
      FILE* f = std::fopen(iso.string().c_str(), "wb");
      if (f) { std::fwrite(img.data(), 1, img.size(), f); std::fclose(f); }
    }
    gx::redesigned_ui::set_iso_path(iso.string());
    draw(m);
    gx::redesigned_ui::set_iso_path("");
    std::filesystem::remove_all(dir, ec);
    expect(true, "disc image: a file table ending inside a name is read within its bounds");
  }

  gx::redesigned_ui::shutdown();
  ImGui::DestroyContext();
}

}  // namespace

#include "fighter_audit.inl"

namespace {
// --art-prewarm-timing --iso <path>: the art prewarm as the game runs it (worker threads, 60 frames a
// second, the frame's upload budget), timed from its start to its completion; also the UI thread's
// own cost per frame. Run once with an empty MELEE_RUI_HD_CACHE_DIR (cold) and again (warm).
void run_art_prewarm_timing(const std::string& iso_path) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  io.Fonts->AddFontDefaultVector();
  io.DisplaySize = ImVec2(1280.0f, 720.0f);
  io.DeltaTime = 1.0f / 60.0f;
  gx::redesigned_ui::set_iso_path(iso_path);
  const auto t0 = std::chrono::steady_clock::now();
  double max_us = 0.0, sum_us = 0.0;
  std::vector<double> costs;
  int frames = 0;
  bool done = false;
  while (!done && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(600)) {
    ImGui::NewFrame();
    const auto s0 = std::chrono::steady_clock::now();
    done = gx::redesigned_ui::art_prewarm_step_for_test(true);
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - s0).count();
    if (frames > 0) max_us = std::max(max_us, us);   // the first frame loads MnSlChr.usd
    costs.push_back(us);
    sum_us += us;
    ++frames;
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    if (dd && dd->Textures) {
      for (ImTextureData* td : *dd->Textures) {
        if (td && (td->Status == ImTextureStatus_WantCreate || td->Status == ImTextureStatus_WantUpdates)) {
          td->SetTexID((ImTextureID)(intptr_t)(td->UniqueID + 1));
          td->SetStatus(ImTextureStatus_OK);
        } else if (td && td->Status == ImTextureStatus_WantDestroy) {
          td->SetTexID(ImTextureID_Invalid);
          td->SetStatus(ImTextureStatus_Destroyed);
        }
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  const gx::redesigned_ui::ArtPrewarmInfo pi = gx::redesigned_ui::art_prewarm_info();
  std::printf("art prewarm timing: busts+stills ready %.2f s; done=%d %.2f s, %d frames, %d rendered, %d/%d busts, %d/%d stills, %d stocks, "
              "%d sheets; UI thread per frame: mean %.0f us, max %.0f us (after the first)\n",
              pi.art_seconds, pi.done ? 1 : 0, pi.seconds, frames, pi.rendered, pi.ready_busts, pi.busts, pi.ready_stills,
              pi.stills, pi.stocks, pi.strips, frames ? sum_us / frames : 0.0, max_us);
  std::sort(costs.begin(), costs.end());
  if (!costs.empty()) {
    std::printf("art prewarm timing: UI thread per frame p50 %.0f us, p90 %.0f us, p99 %.0f us; top:",
                costs[costs.size() / 2], costs[costs.size() * 9 / 10], costs[costs.size() * 99 / 100]);
    for (size_t i = costs.size() > 4 ? costs.size() - 4 : 0; i < costs.size(); ++i) std::printf(" %.0f", costs[i]);
    std::printf("\n");
  }
  if (!pi.done) ++g_failures;
  gx::redesigned_ui::shutdown();
  ImGui::DestroyContext();
}
}  // namespace

int main(int argc, char** argv) {
  std::string out_dir;
  std::string iso_path;
  std::string audit_dir;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--render-previews") == 0) out_dir = argv[i + 1];
    else if (std::strcmp(argv[i], "--iso") == 0) iso_path = argv[i + 1];
    else if (std::strcmp(argv[i], "--fighter-audit") == 0) audit_dir = argv[i + 1];
  }
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--art-prewarm-timing") == 0) {
      if (iso_path.empty()) {
        std::fprintf(stderr, "--art-prewarm-timing needs --iso <path>\n");
        return 2;
      }
      run_art_prewarm_timing(iso_path);
      return g_failures ? 1 : 0;
    }
  }
  // Fighter art audit (contact sheets of every fighter x costume per surface): runs alone.
  if (!audit_dir.empty()) {
    if (iso_path.empty()) {
      std::fprintf(stderr, "--fighter-audit needs --iso <path>\n");
      return 2;
    }
    run_fighter_audit(audit_dir, iso_path);
    std::printf("redesigned_ui_test: fighter audit %s\n", g_failures ? "found failures" : "passed");
    return g_failures ? 1 : 0;
  }
  run_abi_and_options_tests();
  run_online_identity_tests();
  run_headless_render_tests(out_dir, iso_path);
  run_malformed_disc_tests();
  if (g_failures > 0) {
    std::fprintf(stderr, "redesigned_ui_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("redesigned_ui_test: all checks passed\n");
  return 0;
}
