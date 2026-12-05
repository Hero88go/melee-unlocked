// Fighter art audit for the Redesigned UI (included by redesigned_ui_test.cpp).
// Run with `--fighter-audit <out_dir> --iso <path>` (set MELEE_TEST_RUI_HD_SYNC=1 and, to keep the
// user's cache clean, MELEE_RUI_HD_CACHE_DIR=<scratch>): draws every fighter x costume through the
// real screens (CSS roster + doors, VS Splash, Results, Rank Reveal, gutter HUD) and crops each
// surface as the UI shows it into labelled contact sheets, one PNG per surface. Each animated idle
// sheet the screens draw is checked frame by frame (figure inside its cell, steady size).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "hsd_model_renderer.h"

namespace fighter_audit {

struct Combo {
  int ckind = 0;
  int costume = 0;
};

// Contact sheet: fixed cells filled left to right, labels drawn with the UI's own font at the end.
struct Sheet {
  std::string name;
  int cols = 6, cell_w = 0, cell_h = 0, pad = 6, label_h = 18;
  int count = 0;
  std::vector<std::vector<uint8_t>> cells;
  std::vector<std::string> labels;

  void add(const Canvas& src, int x0, int y0, int x1, int y1, int scale, const std::string& label) {
    std::vector<uint8_t> cell((size_t)cell_w * cell_h * 4, 0);
    for (int y = 0; y < cell_h; ++y) {
      for (int x = 0; x < cell_w; ++x) {
        unsigned acc[4] = {0, 0, 0, 0};
        int n = 0;
        for (int sy = 0; sy < scale; ++sy) {
          for (int sx = 0; sx < scale; ++sx) {
            const int px = x0 + x * scale + sx, py = y0 + y * scale + sy;
            if (px < x0 || py < y0 || px >= x1 || py >= y1 || px >= src.w || py >= src.h) continue;
            const uint8_t* p = &src.rgba[((size_t)py * src.w + px) * 4];
            for (int k = 0; k < 4; ++k) acc[k] += p[k];
            ++n;
          }
        }
        uint8_t* o = &cell[((size_t)y * cell_w + x) * 4];
        if (n) {
          for (int k = 0; k < 4; ++k) o[k] = (uint8_t)(acc[k] / n);
        } else {
          o[0] = 30; o[1] = 30; o[2] = 30; o[3] = 255;
        }
      }
    }
    cells.push_back(std::move(cell));
    labels.push_back(label);
  }

  // RGBA straight-alpha image composited over a checker so transparency and clipping read.
  void add_rgba(const uint8_t* rgba, int w, int h, int scale, const std::string& label) {
    std::vector<uint8_t> cell((size_t)cell_w * cell_h * 4, 0);
    for (int y = 0; y < cell_h; ++y) {
      for (int x = 0; x < cell_w; ++x) {
        float acc[4] = {0, 0, 0, 0};
        int n = 0;
        for (int sy = 0; sy < scale; ++sy) {
          for (int sx = 0; sx < scale; ++sx) {
            const int px = x * scale + sx, py = y * scale + sy;
            if (px >= w || py >= h) continue;
            const uint8_t* p = &rgba[((size_t)py * w + px) * 4];
            const float a = p[3] / 255.0f;
            for (int k = 0; k < 3; ++k) acc[k] += p[k] * a;
            acc[3] += a;
            ++n;
          }
        }
        uint8_t* o = &cell[((size_t)y * cell_w + x) * 4];
        const bool chk = (((x / 8) + (y / 8)) & 1) != 0;
        const float bg[3] = {chk ? 46.0f : 34.0f, chk ? 40.0f : 30.0f, chk ? 70.0f : 54.0f};
        const float a = n ? acc[3] / n : 0.0f;
        for (int k = 0; k < 3; ++k) {
          const float fg = acc[3] > 0.0f ? acc[k] / acc[3] : 0.0f;
          o[k] = (uint8_t)std::clamp(fg * a + bg[k] * (1.0f - a), 0.0f, 255.0f);
        }
        o[3] = 255;
      }
    }
    cells.push_back(std::move(cell));
    labels.push_back(label);
  }
};

}  // namespace fighter_audit

void run_fighter_audit(const std::string& out_dir, const std::string& iso_path) {
  using namespace fighter_audit;
  namespace hr = host::hsd_render;
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  gx::redesigned_ui::set_iso_path(iso_path);
  const bool bundled = gx::redesigned_ui::load_fonts(io.Fonts, [](const char* file) {
    return (std::filesystem::path(MU_RUI_FONT_DIR) / file).string();
  });
  if (!bundled) {
    ImFont* f = io.Fonts->AddFontDefaultVector();
    gx::redesigned_ui::set_fonts(f, f, f, f);
  }
  ImFont* label_font = io.Fonts->Fonts.Size > 7 ? io.Fonts->Fonts[7] : io.Fonts->Fonts[0];
  std::filesystem::create_directories(std::filesystem::u8path(out_dir));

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

  auto reset_screen = [&]() {
    MuRedesignedUiSnapshot none{};
    none.valid = 1;
    none.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
    none.screen = MU_RUI_SCREEN_NONE;
    none.active_flags = MU_RUI_FLAG_ALL;
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    gx::redesigned_ui::draw_snapshot_for_test(none, ImGui::GetBackgroundDrawList(), ImVec2(0, 0),
                                              ImVec2(1280.0f, 720.0f), 0.0f, 1.0f);
    ImGui::Render();
    ack_textures(ImGui::GetDrawData());
  };

  // An animated idle sheet the frame drew: its pixels and where on screen (centre x) it went.
  struct AtlasHit {
    const ImTextureData* tex = nullptr;
    float cx = 0.0f;
  };

  // Draws `snap` for `warm` frames, then rasterizes the last one. `pre` paints under the UI.
  auto render = [&](const MuRedesignedUiSnapshot& snap, int w, int h, int warm, ImVec2 p0, ImVec2 p1,
                    std::vector<AtlasHit>* atlases, int atlas_w, int atlas_h) -> Canvas {
    reset_screen();
    Canvas canvas(w, h);
    for (int i = 0; i < warm + 2; ++i) {
      io.DisplaySize = ImVec2((float)w, (float)h);
      io.DeltaTime = 1.0f / 60.0f;
      ImGui::NewFrame();
      ImDrawList* dl = ImGui::GetBackgroundDrawList();
      dl->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(8, 10, 22, 255));
      gx::redesigned_ui::draw_snapshot_for_test(snap, dl, p0, p1, 1.0f + (float)i / 60.0f, 1.0f / 60.0f);
      ImGui::Render();
      ImDrawData* dd = ImGui::GetDrawData();
      ack_textures(dd);
      if (i == warm + 1) {
        canvas.clear(8, 10, 22, 255);
        rasterize_draw_data(canvas, dd);
        if (atlases) {
          for (int li = 0; dd && li < dd->CmdListsCount; ++li) {
            const ImDrawList* cl = dd->CmdLists[li];
            for (const ImDrawCmd& cmd : cl->CmdBuffer) {
              const ImTextureData* td = cmd.TexRef._TexData;
              // An idle sheet: a whole grid of atlas_w x atlas_h frames, more than the 2x2 a still could be
              if (!td || atlas_w <= 0 || atlas_h <= 0 || td->Width % atlas_w != 0 || td->Height % atlas_h != 0 ||
                  (td->Width / atlas_w) * (td->Height / atlas_h) < 5 || cmd.ElemCount == 0) {
                continue;
              }
              float sx = 0.0f;
              for (unsigned e = 0; e < cmd.ElemCount; ++e) sx += cl->VtxBuffer[cmd.VtxOffset + cl->IdxBuffer[cmd.IdxOffset + e]].pos.x;
              const float cx = sx / (float)cmd.ElemCount;
              bool dup = false;
              for (auto& a : *atlases) if (a.tex == td) dup = true;
              if (!dup) atlases->push_back({td, cx});
            }
          }
        }
      }
    }
    return canvas;
  };

  // Checks every cell of an animated sheet: no frame's head is cut by its cell's top edge (the sides
  // may lose a sword or tail tip, the legs run off the bottom), the head sits near the top in some
  // frame, the figure's size holds across the loop, and no frame is empty.
  int anim_failures = 0;
  auto check_atlas = [&](const ImTextureData* td, int fw, int fh, const std::string& who) {
    const uint8_t* px = (const uint8_t*)const_cast<ImTextureData*>(td)->GetPixels();
    if (!px || td->BytesPerPixel != 4) return;
    double cov_min = 1.0, cov_max = 0.0;
    int edge_max = 0, top_gap_min = fh;
    // Every frame of the sheet's grid; the last row may end in unused (empty) cells, nowhere else
    const int cols = td->Width / fw, rows = td->Height / fh;
    int frames = 0;
    bool gap = false, gap_inside = false;
    for (int f = 0; f < cols * rows; ++f) {
      const int ox = (f % cols) * fw, oy = (f / cols) * fh;
      size_t any = 0;
      for (int y = 0; y < fh && !any; ++y) {
        for (int x = 0; x < fw; ++x) {
          if (px[((size_t)(oy + y) * td->Width + ox + x) * 4 + 3] > 0) { any = 1; break; }
        }
      }
      if (!any) { gap = true; continue; }
      if (gap) gap_inside = true;
      ++frames;
    }
    for (int f = 0; f < frames; ++f) {
      const int ox = (f % cols) * fw, oy = (f / cols) * fh;
      size_t opaque = 0;
      int edge = 0, top = fh;
      for (int y = 0; y < fh; ++y) {
        for (int x = 0; x < fw; ++x) {
          if (px[((size_t)(oy + y) * td->Width + ox + x) * 4 + 3] > 128) {
            ++opaque;
            top = std::min(top, y);
            if (y == 0) ++edge;
          }
        }
      }
      const double cov = (double)opaque / ((double)fw * fh);
      cov_min = std::min(cov_min, cov);
      cov_max = std::max(cov_max, cov);
      edge_max = std::max(edge_max, edge);
      top_gap_min = std::min(top_gap_min, top);
    }
    const bool ok = frames >= 8 && !gap_inside && cov_min > 0.06 && cov_max < 0.90 && edge_max <= 2 &&
                    (cov_max - cov_min) < 0.15 && top_gap_min <= fh * 0.10;
    if (!ok) ++anim_failures;
    std::printf("  anim %-26s %dx%d %d frames (%dx%d) cov=%.1f..%.1f%% edge=%d top=%dpx %s\n", who.c_str(), fw, fh,
                frames, cols, rows, cov_min * 100.0, cov_max * 100.0, edge_max, top_gap_min, ok ? "ok" : "FAIL");
  };

  // Labels: one ImGui frame drawn straight onto the finished sheet.
  auto save_sheet = [&](Sheet& s) {
    const int n = (int)s.cells.size();
    if (!n) return;
    const int rows = (n + s.cols - 1) / s.cols;
    const int W = s.cols * (s.cell_w + s.pad) + s.pad;
    const int H = rows * (s.cell_h + s.label_h + s.pad) + s.pad;
    Canvas sheet(W, H);
    sheet.clear(16, 16, 20, 255);
    for (int i = 0; i < n; ++i) {
      const int ox = s.pad + (i % s.cols) * (s.cell_w + s.pad);
      const int oy = s.pad + (i / s.cols) * (s.cell_h + s.label_h + s.pad) + s.label_h;
      for (int y = 0; y < s.cell_h; ++y)
        std::memcpy(&sheet.rgba[((size_t)(oy + y) * W + ox) * 4], &s.cells[i][(size_t)y * s.cell_w * 4], (size_t)s.cell_w * 4);
    }
    io.DisplaySize = ImVec2((float)W, (float)H);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < n; ++i) {
      const float ox = (float)(s.pad + (i % s.cols) * (s.cell_w + s.pad));
      const float oy = (float)(s.pad + (i / s.cols) * (s.cell_h + s.label_h + s.pad));
      dl->AddText(label_font, 14.0f, ImVec2(ox + 2.0f, oy + 1.0f), IM_COL32(255, 230, 120, 255), s.labels[i].c_str());
    }
    ImGui::Render();
    ack_textures(ImGui::GetDrawData());
    rasterize_draw_data(sheet, ImGui::GetDrawData());
    const std::string path = (std::filesystem::path(out_dir) / (s.name + ".png")).string();
    expect(stbi_write_png(path.c_str(), W, H, 4, sheet.rgba.data(), W * 4) != 0, path.c_str());
    std::printf("wrote %s (%d cells)\n", path.c_str(), n);
  };

  // Every fighter x costume (Sheik included; Popo + Nana are one ckind).
  std::vector<Combo> combos;
  for (int c = 0; c < 26; ++c)
    for (int k = 0; k < hr::fighter_costume_count(c); ++k) combos.push_back({c, k});
  auto label_of = [](const Combo& cb) {
    return std::string(hr::fighter_slug(cb.ckind)) + " c" + std::to_string(cb.costume);
  };
  std::printf("fighter audit: %zu fighter x costume combinations\n", combos.size());

  const char* only = std::getenv("MELEE_AUDIT_ONLY");  // optional surface filter: roster,doors,vs,results,rank,hud
  auto want = [&](const char* s) { return !only || !*only || std::strstr(only, s) != nullptr; };

  // ---- CSS: vanilla rects, roster crop, doors ----
  auto css_base = [&]() {
    MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_CSS);
    s.css_active = 1;
    s.css_ready_to_fight = 0;
    s.css_mode_kind = MU_RUI_CSS_MODE_VS;
    s.css_stocks = 4;
    s.css_time_minutes = 8;
    s.css_mode = 1;
    s.css_door_count = 4;
    s.css_unlocked_mask = 0xFFFFFFFFu;
    s.css_rects_valid = 1;
    for (int i = 0; i < 26; ++i) {
      const int row = (i < 9) ? 0 : ((i < 18) ? 1 : 2);
      const int col = (row == 0) ? i : ((row == 1) ? (i - 9) : (i - 18));
      const int row_n = (row == 2) ? 8 : 9;
      const float l = -0.5f * (float)row_n * 5.4f + (float)col * 5.4f;
      const float u = 17.5f - (float)row * (5.2f + 0.45f);
      s.css_icon_rect[i][0] = l;
      s.css_icon_rect[i][1] = l + 5.4f - 0.35f;
      s.css_icon_rect[i][2] = u;
      s.css_icon_rect[i][3] = u - 5.2f;
    }
    for (int p = 0; p < 4; ++p) {
      s.css_ports[p].kind = 3;
      s.css_ports[p].sel_icon = 0xFF;
      s.css_ports[p].hover_icon = 0xFF;
      s.css_ports[p].char_kind = 0xFF;
    }
    return s;
  };
  auto icon_of = [](int ckind) {
    static const int8_t map[26] = {22, 8, 7, 5, 12, 17, 1, 0, 25, 20, 2, 11, 14, 4, 16, 18, 6, 21, 24, 13, 15, 10, 3, 9, 23, -1};
    const int want_k = (ckind == 19) ? 18 : ckind;  // Sheik shares Zelda's tile
    for (int i = 0; i < 26; ++i) if (map[i] == want_k) return i;
    return 0;
  };

  if (want("roster")) {
    gx::redesigned_ui::set_presentation(0, 1, true);
    MuRedesignedUiSnapshot s = css_base();
    Canvas c = render(s, 1920, 1080, 24, ImVec2(0, 0), ImVec2(1920, 1080), nullptr, 0, 0);
    const std::string path = (std::filesystem::path(out_dir) / "A_roster_tiles.png").string();
    // Roster band only, full resolution
    const int x0 = 96, y0 = 132, x1 = 1824, y1 = 548;
    std::vector<uint8_t> crop((size_t)(x1 - x0) * (y1 - y0) * 4);
    for (int y = y0; y < y1; ++y) std::memcpy(&crop[(size_t)(y - y0) * (x1 - x0) * 4], &c.rgba[((size_t)y * c.w + x0) * 4], (size_t)(x1 - x0) * 4);
    stbi_write_png(path.c_str(), x1 - x0, y1 - y0, 4, crop.data(), (x1 - x0) * 4);
    std::printf("wrote %s\n", path.c_str());
  }

  if (want("doors")) {
    Sheet still{"C_css_doors_still", 8, 205, 200};
    Sheet anim{"C_css_doors_anim", 8, 205, 200};
    Sheet strips{"C_css_anim_strips_256x320", 8, 256, 320};
    for (size_t g = 0; g < combos.size(); g += 4) {
      MuRedesignedUiSnapshot s = css_base();
      s.css_ready_to_fight = 1;
      for (int p = 0; p < 4 && g + p < combos.size(); ++p) {
        const Combo& cb = combos[g + p];
        auto& cp = s.css_ports[p];
        cp.kind = 0; cp.is_local = 1; cp.connected = 1;
        cp.sel_icon = (uint8_t)icon_of(cb.ckind); cp.hover_icon = cp.sel_icon;
        cp.char_kind = (uint8_t)cb.ckind;
        cp.costume = (uint8_t)cb.costume;
        cp.costume_count = (uint8_t)hr::fighter_costume_count(cb.ckind);
        cp.locked = 1;
        cp.puck_x = cp.hand_x = (s.css_icon_rect[cp.sel_icon][0] + s.css_icon_rect[cp.sel_icon][1]) * 0.5f;
        cp.puck_y = cp.hand_y = (s.css_icon_rect[cp.sel_icon][2] + s.css_icon_rect[cp.sel_icon][3]) * 0.5f;
        std::snprintf(cp.nametag, sizeof cp.nametag, "P%d", p + 1);
      }
      for (int pass = 0; pass < 2; ++pass) {
        gx::redesigned_ui::set_presentation(0, pass == 0 ? 1 : 0, true);
        std::vector<AtlasHit> hits;
        Canvas c = render(s, 1920, 1080, 20, ImVec2(0, 0), ImVec2(1920, 1080), pass == 1 ? &hits : nullptr, 256, 320);
        for (int p = 0; p < 4 && g + p < combos.size(); ++p) {
          const int x0 = 110 + p * 430;
          (pass == 0 ? still : anim).add(c, x0, 600, x0 + 410, 1000, 2, label_of(combos[g + p]));
        }
        for (const AtlasHit& h : hits) {
          const int p = std::clamp((int)((h.cx - 110.0f) / 430.0f), 0, 3);
          if (g + p >= combos.size()) continue;
          const std::string who = "door " + label_of(combos[g + p]);
          check_atlas(h.tex, 256, 320, who);
          const int sc = std::max((h.tex->Width + strips.cell_w - 1) / strips.cell_w, (h.tex->Height + strips.cell_h - 1) / strips.cell_h);
          strips.add_rgba((const uint8_t*)const_cast<ImTextureData*>(h.tex)->GetPixels(), h.tex->Width, h.tex->Height, sc, label_of(combos[g + p]));
        }
      }
    }
    save_sheet(still);
    save_sheet(anim);
    save_sheet(strips);
  }

  auto ranked_base = [&](uint8_t screen) {
    MuRedesignedUiSnapshot s = make_v2_snap(screen);
    auto& rs = s.ranked_set;
    rs.valid = 1;
    rs.game_num = 2;
    rs.best_of = 3;
    rs.local_port = 0;
    rs.player_count = 2;
    rs.score[0] = 1;
    rs.stage_count = 0;
    rs.picked_stage_kind = 0x1F;
    rs.players[0] = {1, 0, 2, 0, -1, 3, 2, 11, 1528.0f, "P1", "ACE#0", "GOLD 2"};
    rs.players[1] = {1, 1, 9, 2, -1, 4, 1, 13, 1612.0f, "P2", "RIVAL#0", "PLATINUM 1"};
    return s;
  };

  if (want("vs")) {
    Sheet still{"D_vs_splash_still", 8, 300, 340};
    Sheet anim{"D_vs_splash_anim", 8, 300, 340};
    Sheet strips{"D_vs_anim_strips_384x480", 8, 384 / 2, 480 / 2};
    for (size_t g = 0; g < combos.size(); g += 2) {
      MuRedesignedUiSnapshot s = ranked_base(MU_RUI_SCREEN_VS_SPLASH);
      for (int p = 0; p < 2; ++p) {
        const Combo& cb = combos[std::min(g + p, combos.size() - 1)];
        s.ranked_set.players[p].char_kind = (uint8_t)cb.ckind;
        s.ranked_set.players[p].costume = (uint8_t)cb.costume;
      }
      for (int pass = 0; pass < 2; ++pass) {
        gx::redesigned_ui::set_presentation(0, pass == 0 ? 1 : 0, true);
        std::vector<AtlasHit> hits;
        Canvas c = render(s, 1920, 1080, 36, ImVec2(0, 0), ImVec2(1920, 1080), pass == 1 ? &hits : nullptr, 384, 480);
        for (int p = 0; p < 2 && g + p < combos.size(); ++p) {
          const int x0 = p == 0 ? 120 : 1200;
          (pass == 0 ? still : anim).add(c, x0, 60, x0 + 600, 740, 2, label_of(combos[g + p]));
        }
        for (const AtlasHit& h : hits) {
          const int p = h.cx < 960.0f ? 0 : 1;
          if (g + p >= combos.size()) continue;
          check_atlas(h.tex, 384, 480, "vs " + label_of(combos[g + p]));
          const int sc = std::max((h.tex->Width + strips.cell_w - 1) / strips.cell_w, (h.tex->Height + strips.cell_h - 1) / strips.cell_h);
          strips.add_rgba((const uint8_t*)const_cast<ImTextureData*>(h.tex)->GetPixels(), h.tex->Width, h.tex->Height, sc, label_of(combos[g + p]));
        }
      }
    }
    save_sheet(still);
    save_sheet(anim);
    save_sheet(strips);
  }

  if (want("results")) {
    gx::redesigned_ui::set_presentation(0, 1, true);
    Sheet port{"E_results_winner", 8, 250, 235};
    Sheet rows{"E_results_rows", 4, 440, 90};
    for (const Combo& cb : combos) {
      MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_RESULTS);
      s.results.valid = 1;
      s.results.count = 2;
      s.results.stage_kind = 0x1F;
      s.results.match_mode = 1;
      s.results.winner_port = 0;
      s.results.winner_team = -1;
      s.results.duration_centiseconds = 19432;
      s.results.rating_before = NAN;
      s.results.rating_after = NAN;
      s.results.players[0] = {1, 0, 0, (uint8_t)cb.ckind, (uint8_t)cb.costume, -1, 0, 2, 4, 2, 0, 2, 412, 268, "P1"};
      s.results.players[1] = {1, 1, 1, 9, 2, -1, 0, 0, 2, 4, 1, 0, 268, 412, "P2"};
      Canvas c = render(s, 1920, 1080, 48, ImVec2(0, 0), ImVec2(1920, 1080), nullptr, 0, 0);
      port.add(c, 40, 60, 1040, 1000, 4, label_of(cb));
      rows.add(c, 1112, 244, 1552, 334, 1, label_of(cb));
    }
    save_sheet(port);
    save_sheet(rows);
  }

  if (want("rank")) {
    gx::redesigned_ui::set_presentation(0, 1, true);
    Sheet card{"F_rank_reveal", 10, 140, 240};
    for (const Combo& cb : combos) {
      MuRedesignedUiSnapshot s = ranked_base(MU_RUI_SCREEN_RANK_REVEAL);
      auto& rs = s.ranked_set;
      rs.players[0].char_kind = (uint8_t)cb.ckind;
      rs.players[0].costume = (uint8_t)cb.costume;
      rs.reveal_active = 1;
      rs.reveal_status = 2;
      rs.reveal_old_rank_id = 11;
      rs.reveal_new_rank_id = 12;
      rs.reveal_placed = 1;
      rs.reveal_old_rating = 1506.0f;
      rs.reveal_new_rating = 1548.0f;
      std::snprintf(rs.reveal_old_label, 24, "GOLD 2");
      std::snprintf(rs.reveal_new_label, 24, "GOLD 3");
      Canvas c = render(s, 1920, 1080, 72, ImVec2(0, 0), ImVec2(1920, 1080), nullptr, 0, 0);
      card.add(c, 500, 300, 780, 780, 2, label_of(cb));
    }
    save_sheet(card);
  }

  if (want("hud")) {
    gx::redesigned_ui::set_presentation(2, 0, true, false, false);
    Sheet plate{"B_hud_bust_and_stocks", 10, 220, 410};
    for (size_t g = 0; g < combos.size(); g += 2) {
      MuRedesignedUiSnapshot s = make_v2_snap(MU_RUI_SCREEN_MATCH);
      s.match_active = 1;
      s.match_is_stock = 1;
      s.timer_enabled = 1;
      s.timer_seconds = 345;
      for (int p = 0; p < 2; ++p) {
        const Combo& cb = combos[std::min(g + p, combos.size() - 1)];
        s.hud_players[p] = {1, 0, (uint8_t)cb.ckind, (uint8_t)cb.costume, -1, 4, 1, 0, 64, -1, 64.0f, NAN, NAN, 0, 0, 0, 0, 0, 0, "P"};
      }
      Canvas c = render(s, 1920, 1080, 30, ImVec2(240, 0), ImVec2(1680, 1080), nullptr, 0, 0);
      for (int p = 0; p < 2 && g + p < combos.size(); ++p) {
        const int x0 = p == 0 ? 10 : 1690;
        plate.add(c, x0, 310, x0 + 220, 720, 1, label_of(combos[g + p]));
      }
    }
    save_sheet(plate);
    gx::redesigned_ui::set_presentation(0, 0, true, false, false);
  }

  std::printf("fighter audit: %d animated sheet(s) failed the frame checks\n", anim_failures);
  expect(anim_failures == 0, "fighter audit: every animated idle sheet keeps its figure inside each cell");
  gx::redesigned_ui::shutdown();
  ImGui::DestroyContext();
}
