// Ink glyph cache and halftone tile for the "Main Stage" Redesigned UI.
//
// Over-game type is legible because of its ink: a void outline outside every glyph and a hard
// shadow of that outlined shape (DIRECTION.md 3.5). Drawing the outline as twelve offset copies is
// cheap, but a translucent shadow built the same way stacks its own alpha and turns soft. So each
// (face, size, outline, glyph) is dilated once on the CPU: the glyph's coverage from the font
// atlas, a Euclidean distance transform, and a hard antialiased edge at the outline radius. The
// result lives in a small RGBA page texture; the outline and the shadow are then one quad each per
// glyph, with exact alpha. Until a glyph's entry is ready (work is metered per frame) the outline
// falls back to offset copies and the shadow waits.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <deque>

namespace gx::redesigned::theme {
namespace ink_detail {

struct Entry {
  bool ready = false;
  bool failed = false;
  int page = -1;
  int x = 0, y = 0, w = 0, h = 0;   // pixels in the page
  int pad = 0;                      // pixels of padding around the glyph bitmap
  int src_w = 0, src_h = 0;         // glyph bitmap size
};

struct Job {
  uint64_t key = 0;
  std::vector<uint8_t> alpha;   // glyph coverage
  int w = 0, h = 0;
  int pad = 0;
  float radius = 0.0f;
};

// Squared Euclidean distance transform of one row/column (Felzenszwalb & Huttenlocher).
inline void edt_1d(const float* f, int n, float* d, int* v, float* z) {
  int k = 0;
  v[0] = 0;
  z[0] = -1e20f;
  z[1] = 1e20f;
  for (int q = 1; q < n; ++q) {
    float s;
    for (;;) {
      const int p = v[k];
      s = ((f[q] + (float)q * q) - (f[p] + (float)p * p)) / (2.0f * (float)(q - p));
      if (s <= z[k] && k > 0) { --k; continue; }
      if (s <= z[k]) { k = -1; }
      break;
    }
    ++k;
    v[k] = q;
    z[k] = s;
    z[k + 1] = 1e20f;
  }
  k = 0;
  for (int q = 0; q < n; ++q) {
    while (z[k + 1] < (float)q) ++k;
    const float dq = (float)(q - v[k]);
    d[q] = dq * dq + f[v[k]];
  }
}

// Reusable scratch buffers for dilate() so each glyph dilation makes zero heap allocations after warm-up.
struct DilateScratch {
  std::vector<float> grid, f, d, z;
  std::vector<int> v;
  std::vector<uint8_t> out;
};

// Builds the dilated RGBA bitmap (white, alpha = outline coverage) for a job into `s.out`.
inline const std::vector<uint8_t>& dilate(const Job& j, DilateScratch& s) {
  const int W = j.w + 2 * j.pad, H = j.h + 2 * j.pad;
  s.grid.assign((size_t)W * H, 1e20f);
  for (int y = 0; y < j.h; ++y)
    for (int x = 0; x < j.w; ++x)
      if (j.alpha[(size_t)y * j.w + x] >= 128) s.grid[(size_t)(y + j.pad) * W + (x + j.pad)] = 0.0f;
  const int n = std::max(W, H);
  if ((int)s.f.size() < n) {
    s.f.resize(n);
    s.d.resize(n);
    s.v.resize(n);
  }
  if ((int)s.z.size() < n + 1) s.z.resize(n + 1);
  for (int x = 0; x < W; ++x) {   // columns
    for (int y = 0; y < H; ++y) s.f[y] = s.grid[(size_t)y * W + x];
    edt_1d(s.f.data(), H, s.d.data(), s.v.data(), s.z.data());
    for (int y = 0; y < H; ++y) s.grid[(size_t)y * W + x] = s.d[y];
  }
  for (int y = 0; y < H; ++y) {   // rows
    float* row = &s.grid[(size_t)y * W];
    std::copy(row, row + W, s.f.begin());
    edt_1d(s.f.data(), W, s.d.data(), s.v.data(), s.z.data());
    std::copy(s.d.begin(), s.d.begin() + W, row);
  }
  s.out.resize((size_t)W * H * 4);
  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      const float dist = std::sqrt(s.grid[(size_t)y * W + x]);
      float a = std::clamp(j.radius + 0.5f - dist, 0.0f, 1.0f);
      const int sx = x - j.pad, sy = y - j.pad;
      if (sx >= 0 && sy >= 0 && sx < j.w && sy < j.h) a = std::max(a, j.alpha[(size_t)sy * j.w + sx] / 255.0f);
      uint8_t* px = &s.out[((size_t)y * W + x) * 4];
      px[0] = px[1] = px[2] = 255;
      px[3] = (uint8_t)std::lround(a * 255.0f);
    }
  }
  return s.out;
}

class InkCache {
 public:
  static constexpr int kPage = 1024;
  static constexpr int kMaxPages = 8;

  // Once per frame before drawing (keeps the page textures registered and does metered work).
  void begin_frame(bool synchronous) {
    for (auto& p : pages_) {
      if (!p.tex) continue;
      gx::keep_user_texture(p.tex.get(), registered_in_);
      if (p.tex->Status == ImTextureStatus_OK && p.tex->Updates.Size > 0) {
        p.tex->Updates.resize(0);
        p.tex->UpdateRect.x = p.tex->UpdateRect.y = (unsigned short)~0;
        p.tex->UpdateRect.w = p.tex->UpdateRect.h = 0;
      }
    }
    // Metered: about 300k distance-transform pixels a frame (always at least one glyph), all of it
    // when deterministic captures ask for synchronous work.
    long long budget = synchronous ? (1LL << 40) : 300000LL;
    while (!jobs_.empty() && (budget > 0)) {
      Job j = std::move(jobs_.front());
      jobs_.pop_front();
      budget -= (long long)(j.w + 2 * j.pad) * (j.h + 2 * j.pad);
      finish(j);
    }
  }

  // The entry for a glyph, queuing its dilation on first use. Null while the font has no bitmap
  // for it (or the bitmap is not 1:1 with the glyph quad).
  const Entry* get(ImFont* font, float px, unsigned int cp, float radius) {
    if (!font || radius <= 0.0f) return nullptr;
    const uint64_t key = make_key(font, px, cp, radius);
    auto it = entries_.find(key);
    if (it != entries_.end()) return it->second.failed ? nullptr : &it->second;
    if (WarmProbe* p = warm_probe()) {   // a prewarm probe only records what it would need
      p->need(font, px, cp, radius);
      return nullptr;
    }
    Entry& e = entries_[key];
    Job j;
    if (!extract(font, px, cp, radius, &j)) { e.failed = true; return nullptr; }
    j.key = key;
    e.pad = j.pad;
    e.src_w = j.w;
    e.src_h = j.h;
    jobs_.push_back(std::move(j));
    return &e;
  }

  ImTextureData* page_texture(int page) const {
    return (page >= 0 && page < (int)pages_.size()) ? pages_[(size_t)page].tex.get() : nullptr;
  }

  void reset(bool context_teardown) {
    ++generation_;
    ImGuiContext* now = ImGui::GetCurrentContext();
    for (auto& p : pages_) {
      if (!p.tex) continue;
      if (now && now->UserTextures.contains(p.tex.get())) {
        if (context_teardown) {
          ImGui::UnregisterUserTexture(p.tex.get());
        } else {
          p.tex->WantDestroyNextFrame = true;
          p.tex->SetStatus(ImTextureStatus_WantDestroy);
          p.tex->UnusedFrames = 1;
          retired_.push_back(std::move(p.tex));
          continue;
        }
      }
    }
    pages_.clear();
    entries_.clear();
    jobs_.clear();
  }

  // Lets the backend free retired pages once it has seen them as WantDestroy.
  void pump_retired() {
    ImGuiContext* now = ImGui::GetCurrentContext();
    for (size_t i = retired_.size(); i > 0; --i) {
      auto& t = retired_[i - 1];
      if (!now || !now->UserTextures.contains(t.get()) || t->Status == ImTextureStatus_Destroyed) {
        if (now && now->UserTextures.contains(t.get())) ImGui::UnregisterUserTexture(t.get());
        retired_.erase(retired_.begin() + (ptrdiff_t)(i - 1));
        continue;
      }
      t->UnusedFrames++;
    }
  }

  size_t pending() const { return jobs_.size(); }
  uint64_t generation() const { return generation_; }   // bumped when every entry is dropped

 private:
  struct Page {
    std::unique_ptr<ImTextureData> tex;
    int shelf_x = 0, shelf_y = 0, shelf_h = 0;
    bool dedicated = false;
  };

  static uint64_t make_key(ImFont* font, float px, unsigned int cp, float radius) {
    const uint64_t f = (uint64_t)(uintptr_t)font;
    const uint64_t p = (uint64_t)std::lround(px * 4.0f) & 0xFFFFu;
    const uint64_t r = (uint64_t)std::lround(radius * 4.0f) & 0xFFFu;
    return (f * 0x9E3779B97F4A7C15ull) ^ (p << 44) ^ (r << 32) ^ (uint64_t)(cp & 0x1FFFFFu);
  }

  static bool extract(ImFont* font, float px, unsigned int cp, float radius, Job* j) {
    ImFontBaked* b = font->GetFontBaked(px);
    ImFontGlyph* g = b ? b->FindGlyphNoFallback((ImWchar)cp) : nullptr;
    ImFontAtlas* atlas = font->OwnerAtlas;
    if (!g || !g->Visible || g->PackId < 0 || !atlas || !atlas->TexData || !atlas->TexData->Pixels) return false;
    ImFontAtlasRect r;
    if (!atlas->GetCustomRect(g->PackId, &r) || r.w == 0 || r.h == 0) return false;
    if (std::fabs((float)r.w - (g->X1 - g->X0)) > 1.01f || std::fabs((float)r.h - (g->Y1 - g->Y0)) > 1.01f) return false;
    ImTextureData* tex = atlas->TexData;
    j->w = r.w;
    j->h = r.h;
    j->radius = radius;
    j->pad = (int)std::ceil(radius) + 2;
    j->alpha.resize((size_t)r.w * r.h);
    const int bpp = tex->BytesPerPixel;
    for (int y = 0; y < r.h; ++y) {
      const unsigned char* src = (const unsigned char*)tex->GetPixelsAt(r.x, r.y + y);
      for (int x = 0; x < r.w; ++x) j->alpha[(size_t)y * r.w + x] = bpp == 4 ? src[x * 4 + 3] : src[x];
    }
    return true;
  }

  void finish(const Job& j) {
    auto it = entries_.find(j.key);
    if (it == entries_.end()) return;
    Entry& e = it->second;
    const int W = j.w + 2 * j.pad, H = j.h + 2 * j.pad;
    int page = -1, x = 0, y = 0;
    if (!allocate(W, H, &page, &x, &y)) {
      // Out of room: start over next frame rather than grow without bound.
      e.failed = true;
      want_reset_ = true;
      return;
    }
    const std::vector<uint8_t>& rgba = dilate(j, scratch_);
    ImTextureData* tex = pages_[(size_t)page].tex.get();
    for (int row = 0; row < H; ++row)
      std::memcpy(tex->GetPixelsAt(x, y + row), &rgba[(size_t)row * W * 4], (size_t)W * 4);
    if (tex->Status == ImTextureStatus_OK || tex->Status == ImTextureStatus_WantUpdates)
      ImTextureDataQueueUpload(tex, x, y, W, H);
    e.page = page;
    e.x = x;
    e.y = y;
    e.w = W;
    e.h = H;
    e.ready = true;
  }

  bool allocate(int w, int h, int* page, int* x, int* y) {
    if (w > kPage || h > kPage) {
      if ((int)pages_.size() >= kMaxPages) return false;
      Page p;
      p.dedicated = true;
      p.tex = std::make_unique<ImTextureData>();
      p.tex->Create(ImTextureFormat_RGBA32, w, h);
      p.tex->UseColors = false;
      gx::keep_user_texture(p.tex.get(), registered_in_);
      pages_.push_back(std::move(p));
      *page = (int)pages_.size() - 1;
      *x = *y = 0;
      return true;
    }
    for (size_t i = 0; i < pages_.size(); ++i) {
      Page& p = pages_[i];
      if (p.dedicated) continue;
      int sx = p.shelf_x, sy = p.shelf_y, sh = p.shelf_h;
      if (sx + w > kPage) { sy += sh + 1; sx = 0; sh = 0; }
      if (sy + h <= kPage) {
        *page = (int)i; *x = sx; *y = sy;
        p.shelf_x = sx + w + 1;
        p.shelf_y = sy;
        p.shelf_h = std::max(sh, h);
        return true;
      }
    }
    if ((int)pages_.size() >= kMaxPages) return false;
    Page p;
    p.tex = std::make_unique<ImTextureData>();
    p.tex->Create(ImTextureFormat_RGBA32, kPage, kPage);
    p.tex->UseColors = false;
    gx::keep_user_texture(p.tex.get(), registered_in_);
    p.shelf_x = w + 1;
    p.shelf_h = h;
    pages_.push_back(std::move(p));
    *page = (int)pages_.size() - 1;
    *x = *y = 0;
    return true;
  }

 public:
  bool want_reset_ = false;

 private:
  std::unordered_map<uint64_t, Entry> entries_;
  std::vector<Page> pages_;
  std::deque<Job> jobs_;
  std::vector<std::unique_ptr<ImTextureData>> retired_;
  DilateScratch scratch_;
  ImGuiContext* registered_in_ = nullptr;
  uint64_t generation_ = 0;
};

inline InkCache& cache() {
  static InkCache c;
  return c;
}

// Halftone dot tile (3.6): 8 x 8 dots at a whole-pixel pitch. One tile per pitch in use (the pitch
// only changes with the picture height), kept until the overlay is torn down.
class HalftoneTile {
 public:
  ImTextureData* get(int pitch) {
    pitch = std::clamp(pitch, 4, 64);
    for (auto& t : tiles_) {
      if (t.pitch == pitch) { gx::keep_user_texture(t.tex.get(), registered_in_); return t.tex.get(); }
    }
    if (tiles_.size() >= 4) return nullptr;
    Tile t;
    t.pitch = pitch;
    const int n = pitch * 8;
    t.tex = std::make_unique<ImTextureData>();
    t.tex->Create(ImTextureFormat_RGBA32, n, n);
    const float r = 0.28f * pitch;
    for (int y = 0; y < n; ++y) {
      for (int x = 0; x < n; ++x) {
        const float cx = (float)(x % pitch) + 0.5f - pitch * 0.5f, cy = (float)(y % pitch) + 0.5f - pitch * 0.5f;
        const float a = std::clamp(r + 0.5f - std::sqrt(cx * cx + cy * cy), 0.0f, 1.0f);
        unsigned char* px = (unsigned char*)t.tex->GetPixelsAt(x, y);
        px[0] = px[1] = px[2] = 255;
        px[3] = (unsigned char)std::lround(a * 255.0f);
      }
    }
    gx::keep_user_texture(t.tex.get(), registered_in_);
    tiles_.push_back(std::move(t));
    return tiles_.back().tex.get();
  }
  void reset() {
    ImGuiContext* now = ImGui::GetCurrentContext();
    for (auto& t : tiles_)
      if (now && t.tex && now->UserTextures.contains(t.tex.get())) ImGui::UnregisterUserTexture(t.tex.get());
    tiles_.clear();
  }

 private:
  struct Tile { int pitch = 0; std::unique_ptr<ImTextureData> tex; };
  std::vector<Tile> tiles_;
  ImGuiContext* registered_in_ = nullptr;
};

inline HalftoneTile& halftone_tile() {
  static HalftoneTile t;
  return t;
}

// Antialiased annulus and disc masks (white, alpha = coverage): the lens ring's two bands and the stock
// icons' discs as one textured quad each (review round 4, H28: the ring's stroked circles were 190
// vertices a lens, a stock icon's two filled discs about 80). Round 5 (H30): a mask is built in screen
// pixels (its radii times the framebuffer scale, so above 1080p it is never magnified) and drawn texel
// for pixel, its quad's corner on a whole screen pixel; a centre between pixels is a quarter-pixel
// phase of the mask itself, so nothing is resampled. The table never refuses: when it is full the
// least recently used mask goes, and a prewarm re-key for a new picture size empties it.
class RingTiles {
 public:
  static constexpr int kMax = 64;
  // The mask for inner..outer screen px with its centre at (side / 2 + phx / 4, side / 2 + phy / 4)
  // texels, and its side in px. Null only for a degenerate ring.
  ImTextureData* get(float inner, float outer, int phx, int phy, int* side) {
    if (!(outer > inner) || outer > 2048.0f) return nullptr;
    const int qi = (int)std::lround(inner * 8.0f), qo = (int)std::lround(outer * 8.0f), ph = (phx & 3) | ((phy & 3) << 2);
    const int frame = ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0;
    for (auto& t : tiles_) {
      if (t.inner == qi && t.outer == qo && t.phase == ph) {
        gx::keep_user_texture(t.tex.get(), registered_in_);
        t.used = frame;
        *side = t.side;
        return t.tex.get();
      }
    }
    if (tiles_.size() >= (size_t)kMax) {
      // The least recently used mask goes (one drawn this frame stays: its quad is already queued).
      size_t lru = tiles_.size();
      for (size_t i = 0; i < tiles_.size(); ++i)
        if (tiles_[i].used != frame && (lru == tiles_.size() || tiles_[i].used < tiles_[lru].used)) lru = i;
      if (lru == tiles_.size()) lru = 0;
      retire(std::move(tiles_[lru].tex));
      tiles_.erase(tiles_.begin() + (ptrdiff_t)lru);
      ++evicted_;
    }
    Tile t;
    t.inner = qi;
    t.outer = qo;
    t.phase = ph;
    t.used = frame;
    t.side = 2 * ((int)std::ceil(outer) + 2);
    t.tex = std::make_unique<ImTextureData>();
    t.tex->Create(ImTextureFormat_RGBA32, t.side, t.side);
    t.tex->UseColors = false;
    std::memset(t.tex->GetPixelsAt(0, 0), 0, (size_t)t.side * t.side * 4);
    const float cx = t.side * 0.5f + (phx & 3) * 0.25f, cy = t.side * 0.5f + (phy & 3) * 0.25f;
    const float o2 = (outer + 1.0f) * (outer + 1.0f), i2 = inner > 1.0f ? (inner - 1.0f) * (inner - 1.0f) : -1.0f;
    for (int y = 0; y < t.side; ++y) {
      const float dy = (float)y + 0.5f - cy, dy2 = dy * dy;
      if (dy2 >= o2) continue;
      // Only the pixels the band can touch: outside outer + 1 and inside inner - 1 stay clear.
      const float xo = std::sqrt(o2 - dy2), xi = i2 > dy2 ? std::sqrt(i2 - dy2) : -1.0f;
      const int x0 = std::max(0, (int)std::floor(cx - xo)), x1 = std::min(t.side, (int)std::ceil(cx + xo) + 1);
      unsigned char* row = (unsigned char*)t.tex->GetPixelsAt(0, y);
      for (int x = x0; x < x1; ++x) {
        const float dx = (float)x + 0.5f - cx;
        if (xi > 0.0f && std::fabs(dx) < xi) continue;
        const float d = std::sqrt(dx * dx + dy2);
        const float a = (inner > 0.0f ? std::clamp(d - inner + 0.5f, 0.0f, 1.0f) : 1.0f) * std::clamp(outer + 0.5f - d, 0.0f, 1.0f);
        unsigned char* px = row + (size_t)x * 4;
        px[0] = px[1] = px[2] = 255;
        px[3] = (unsigned char)std::lround(a * 255.0f);
      }
    }
    gx::keep_user_texture(t.tex.get(), registered_in_);
    tiles_.push_back(std::move(t));
    *side = tiles_.back().side;
    return tiles_.back().tex.get();
  }
  // Every mask goes (a new picture size: none of them is drawn again).
  void clear() {
    for (auto& t : tiles_) retire(std::move(t.tex));
    tiles_.clear();
  }
  // Lets the backend free retired masks once it has seen them as WantDestroy.
  void pump_retired() {
    ImGuiContext* now = ImGui::GetCurrentContext();
    for (size_t i = retired_.size(); i > 0; --i) {
      auto& t = retired_[i - 1];
      if (!now || !now->UserTextures.contains(t.get()) || t->Status == ImTextureStatus_Destroyed) {
        if (now && now->UserTextures.contains(t.get())) ImGui::UnregisterUserTexture(t.get());
        retired_.erase(retired_.begin() + (ptrdiff_t)(i - 1));
        continue;
      }
      t->UnusedFrames++;
    }
  }
  void reset() {
    ImGuiContext* now = ImGui::GetCurrentContext();
    for (auto& t : tiles_)
      if (now && t.tex && now->UserTextures.contains(t.tex.get())) ImGui::UnregisterUserTexture(t.tex.get());
    for (auto& t : retired_)
      if (now && t && now->UserTextures.contains(t.get())) ImGui::UnregisterUserTexture(t.get());
    tiles_.clear();
    retired_.clear();
  }
  size_t size() const { return tiles_.size(); }
  uint64_t evicted() const { return evicted_; }

 private:
  void retire(std::unique_ptr<ImTextureData> tex) {
    ImGuiContext* now = ImGui::GetCurrentContext();
    if (!tex || !now || !now->UserTextures.contains(tex.get())) return;   // never registered: just freed
    tex->WantDestroyNextFrame = true;
    tex->SetStatus(ImTextureStatus_WantDestroy);
    tex->UnusedFrames = 1;
    retired_.push_back(std::move(tex));
  }
  struct Tile { int inner = 0, outer = 0, phase = 0, side = 0, used = 0; std::unique_ptr<ImTextureData> tex; };
  std::vector<Tile> tiles_;
  std::vector<std::unique_ptr<ImTextureData>> retired_;
  ImGuiContext* registered_in_ = nullptr;
  uint64_t evicted_ = 0;
};

inline RingTiles& ring_tiles() {
  static RingTiles t;
  return t;
}

// The overlay's framebuffer scale: above 1080 lines it is laid out in 1080 units and drawn scaled.
inline float ui_fb_scale() {
  const float fb = ImGui::GetCurrentContext() ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
  return fb > 0.0f ? fb : 1.0f;
}

}  // namespace ink_detail

// A layout point on the nearest whole screen pixel.
inline ImVec2 snap_px(ImVec2 p) {
  const float fb = ink_detail::ui_fb_scale();
  return ImVec2(std::round(p.x * fb) / fb, std::round(p.y * fb) / fb);
}

// A ring from `inner` to `outer` layout units around `c`: one textured quad from a mask built in screen
// pixels, drawn texel for pixel (the centre to a quarter of a pixel).
inline void ring(ImDrawList* dl, ImVec2 c, float inner, float outer, ImU32 col) {
  const float fb = ink_detail::ui_fb_scale();
  const float qx = std::round(c.x * fb * 4.0f) * 0.25f, qy = std::round(c.y * fb * 4.0f) * 0.25f;
  const float bx = std::floor(qx), by = std::floor(qy);
  int side = 0;
  ImTextureData* t = ink_detail::ring_tiles().get(std::max(0.0f, inner * fb), outer * fb, (int)std::lround((qx - bx) * 4.0f),
                                                  (int)std::lround((qy - by) * 4.0f), &side);
  if (!t) return;
  const float h = (float)(side / 2);
  const ImVec2 a((bx - h) / fb, (by - h) / fb), b((bx + h) / fb, (by + h) / fb);
  dl->AddImage(t->GetTexRef(), a, b, ImVec2(0, 0), ImVec2(1, 1), col);
}
inline void disc(ImDrawList* dl, ImVec2 c, float r, ImU32 col) { ring(dl, c, 0.0f, r, col); }
// Builds a ring's mask for one quarter-pixel phase without drawing it (the match prewarm: a lens can
// stand anywhere, so all sixteen phases are made on menu frames, never in the match).
inline void ring_warm(float inner, float outer, int phase) {
  const float fb = ink_detail::ui_fb_scale();
  int side = 0;
  ink_detail::ring_tiles().get(std::max(0.0f, inner * fb), outer * fb, phase & 3, (phase >> 2) & 3, &side);
}

// Call once per frame before any ink is drawn.
inline void ink_begin_frame(bool synchronous) {
  auto& c = ink_detail::cache();
  if (c.want_reset_) { c.want_reset_ = false; c.reset(false); }
  c.pump_retired();
  ink_detail::ring_tiles().pump_retired();
  c.begin_frame(synchronous);
}
inline void ink_reset(bool context_teardown) {
  ink_detail::cache().reset(context_teardown);
  if (context_teardown) {
    ink_detail::halftone_tile().reset();
    ink_detail::ring_tiles().reset();
  }
}
// Queues the ink for every glyph of `text` without drawing (e.g. GO! while READY is up).
inline void ink_prewarm(ImFont* font, float px, const char* text, float radius) {
  if (!text || !font) return;
  const char* end = text + std::strlen(text);
  for (const char* p = text; p < end;) {
    unsigned int c;
    p = next_codepoint(p, end, &c);
    if (!c) break;
    ink_detail::cache().get(font, px, c, radius);
  }
}
inline size_t ink_pending() { return ink_detail::cache().pending(); }
inline uint64_t ink_generation() { return ink_detail::cache().generation(); }

inline void emit_ink(ImDrawList* dl, ImFont* font, float px, const std::vector<GlyphQuad>& quads, const Ink& ink,
                     const Affine& m, float alpha) {
  if (quads.empty() || alpha <= 0.0f) return;
  font = pick_font(font);
  auto& cache = ink_detail::cache();
  const bool has_shadow = alpha_of(ink.shadow_col) > 0.0f && (ink.shadow.x != 0.0f || ink.shadow.y != 0.0f);
  if (ink.outline <= 0.0f) {
    // No outline: the shadow is a plain offset copy of the glyphs.
    if (has_shadow)
      emit_glyphs(dl, font, quads, mul_alpha(ink.shadow_col, alpha), m.after(Affine::translate(ink.shadow.x, ink.shadow.y)));
    return;
  }
  thread_local std::vector<const ink_detail::Entry*> entries;
  entries.assign(quads.size(), nullptr);
  bool all_ready = true;
  for (size_t i = 0; i < quads.size(); ++i) {
    const ink_detail::Entry* e = cache.get(font, px, quads[i].cp, ink.outline);
    entries[i] = (e && e->ready) ? e : nullptr;
    if (!entries[i]) all_ready = false;
  }
  auto emit_layer = [&](ImU32 col, ImVec2 off) {
    // Ready glyphs, grouped per page so each page is one draw command.
    for (int page = 0;; ++page) {
      ImTextureData* tex = cache.page_texture(page);
      if (!tex) break;
      int count = 0;
      for (size_t i = 0; i < quads.size(); ++i) if (entries[i] && entries[i]->page == page) ++count;
      if (!count) continue;
      dl->PushTexture(tex->GetTexRef());
      const float iw = 1.0f / (float)tex->Width, ih = 1.0f / (float)tex->Height;
      for (size_t i = 0; i < quads.size(); ++i) {
        const ink_detail::Entry* e = entries[i];
        if (!e || e->page != page) continue;
        const ImVec2 a(quads[i].p0.x - e->pad + off.x, quads[i].p0.y - e->pad + off.y);
        const ImVec2 c(a.x + e->w, a.y + e->h);
        const ImVec2 uv0(e->x * iw, e->y * ih), uv1((e->x + e->w) * iw, (e->y + e->h) * ih);
        const ImVec2 p[4] = {m(a), m(ImVec2(c.x, a.y)), m(c), m(ImVec2(a.x, c.y))};
        const ImVec2 uv[4] = {uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y)};
        prim_quad_uv_clipped(dl, p, uv, col);
      }
      dl->PopTexture();
    }
  };
  if (has_shadow && all_ready) emit_layer(mul_alpha(ink.shadow_col, alpha), ink.shadow);
  emit_layer(mul_alpha(ink.outline_col, alpha), ImVec2(0.0f, 0.0f));
  if (!all_ready) {
    // Twelve offset copies on a circle stand in for the glyphs whose entry is still queued.
    thread_local std::vector<GlyphQuad> pending;
    pending.clear();
    for (size_t i = 0; i < quads.size(); ++i) if (!entries[i]) pending.push_back(quads[i]);
    const ImU32 col = mul_alpha(ink.outline_col, alpha);
    for (int k = 0; k < 12; ++k) {
      const float th = (float)k * (3.14159265f / 6.0f);
      emit_glyphs(dl, font, pending, col, m.after(Affine::translate(std::cos(th) * ink.outline, std::sin(th) * ink.outline)));
    }
  }
}

inline void halftone(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float u, float alpha, bool fade) {
  if (alpha <= 0.0f || p1.x <= p0.x || p1.y <= p0.y) return;
  const int pitch = std::max(4, (int)std::lround(10.0f * u));
  ImTextureData* tex = ink_detail::halftone_tile().get(pitch);
  if (!tex) return;
  const float tile = (float)tex->Width;
  const int nx = (int)std::ceil((p1.x - p0.x) / tile), ny = (int)std::ceil((p1.y - p0.y) / tile);
  dl->PushTexture(tex->GetTexRef());
  auto col_at = [&](ImVec2 p) {
    float a = alpha;
    if (fade) {
      const float t = ((p.x - p0.x) / (p1.x - p0.x) + (p.y - p0.y) / (p1.y - p0.y)) * 0.5f;
      a *= std::clamp(1.0f - t, 0.0f, 1.0f);
    }
    return tok::void_(a);
  };
  if (clip_planes().empty()) {
    dl->PrimReserve(nx * ny * 6, nx * ny * 4);
    for (int j = 0; j < ny; ++j) {
      for (int i = 0; i < nx; ++i) {
        const ImVec2 a(p0.x + i * tile, p0.y + j * tile);
        const ImVec2 c(std::min(p1.x, a.x + tile), std::min(p1.y, a.y + tile));
        const ImVec2 uv1((c.x - a.x) / tile, (c.y - a.y) / tile);
        const ImDrawIdx idx = (ImDrawIdx)dl->_VtxCurrentIdx;
        dl->PrimWriteIdx(idx); dl->PrimWriteIdx((ImDrawIdx)(idx + 1)); dl->PrimWriteIdx((ImDrawIdx)(idx + 2));
        dl->PrimWriteIdx(idx); dl->PrimWriteIdx((ImDrawIdx)(idx + 2)); dl->PrimWriteIdx((ImDrawIdx)(idx + 3));
        dl->PrimWriteVtx(a, ImVec2(0, 0), col_at(a));
        dl->PrimWriteVtx(ImVec2(c.x, a.y), ImVec2(uv1.x, 0), col_at(ImVec2(c.x, a.y)));
        dl->PrimWriteVtx(c, uv1, col_at(c));
        dl->PrimWriteVtx(ImVec2(a.x, c.y), ImVec2(0, uv1.y), col_at(ImVec2(a.x, c.y)));
      }
    }
  } else {
    for (int j = 0; j < ny; ++j) {
      for (int i = 0; i < nx; ++i) {
        const ImVec2 a(p0.x + i * tile, p0.y + j * tile);
        const ImVec2 c(std::min(p1.x, a.x + tile), std::min(p1.y, a.y + tile));
        const ImVec2 uv1((c.x - a.x) / tile, (c.y - a.y) / tile);
        const ClipVert in[4] = {{a, ImVec2(0, 0)}, {ImVec2(c.x, a.y), ImVec2(uv1.x, 0)},
                                {c, uv1}, {ImVec2(a.x, c.y), ImVec2(0, uv1.y)}};
        ClipVert out[16];
        const int n = clip_convex(in, 4, out, 16);
        if (n < 3) continue;
        dl->PrimReserve((n - 2) * 3, n);
        const ImDrawIdx first = (ImDrawIdx)dl->_VtxCurrentIdx;
        for (int k = 0; k < n; ++k) dl->PrimWriteVtx(out[k].p, out[k].uv, col_at(out[k].p));
        for (int k = 1; k + 1 < n; ++k) {
          dl->PrimWriteIdx(first);
          dl->PrimWriteIdx((ImDrawIdx)(first + k));
          dl->PrimWriteIdx((ImDrawIdx)(first + k + 1));
        }
      }
    }
  }
  dl->PopTexture();
}

}  // namespace gx::redesigned::theme
