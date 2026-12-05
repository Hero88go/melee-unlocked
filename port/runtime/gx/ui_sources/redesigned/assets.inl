// Runtime Melee disc asset decoder and 4-tier HD asset pipeline for the Redesigned UI refresh.
// Tier 1: User drop-in PNG overrides (TexturePacks/RedesignedUI/), cosmetic companion PNGs,
//         and Dolphin HD texture packs (XXH64 tex1_* hashes).
// Tier 2: Persistent disk-cached host-side 3D HSD model renders (256x256 fighter bust icons,
//         512x640 posed fighter hero portraits including real Sheik, and 1280x720 / 640x360
//         3D stage establishing shots) rendered off-thread from PlXx*.dat / GrXx.dat with
//         zero simulation thread cost and 100% online/all-backend compatibility.
// Tier 3: Native disc art (MnSlChr.usd, MnSlMap.usd, IfAll.usd) + Lanczos-3 (upscale.inl)
//         used as an instant zero-wait placeholder and fallback.
// Tier 4: Procedural vector stand-ins when no disc is mounted.
// Uses gx::keep_user_texture() / ImGui::RegisterUserTexture() for leak-free GPU upload
// across D3D12, D3D11, Vulkan, OpenGL3, and HDR context rebuilds.
// SPDX-License-Identifier: GPL-2.0-or-later

#include "hsd_model_renderer.h"
#include "test_env.h"   // MELEE_TEST_RUI_* reads go through the session policy

#ifndef MU_RUI_ASSETS_STB_INCLUDED
#define MU_RUI_ASSETS_STB_INCLUDED
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#endif

namespace gx::redesigned::assets {

struct UpscaleJob;   // upscale.inl
struct HdAssetJob;   // 4-tier HD asset worker below

struct CachedTex {
  std::unique_ptr<ImTextureData> tex;
  ImGuiContext* registered_in = nullptr;
  int w = 0, h = 0;
  bool attempted = false;
  float coverage = 0.0f;   // stock icons: radius of the art's opaque pixels from the centre (24 px space)
  int anim_cols = 1;       // animated 3D sprite-sheet columns (1 = static texture)
  int anim_rows = 1;       // animated 3D sprite-sheet rows (1 = static texture)
  int anim_frames = 0;     // frames in the sheet (one whole idle loop; the last row may be part-filled)
  float anim_fps = 10.0f;  // animated 3D loop playback speed (frames / loop seconds: the game's speed)
  std::shared_ptr<UpscaleJob> upscale;   // menu art: enlargement in flight (upscale.inl)
  std::shared_ptr<HdAssetJob> hd_job;    // 4-tier HD override / 3D render / cache decode in flight
  std::unique_ptr<ImTextureData> fade_from;   // the fallback the new art cross-fades from (art_fade)
  int last_drawn_frame = -1000;  // the ImGui frame a screen last asked for this slot
  bool promotable = false;       // hd_job was queued below high (prewarm, prefetch): a draw promotes it
};

struct RetiredTex {
  std::unique_ptr<ImTextureData> tex;
  ImGuiContext* context = nullptr;
};

// ---- Art fade-in ----
// Art that becomes ready for a slot a screen already drew with its fallback (the disc's own small
// picture, or the stand-in) cross-fades in over kArtFadeSec instead of popping. Motion Reduced and
// Off swap at once. The registry is keyed by the new texture, so every draw helper finds it.
constexpr float kArtFadeSec = 0.150f;

inline float art_fade_alpha(double started, double now, bool instant) {
  if (instant) return 1.0f;
  return std::clamp((float)((now - started) / (double)kArtFadeSec), 0.0f, 1.0f);
}

struct ArtFade {
  ImTextureData* from = nullptr;   // nullptr: the slot drew its stand-in
  double t0 = 0.0;
};

inline std::unordered_map<const ImTextureData*, ArtFade>& art_fades() {
  static std::unordered_map<const ImTextureData*, ArtFade> m;
  return m;
}

inline double art_clock() { return ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0; }

// The fade-in alpha of `tex` (1 once settled, or when it never faded) and the texture it replaces
// (nullptr when there is none or the fade is over).
inline float art_fade(const ImTextureData* tex, ImTextureData** from) {
  if (from) *from = nullptr;
  auto& m = art_fades();
  if (!tex || m.empty()) return 1.0f;
  const auto it = m.find(tex);
  if (it == m.end()) return 1.0f;
  const float a = art_fade_alpha(it->second.t0, art_clock(), !motion::full());
  if (a < 1.0f && from) *from = it->second.from;
  return a;
}

inline ImU32 art_tint(ImU32 tint, float k) {
  const float a = (float)((tint >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(k, 0.0f, 1.0f);
  return (tint & ~IM_COL32_A_MASK) | ((ImU32)std::lround(a) << IM_COL32_A_SHIFT);
}

struct DatView {
  const uint8_t* data = nullptr;
  uint32_t size = 0;
  bool ok(uint32_t at, uint32_t n) const { return data && at <= size && n <= size - at; }
  uint32_t u32(uint32_t at) const {
    return ok(at, 4) ? ((uint32_t)data[at] << 24 | (uint32_t)data[at + 1] << 16 |
                        (uint32_t)data[at + 2] << 8 | data[at + 3]) : 0;
  }
  uint16_t u16(uint32_t at) const {
    return ok(at, 2) ? (uint16_t)((uint16_t)data[at] << 8 | data[at + 1]) : 0;
  }
  uint8_t u8(uint32_t at) const { return ok(at, 1) ? data[at] : 0; }
  float f32(uint32_t at) const {
    const uint32_t bits = u32(at);
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof v);
    return v;
  }
};

struct DecodedImage {
  int w = 0, h = 0;
  std::vector<uint8_t> rgba;
};

// Reads a single file from a raw GameCube ISO/GCM by FST filename (case-insensitive).
// Used as fallback when no host VFS/RVZ/mod disc-reader callback is registered.
inline std::vector<uint8_t> read_disc_file_from_iso(const std::string& iso_path, const char* wanted) {
  if (iso_path.empty() || !wanted) return {};
  std::ifstream f(std::filesystem::u8path(iso_path), std::ios::binary);
  if (!f) return {};
  auto read_at = [&](uint64_t at, void* out, size_t n) -> bool {
    f.clear();
    f.seekg((std::streamoff)at);
    f.read((char*)out, (std::streamsize)n);
    return (size_t)f.gcount() == n;
  };
  auto be32 = [](const uint8_t* p) -> uint32_t {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
  };
  char disc_id[6] = {};
  if (!read_at(0, disc_id, 6) || std::memcmp(disc_id, "GALE01", 6) != 0) return {};
  uint8_t h[8] = {};
  if (!read_at(0x424, h, 8)) return {};
  const uint32_t fst_off = be32(h), fst_size = be32(h + 4);
  if (fst_size < 12 || fst_size > 32u * 1024 * 1024) return {};
  std::vector<uint8_t> fst(fst_size);
  if (!read_at(fst_off, fst.data(), fst_size)) return {};
  const uint32_t count = be32(fst.data() + 8);
  if (!count || (uint64_t)count * 12 > fst_size) return {};
  for (uint32_t i = 1; i < count; ++i) {
    const uint8_t* e = fst.data() + (size_t)i * 12;
    if (e[0]) continue;
    const uint32_t name_at = count * 12 + (be32(e) & 0xFFFFFFu);
    if (name_at >= fst_size) continue;
    const char* name = (const char*)fst.data() + name_at;
    bool eq = true;
    for (size_t k = 0;; ++k) {
      if ((size_t)name_at + k >= fst_size) { eq = false; break; }  // unterminated last name
      const char a = (char)std::tolower((unsigned char)name[k]);
      const char b = (char)std::tolower((unsigned char)wanted[k]);
      if (a != b) { eq = false; break; }
      if (!a) break;
    }
    if (!eq) continue;
    const uint32_t off = be32(e + 4), sz = be32(e + 8);
    if (sz < 0x20 || sz > 64u * 1024 * 1024) return {};
    std::vector<uint8_t> out(sz);
    if (!read_at(off, out.data(), sz)) return {};
    return out;
  }
  return {};
}

// Finds a root symbol's data-block offset in a HAL .dat/.usd archive.
inline bool find_dat_root(const std::vector<uint8_t>& file, const char* symbol,
                          DatView* out_view, uint32_t* out_root_off) {
  if (file.size() < 0x20 || !symbol) return false;
  auto be32 = [&](size_t at) -> uint32_t {
    return ((uint32_t)file[at] << 24) | ((uint32_t)file[at + 1] << 16) |
           ((uint32_t)file[at + 2] << 8) | file[at + 3];
  };
  const uint32_t data_size = be32(4);
  const uint32_t reloc_cnt = be32(8);
  const uint32_t root_cnt = be32(12);
  const uint32_t ref_cnt = be32(16);
  const uint64_t reloc_off = 0x20ull + data_size;
  const uint64_t roots_off = reloc_off + (uint64_t)reloc_cnt * 4ull;
  // Each count is widened on its own: a malformed or modded archive's root_cnt + ref_cnt must not
  // wrap in 32 bits and pass the bound below with a small sum (DatArchive::parse caps roots too).
  if (root_cnt > 4096u || ref_cnt > 4096u) return false;
  const uint64_t str_off = roots_off + ((uint64_t)root_cnt + (uint64_t)ref_cnt) * 8ull;
  if (str_off > file.size() || data_size > file.size() - 0x20) return false;
  if (roots_off + (uint64_t)root_cnt * 8ull > str_off) return false;
  const size_t symbol_len = std::strlen(symbol);
  for (uint32_t i = 0; i < root_cnt; ++i) {
    const size_t entry = (size_t)roots_off + (size_t)i * 8;
    const uint32_t node_off = be32(entry);
    const uint32_t name_off = be32(entry + 4);
    if (str_off + name_off >= file.size()) continue;
    const char* name = (const char*)file.data() + str_off + name_off;
    const size_t left = file.size() - (size_t)(str_off + name_off);
    const size_t len = strnlen(name, left);
    if (len == left || len != symbol_len) continue;   // no terminator before the file's end, or another length
    if (std::memcmp(name, symbol, symbol_len) == 0) {
      out_view->data = file.data() + 0x20;
      out_view->size = data_size;
      *out_root_off = node_off;
      return true;
    }
  }
  return false;
}

// Dolphin-compatible XXH64 (seed 0) matching texture_pack.cpp / Dolphin HiresTextures.cpp.
inline uint64_t rui_xxh64(const void* data, size_t len) {
  constexpr uint64_t P1 = 0x9E3779B185EBCA87ull, P2 = 0xC2B2AE3D27D4EB4Full,
                     P3 = 0x165667B19E3779F9ull, P4 = 0x85EBCA77C2B2AE63ull, P5 = 0x27D4EB2F165667C5ull;
  auto rotl = [](uint64_t v, int r) -> uint64_t { return (v << r) | (v >> (64 - r)); };
  auto rd64 = [](const uint8_t* p) -> uint64_t { uint64_t v; std::memcpy(&v, p, 8); return v; };
  auto rd32 = [](const uint8_t* p) -> uint32_t { uint32_t v; std::memcpy(&v, p, 4); return v; };
  auto rnd = [&](uint64_t acc, uint64_t in) -> uint64_t { return rotl(acc + in * P2, 31) * P1; };
  auto mrg = [&](uint64_t h, uint64_t v) -> uint64_t { return (h ^ (rotl(v * P2, 31) * P1)) * P1 + P4; };
  const uint8_t* p = (const uint8_t*)data;
  const uint8_t* const end = p + len;
  uint64_t h;
  if (len >= 32) {
    const uint8_t* const limit = end - 32;
    uint64_t v1 = P1 + P2, v2 = P2, v3 = 0, v4 = 0 - P1;
    do {
      v1 = rnd(v1, rd64(p)); p += 8;
      v2 = rnd(v2, rd64(p)); p += 8;
      v3 = rnd(v3, rd64(p)); p += 8;
      v4 = rnd(v4, rd64(p)); p += 8;
    } while (p <= limit);
    h = rotl(v1, 1) + rotl(v2, 7) + rotl(v3, 12) + rotl(v4, 18);
    h = mrg(h, v1); h = mrg(h, v2); h = mrg(h, v3); h = mrg(h, v4);
  } else {
    h = P5;
  }
  h += (uint64_t)len;
  while (p + 8 <= end) { h ^= rotl(rd64(p) * P2, 31) * P1; h = rotl(h, 27) * P1 + P4; p += 8; }
  if (p + 4 <= end) { h ^= (uint64_t)rd32(p) * P1; h = rotl(h, 23) * P2 + P3; p += 4; }
  while (p < end) { h ^= (uint64_t)(*p) * P5; h = rotl(h, 11) * P1; ++p; }
  h ^= h >> 33; h *= P2; h ^= h >> 29; h *= P3; h ^= h >> 32;
  return h;
}

// Computes Dolphin's tex1_<w>x<h>[_m]_<tex_hash>[_<tlut_hash>]_<fmt> base name for an HSD image.
inline void compute_dolphin_tex_names(const uint8_t* texture, uint32_t texture_size,
                                      uint32_t w, uint32_t h, uint32_t fmt,
                                      const uint8_t* tlut, size_t tlut_bytes,
                                      std::string* out_no_mip, std::string* out_mip) {
  if (!texture || !texture_size) return;
  const uint8_t* tlut_slice = tlut;
  size_t tlut_size = tlut_bytes;
  uint32_t low = 0xFFFFu, high = 0u;
  switch (tlut_size) {
    case 0: break;
    case 16 * 2:
      for (size_t i = 0; i < texture_size; ++i) {
        low = std::min<uint32_t>(low, texture[i] & 0xFu);
        low = std::min<uint32_t>(low, texture[i] >> 4);
        high = std::max<uint32_t>(high, texture[i] & 0xFu);
        high = std::max<uint32_t>(high, texture[i] >> 4);
      }
      break;
    case 256 * 2:
      for (size_t i = 0; i < texture_size; ++i) {
        low = std::min<uint32_t>(low, texture[i]);
        high = std::max<uint32_t>(high, texture[i]);
      }
      break;
    case 16384 * 2:
      for (size_t i = 0; i < texture_size / 2; ++i) {
        const uint32_t v = (uint32_t)(((uint32_t)texture[i * 2] << 8) | texture[i * 2 + 1]) & 0x3FFFu;
        low = std::min(low, v);
        high = std::max(high, v);
      }
      break;
    default: tlut_size = 0; break;
  }
  if (tlut_size > 0 && low <= high) {
    const size_t sliced_bytes = 2u * (size_t)(high + 1u - low);
    if (2u * (size_t)low + sliced_bytes <= tlut_bytes) {
      tlut_slice = tlut + 2u * low;
      tlut_size = sliced_bytes;
    } else {
      tlut_size = 0;
    }
  } else {
    tlut_size = 0;
  }
  const uint64_t tex_hash = rui_xxh64(texture, texture_size);
  const uint64_t tlut_hash = tlut_size ? rui_xxh64(tlut_slice, tlut_size) : 0ull;
  auto fmt_name = [&](bool mip) -> std::string {
    char buf[128];
    int n = std::snprintf(buf, sizeof buf, "tex1_%ux%u%s_%016llx", w, h, mip ? "_m" : "",
                          (unsigned long long)tex_hash);
    if (tlut_size) n += std::snprintf(buf + n, sizeof buf - (size_t)n, "_%016llx", (unsigned long long)tlut_hash);
    std::snprintf(buf + n, sizeof buf - (size_t)n, "_%u", fmt);
    return std::string(buf);
  };
  if (out_no_mip) *out_no_mip = fmt_name(false);
  if (out_mip) *out_mip = fmt_name(true);
}

// Decodes one HSD_ImageDesc + optional HSD_TlutDesc pair from a HAL archive data block,
// optionally returning Dolphin's tex1_* base names for HD texture-pack lookup.
inline bool decode_hsd_image(const DatView& d, uint32_t img_off, uint32_t tlut_off,
                             DecodedImage* out,
                             std::string* out_texpack_base = nullptr,
                             std::string* out_texpack_mip = nullptr) {
  if (!img_off || !d.ok(img_off, 0x18) || !out) return false;
  const uint32_t pixels_off = d.u32(img_off + 0);
  const uint32_t w = d.u16(img_off + 4);
  const uint32_t h = d.u16(img_off + 6);
  const uint32_t fmt = d.u32(img_off + 8);
  if (!w || !h || w > 512 || h > 512) return false;
  const bool fmt_ok = fmt <= 6 || fmt == 8 || fmt == 9 || fmt == 10 || fmt == 14;
  if (!fmt_ok) return false;
  const uint32_t bytes = gx::texture_level_bytes(w, h, fmt);
  if (!bytes || !d.ok(pixels_off, bytes)) return false;

  const uint8_t* tlut_ptr = nullptr;
  uint32_t tlut_fmt = 0;
  size_t tlut_bytes = 0;
  const bool paletted = (fmt == 8 || fmt == 9 || fmt == 10);
  if (paletted) {
    if (!tlut_off || !d.ok(tlut_off, 0x10)) return false;
    const uint32_t lut_off = d.u32(tlut_off + 0);
    tlut_fmt = d.u32(tlut_off + 4);
    const uint32_t entries = fmt == 8 ? 16u : fmt == 9 ? 256u : 16384u;
    if (tlut_fmt > 2 || !d.ok(lut_off, entries * 2u)) return false;
    tlut_ptr = d.data + lut_off;
    tlut_bytes = (size_t)entries * 2u;
  }

  if (out_texpack_base || out_texpack_mip) {
    compute_dolphin_tex_names(d.data + pixels_off, bytes, w, h, fmt, tlut_ptr, tlut_bytes,
                              out_texpack_base, out_texpack_mip);
  }

  out->w = (int)w;
  out->h = (int)h;
  gx::decode_texture(d.data + pixels_off, w, h, fmt, tlut_ptr, tlut_fmt, out->rgba);
  return out->rgba.size() == (size_t)w * h * 4;
}

// Decodes an HSD_FObjDesc track into exact (frame -> integer value) keyframes.
inline void decode_fobj_keyframes(const DatView& d, uint32_t fobj_off,
                                  uint8_t wanted_type,
                                  std::unordered_map<int, int>& out_kf) {
  int guard = 0;
  while (fobj_off && d.ok(fobj_off, 0x14) && guard++ < 32) {
    const uint32_t next = d.u32(fobj_off + 0);
    const uint32_t length = d.u32(fobj_off + 4);
    const float start_frame = d.f32(fobj_off + 8);
    const uint8_t type = d.u8(fobj_off + 12);
    const uint8_t frac_val = d.u8(fobj_off + 13);
    const uint32_t ad = d.u32(fobj_off + 16);
    if (type == wanted_type && length > 0 && d.ok(ad, length)) {
      const uint8_t* raw = d.data + ad;
      size_t pos = 0;
      int t = (int)std::lround(start_frame);
      const int fmt = (frac_val >> 5) & 7;
      const float scale = (float)(1u << (frac_val & 0x1Fu));
      auto read_var = [&](size_t& p) -> int {
        int val = 0, shift = 0;
        while (p < length && shift < 28) {
          const uint8_t b = raw[p++];
          val |= (int)(b & 0x7Fu) << shift;
          if (!(b & 0x80u)) break;
          shift += 7;
        }
        return val;
      };
      auto read_val = [&](size_t& p) -> float {
        if (fmt == 0 && p + 4 <= length) {
          const uint32_t bits = ((uint32_t)raw[p] << 24) | ((uint32_t)raw[p + 1] << 16) |
                                ((uint32_t)raw[p + 2] << 8) | raw[p + 3];
          p += 4;
          float v = 0.0f;
          std::memcpy(&v, &bits, sizeof v);
          return v;
        }
        if (fmt == 1 && p + 2 <= length) {
          const int16_t s = (int16_t)((uint16_t)raw[p] << 8 | raw[p + 1]);
          p += 2;
          return (float)s / scale;
        }
        if (fmt == 2 && p + 2 <= length) {
          const uint16_t u = (uint16_t)((uint16_t)raw[p] << 8 | raw[p + 1]);
          p += 2;
          return (float)u / scale;
        }
        if (fmt == 3 && p + 1 <= length) {
          const int8_t s = (int8_t)raw[p++];
          return (float)s / scale;
        }
        if (p + 1 <= length) {
          return (float)raw[p++] / scale;
        }
        return 0.0f;
      };
      while (pos < length) {
        const uint8_t hdr = raw[pos++];
        const int op = hdr & 0x0F;
        // A key-run count past kMaxRun is a malformed track (Melee's longest is far below it); the
        // hi part is widened before the shift so a 28-bit varint cannot overflow int. The loop
        // stops at the track's end, where read_val/read_var no longer advance.
        constexpr int64_t kMaxRun = 2048;
        int64_t cnt = ((hdr >> 4) & 7) + 1;
        if (hdr & 0x80u) {
          const int64_t hi = (int64_t)(uint32_t)read_var(pos);
          cnt = std::min<int64_t>(((hdr >> 4) & 7) + (hi << 3) + 1, kMaxRun);
        }
        for (int64_t i = 0; i < cnt && pos < length; ++i) {
          if (op == 1 || op == 2 || op == 3) {
            const float v = read_val(pos);
            const int dt = read_var(pos);
            out_kf[t] = (int)std::lround(v);
            t += dt;
          } else if (op == 4) {
            const float v = read_val(pos);
            (void)read_val(pos);
            const int dt = read_var(pos);
            out_kf[t] = (int)std::lround(v);
            t += dt;
          } else if (op == 5) {
            (void)read_val(pos);
          } else if (op == 6) {
            const float v = read_val(pos);
            out_kf[t] = (int)std::lround(v);
          } else {
            pos = length;
            break;
          }
        }
      }
      break;
    }
    fobj_off = next;
  }
}

struct TexAnimTable {
  uint32_t imagetbl_off = 0;
  uint32_t tluttbl_off = 0;
  uint16_t n_images = 0;
  uint16_t n_tluts = 0;
  std::unordered_map<int, int> timg_kf;  // HSD_A_T_TIMG (1): frame -> image index
  std::unordered_map<int, int> tclt_kf;  // HSD_A_T_TCLT (10): frame -> tlut index

  bool valid() const { return imagetbl_off != 0 && n_images > 0; }

  bool resolve_frame(int frame, int* out_img_idx, int* out_tlut_idx) const {
    if (!valid()) return false;
    int img_idx = -1;
    if (!timg_kf.empty()) {
      auto it = timg_kf.find(frame);
      if (it == timg_kf.end()) return false;
      img_idx = it->second;
    } else {
      img_idx = frame;
    }
    if (img_idx < 0 || img_idx >= (int)n_images) return false;
    int tlut_idx = img_idx;
    if (!tclt_kf.empty()) {
      auto it = tclt_kf.find(frame);
      if (it != tclt_kf.end()) tlut_idx = it->second;
    }
    *out_img_idx = img_idx;
    *out_tlut_idx = (tlut_idx >= 0 && tlut_idx < (int)n_tluts) ? tlut_idx : -1;
    return true;
  }
};

inline bool parse_texanim_node(const DatView& d, uint32_t texanim, TexAnimTable* out) {
  if (!texanim || !d.ok(texanim, 0x18) || !out) return false;
  const uint32_t aobj = d.u32(texanim + 0x08);
  const uint32_t img_tbl = d.u32(texanim + 0x0C);
  const uint32_t tlut_tbl = d.u32(texanim + 0x10);
  const uint16_t n_img = d.u16(texanim + 0x14);
  const uint16_t n_tlut = d.u16(texanim + 0x16);
  if (!img_tbl || n_img == 0 || n_img > 512 || !d.ok(img_tbl, (uint32_t)n_img * 4u)) return false;
  out->imagetbl_off = img_tbl;
  out->tluttbl_off = tlut_tbl;
  out->n_images = n_img;
  out->n_tluts = n_tlut;
  out->timg_kf.clear();
  out->tclt_kf.clear();
  if (aobj && d.ok(aobj, 0x10)) {
    const uint32_t fobj = d.u32(aobj + 8);
    decode_fobj_keyframes(d, fobj, 1u, out->timg_kf);   // HSD_A_T_TIMG
    decode_fobj_keyframes(d, fobj, 10u, out->tclt_kf);  // HSD_A_T_TCLT
  }
  return true;
}

inline void collect_texanims(const DatView& d, uint32_t maj_off, int depth,
                             std::vector<TexAnimTable>& out,
                             std::unordered_set<uint32_t>& visited) {
  if (!maj_off || depth > 48 || !d.ok(maj_off, 0x10) || !visited.insert(maj_off).second) return;
  const uint32_t child = d.u32(maj_off + 0);
  const uint32_t next = d.u32(maj_off + 4);
  uint32_t matanim = d.u32(maj_off + 8);
  int guard = 0;
  while (matanim && d.ok(matanim, 0x10) && guard++ < 64) {
    uint32_t texanim = d.u32(matanim + 8);
    int tguard = 0;
    while (texanim && d.ok(texanim, 0x18) && tguard++ < 32) {
      TexAnimTable tbl;
      if (parse_texanim_node(d, texanim, &tbl)) out.push_back(std::move(tbl));
      texanim = d.u32(texanim + 0);
    }
    matanim = d.u32(matanim + 0);
  }
  collect_texanims(d, child, depth + 1, out, visited);
  collect_texanims(d, next, depth + 1, out, visited);
}

inline bool decode_from_texanim(const DatView& d, const TexAnimTable& tbl, int frame,
                                DecodedImage* out,
                                std::string* out_texpack_base = nullptr,
                                std::string* out_texpack_mip = nullptr) {
  int img_idx = -1, tlut_idx = -1;
  if (!tbl.resolve_frame(frame, &img_idx, &tlut_idx)) return false;
  const uint32_t img_off = d.u32(tbl.imagetbl_off + (uint32_t)img_idx * 4u);
  const uint32_t tlut_off = (tbl.tluttbl_off && tlut_idx >= 0)
                                ? d.u32(tbl.tluttbl_off + (uint32_t)tlut_idx * 4u)
                                : 0;
  return decode_hsd_image(d, img_off, tlut_off, out, out_texpack_base, out_texpack_mip);
}

// Synthesizes a sharp 64x64 costume-matched Sheik HUD portrait directly from Sheik's decoded
// 24x24 IfAll.usd face icon (since retail MnSlChr.usd only holds Zelda's icon/CSP).
inline DecodedImage compose_sheik_portrait(const DecodedImage& sheik_face, int costume) {
  DecodedImage out;
  out.w = 64;
  out.h = 64;
  out.rgba.resize(64u * 64u * 4u, 0);

  // Subtle costume-tuned deep Sheikah indigo backdrop
  static const uint8_t kTint[5][3] = {
    { 54,  86, 168 }, // Default indigo
    {158,  52,  66 }, // Red
    { 48, 108, 186 }, // Blue
    { 46, 134,  92 }, // Green
    {142, 152, 174 }, // White
  };
  const int c = std::clamp(costume, 0, 4);
  const float tr = (float)kTint[c][0], tg = (float)kTint[c][1], tb = (float)kTint[c][2];

  for (int y = 0; y < 64; ++y) {
    const float ny = ((float)y + 0.5f) / 64.0f;
    for (int x = 0; x < 64; ++x) {
      const float nx = ((float)x + 0.5f) / 64.0f;
      const float dx = nx - 0.5f, dy = ny - 0.44f;
      const float dist = std::sqrt(dx * dx + dy * dy);
      const float glow = std::clamp(1.0f - dist * 1.45f, 0.0f, 1.0f);
      const float bg_r = 14.0f + tr * (0.28f + 0.58f * glow) * (1.05f - 0.35f * ny);
      const float bg_g = 18.0f + tg * (0.28f + 0.58f * glow) * (1.05f - 0.35f * ny);
      const float bg_b = 30.0f + tb * (0.30f + 0.58f * glow) * (1.05f - 0.35f * ny);
      uint8_t* dst = &out.rgba[((size_t)y * 64u + (size_t)x) * 4u];
      dst[0] = (uint8_t)std::clamp(bg_r, 0.0f, 255.0f);
      dst[1] = (uint8_t)std::clamp(bg_g, 0.0f, 255.0f);
      dst[2] = (uint8_t)std::clamp(bg_b, 0.0f, 255.0f);
      dst[3] = 255;
    }
  }

  // Bilinearly composite Sheik's 24x24 face centered at 48x48 with crisp alpha
  if (sheik_face.w > 0 && sheik_face.h > 0 &&
      sheik_face.rgba.size() == (size_t)sheik_face.w * sheik_face.h * 4u) {
    const float ox = 8.0f, oy = 8.0f, dw = 48.0f, dh = 48.0f;
    for (int y = 0; y < 64; ++y) {
      const float v = ((float)y + 0.5f - oy) / dh;
      if (v < 0.0f || v >= 1.0f) continue;
      for (int x = 0; x < 64; ++x) {
        const float u = ((float)x + 0.5f - ox) / dw;
        if (u < 0.0f || u >= 1.0f) continue;
        const float fx = u * (float)(sheik_face.w - 1);
        const float fy = v * (float)(sheik_face.h - 1);
        const int x0 = (int)fx, y0 = (int)fy;
        const int x1 = std::min(x0 + 1, sheik_face.w - 1);
        const int y1 = std::min(y0 + 1, sheik_face.h - 1);
        const float tx = fx - (float)x0, ty = fy - (float)y0;
        auto sample = [&](int ch) -> float {
          const float s00 = (float)sheik_face.rgba[((size_t)y0 * sheik_face.w + x0) * 4u + ch];
          const float s10 = (float)sheik_face.rgba[((size_t)y0 * sheik_face.w + x1) * 4u + ch];
          const float s01 = (float)sheik_face.rgba[((size_t)y1 * sheik_face.w + x0) * 4u + ch];
          const float s11 = (float)sheik_face.rgba[((size_t)y1 * sheik_face.w + x1) * 4u + ch];
          const float top = s00 + (s10 - s00) * tx;
          const float bot = s01 + (s11 - s01) * tx;
          return top + (bot - top) * ty;
        };
        const float sa = sample(3) / 255.0f;
        if (sa <= 0.01f) continue;
        uint8_t* dst = &out.rgba[((size_t)y * 64u + (size_t)x) * 4u];
        dst[0] = (uint8_t)std::clamp(sample(0) * sa + (float)dst[0] * (1.0f - sa), 0.0f, 255.0f);
        dst[1] = (uint8_t)std::clamp(sample(1) * sa + (float)dst[1] * (1.0f - sa), 0.0f, 255.0f);
        dst[2] = (uint8_t)std::clamp(sample(2) * sa + (float)dst[2] * (1.0f - sa), 0.0f, 255.0f);
        dst[3] = 255;
      }
    }
  }
  return out;
}

// Registers a newly decoded RGBA32 texture via gx::keep_user_texture() / ImGui::RegisterUserTexture()
// so D3D12, D3D11, Vulkan, and OpenGL3 all upload it cleanly and survive HDR context rebuilds (P0-3).
inline std::unique_ptr<ImTextureData> upload_rgba_texture(const DecodedImage& img,
                                                          ImGuiContext*& registered_in) {
  if (img.w <= 0 || img.h <= 0 || img.rgba.size() != (size_t)img.w * img.h * 4u) return nullptr;
  auto tex = std::make_unique<ImTextureData>();
  tex->Create(ImTextureFormat_RGBA32, img.w, img.h);
  std::memcpy(tex->GetPixels(), img.rgba.data(), img.rgba.size());
  tex->UseColors = true;
  tex->SetStatus(ImTextureStatus_WantCreate);
  gx::keep_user_texture(tex.get(), registered_in);
  return tex;
}

}  // namespace gx::redesigned::assets
#include "upscale.inl"
namespace gx::redesigned::assets {

// ---- 4-Tier Zero-Impact HD Asset Pipeline (Overrides -> Cached 3D HSD Renders -> Upscale -> Stand-ins) ----

inline bool hd_assets_enabled() {
  static const bool on = [] {
    const char* v = host::test_env::getenv("MELEE_TEST_RUI_NO_HD_ASSETS");
    return !(v && *v == '1');
  }();
  return on;
}

inline bool hd_assets_sync() {
  static const bool on = [] {
    const char* v = host::test_env::getenv("MELEE_TEST_RUI_HD_SYNC");
    return v && *v == '1';
  }();
  return on;
}

// Raised by HdAssetWorker::stop() (redesigned_ui::shutdown): a job a worker is running then reads no
// more disc files (read_disc_or_iso returns nothing), so it falls through to its end quickly.
inline std::atomic<bool> g_hd_stopping{false};
// While a match is on screen (prewarm::frame) the workers leave the prewarm and lowest queues
// alone: the art prewarm never takes CPU from a match. What a screen draws (high, normal) still runs.
inline std::atomic<bool> g_hd_background_paused{false};

namespace hd_detail {

inline void fnv1a_update(uint64_t& h, const void* data, size_t len) {
  const uint8_t* p = (const uint8_t*)data;
  for (size_t i = 0; i < len; ++i) {
    h ^= (uint64_t)p[i];
    h *= 1099511628211ull;
  }
}

inline void fnv1a_u32(uint64_t& h, uint32_t v) { fnv1a_update(h, &v, sizeof v); }

inline bool decode_png_bytes(const std::vector<uint8_t>& png, DecodedImage* out) {
  if (png.size() < 8 || !out) return false;
  if (png.size() > (size_t)std::numeric_limits<int>::max()) return false;
  int w = 0, h = 0, ch = 0;
  // The header's size is checked before any pixel is decoded: a user drop-in or a corrupt cache
  // file declaring a huge image must not make stb allocate and inflate it first.
  if (!stbi_info_from_memory(png.data(), (int)png.size(), &w, &h, &ch)) return false;
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return false;
  unsigned char* px = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &ch, 4);
  if (!px) return false;
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
    stbi_image_free(px);
    return false;
  }
  out->w = w;
  out->h = h;
  out->rgba.assign(px, px + (size_t)w * (size_t)h * 4u);
  stbi_image_free(px);
  return true;
}

inline bool unpack_murb(const std::vector<uint8_t>& bytes, DecodedImage* out) {
  if (bytes.size() < 12 || !out) return false;
  if (bytes[0] != 'M' || bytes[1] != 'U' || bytes[2] != 'R' || bytes[3] != 'B') return false;
  uint32_t w = 0, h = 0;
  std::memcpy(&w, bytes.data() + 4, 4);
  std::memcpy(&h, bytes.data() + 8, 4);
  if (w == 0 || h == 0 || w > 4096 || h > 4096) return false;
  const size_t need = (size_t)w * (size_t)h * 4u;
  if (bytes.size() < 12u + need) return false;
  out->w = (int)w;
  out->h = (int)h;
  out->rgba.assign(bytes.begin() + 12, bytes.begin() + 12 + (ptrdiff_t)need);
  return true;
}

inline std::vector<uint8_t> read_file_bytes(const std::filesystem::path& p) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(p, ec)) return {};
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  if (!f) return {};
  const auto sz = f.tellg();
  if (sz <= 0 || sz > 32 * 1024 * 1024) return {};
  std::vector<uint8_t> out((size_t)sz);
  f.seekg(0);
  if (!f.read((char*)out.data(), (std::streamsize)sz)) return {};
  return out;
}

inline void write_png_stream_cb(void* ctx, void* data, int size) {
  auto* out = (std::ofstream*)ctx;
  if (out && data && size > 0) out->write((const char*)data, size);
}

inline bool write_png_atomic(const std::filesystem::path& file, const DecodedImage& img) {
  if (img.w <= 0 || img.h <= 0 || img.rgba.size() != (size_t)img.w * (size_t)img.h * 4u) return false;
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  static std::atomic<uint64_t> tmp_seq{0};
  const uint64_t seq = tmp_seq.fetch_add(1, std::memory_order_relaxed);
  const std::filesystem::path tmp = std::filesystem::u8path(file.u8string() + ".tmp." + std::to_string(seq));
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out || !stbi_write_png_to_func(write_png_stream_cb, &out, img.w, img.h, 4, img.rgba.data(), img.w * 4) || !out) {
      out.close();
      std::filesystem::remove(tmp, ec);
      return false;
    }
    // The flush at close can fail (disk full); a truncated file must never be renamed into place.
    out.close();
    if (out.fail()) {
      std::filesystem::remove(tmp, ec);
      return false;
    }
  }
  std::filesystem::rename(tmp, file, ec);
  if (ec) {
    // Windows rename fails if destination already exists (concurrent/stale write); replace safely.
    std::filesystem::remove(file, ec);
    ec.clear();
    std::filesystem::rename(tmp, file, ec);
    if (ec) {
      std::filesystem::remove(tmp, ec);
      return false;
    }
  }
  return true;
}

inline std::filesystem::path hd_cache_dir() {
  if (const char* env = std::getenv("MELEE_RUI_HD_CACHE_DIR"); env && *env) {
    return std::filesystem::u8path(env);
  }
  if (const char* local = std::getenv("LOCALAPPDATA"); local && *local) {
    return std::filesystem::u8path(local) / "MeleeUnlocked" / "Cache" / "ui-hd-v1";
  }
  if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) {
    return std::filesystem::u8path(xdg) / "melee-unlocked" / "ui-hd-v1";
  }
  if (const char* home = std::getenv("HOME"); home && *home) {
    return std::filesystem::u8path(home) / ".cache" / "melee-unlocked" / "ui-hd-v1";
  }
  return {};
}

inline std::vector<std::filesystem::path> override_roots() {
  std::vector<std::filesystem::path> roots;
  if (const char* env = std::getenv("MELEE_RUI_OVERRIDE_DIR"); env && *env) {
    roots.push_back(std::filesystem::u8path(env));
  }
  roots.push_back(std::filesystem::u8path("TexturePacks") / "RedesignedUI");
  if (const char* local = std::getenv("LOCALAPPDATA"); local && *local) {
    roots.push_back(std::filesystem::u8path(local) / "MeleeUnlocked" / "TexturePacks" / "RedesignedUI");
  }
  return roots;
}

inline bool try_load_override_png(const gx::redesigned_ui::DiscFileReader& reader,
                                  const std::vector<std::string>& rel_candidates,
                                  DecodedImage* out) {
  const auto roots = override_roots();
  for (const auto& rel : rel_candidates) {
    if (rel.empty()) continue;
    for (const auto& root : roots) {
      const auto bytes = read_file_bytes(root / std::filesystem::u8path(rel));
      if (!bytes.empty() && decode_png_bytes(bytes, out)) return true;
    }
    if (reader) {
      const std::string q = "@override:" + rel;
      const auto bytes = reader(q.c_str());
      if (!bytes.empty() && decode_png_bytes(bytes, out)) return true;
    }
  }
  return false;
}

inline bool try_load_companion_png(const gx::redesigned_ui::DiscFileReader& reader,
                                   const char* kind, const std::string& target_file,
                                   DecodedImage* out) {
  if (!reader || !kind || target_file.empty()) return false;
  const std::string q = std::string("@companion:") + kind + ":" + target_file;
  const auto bytes = reader(q.c_str());
  return !bytes.empty() && decode_png_bytes(bytes, out);
}

inline bool try_load_texpack_rgba(const gx::redesigned_ui::DiscFileReader& reader,
                                  const std::string& base_no_mip, const std::string& base_mip,
                                  DecodedImage* out) {
  if (!reader) return false;
  for (const std::string* name : {&base_no_mip, &base_mip}) {
    if (!name || name->empty()) continue;
    const std::string q = "@texpack:" + *name;
    const auto packed = reader(q.c_str());
    if (!packed.empty() && unpack_murb(packed, out)) return true;
  }
  return false;
}

inline std::vector<uint8_t> read_disc_or_iso(const gx::redesigned_ui::DiscFileReader& reader,
                                             const std::string& iso_path, const char* filename) {
  if (!filename || !*filename) return {};
  if (g_hd_stopping.load(std::memory_order_acquire)) return {};   // shutting down: no new reads
  if (reader) {
    auto bytes = reader(filename);
    if (!bytes.empty()) return bytes;
  }
  return read_disc_file_from_iso(iso_path, filename);
}

inline bool is_legal_stage_icon(int stage_icon_idx) {
  return stage_icon_idx == 24 || stage_icon_idx == 25 || stage_icon_idx == 6 ||
         stage_icon_idx == 26 || stage_icon_idx == 8 || stage_icon_idx == 18;
}

inline std::string hex16(uint64_t v) {
  char buf[20];
  std::snprintf(buf, sizeof buf, "%016llx", (unsigned long long)v);
  return std::string(buf);
}

}  // namespace hd_detail

enum class HdAssetKind : uint8_t {
  FighterBustIcon,
  FighterPortrait,
  StagePreview,
  FighterAnimStrip,
  FighterSwatch,
};

struct HdAssetJob {
  HdAssetKind kind = HdAssetKind::FighterBustIcon;
  int id = -1;            // ckind (0..25) or stage_icon_idx (0..28)
  int costume = 0;
  int target_w = 256;
  int target_h = 256;
  int anim_cols = 0;      // FighterAnimStrip grid columns (out: set by the render or the cache sidecar)
  int anim_rows = 0;      // FighterAnimStrip grid rows (out)
  int anim_frames = 0;    // FighterAnimStrip frames in one loop (out)
  int anim_max_frames = host::hsd_render::kAnimSheetFramesDoor;  // FighterAnimStrip: most frames per loop
  float out_fps = 10.0f;  // FighterAnimStrip playback FPS (frames / loop seconds)
  uint8_t swatch_rgb[3] = {0, 0, 0};
  bool swatch_ok = false;
  int fallback_k = 4;     // Lanczos factor if Tier 1 + Tier 2 both miss
  bool art_only = false;  // FighterPortrait: no Tier 2 3D render; the disc's art, enlarged (the doors)
  bool high_priority = true;
  int queue = -1;         // HdAssetWorker queue (0 high .. 3 lowest); -1 = from high_priority
  bool warm_only = false; // anim strips (art prewarm): fill the disk cache only, never decode a hit
  bool rendered = false;  // out: Tier 2 rendered now (false: override, disk cache hit or fallback)
  gx::redesigned_ui::DiscFileReader disc_reader;
  std::string iso_path;
  std::string texpack_base;
  std::string texpack_mip;
  DecodedImage fallback_native;
  DecodedImage out;
  std::atomic<bool> done{false};
};

// Tier 1a drop-in override candidates for a fighter's hero portrait (TexturePacks/RedesignedUI/).
inline std::vector<std::string> fighter_portrait_override_rels(int ckind, int costume) {
  std::vector<std::string> rels;
  const char* slug = host::hsd_render::fighter_slug(ckind);
  if (!slug || !*slug) return rels;
  const std::string costume_file = host::hsd_render::fighter_costume_filename(ckind, costume);
  rels.push_back(std::string("hd_art/fighters/") + slug + "_" + std::to_string(costume) + "_portrait.png");
  rels.push_back(std::string("portraits/") + slug + "_" + std::to_string(costume) + ".png");
  if (!costume_file.empty()) {
    const std::string stem = costume_file.size() > 4 ? costume_file.substr(0, costume_file.size() - 4) : costume_file;
    rels.push_back(std::string("portraits/") + stem + ".png");
  }
  if (costume == 0) rels.push_back(std::string("portraits/") + slug + ".png");
  return rels;
}

// Sidecar beside a cached idle sheet PNG with what the PNG alone loses, one line of text:
// "<fps> <frames> <cols> <rows> <loop_ticks>", e.g. "30.0000 30 6 5 60" (fps = frames / loop seconds,
// frame k at column k % cols, row k / cols).
inline std::filesystem::path anim_fps_sidecar(const std::filesystem::path& png) {
  return std::filesystem::u8path(png.u8string() + ".fps");
}

struct AnimSheetLayout {
  float fps = 0.0f;
  int frames = 0, cols = 0, rows = 0, loop_ticks = 0;
};

inline bool parse_anim_sidecar(const std::vector<uint8_t>& bytes, AnimSheetLayout* out) {
  if (bytes.empty() || bytes.size() > 256) return false;
  const std::string text(bytes.begin(), bytes.end());
  AnimSheetLayout l;
  if (std::sscanf(text.c_str(), "%f %d %d %d %d", &l.fps, &l.frames, &l.cols, &l.rows, &l.loop_ticks) != 5) return false;
  if (!(l.fps >= 1.0f && l.fps <= 60.5f) || l.frames < 1 || l.frames > 256 || l.cols < 1 || l.cols > 16 ||
      l.rows < 1 || l.rows > 16 || l.cols * l.rows < l.frames || l.loop_ticks < 1) {
    return false;
  }
  *out = l;
  return true;
}

// Executes one 4-tier HD asset job (safe on any worker thread, or synchronously in test mode).
inline void run_hd_asset_job(HdAssetJob& job) {
  using namespace hd_detail;
  DecodedImage result;
  bool got = false;

  if (job.kind == HdAssetKind::FighterBustIcon || job.kind == HdAssetKind::FighterPortrait) {
    const bool is_icon = (job.kind == HdAssetKind::FighterBustIcon);
    const char* slug = host::hsd_render::fighter_slug(job.id);
    const char* code = host::hsd_render::fighter_code(job.id);
    const std::string costume_file = host::hsd_render::fighter_costume_filename(job.id, job.costume);

    // Tier 1a: Friendly drop-in PNG overrides in TexturePacks/RedesignedUI/{icons,portraits,hd_art}/
    std::vector<std::string> rels;
    if (slug && *slug) {
      if (is_icon) {
        rels.push_back(std::string("hd_art/fighters/") + slug + "_" + std::to_string(job.costume) + "_icon.png");
        if (job.costume == 0) rels.push_back(std::string("hd_art/fighters/") + slug + "_icon.png");
        if (job.costume > 0) rels.push_back(std::string("icons/") + slug + "_" + std::to_string(job.costume) + ".png");
        rels.push_back(std::string("icons/") + slug + ".png");
        if (code && *code) {
          std::string lc(code);
          for (char& ch : lc) ch = (char)std::tolower((unsigned char)ch);
          rels.push_back(std::string("icons/") + lc + ".png");
        }
      } else {
        rels = fighter_portrait_override_rels(job.id, job.costume);
      }
    }
    got = try_load_override_png(job.disc_reader, rels, &result);

    // Tier 1b: Active cosmetic mod companion PNG (for portraits)
    if (!got && !is_icon && !costume_file.empty()) {
      got = try_load_companion_png(job.disc_reader, "csp", costume_file, &result);
    }

    // Tier 1c: Dolphin HD texture pack (XXH64 lookup on the extracted disc texture)
    if (!got && (!job.texpack_base.empty() || !job.texpack_mip.empty())) {
      got = try_load_texpack_rgba(job.disc_reader, job.texpack_base, job.texpack_mip, &result);
    }

    // Tier 2: Persistent disk-cached host-side 3D HSD model render from PlXx*.dat + GmRstM*.dat
    // (not for art_only: the select doors show the high-res costume art, owner 2026-12-05).
    if (!got && !costume_file.empty() && !job.art_only) {
      const std::string ft_file = host::hsd_render::fighter_data_filename(job.id);
      const std::string rst_file = host::hsd_render::fighter_result_anim_filename(job.id);
      const std::string wait_file = host::hsd_render::fighter_wait_anim_filename(job.id);
      const auto costume_dat = read_disc_or_iso(job.disc_reader, job.iso_path, costume_file.c_str());
      if (!costume_dat.empty()) {
        const auto ft_dat = read_disc_or_iso(job.disc_reader, job.iso_path, ft_file.c_str());
        // Prefer camera-facing GmRstM{Ca..Zd}.dat (GmRstMPn.dat for ICs); fall back to PlXxDViWaitAJ.dat
        auto anim_dat = read_disc_or_iso(job.disc_reader, job.iso_path, rst_file.c_str());
        if (anim_dat.empty()) {
          anim_dat = read_disc_or_iso(job.disc_reader, job.iso_path, wait_file.c_str());
        }
        // Ice Climbers (ckind == 14): also load Nana partner costume + fighter data for duo composition
        std::vector<uint8_t> nana_costume_dat, nana_ft_dat;
        if (job.id == 14) {
          const std::string nana_cost = host::hsd_render::fighter_nana_costume_filename(job.costume);
          nana_costume_dat = read_disc_or_iso(job.disc_reader, job.iso_path, nana_cost.c_str());
          if (!nana_costume_dat.empty()) {
            nana_ft_dat = read_disc_or_iso(job.disc_reader, job.iso_path, "PlNn.dat");
          }
        }

        const uint32_t ver = host::hsd_render::renderer_cache_version();
        uint64_t h = 14695981039346656037ull;
        fnv1a_u32(h, ver);
        fnv1a_u32(h, (uint32_t)job.kind);
        fnv1a_u32(h, (uint32_t)job.id);
        fnv1a_u32(h, (uint32_t)job.costume);
        fnv1a_u32(h, (uint32_t)job.target_w);
        fnv1a_u32(h, (uint32_t)job.target_h);
        fnv1a_update(h, costume_dat.data(), costume_dat.size());
        if (!ft_dat.empty()) fnv1a_update(h, ft_dat.data(), ft_dat.size());
        if (!anim_dat.empty()) fnv1a_update(h, anim_dat.data(), anim_dat.size());
        if (!nana_costume_dat.empty()) fnv1a_update(h, nana_costume_dat.data(), nana_costume_dat.size());

        const auto cache_dir = hd_cache_dir();
        std::filesystem::path cache_file;
        if (!cache_dir.empty()) {
          const std::string prefix = is_icon ? "icon_" : "portrait_";
          const std::string name = prefix + (slug ? slug : "fighter") + "_" + std::to_string(job.costume) +
                                   "_v" + std::to_string(ver) + "_" + hex16(h) + ".png";
          cache_file = cache_dir / std::filesystem::u8path(name);
          const auto cached_png = read_file_bytes(cache_file);
          if (!cached_png.empty() && decode_png_bytes(cached_png, &result)) {
            got = true;
          }
        }
        if (!got) {
          std::vector<uint8_t> rgba;
          host::hsd_render::FighterRenderOptions ropts{};
          ropts.preset = is_icon ? host::hsd_render::FighterPreset::BustIcon
                                 : host::hsd_render::FighterPreset::HeroPortrait;
          ropts.backdrop = is_icon ? host::hsd_render::BackdropMode::StudioIndigo
                                   : host::hsd_render::BackdropMode::Transparent;
          ropts.ckind = job.id;
          ropts.costume = job.costume;
          ropts.ssaa = 2;
          if (!nana_costume_dat.empty()) {
            ropts.partner_costume_dat = nana_costume_dat.data();
            ropts.partner_costume_size = nana_costume_dat.size();
            ropts.partner_fighter_dat = nana_ft_dat.empty() ? nullptr : nana_ft_dat.data();
            ropts.partner_fighter_size = nana_ft_dat.size();
          }
          const bool ok = host::hsd_render::render_fighter(
              costume_dat.data(), costume_dat.size(),
              ft_dat.empty() ? nullptr : ft_dat.data(), ft_dat.size(),
              anim_dat.empty() ? nullptr : anim_dat.data(), anim_dat.size(),
              job.target_w, job.target_h, ropts, &rgba);
          if (ok && rgba.size() == (size_t)job.target_w * (size_t)job.target_h * 4u) {
            result.w = job.target_w;
            result.h = job.target_h;
            result.rgba = std::move(rgba);
            got = true;
            job.rendered = true;
            if (!cache_file.empty()) write_png_atomic(cache_file, result);
          }
        }
      }
    }
  } else if (job.kind == HdAssetKind::StagePreview) {
    const char* slug = host::hsd_render::stage_slug(job.id);
    const char* dat_name = host::hsd_render::stage_dat_filename(job.id);

    // Tier 1a: Friendly drop-in PNG overrides in TexturePacks/RedesignedUI/stages/
    std::vector<std::string> rels;
    if (slug && *slug) rels.push_back(std::string("stages/") + slug + ".png");
    if (dat_name && *dat_name) {
      std::string stem(dat_name);
      if (stem.size() > 4) stem.resize(stem.size() - 4);
      rels.push_back(std::string("stages/") + stem + ".png");
    }
    got = try_load_override_png(job.disc_reader, rels, &result);

    // Tier 1c: Dolphin HD texture pack (XXH64 lookup on MnSlMap.usd texture)
    if (!got && (!job.texpack_base.empty() || !job.texpack_mip.empty())) {
      got = try_load_texpack_rgba(job.disc_reader, job.texpack_base, job.texpack_mip, &result);
    }

    // Tier 2: Persistent disk-cached host-side 3D HSD stage render from GrXx.dat
    if (!got && dat_name && *dat_name) {
      const auto stage_dat = read_disc_or_iso(job.disc_reader, job.iso_path, dat_name);
      if (!stage_dat.empty()) {
        const uint32_t ver = host::hsd_render::renderer_cache_version();
        uint64_t h = 14695981039346656037ull;
        fnv1a_u32(h, ver);
        fnv1a_u32(h, (uint32_t)job.kind);
        fnv1a_u32(h, (uint32_t)job.id);
        fnv1a_u32(h, (uint32_t)job.target_w);
        fnv1a_u32(h, (uint32_t)job.target_h);
        fnv1a_update(h, stage_dat.data(), stage_dat.size());

        const auto cache_dir = hd_cache_dir();
        std::filesystem::path cache_file;
        if (!cache_dir.empty()) {
          const std::string name = std::string("stage_") + (slug ? slug : "stage") + "_" +
                                   std::to_string(job.target_w) + "x" + std::to_string(job.target_h) +
                                   "_v" + std::to_string(ver) + "_" + hex16(h) + ".png";
          cache_file = cache_dir / std::filesystem::u8path(name);
          const auto cached_png = read_file_bytes(cache_file);
          if (!cached_png.empty() && decode_png_bytes(cached_png, &result)) {
            got = true;
          }
        }
        if (!got) {
          std::vector<uint8_t> rgba;
          if (host::hsd_render::render_stage_preview(stage_dat.data(), stage_dat.size(), job.id,
                                                     job.target_w, job.target_h, &rgba) &&
              rgba.size() == (size_t)job.target_w * (size_t)job.target_h * 4u) {
            result.w = job.target_w;
            result.h = job.target_h;
            result.rgba = std::move(rgba);
            got = true;
            if (!cache_file.empty()) write_png_atomic(cache_file, result);
          }
        }
      }
    }
  } else if (job.kind == HdAssetKind::FighterAnimStrip) {
    const char* slug = host::hsd_render::fighter_slug(job.id);
    const std::string costume_file = host::hsd_render::fighter_costume_filename(job.id, job.costume);
    // A user portrait override or cosmetic-mod companion CSP wins over the disc model: the loop is
    // skipped (empty out) so the still, which shows that art, stays in place.
    DecodedImage override_probe;
    const bool has_user_portrait =
        try_load_override_png(job.disc_reader, fighter_portrait_override_rels(job.id, job.costume), &override_probe) ||
        (!costume_file.empty() && try_load_companion_png(job.disc_reader, "csp", costume_file, &override_probe));
    if (!has_user_portrait && !costume_file.empty()) {
      const std::string ft_file = host::hsd_render::fighter_data_filename(job.id);
      const std::string rst_file = host::hsd_render::fighter_result_anim_filename(job.id);
      const std::string wait_file = host::hsd_render::fighter_wait_anim_filename(job.id);
      const auto costume_dat = read_disc_or_iso(job.disc_reader, job.iso_path, costume_file.c_str());
      if (!costume_dat.empty()) {
        const auto ft_dat = read_disc_or_iso(job.disc_reader, job.iso_path, ft_file.c_str());
        auto anim_dat = read_disc_or_iso(job.disc_reader, job.iso_path, rst_file.c_str());
        if (anim_dat.empty()) anim_dat = read_disc_or_iso(job.disc_reader, job.iso_path, wait_file.c_str());

        std::vector<uint8_t> nana_costume_dat, nana_ft_dat;
        if (job.id == 14) {
          const std::string nana_cost = host::hsd_render::fighter_nana_costume_filename(job.costume);
          nana_costume_dat = read_disc_or_iso(job.disc_reader, job.iso_path, nana_cost.c_str());
          if (!nana_costume_dat.empty()) {
            nana_ft_dat = read_disc_or_iso(job.disc_reader, job.iso_path, "PlNn.dat");
          }
        }

        const uint32_t ver = host::hsd_render::renderer_cache_version();
        uint64_t h = 14695981039346656037ull;
        fnv1a_u32(h, ver);
        fnv1a_u32(h, (uint32_t)job.kind);
        fnv1a_u32(h, (uint32_t)job.id);
        fnv1a_u32(h, (uint32_t)job.costume);
        fnv1a_u32(h, (uint32_t)job.anim_max_frames);
        fnv1a_u32(h, 3u);  // Sheet layout rev: 3 = one whole loop at the game's speed, grid + fps in the sidecar
        fnv1a_u32(h, (uint32_t)job.target_w);
        fnv1a_u32(h, (uint32_t)job.target_h);
        fnv1a_update(h, costume_dat.data(), costume_dat.size());
        if (!ft_dat.empty()) fnv1a_update(h, ft_dat.data(), ft_dat.size());
        if (!anim_dat.empty()) fnv1a_update(h, anim_dat.data(), anim_dat.size());
        if (!nana_costume_dat.empty()) fnv1a_update(h, nana_costume_dat.data(), nana_costume_dat.size());

        const auto cache_dir = hd_cache_dir();
        std::filesystem::path cache_file;
        if (!cache_dir.empty()) {
          const std::string name = std::string("anim_") + (slug ? slug : "fighter") + "_" +
                                   std::to_string(job.costume) + "_v" + std::to_string(ver) + "_" + hex16(h) + ".png";
          cache_file = cache_dir / std::filesystem::u8path(name);
          std::error_code wec;
          if (job.warm_only && std::filesystem::exists(cache_file, wec)) {
            return;   // the prewarm only fills the disk cache: a sheet already there needs nothing
          }
          const auto cached_png = job.warm_only ? std::vector<uint8_t>{} : read_file_bytes(cache_file);
          AnimSheetLayout layout;
          if (!cached_png.empty() && parse_anim_sidecar(read_file_bytes(anim_fps_sidecar(cache_file)), &layout) &&
              decode_png_bytes(cached_png, &result) && result.w == layout.cols * job.target_w &&
              result.h == layout.rows * job.target_h) {
            got = true;
            job.anim_cols = layout.cols;
            job.anim_rows = layout.rows;
            job.anim_frames = layout.frames;
            job.out_fps = layout.fps;
          } else {
            result = DecodedImage{};
          }
        }
        if (!got) {
          host::hsd_render::FighterRenderOptions ropts{};
          ropts.preset = host::hsd_render::FighterPreset::HeroPortrait;
          ropts.backdrop = host::hsd_render::BackdropMode::Transparent;
          ropts.ckind = job.id;
          ropts.costume = job.costume;
          ropts.ssaa = 2;
          if (!nana_costume_dat.empty()) {
            ropts.partner_costume_dat = nana_costume_dat.data();
            ropts.partner_costume_size = nana_costume_dat.size();
            ropts.partner_fighter_dat = nana_ft_dat.empty() ? nullptr : nana_ft_dat.data();
            ropts.partner_fighter_size = nana_ft_dat.size();
          }
          host::hsd_render::FighterAnimStripSpec strip{};
          strip.cols = 0;  // one whole loop at the game's speed, grid picked by the renderer
          strip.rows = 0;
          strip.max_frames = job.anim_max_frames;
          strip.frame_w = job.target_w;
          strip.frame_h = job.target_h;
          std::vector<uint8_t> rgba;
          float fps = 10.0f;
          host::hsd_render::FighterAnimLoopInfo info{};
          if (host::hsd_render::render_fighter_anim_strip(
                  costume_dat.data(), costume_dat.size(),
                  ft_dat.empty() ? nullptr : ft_dat.data(), ft_dat.size(),
                  anim_dat.empty() ? nullptr : anim_dat.data(), anim_dat.size(),
                  ropts, strip, &rgba, &fps, &info) &&
              info.cols > 0 && info.rows > 0 &&
              rgba.size() == (size_t)info.cols * strip.frame_w * (size_t)info.rows * strip.frame_h * 4u) {
            result.w = info.cols * strip.frame_w;
            result.h = info.rows * strip.frame_h;
            result.rgba = std::move(rgba);
            job.anim_cols = info.cols;
            job.anim_rows = info.rows;
            job.anim_frames = info.frames;
            job.out_fps = fps;
            got = true;
            job.rendered = true;
            if (!cache_file.empty()) {
              // Sidecar first: a cached PNG is only used with a valid sidecar beside it
              std::error_code ec;
              std::filesystem::create_directories(cache_file.parent_path(), ec);
              {
                std::ofstream fo(anim_fps_sidecar(cache_file), std::ios::binary | std::ios::trunc);
                char fbuf[96];
                std::snprintf(fbuf, sizeof fbuf, "%.4f %d %d %d %d", (double)fps, info.frames, info.cols, info.rows,
                              (int)std::lround(info.loop_frames));
                fo << fbuf;
              }
              write_png_atomic(cache_file, result);
            }
          }
        }
      }
    }
  } else if (job.kind == HdAssetKind::FighterSwatch) {
    const std::string costume_file = host::hsd_render::fighter_costume_filename(job.id, job.costume);
    if (!costume_file.empty()) {
      const auto costume_dat = read_disc_or_iso(job.disc_reader, job.iso_path, costume_file.c_str());
      const std::string ft_file = host::hsd_render::fighter_data_filename(job.id);
      const auto ft_dat = read_disc_or_iso(job.disc_reader, job.iso_path, ft_file.c_str());
      // Costume 0 as the base, so a costume whose largest surface never changes colour (Fox's fur)
      // still gets its own swatch from what it recolours
      std::vector<uint8_t> base_dat;
      if (job.costume > 0) {
        const std::string base_file = host::hsd_render::fighter_costume_filename(job.id, 0);
        base_dat = read_disc_or_iso(job.disc_reader, job.iso_path, base_file.c_str());
      }
      if (host::hsd_render::extract_costume_swatch_rgb(
              costume_dat.empty() ? nullptr : costume_dat.data(), costume_dat.size(),
              ft_dat.empty() ? nullptr : ft_dat.data(), ft_dat.size(),
              job.id, job.costume, job.swatch_rgb,
              base_dat.empty() ? nullptr : base_dat.data(), base_dat.size())) {
        job.swatch_ok = true;
      }
    }
    return;
  }

  // Tier 3 fallback: if neither overrides nor 3D render succeeded, enlarge the native disc texture.
  if (!got && upscale_enabled() && job.fallback_k >= 2 && job.fallback_native.w > 0 && job.fallback_native.h > 0) {
    result = upscale_art(job.fallback_native, job.fallback_k);
    got = (result.w > 0 && result.h > 0);
  }
  if (got && !job.warm_only) job.out = std::move(result);
}

// Background worker threads with four priority queues: high (what a screen draws now: CSS icons,
// active portraits, the 6 legal stages), normal (costume prefetch, secondary stages), prewarm (the
// art prewarm's busts and door stills) and lowest (the prewarm's animated sheets). Zero game-thread impact.
class HdAssetWorker {
 public:
  static constexpr int kQueues = 4;
  static HdAssetWorker& get() {
    // Never destroyed: a thread that outlived stop()'s bounded wait still holds `this`.
    static HdAssetWorker* w = new HdAssetWorker();
    return *w;
  }
  // The worker when one was ever made, else nullptr (stop and pause never start threads).
  static HdAssetWorker* existing() { return instance_().load(std::memory_order_acquire); }
  static int queue_of(const HdAssetJob& job) {
    return job.queue >= 0 ? std::min(job.queue, kQueues - 1) : (job.high_priority ? 0 : 1);
  }
  void submit(std::shared_ptr<HdAssetJob> job) {
    if (!job) return;
    {
      std::lock_guard<std::mutex> lock(mu_);
      start_locked();
      q_[queue_of(*job)].push_back(std::move(job));
    }
    cv_.notify_one();
  }
  // A screen now draws what a lower queue still holds: it moves to the back of the high queue.
  // Returns false when a worker already took it (or it was never queued).
  bool promote(const std::shared_ptr<HdAssetJob>& job) {
    if (!job) return false;
    std::lock_guard<std::mutex> lock(mu_);
    for (int qi = 1; qi < kQueues; ++qi) {
      auto& q = q_[qi];
      for (auto it = q.begin(); it != q.end(); ++it) {
        if (*it == job) {
          q.erase(it);
          q_[0].push_back(job);
          return true;
        }
      }
    }
    return false;
  }
  // Pauses (a match on screen) or resumes the prewarm and lowest queues. Cheap to call every frame.
  static void set_background_paused(bool paused) {
    if (g_hd_background_paused.exchange(paused, std::memory_order_acq_rel) == paused || paused) return;
    if (HdAssetWorker* w = existing()) {
      { std::lock_guard<std::mutex> lock(w->mu_); }   // a worker between its check and its wait sees it
      w->cv_.notify_all();
    }
  }
  // Drops every queued job (marked done), tells running jobs to stop reading the disc, and waits up
  // to `wait_ms` for the threads to finish, then joins them. A thread still inside a long render
  // after that is detached (it exits at its next check: this object is never destroyed). The next
  // submit starts fresh threads. Returns true when every thread was joined.
  bool stop(int wait_ms) {
    std::vector<std::thread> threads;
    {
      std::lock_guard<std::mutex> lock(mu_);
      if (threads_.empty()) return true;
      g_hd_stopping.store(true, std::memory_order_release);
      ++generation_;
      for (auto& q : q_) {
        for (auto& job : q) job->done.store(true, std::memory_order_release);
        q.clear();
      }
      threads.swap(threads_);
    }
    cv_.notify_all();
    bool all = true;
    {
      std::unique_lock<std::mutex> lock(mu_);
      all = idle_cv_.wait_for(lock, std::chrono::milliseconds(std::max(0, wait_ms)),
                              [this] { return running_ == 0; });
    }
    for (auto& t : threads) {
      if (all) t.join();
      else t.detach();
    }
    g_hd_stopping.store(false, std::memory_order_release);
    return all;
  }
  int threads_running() {
    std::lock_guard<std::mutex> lock(mu_);
    return running_;
  }

 private:
  static std::atomic<HdAssetWorker*>& instance_() {
    static std::atomic<HdAssetWorker*> p{nullptr};
    return p;
  }
  HdAssetWorker() { instance_().store(this, std::memory_order_release); }
  void start_locked() {
    if (!threads_.empty()) return;
    const unsigned hc = std::thread::hardware_concurrency();
    const unsigned n_threads = (hc >= 4u) ? 2u : 1u;
    const uint64_t gen = generation_;
    const bool prune = !pruned_;
    pruned_ = true;
    for (unsigned i = 0; i < n_threads; ++i) {
      ++running_;
      // The process's first thread first removes the disk-cache files an earlier renderer version
      // wrote (never read again), off the UI thread.
      const bool first = prune && i == 0;
      threads_.emplace_back([this, gen, first] {
        if (first) {
          try {
            host::hsd_render::prune_render_cache(hd_detail::hd_cache_dir(),
                                                 host::hsd_render::renderer_cache_version());
          } catch (...) {
          }
        }
        run(gen);
      });
    }
  }
  // The first queue a worker may take from now, or -1. Prewarm and lowest wait while a match is on.
  int next_queue_locked() const {
    const bool paused = g_hd_background_paused.load(std::memory_order_acquire);
    for (int qi = 0; qi < kQueues; ++qi) {
      if (paused && qi >= 2) break;
      if (!q_[qi].empty()) return qi;
    }
    return -1;
  }
  void run(uint64_t gen) {
    for (;;) {
      std::shared_ptr<HdAssetJob> job;
      {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [&] { return generation_ != gen || next_queue_locked() >= 0; });
        if (generation_ != gen) {
          if (--running_ == 0) idle_cv_.notify_all();
          return;
        }
        auto& q = q_[next_queue_locked()];
        job = std::move(q.front());
        q.pop_front();
      }
      if (job.use_count() > 1) {
        try {
          run_hd_asset_job(*job);
        } catch (...) {
          // Never terminate the game process on a malformed override or out-of-memory error.
        }
      }
      job->done.store(true, std::memory_order_release);
    }
  }
  std::mutex mu_;
  std::condition_variable cv_;
  std::condition_variable idle_cv_;
  std::deque<std::shared_ptr<HdAssetJob>> q_[kQueues];
  std::vector<std::thread> threads_;
  uint64_t generation_ = 0;
  int running_ = 0;
  bool pruned_ = false;
};

// redesigned_ui::shutdown(): the HD workers stop, and are joined (bounded wait), before the state
// they may still touch goes away.
inline void stop_hd_workers() {
  if (HdAssetWorker* w = HdAssetWorker::existing()) w->stop(2000);
  g_hd_background_paused.store(false, std::memory_order_release);
}

class DiscAssetBank {
 public:
  void set_iso(const std::string& iso) {
    if (iso == iso_path_) return;
    clear(false);
    iso_path_ = iso;
  }

  void set_disc_reader(gx::redesigned_ui::DiscFileReader reader, uint64_t generation) {
    if (generation == reader_generation_) return;
    clear(false);
    disc_reader_ = std::move(reader);
    reader_generation_ = generation;
  }

  // Advances deferred GPU destruction for retired textures so D3D12/D3D11/Vulkan/GL3
  // release SRVs/descriptors after in-flight frames complete without ever leaking.
  void pump_retired() {
    ImGuiContext* now = ImGui::GetCurrentContext();
    for (size_t i = retired_.size(); i > 0; --i) {
      auto& r = retired_[i - 1];
      if (!r.tex) {
        retired_.erase(retired_.begin() + (ptrdiff_t)(i - 1));
        continue;
      }
      if (!now || r.context != now || !now->UserTextures.contains(r.tex.get())) {
        // Context already tore down or texture was unregistered externally.
        retired_.erase(retired_.begin() + (ptrdiff_t)(i - 1));
        continue;
      }
      if (r.tex->Status == ImTextureStatus_Destroyed) {
        ImGui::UnregisterUserTexture(r.tex.get());
        retired_.erase(retired_.begin() + (ptrdiff_t)(i - 1));
        continue;
      }
      if (r.tex->Status != ImTextureStatus_WantDestroy) {
        r.tex->SetStatus(ImTextureStatus_WantDestroy);
      }
      r.tex->UnusedFrames++;
    }
  }

  void clear(bool immediate_context_teardown = true) {
    ImGuiContext* now = ImGui::GetCurrentContext();
    auto release_tex = [&](std::unique_ptr<ImTextureData>& t) {
      if (!t) return;
      ImTextureData* raw = t.get();
      if (immediate_context_teardown || !now) {
        if (now && now->UserTextures.contains(raw)) {
          ImGui::UnregisterUserTexture(raw);
        }
      } else if (now->UserTextures.contains(raw)) {
        raw->SetStatus(ImTextureStatus_WantDestroy);
        raw->UnusedFrames = 0;
        retired_.push_back({std::move(t), now});
      }
    };
    auto release_map = [&](auto& m) {
      for (auto& kv : m) {
        release_tex(kv.second.tex);
        release_tex(kv.second.fade_from);
      }
      m.clear();
    };
    art_fades().clear();
    prewarm_ = {};
    prewarm_tasks_.clear();
    prewarm_next_ = 0;
    prewarm_pending_.clear();
    prewarm_strips_.clear();
    release_map(stock_textures_);
    release_map(css_icon_textures_);
    release_map(sheik_portrait_textures_);
    release_map(csp_textures_);
    release_map(anim_portrait_textures_);
    release_map(stage_textures_);
    release_map(title_stage_textures_);
    if (immediate_context_teardown || !now) {
      if (now) {
        for (auto& r : retired_) {
          if (r.tex && now->UserTextures.contains(r.tex.get())) {
            ImGui::UnregisterUserTexture(r.tex.get());
          }
        }
      }
      retired_.clear();
    }
    ifall_bytes_.clear();
    mnslchr_bytes_.clear();
    mnslmap_bytes_.clear();
    ifall_loaded_ = mnslchr_loaded_ = mnslmap_loaded_ = false;
    stock_table_ = {};
    csp_table_ = {};
    css_joint_imgs_.clear();
    stage_stacked_odd_ = {};
    stage_stacked_even_ = {};
    stage_large_ = {};
    stage_special_ = {};
    stage_schematics_.clear();
    costume_swatches_.clear();
    anim_last_use_.clear();
    prefetched_fighters_.clear();
  }

  // Returns an ImTextureData* for a fighter's costume-matched 24x24 stock icon (IfAll.usd), enlarged
  // `k` times with nearest sampling: drawn with the bilinear sampler at a size between k-1 and k
  // times native, that is sharp-bilinear (DIRECTION.md 3.8). `coverage` receives the radius of the
  // art's opaque pixels from the icon centre, in the native icon's 24 px space (an override of any
  // size is normalized to it).
  // Tier 1 overrides (TexturePacks/RedesignedUI/stocks/, cosmetic companions, Dolphin texpack) win
  // when present.
  ImTextureData* stock_icon(int ckind, int costume, int k = 1, float* coverage = nullptr) {
    if (!has_source() || ckind < 0 || ckind >= 26) return nullptr;
    const int c = std::clamp(costume, 0, 5);
    k = std::clamp(k, 1, 8);
    const int key = (ckind * 8 + c) * 16 + k;
    auto& entry = stock_textures_[key];
    if (entry.attempted) {
      if (entry.tex) gx::keep_user_texture(entry.tex.get(), entry.registered_in);
      if (coverage) *coverage = entry.coverage;
      return entry.tex.get();
    }
    entry.attempted = true;
    ensure_ifall();
    if (!stock_table_.valid()) return nullptr;
    // Exact gm_80168B34 formula: Zelda=0x12, Sheik=0x19, ckind > 19 -> ckind - 1; stride = 30.
    int base = ckind;
    if (ckind == 18) base = 0x12;
    else if (ckind == 19) base = 0x19;
    else if (ckind > 19) base = ckind - 1;
    DecodedImage img;
    std::string tp_base, tp_mip;
    if (!decode_from_texanim(ifall_view_, stock_table_, base + c * 30, &img, &tp_base, &tp_mip)) {
      if (c == 0 || !decode_from_texanim(ifall_view_, stock_table_, base, &img, &tp_base, &tp_mip)) return nullptr;
    }
    bool hd_override = false;
    if (hd_assets_enabled()) {
      const char* slug = host::hsd_render::fighter_slug(ckind);
      const std::string costume_file = host::hsd_render::fighter_costume_filename(ckind, c);
      std::vector<std::string> rels;
      if (slug && *slug) {
        rels.push_back(std::string("stocks/") + slug + "_" + std::to_string(c) + ".png");
        if (c == 0) rels.push_back(std::string("stocks/") + slug + ".png");
      }
      DecodedImage ov;
      if (hd_detail::try_load_override_png(disc_reader_, rels, &ov) ||
          hd_detail::try_load_companion_png(disc_reader_, "stock", costume_file, &ov) ||
          hd_detail::try_load_texpack_rgba(disc_reader_, tp_base, tp_mip, &ov)) {
        img = std::move(ov);
        hd_override = (img.w > 24 || img.h > 24);
      }
    }
    if (ckind == 3 && !hd_override) {
      // Mr. Game & Watch's icon is a black (or deep costume) silhouette that vanishes on the void
      // disc: give it the paper-white sticker edge his bust and door figure wear, one native pixel
      // around the art (8-neighbour), so the head and nose read at stock size.
      const std::vector<uint8_t> src = img.rgba;
      auto solid = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < img.w && y < img.h && src[((size_t)y * img.w + x) * 4 + 3] > 127;
      };
      for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
          if (solid(x, y)) continue;
          bool edge = false;
          for (int dy = -1; dy <= 1 && !edge; ++dy)
            for (int dx = -1; dx <= 1 && !edge; ++dx) edge = solid(x + dx, y + dy);
          if (!edge) continue;
          uint8_t* p = &img.rgba[((size_t)y * img.w + x) * 4];
          p[0] = 240; p[1] = 238; p[2] = 230; p[3] = 255;
        }
    }
    // Coverage: the farthest pixel with alpha over half from the centre, normalized to 24px space.
    float cov = 0.0f;
    const float cx = img.w * 0.5f, cy = img.h * 0.5f;
    for (int y = 0; y < img.h; ++y)
      for (int x = 0; x < img.w; ++x)
        if (img.rgba[((size_t)y * img.w + x) * 4 + 3] > 127) {
          const float dx = std::max(std::fabs(x - cx), std::fabs(x + 1.0f - cx));
          const float dy = std::max(std::fabs(y - cy), std::fabs(y + 1.0f - cy));
          cov = std::max(cov, std::sqrt(dx * dx + dy * dy));
        }
    // Any size (a 96 px override, a 16 px pack icon) reports in the native icon's 24 px space, which
    // is what hud.inl's draw_stock_icon / draw_stock_half scale from (whatever the texture's width).
    const float norm_scale = img.w > 0 ? (24.0f / (float)img.w) : 1.0f;
    entry.coverage = cov > 0.0f ? (cov * norm_scale) : (img.w * 0.5f * norm_scale);
    if (coverage) *coverage = entry.coverage;
    if (k > 1 && !hd_override) {
      DecodedImage big;
      big.w = img.w * k;
      big.h = img.h * k;
      big.rgba.resize((size_t)big.w * big.h * 4);
      for (int y = 0; y < big.h; ++y)
        for (int x = 0; x < big.w; ++x)
          std::memcpy(&big.rgba[((size_t)y * big.w + x) * 4], &img.rgba[((size_t)(y / k) * img.w + x / k) * 4], 4);
      img = std::move(big);
    }
    entry.w = img.w;
    entry.h = img.h;
    entry.tex = upload_rgba_texture(img, entry.registered_in);
    return entry.tex.get();
  }

  // Dedicated costume-matched portrait for Sheik (ckind == 19): shows instant composed IfAll.usd
  // placeholder on frame 0 and hot-swaps to Sheik's real 256x256 3D PlSk*.dat bust render (Tier 2)
  // or user override (Tier 1).
  ImTextureData* sheik_hud_portrait(int costume) {
    CachedTex* e = sheik_entry(costume, kQueueHigh);
    if (!e) return nullptr;
    touch(*e);
    return e->tex.get();
  }

  // Returns an ImTextureData* for a fighter's square Match HUD portrait (Sheik uses her real
  // costume-matched 3D Sheik portrait; all other fighters use their 256x256 3D CSS bust icon).
  ImTextureData* hud_portrait(int ckind, int costume) {
    if (ckind == 19) return sheik_hud_portrait(costume);
    return css_icon(ckind, costume);
  }

  // Returns an ImTextureData* for a fighter's CSS head icon: instant 64x56 MnSlChr.usd placeholder
  // upgraded off-thread via 4-tier HD pipeline to a crisp 3D bust icon (or user override). The roster
  // shows costume 0; the Match HUD asks for the costume in play.
  ImTextureData* css_icon(int ckind, int costume = 0) {
    CachedTex* e = css_icon_entry(ckind, costume, kQueueHigh);
    if (!e) return nullptr;
    touch(*e);
    return e->tex.get();
  }

  // Returns an ImTextureData* for a fighter's hero portrait: instant 136x188 MnSlChr.usd CSP
  // upgraded off-thread via 4-tier HD pipeline to a crisp 512x640 posed 3D portrait (incl. Sheik).
  // True while (ckind, costume)'s HD portrait is still on its way (decode, render or enlargement in
  // flight): its slot shows the disc's small picture until then. Queues it like csp_portrait and moves
  // it along, but does not mark it drawn, so the art swaps in without a fade from that picture. The
  // door holds the costume it showed before while this is true (X/Y never flash the small picture).
  bool csp_portrait_pending(int ckind, int costume) {
    if (!hd_assets_enabled()) return false;
    CachedTex* e = csp_entry(ckind, costume, kQueueHigh);
    if (!e) return false;
    if (e->promotable && e->hd_job) HdAssetWorker::get().promote(e->hd_job);
    e->promotable = false;
    poll_pending(*e);
    return e->hd_job != nullptr || e->upscale != nullptr;
  }

  ImTextureData* csp_portrait(int ckind, int costume) {
    CachedTex* e = csp_entry(ckind, costume, kQueueHigh);
    if (!e) return nullptr;
    touch(*e);
    return e->tex.get();
  }

  // The fighter's 3D posed still (the rendered slot), for the big VS splash figures: nullptr while it
  // is on its way, so the splash never shows the costume art first (owner 2026-12-05: it flashed the
  // portrait, then the 3D model). Without HD assets it is the plain portrait.
  ImTextureData* rendered_still(int ckind, int costume) {
    if (!hd_assets_enabled()) return csp_portrait(ckind, costume);
    CachedTex* e = csp_entry(ckind, costume, kQueueHigh, true);
    if (!e) return nullptr;
    if (e->promotable && e->hd_job) HdAssetWorker::get().promote(e->hd_job);
    e->promotable = false;
    poll_pending(*e);
    if (e->hd_job != nullptr || e->upscale != nullptr) return nullptr;
    touch(*e);
    return e->tex.get();
  }

  // Queues (ckind, costume)'s 3D posed still in the background (the select, on lock-in), so the VS
  // splash has it on its first frame. Cached on disk after the first time.
  void prefetch_rendered_still(int ckind, int costume) {
    if (!has_source() || !hd_assets_enabled() || hd_assets_sync()) return;
    csp_entry(ckind, costume, kQueueNormal, true);
  }

  // Host-side live animated 3D fighter loop (0.000 ms sim cost, all 4 doors, all 26 fighters + Sheik + mods):
  // Returns the idle sheet (one whole loop of the fighter's idle at the game's speed) + the (uv0, uv1)
  // of the frame for `time_sec`, falling back seamlessly to the static 512x640 HD portrait (uv0=(0,0),
  // uv1=(1,1)) while baking off-thread or when `animate == false` (Motion Reduced/Off). `large` picks
  // 384x480 frames for fighters drawn past ~400 px tall (VS Splash); the default 256x320 frames suit
  // the CSS doors. With `next`, a sheet played under 24 fps also reports the following frame and how far
  // the clock is towards it (next->blend, 0..1), for the caller to blend the two.
  // Never blocks: the first call queues a low-priority bake and returns the still.
  struct AnimNextFrame {
    ImVec2 uv0{0.0f, 0.0f}, uv1{1.0f, 1.0f};
    float blend = 0.0f;
  };
  ImTextureData* animated_portrait(int ckind, int costume, float time_sec,
                                   ImVec2* uv0, ImVec2* uv1, bool animate = true, bool large = false,
                                   AnimNextFrame* next = nullptr) {
    if (uv0) *uv0 = ImVec2(0.0f, 0.0f);
    if (uv1) *uv1 = ImVec2(1.0f, 1.0f);
    if (next) *next = AnimNextFrame{};
    if (!has_source() || ckind < 0 || ckind >= 26) return nullptr;
    // The big figures (VS splash) fall back on the 3D posed still, never the costume art.
    ImTextureData* fallback = large ? rendered_still(ckind, costume) : csp_portrait(ckind, costume);
    if (!animate || !hd_assets_enabled()) return fallback;

    const int c = std::clamp(costume, 0, 5);
    const int key = (ckind * 8 + c) * 2 + (large ? 1 : 0);
    anim_last_use_[key] = ++anim_use_clock_;
    if (!anim_portrait_textures_.count(key)) evict_anim_strips(key);
    auto& entry = anim_portrait_textures_[key];
    if (!entry.attempted) {
      entry.attempted = true;
      auto job = std::make_shared<HdAssetJob>();
      job->kind = HdAssetKind::FighterAnimStrip;
      job->id = ckind;
      job->costume = c;
      job->anim_max_frames = large ? host::hsd_render::kAnimSheetFramesLarge : host::hsd_render::kAnimSheetFramesDoor;
      job->target_w = large ? 384 : 256;
      job->target_h = large ? 480 : 320;
      job->high_priority = false;  // Never delay static portraits or CSS icons
      job->disc_reader = disc_reader_;
      job->iso_path = iso_path_;
      if (hd_assets_sync()) {
        run_hd_asset_job(*job);
        if (job->out.w > 0 && job->out.h > 0) {
          entry.w = job->out.w;
          entry.h = job->out.h;
          entry.anim_cols = job->anim_cols;
          entry.anim_rows = job->anim_rows;
          entry.anim_frames = job->anim_frames;
          entry.anim_fps = job->out_fps;
          entry.tex = upload_rgba_texture(job->out, entry.registered_in);
        }
      } else {
        entry.hd_job = job;
        HdAssetWorker::get().submit(std::move(job));
      }
    } else {
      poll_pending(entry);
    }

    if (entry.tex && entry.anim_cols > 0 && entry.anim_rows > 0) {
      gx::keep_user_texture(entry.tex.get(), entry.registered_in);
      const int cells = entry.anim_cols * entry.anim_rows;
      const int total = (entry.anim_frames > 0 && entry.anim_frames <= cells) ? entry.anim_frames : cells;
      // The loop's own clock: frame k shows from k / fps for 1 / fps, so one pass over the sheet takes
      // exactly the idle's loop time; double precision keeps a long session's clock from coarsening
      const double pos = (total > 1) ? std::max(0.0, (double)time_sec) * (double)entry.anim_fps : 0.0;
      const double whole = std::floor(pos);
      const int idx = (int)std::fmod(whole, (double)total);
      const float du = 1.0f / (float)entry.anim_cols;
      const float dv = 1.0f / (float)entry.anim_rows;
      // Half a texel in from the cell's edges: bilinear filtering never reaches into the next frame
      const float iu = 0.5f / (float)std::max(1, entry.w);
      const float iv = 0.5f / (float)std::max(1, entry.h);
      auto cell_uv = [&](int k, ImVec2* a, ImVec2* b) {
        const int col = k % entry.anim_cols;
        const int row = k / entry.anim_cols;
        if (a) *a = ImVec2((float)col * du + iu, (float)row * dv + iv);
        if (b) *b = ImVec2((float)(col + 1) * du - iu, (float)(row + 1) * dv - iv);
      };
      cell_uv(idx, uv0, uv1);
      if (next && total > 1 && entry.anim_fps < 24.0f) {
        cell_uv((idx + 1) % total, &next->uv0, &next->uv1);
        next->blend = (float)(pos - whole);
      }
      return entry.tex.get();
    }
    return fallback;
  }

  // The live GPU fighter (live_fighter.h) can be drawn: a backend that draws it, a disc, HD art on.
  bool live_fighters_available() const {
    return gx::live_fighter::supported() && has_source() && hd_assets_enabled() && !hd_assets_sync();
  }

  // The live GPU fighter's build for (ckind, costume), run on its worker: the same DATs and options as
  // the idle sheet (GmRstM*.dat, else PlXxDViWaitAJ.dat; Nana's for the Ice Climbers), framed for the
  // sheets' 4:5 frames.
  gx::live_fighter::AssetLoader live_fighter_loader(int ckind, int costume) const {
    auto reader = disc_reader_;
    const std::string iso = iso_path_;
    return [reader, iso, ckind, costume]() -> std::shared_ptr<host::hsd_render::LiveFighterAsset> {
      using namespace host::hsd_render;
      const auto cost = hd_detail::read_disc_or_iso(reader, iso, fighter_costume_filename(ckind, costume).c_str());
      if (cost.empty()) return nullptr;
      const auto ftd = hd_detail::read_disc_or_iso(reader, iso, fighter_data_filename(ckind).c_str());
      auto anim = hd_detail::read_disc_or_iso(reader, iso, fighter_result_anim_filename(ckind).c_str());
      if (anim.empty()) anim = hd_detail::read_disc_or_iso(reader, iso, fighter_wait_anim_filename(ckind).c_str());
      std::vector<uint8_t> nana_cost, nana_ftd;
      FighterRenderOptions o{};
      o.preset = FighterPreset::HeroPortrait;
      o.backdrop = BackdropMode::Transparent;
      o.ckind = ckind;
      o.costume = costume;
      o.ssaa = 2;
      if (ckind == 14) {
        nana_cost = hd_detail::read_disc_or_iso(reader, iso, fighter_nana_costume_filename(costume).c_str());
        if (!nana_cost.empty()) {
          nana_ftd = hd_detail::read_disc_or_iso(reader, iso, "PlNn.dat");
          o.partner_costume_dat = nana_cost.data();
          o.partner_costume_size = nana_cost.size();
          o.partner_fighter_dat = nana_ftd.empty() ? nullptr : nana_ftd.data();
          o.partner_fighter_size = nana_ftd.size();
        }
      }
      return LiveFighterAsset::build(cost.data(), cost.size(), ftd.empty() ? nullptr : ftd.data(), ftd.size(),
                                     anim.empty() ? nullptr : anim.data(), anim.size(), o, 256, 320);
    };
  }

  // Sheets are up to 15 MiB (48 frames of 256x320) or 22.5 MiB (32 of 384x480, VS Splash) each, most
  // 9-13 MiB: keep the most recently drawn few resident; an evicted one comes back from the disk
  // cache on its next use. Sheets still baking are never evicted.
  static constexpr size_t kMaxAnimStrips = 8;
  void evict_anim_strips(int keep_key) {
    while (anim_portrait_textures_.size() >= kMaxAnimStrips) {
      int lru = -1;
      uint64_t lru_t = ~0ull;
      for (const auto& kv : anim_portrait_textures_) {
        if (kv.first == keep_key || kv.second.hd_job) continue;
        const auto it = anim_last_use_.find(kv.first);
        const uint64_t t = (it != anim_last_use_.end()) ? it->second : 0;
        if (t < lru_t) {
          lru_t = t;
          lru = kv.first;
        }
      }
      if (lru < 0) return;
      CachedTex& e = anim_portrait_textures_[lru];
      if (e.tex) {
        ImGuiContext* now = ImGui::GetCurrentContext();
        ImTextureData* raw = e.tex.get();
        if (now && now->UserTextures.contains(raw)) {
          raw->SetStatus(ImTextureStatus_WantDestroy);
          raw->UnusedFrames = 0;
          retired_.push_back({std::move(e.tex), now});
        }
      }
      anim_portrait_textures_.erase(lru);
      anim_last_use_.erase(lru);
    }
  }

  // Pre-caches all costumes (0..count-1) for `ckind` (static HD door portraits, HUD busts and real
  // swatches) on background worker threads at normal priority so X/Y costume cycling is instant.
  // The select calls it on lock-in and once a cursor has rested on a fighter for a moment.
  void prefetch_fighter_costumes(int ckind) {
    // Background-only: in synchronous test mode this would bake every costume inline
    if (!has_source() || !hd_assets_enabled() || hd_assets_sync() || ckind < 0 || ckind >= 26) return;
    if (!prefetched_fighters_.insert(ckind).second) return;
    const int n = host::hsd_render::fighter_costume_count(ckind);
    for (int c = 0; c < n; ++c) {
      uint8_t dummy[3];
      (void)costume_swatch_rgb(ckind, c, dummy);
      csp_entry(ckind, c, kQueueNormal);
      css_icon_entry(ckind, c, kQueueNormal);
    }
  }
  bool costumes_prefetched(int ckind) const { return prefetched_fighters_.count(ckind) != 0; }

  // ---- Art prewarm ----
  // Once per disc source, while the overlay shows a screen other than the select or a match, the
  // fighter art the select and the HUD draw first is requested in the background: every roster bust
  // (costume 0), every fighter's stock icons, every costume-0 door still and, with Motion Full, the
  // idle sheets (disk cache only, lowest priority). A disk cache hit only decodes its PNG on a
  // worker; finished art reaches the GPU within the frame's upload budget (poll_pending). Nothing
  // here waits on a worker or touches the game.
  using ArtPrewarmInfo = gx::redesigned_ui::ArtPrewarmInfo;

  bool start_art_prewarm(bool strips) {
    if (prewarm_.started || !has_source() || !hd_assets_enabled()) return false;
    prewarm_ = {};
    prewarm_.started = true;
    prewarm_tasks_.clear();
    prewarm_next_ = 0;
    prewarm_pending_.clear();
    prewarm_strips_.clear();
    for (int ck = 0; ck < 26; ++ck) prewarm_tasks_.push_back({PrewarmKind::Bust, ck, 0});
    for (int ck = 0; ck < 26; ++ck) prewarm_tasks_.push_back({PrewarmKind::Still, ck, 0});
    for (int ck = 0; ck < 26; ++ck) {
      const int n = std::max(1, host::hsd_render::fighter_costume_count(ck));
      for (int c = 0; c < n; ++c) prewarm_tasks_.push_back({PrewarmKind::Stock, ck, c});
    }
    // The sheets only fill the disk cache; a synchronous test run would bake all 26 inline
    if (strips && !hd_assets_sync()) {
      for (int ck = 0; ck < 26; ++ck) prewarm_tasks_.push_back({PrewarmKind::Strip, ck, 0});
    }
    for (const auto& t : prewarm_tasks_) {
      if (t.kind == PrewarmKind::Bust) ++prewarm_.busts;
      else if (t.kind == PrewarmKind::Still) ++prewarm_.stills;
      else if (t.kind == PrewarmKind::Stock) ++prewarm_.stocks;
      else ++prewarm_.strips;
    }
    prewarm_.total = (int)prewarm_tasks_.size();
    prewarm_rendered0_ = hd_rendered_;
    prewarm_t0_ = std::chrono::steady_clock::now();
    return true;
  }

  // One frame's step. Returns true on the frame the prewarm completes.
  bool pump_art_prewarm() {
    if (!prewarm_.started || prewarm_.done) return false;
    const auto t_frame = std::chrono::steady_clock::now();
    auto spent_us = [&] {
      return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t_frame).count();
    };
    // 1. Swap in what the workers finished, oldest first, at most kPrewarmSwapsPerFrame and within
    // the frame's upload budget (shared with the screens, which poll first: this runs after the draw).
    int swaps = 0;
    for (size_t i = 0; i < prewarm_pending_.size();) {
      CachedTex* e = prewarm_pending_[i];
      if (e->hd_job && swaps < kPrewarmSwapsPerFrame && e->hd_job->done.load(std::memory_order_acquire)) {
        poll_pending(*e);
        if (!e->hd_job) ++swaps;
      }
      if (!e->hd_job) prewarm_pending_.erase(prewarm_pending_.begin() + (ptrdiff_t)i);
      else ++i;
    }
    for (size_t i = prewarm_strips_.size(); i > 0; --i) {
      if (prewarm_strips_[i - 1]->done.load(std::memory_order_acquire)) {
        if (prewarm_strips_[i - 1]->rendered) ++hd_rendered_;
        prewarm_strips_.erase(prewarm_strips_.begin() + (ptrdiff_t)(i - 1));
      }
    }
    // 2. Issue requests with what is left of the frame's kPrewarmUsPerFrame (always at least one, so
    // it moves on). Each decodes its small disc picture on this thread; the first of all also loads
    // MnSlChr.usd once, and Sheik's bust IfAll.usd, as the select would on its first frame.
    bool first = true;
    while (prewarm_next_ < prewarm_tasks_.size() && ((first && swaps == 0) || spent_us() < kPrewarmUsPerFrame)) {
      first = false;
      const PrewarmTask t = prewarm_tasks_[prewarm_next_++];
      CachedTex* e = nullptr;
      switch (t.kind) {
        case PrewarmKind::Bust: e = css_icon_entry(t.ckind, t.costume, kQueuePrewarm); break;
        case PrewarmKind::Still: e = csp_entry(t.ckind, t.costume, kQueuePrewarm); break;
        case PrewarmKind::Stock: (void)stock_icon(t.ckind, t.costume, 1); break;
        case PrewarmKind::Strip: queue_warm_strip(t.ckind, t.costume); break;
      }
      if (e && e->hd_job) prewarm_pending_.push_back(e);
      ++prewarm_.issued;
    }
    prewarm_.pending = (int)(prewarm_pending_.size() + prewarm_strips_.size());
    prewarm_.rendered = hd_rendered_ - prewarm_rendered0_;
    // The busts and stills are the plan's first tasks: once all are issued and none is pending, the
    // select's art is ready (the stocks and sheets may still be going).
    if (prewarm_.art_seconds <= 0.0 && prewarm_next_ >= (size_t)(prewarm_.busts + prewarm_.stills) &&
        prewarm_pending_.empty()) {
      prewarm_.art_seconds =
          std::chrono::duration<double>(std::chrono::steady_clock::now() - prewarm_t0_).count();
    }
    if (prewarm_next_ < prewarm_tasks_.size() || prewarm_.pending > 0) return false;
    prewarm_.done = true;
    prewarm_.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - prewarm_t0_).count();
    for (int ck = 0; ck < 26; ++ck) {
      const CachedTex* b = (ck == 19) ? find_entry(sheik_portrait_textures_, 0)
                                      : find_entry(css_icon_textures_, ck * 8);
      if (b && b->tex && b->w >= 128) ++prewarm_.ready_busts;
      const CachedTex* st = find_entry(csp_textures_, ck * 8);
      if (st && st->tex && st->w >= 256) ++prewarm_.ready_stills;
    }
    return true;
  }

  ArtPrewarmInfo art_prewarm_info() const { return prewarm_; }

  // Returns the real model-sampled dominant clothing color (RGB8) for (ckind, costume), or false
  // while the lightweight async sample job is in flight (returns immediately on cache hit).
  bool costume_swatch_rgb(int ckind, int costume, uint8_t out_rgb[3]) {
    if (!out_rgb || !has_source() || ckind < 0 || ckind >= 26) return false;
    const int c = std::clamp(costume, 0, 5);
    const int key = ckind * 8 + c;
    auto& sw = costume_swatches_[key];
    if (!sw.attempted) {
      sw.attempted = true;
      auto job = std::make_shared<HdAssetJob>();
      job->kind = HdAssetKind::FighterSwatch;
      job->id = ckind;
      job->costume = c;
      job->high_priority = false;
      job->disc_reader = disc_reader_;
      job->iso_path = iso_path_;
      if (hd_assets_sync()) {
        run_hd_asset_job(*job);
        if (job->swatch_ok) {
          std::memcpy(sw.rgb, job->swatch_rgb, 3);
          sw.valid = true;
        }
      } else {
        sw.job = job;
        HdAssetWorker::get().submit(std::move(job));
      }
    } else if (sw.job && sw.job->done.load(std::memory_order_acquire)) {
      if (sw.job->swatch_ok) {
        std::memcpy(sw.rgb, sw.job->swatch_rgb, 3);
        sw.valid = true;
      }
      sw.job.reset();
    }
    if (!sw.valid) return false;
    std::memcpy(out_rgb, sw.rgb, 3);
    return true;
  }

  // Returns an ImTextureData* for a stage preview: instant 64x56 MnSlMap.usd placeholder upgraded
  // off-thread via 4-tier HD pipeline to a crisp 3D establishing shot (1280x720 high-priority for
  // the 6 legal stages, 640x360 for secondary stages) or user override.
  ImTextureData* stage_preview(int stage_icon_idx) {
    if (!has_source() || stage_icon_idx < 0 || stage_icon_idx >= 29) return nullptr;
    auto& entry = stage_textures_[stage_icon_idx];
    if (entry.attempted) {
      touch(entry);
      return entry.tex.get();
    }
    entry.attempted = true;
    ensure_mnslmap();
    // Exact x9 values from mnStageSel_803F06D0[0..28] in mnstagesel.c
    static constexpr uint8_t kStageX9[29] = {
      0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x08, 0x09, 0x0A, 0x0B,
      0x0C, 0x0D, 0x06, 0x07, 0x12, 0x13, 0x10, 0x11, 0x0E, 0x0F,
      0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C
    };
    const int x9 = (int)kStageX9[stage_icon_idx];
    const TexAnimTable* tbl = nullptr;
    int frame = 0;
    if (stage_icon_idx <= 21) {
      // Paired stacked stage icons: even = child->next, odd = child; frame = x9 / 2 + 2
      tbl = (stage_icon_idx & 1) ? &stage_stacked_odd_ : &stage_stacked_even_;
      frame = x9 / 2 + 2;
    } else if (stage_icon_idx <= 23) {
      // Large icons (Flat Zone / etc.): frame = x9 - 0x14
      tbl = &stage_large_;
      frame = x9 - 0x14;
    } else {
      // Special stages (Battlefield, Final Destination, Dream Land 64, YI64, KJ64): frame = x9 - 0x16
      tbl = &stage_special_;
      frame = x9 - 0x16;
    }
    DecodedImage img;
    std::string tp_base, tp_mip;
    if (tbl && tbl->valid()) {
      decode_from_texanim(mnslmap_view_, *tbl, frame, &img, &tp_base, &tp_mip);
    }
    if (hd_assets_enabled()) {
      const bool legal = hd_detail::is_legal_stage_icon(stage_icon_idx);
      const int tw = legal ? 1280 : 640;
      const int th = legal ? 720 : 360;
      upload_hd_art(entry, std::move(img), HdAssetKind::StagePreview, stage_icon_idx, 0, tw, th, 4,
                    legal ? kQueueHigh : kQueueNormal, tp_base, tp_mip);
    } else if (img.w > 0 && img.h > 0) {
      upload_menu_art(entry, std::move(img), 4);
    }
    return entry.tex.get();
  }

  // Returns cached world-space collision schematic (main floor, platforms, blast zones) auto-parsed
  // from GrXx.dat for any of the 29 Melee stages, or nullptr if no disc is mounted / parse failed.
  const host::hsd_render::StageSchematic* stage_schematic(int stage_icon_idx) {
    if (!has_source() || stage_icon_idx < 0 || stage_icon_idx >= 29) return nullptr;
    auto it = stage_schematics_.find(stage_icon_idx);
    if (it != stage_schematics_.end()) {
      return it->second.valid ? &it->second : nullptr;
    }
    host::hsd_render::StageSchematic sc{};
    const char* dat_name = host::hsd_render::stage_dat_filename(stage_icon_idx);
    if (dat_name && *dat_name) {
      const auto bytes = read_disc_file(dat_name);
      if (!bytes.empty()) {
        host::hsd_render::extract_stage_schematic(bytes.data(), bytes.size(), &sc);
      }
    }
    auto [ins, _] = stage_schematics_.emplace(stage_icon_idx, std::move(sc));
    return ins->second.valid ? &ins->second : nullptr;
  }

  // ---- The start screens' art (menus title_kit.inl). Each returns the slot's texture only once its
  // HD art is in (never the disc's small picture: a start screen does not show art popping in); the
  // first ask queues the request below the screens' own (prewarm queue; the stage on the lowest).
  // `draw`: the screen draws it this frame (kept registered, a late swap may land); otherwise only
  // finished work is taken in (budgeted, no fade).
  bool title_art_available() const { return has_source() && hd_assets_enabled(); }

  // The fighter's 512 x 640 posed still (costume 0), the select's own slot.
  ImTextureData* title_still(int ckind, bool draw) {
    CachedTex* e = csp_entry(ckind, 0, kQueuePrewarm, true);
    return title_take(e, draw, 256);
  }

  // The fighter's 384 x 384 bust (costume 0), the select's own slot.
  ImTextureData* title_bust(int ckind, bool draw) {
    CachedTex* e = css_icon_entry(ckind, 0, kQueuePrewarm);
    return title_take(e, draw, 192);
  }

  // A tournament stage at 1920 x 1080 (start screen E): the engine's render of the stage file, made once
  // and kept in the disk cache (its key holds the size). No disc picture stands in.
  ImTextureData* title_stage(int stage_icon_idx, bool draw) {
    if (!has_source() || !hd_assets_enabled() || stage_icon_idx < 0 || stage_icon_idx >= 29) return nullptr;
    auto& entry = title_stage_textures_[stage_icon_idx];
    if (!entry.attempted) {
      entry.attempted = true;
      upload_hd_art(entry, DecodedImage{}, HdAssetKind::StagePreview, stage_icon_idx, 0, 1920, 1080, 1,
                    kQueueLowest, std::string(), std::string());
    }
    return title_take(&entry, draw, 1280);
  }

  // The disc asset bank's start-screen slots in flight or in (tests).
  int title_stage_slots() const { return (int)title_stage_textures_.size(); }


  static constexpr int kQueueHigh = 0;      // HdAssetWorker queues
  static constexpr int kQueueNormal = 1;
  static constexpr int kQueuePrewarm = 2;
  static constexpr int kQueueLowest = 3;
  static constexpr int kPrewarmSwapsPerFrame = 2;   // the prewarm's own HD swaps a frame
  static constexpr double kPrewarmUsPerFrame = 500.0;   // its UI-thread time a frame (swaps + issuing)
  static constexpr int kUploadsPerFrame = 3;        // HD swaps a frame (screens and prewarm together)
  static constexpr double kUploadUsPerFrame = 500.0;

  template <class Map>
  static const CachedTex* find_entry(const Map& m, int key) {
    const auto it = m.find(key);
    return it == m.end() ? nullptr : &it->second;
  }

  static int frame_now() { return ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0; }

  // A start screen's slot: its texture once the HD work is done and at least `min_w` wide.
  ImTextureData* title_take(CachedTex* e, bool draw, int min_w) {
    if (!e) return nullptr;
    if (draw) touch(*e);
    else if (e->hd_job && e->hd_job->done.load(std::memory_order_acquire)) poll_pending(*e);
    if (e->hd_job || !e->tex || e->w < min_w) return nullptr;
    if (!draw) gx::keep_user_texture(e->tex.get(), e->registered_in);
    return e->tex.get();
  }

  // The Sheik HUD/CSS portrait slot for `costume`, its request queued on `queue` the first time.
  CachedTex* sheik_entry(int costume, int queue) {
    if (!has_source()) return nullptr;
    const int c = std::clamp(costume, 0, 4);
    auto& entry = sheik_portrait_textures_[c];
    if (entry.attempted) return &entry;
    entry.attempted = true;
    ensure_ifall();
    DecodedImage composed;
    std::string tp_base, tp_mip;
    if (stock_table_.valid()) {
      DecodedImage face;
      if (decode_from_texanim(ifall_view_, stock_table_, 0x19 + c * 30, &face, &tp_base, &tp_mip) ||
          (c != 0 && decode_from_texanim(ifall_view_, stock_table_, 0x19, &face, &tp_base, &tp_mip))) {
        composed = compose_sheik_portrait(face, c);
      }
    }
    if (hd_assets_enabled()) {
      upload_hd_art(entry, std::move(composed), HdAssetKind::FighterBustIcon, 19, c, 384, 384, 4, queue,
                    std::string(), std::string());
    } else if (composed.w > 0 && composed.h > 0) {
      upload_menu_art(entry, std::move(composed), 4);
    }
    return &entry;
  }

  // The CSS bust slot for (ckind, costume), its request queued on `queue` the first time.
  CachedTex* css_icon_entry(int ckind, int costume, int queue) {
    if (!has_source() || ckind < 0 || ckind >= 26) return nullptr;
    const int c = std::clamp(costume, 0, std::max(0, host::hsd_render::fighter_costume_count(ckind) - 1));
    if (ckind == 19) return sheik_entry(c, queue);
    auto& entry = css_icon_textures_[ckind * 8 + c];
    if (entry.attempted) return &entry;
    entry.attempted = true;
    ensure_mnslchr();
    // Exact CSSIconJointId table from mn/types.h (DFS index in MnSelectChrDataTable.models.menu.joint)
    static constexpr int kCkindToJoint[26] = {
      0x16, 0x15, 0x17, 0x21, 0x1A, 0x12, 0x1D, 0x11, 0x10, 0x22,
      0x20, 0x18, 0x13, 0x1E, 0x19, 0x1F, 0x1B, 0x14, 0x1C, 0x1C,
      0x08, 0x0A, 0x04, 0x0E, 0x0C, 0x06
    };
    DecodedImage img;
    std::string tp_base, tp_mip;
    auto it = css_joint_imgs_.find(kCkindToJoint[ckind]);
    if (it != css_joint_imgs_.end()) {
      decode_hsd_image(mnslchr_view_, it->second.first, it->second.second, &img, &tp_base, &tp_mip);
    }
    if (c != 0) {  // the disc's CSS icon (and an HD pack's copy of it) only shows costume 0
      tp_base.clear();
      tp_mip.clear();
    }
    if (hd_assets_enabled()) {
      upload_hd_art(entry, std::move(img), HdAssetKind::FighterBustIcon, ckind, c, 384, 384, 4, queue,
                    tp_base, tp_mip);
    } else if (img.w > 0 && img.h > 0) {
      upload_menu_art(entry, std::move(img), 4);
    }
    return &entry;
  }

  // The door still (hero portrait) slot for (ckind, costume), its request queued on `queue` the first time.
  // `rendered` false (the doors, VS splash, results): the disc's costume art in high resolution (a drop-in,
  // a texture pack, else the Lanczos enlargement). True (the start screens): the 3D posed still, in a
  // slot of its own (key + 1000).
  CachedTex* csp_entry(int ckind, int costume, int queue, bool rendered = false) {
    if (!has_source() || ckind < 0 || ckind >= 26) return nullptr;
    const int c = std::clamp(costume, 0, 5);
    auto& entry = csp_textures_[ckind * 8 + c + (rendered ? 1000 : 0)];
    if (entry.attempted) return &entry;
    entry.attempted = true;
    ensure_mnslchr();
    DecodedImage img;
    std::string tp_base, tp_mip;
    if (csp_table_.valid()) {
      // Exact ICONHUD_* mapping from mn/forward.h + mnCharSel_8025DB34 (frame = hud_idx + color * 30).
      int hud_idx = ckind;
      if (ckind == 19) hud_idx = 0x12;       // Sheik shares Zelda's selectable slot on CSS
      else if (ckind > 19) hud_idx = ckind - 1;
      if (!decode_from_texanim(mnslchr_view_, csp_table_, hud_idx + c * 30, &img, &tp_base, &tp_mip)) {
        if (c != 0) decode_from_texanim(mnslchr_view_, csp_table_, hud_idx, &img, &tp_base, &tp_mip);
      }
    }
    if (hd_assets_enabled()) {
      upload_hd_art(entry, std::move(img), HdAssetKind::FighterPortrait, ckind, c, 512, 640, 3, queue,
                    tp_base, tp_mip, !rendered);
    } else if (img.w > 0 && img.h > 0) {
      upload_menu_art(entry, std::move(img), 3);
    }
    return &entry;
  }

  // The prewarm's idle sheet: fills the disk cache on the lowest queue, never uploaded here (the
  // door's animated_portrait decodes it from the cache when it first loops).
  void queue_warm_strip(int ckind, int costume) {
    if (!has_source() || ckind < 0 || ckind >= 26 || hd_assets_sync()) return;
    auto job = std::make_shared<HdAssetJob>();
    job->kind = HdAssetKind::FighterAnimStrip;
    job->id = ckind;
    job->costume = std::clamp(costume, 0, 5);
    job->anim_max_frames = host::hsd_render::kAnimSheetFramesDoor;  // the door's sheet, same cache key
    job->target_w = 256;
    job->target_h = 320;
    job->queue = kQueueLowest;
    job->warm_only = true;
    job->disc_reader = disc_reader_;
    job->iso_path = iso_path_;
    prewarm_strips_.push_back(job);
    HdAssetWorker::get().submit(std::move(job));
  }

  // A screen draws this slot now: its queued request moves up to the high queue, finished art is
  // swapped in (budgeted), a settled fade lets its fallback go, and both stay registered.
  void touch(CachedTex& entry) {
    entry.last_drawn_frame = frame_now();
    if (entry.promotable && entry.hd_job) HdAssetWorker::get().promote(entry.hd_job);
    entry.promotable = false;
    poll_pending(entry);
    if (!art_fades().empty() && entry.tex && art_fade(entry.tex.get(), nullptr) >= 1.0f) end_fade(entry);
    if (entry.tex) gx::keep_user_texture(entry.tex.get(), entry.registered_in);
    if (entry.fade_from) gx::keep_user_texture(entry.fade_from.get(), entry.registered_in);
  }

  void retire(std::unique_ptr<ImTextureData>& t) {
    if (!t) return;
    ImGuiContext* now = ImGui::GetCurrentContext();
    if (now && now->UserTextures.contains(t.get())) {
      t->SetStatus(ImTextureStatus_WantDestroy);
      t->UnusedFrames = 0;
      retired_.push_back({std::move(t), now});
    }
    t.reset();
  }

  void end_fade(CachedTex& entry) {
    if (entry.tex) art_fades().erase(entry.tex.get());
    retire(entry.fade_from);
  }

  // The frame's HD upload budget (kUploadsPerFrame swaps, ~kUploadUsPerFrame of copying; the first
  // swap of a frame always fits). Synchronous test runs and context-less calls are not budgeted.
  bool take_upload_budget() {
    if (hd_assets_sync() || !ImGui::GetCurrentContext()) return true;
    const int f = frame_now();
    if (f != budget_frame_) {
      budget_frame_ = f;
      uploads_left_ = kUploadsPerFrame;
      upload_us_left_ = kUploadUsPerFrame;
    }
    if (uploads_left_ <= 0 || upload_us_left_ <= 0.0) return false;
    --uploads_left_;
    return true;
  }

  // Uploads `next_img` in place of the slot's texture. With `fade`, the old texture (or the
  // stand-in, when there was none) stays as the cross-fade's start until the fade settles.
  void swap_texture(CachedTex& entry, const DecodedImage& next_img, bool fade = false) {
    auto big = upload_rgba_texture(next_img, entry.registered_in);
    if (!big) return;
    end_fade(entry);   // a fade still running settles at once
    if (fade) entry.fade_from = std::move(entry.tex);
    else retire(entry.tex);
    entry.tex = std::move(big);
    entry.w = next_img.w;
    entry.h = next_img.h;
    if (fade) art_fades()[entry.tex.get()] = ArtFade{entry.fade_from.get(), art_clock()};
  }

  // 4-tier HD pipeline: shows the native disc texture immediately on frame 0 and upgrades it
  // off-thread via HdAssetWorker (Tier 1 overrides -> Tier 2 cached 3D render -> Tier 3 upscale).
  void upload_hd_art(CachedTex& entry, DecodedImage native_img, HdAssetKind kind, int id, int costume,
                     int target_w, int target_h, int fallback_k, int queue,
                     const std::string& tp_base, const std::string& tp_mip, bool art_only = false) {
    auto job = std::make_shared<HdAssetJob>();
    job->kind = kind;
    job->id = id;
    job->costume = costume;
    job->target_w = target_w;
    job->target_h = target_h;
    job->fallback_k = fallback_k;
    job->art_only = art_only;
    job->high_priority = (queue == kQueueHigh);
    job->queue = queue;
    job->disc_reader = disc_reader_;
    job->iso_path = iso_path_;
    job->texpack_base = tp_base;
    job->texpack_mip = tp_mip;
    job->fallback_native = native_img;

    if (hd_assets_sync()) {
      run_hd_asset_job(*job);
      if (job->rendered) ++hd_rendered_;
      if (job->out.w > 0 && job->out.h > 0) {
        entry.w = job->out.w;
        entry.h = job->out.h;
        entry.tex = upload_rgba_texture(job->out, entry.registered_in);
        return;
      }
    } else {
      entry.hd_job = job;
      entry.promotable = (queue != kQueueHigh);
      HdAssetWorker::get().submit(std::move(job));
    }

    if (native_img.w > 0 && native_img.h > 0) {
      entry.w = native_img.w;
      entry.h = native_img.h;
      entry.tex = upload_rgba_texture(native_img, entry.registered_in);
    }
  }

  // Menu art: uploads the native image now and queues its enlargement by `k` (upscale.inl). The
  // enlarged texture replaces the native one on the first access after the worker finishes.
  void upload_menu_art(CachedTex& entry, DecodedImage img, int k) {
    if (upscale_enabled() && upscale_sync()) img = upscale_art(img, k);
    entry.w = img.w;
    entry.h = img.h;
    if (upscale_enabled() && !upscale_sync() && k >= 2) {
      auto job = std::make_shared<UpscaleJob>();
      job->in = img;
      job->k = k;
      entry.upscale = job;
      UpscaleWorker::get().submit(std::move(job));
    }
    entry.tex = upload_rgba_texture(img, entry.registered_in);
  }

  // Swaps in a finished HD render/override or Lanczos enlargement within the frame's upload budget
  // (over budget it stays done and waits for a later frame); retires the old GPU texture safely, or
  // keeps it for the cross-fade when a screen drew this slot in the last few frames (Motion Full).
  void poll_pending(CachedTex& entry) {
    const bool shown = entry.last_drawn_frame >= frame_now() - 2;
    if (entry.hd_job && entry.hd_job->done.load(std::memory_order_acquire)) {
      HdAssetJob& done = *entry.hd_job;
      if (done.out.w > 0 && done.out.h > 0) {
        if (!take_upload_budget()) return;
        const auto t0 = std::chrono::steady_clock::now();
        std::shared_ptr<HdAssetJob> job = std::move(entry.hd_job);
        if (job->rendered) ++hd_rendered_;
        const bool anim = (job->kind == HdAssetKind::FighterAnimStrip);
        if (anim) {
          entry.anim_cols = job->anim_cols;
          entry.anim_rows = job->anim_rows;
          entry.anim_frames = job->anim_frames;
          entry.anim_fps = job->out_fps;
        }
        // A sprite sheet's first texture is not a picture of the same thing: it never fades
        swap_texture(entry, job->out, shown && !anim && motion::full());
        upload_us_left_ -= std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
      } else {
        if (done.rendered) ++hd_rendered_;
        entry.hd_job.reset();
      }
    }
    if (entry.upscale && entry.upscale->done.load(std::memory_order_acquire)) {
      std::shared_ptr<UpscaleJob> job = std::move(entry.upscale);
      if (job->out.w > 0 && job->out.h > 0) {
        swap_texture(entry, job->out);
      }
    }
  }

  bool has_source() const { return (bool)disc_reader_ || !iso_path_.empty(); }

  std::vector<uint8_t> read_disc_file(const char* name) const {
    if (disc_reader_) {
      auto bytes = disc_reader_(name);
      if (!bytes.empty()) return bytes;
    }
    return read_disc_file_from_iso(iso_path_, name);
  }

  void ensure_ifall() {
    if (ifall_loaded_) return;
    ifall_loaded_ = true;
    ifall_bytes_ = read_disc_file("IfAll.usd");
    uint32_t root = 0;
    if (!find_dat_root(ifall_bytes_, "Stc_scemdls", &ifall_view_, &root)) return;
    const uint32_t md = ifall_view_.u32(root);
    if (!md || !ifall_view_.ok(md, 0x10)) return;
    const uint32_t maj = ifall_view_.u32(md + 8);
    std::vector<TexAnimTable> tables;
    std::unordered_set<uint32_t> seen;
    collect_texanims(ifall_view_, maj, 0, tables, seen);
    for (auto& t : tables) {
      if (t.n_images >= 100) {
        stock_table_ = std::move(t);
        break;
      }
    }
  }

  void collect_css_menu_joints(uint32_t jobj, int& dfs_idx, std::unordered_set<uint32_t>& seen) {
    if (!jobj || !mnslchr_view_.ok(jobj, 0x40) || !seen.insert(jobj).second) return;
    const int my_idx = dfs_idx++;
    uint32_t dobj = mnslchr_view_.u32(jobj + 0x10);
    int dg = 0;
    while (dobj && mnslchr_view_.ok(dobj, 0x10) && dg++ < 32) {
      const uint32_t mobj = mnslchr_view_.u32(dobj + 0x08);
      if (mobj && mnslchr_view_.ok(mobj, 0x14)) {
        uint32_t tobj = mnslchr_view_.u32(mobj + 0x08);
        int tg = 0;
        while (tobj && mnslchr_view_.ok(tobj, 0x54) && tg++ < 16) {
          const uint32_t img = mnslchr_view_.u32(tobj + 0x4C);
          const uint32_t tlut = mnslchr_view_.u32(tobj + 0x50);
          if (img && mnslchr_view_.ok(img, 0x18) &&
              mnslchr_view_.u16(img + 4) == 64 && mnslchr_view_.u16(img + 6) == 56 &&
              mnslchr_view_.u32(img + 8) == 9u) {
            css_joint_imgs_[my_idx] = {img, tlut};
          }
          tobj = mnslchr_view_.u32(tobj + 0x04);
        }
      }
      dobj = mnslchr_view_.u32(dobj + 0x04);
    }
    collect_css_menu_joints(mnslchr_view_.u32(jobj + 0x08), dfs_idx, seen);
    collect_css_menu_joints(mnslchr_view_.u32(jobj + 0x0C), dfs_idx, seen);
  }

  void ensure_mnslchr() {
    if (mnslchr_loaded_) return;
    mnslchr_loaded_ = true;
    mnslchr_bytes_ = read_disc_file("MnSlChr.usd");
    uint32_t root = 0;
    if (!find_dat_root(mnslchr_bytes_, "MnSelectChrDataTable", &mnslchr_view_, &root)) return;

    // 1. Collect all 25 square 64x56 CI8 CSS icons from models.menu.joint (root + 0x40)
    if (mnslchr_view_.ok(root + 0x40, 0x10)) {
      const uint32_t menu_jobj = mnslchr_view_.u32(root + 0x40);
      int dfs_idx = 0;
      std::unordered_set<uint32_t> jseen;
      collect_css_menu_joints(menu_jobj, dfs_idx, jseen);
    }

    // 2. Collect the 118-entry 136x188 CI8 CSP portrait TexAnim from models.door (root + 0x90)
    for (uint32_t off : {0x90u, 0x40u, 0x70u}) {
      if (!mnslchr_view_.ok(root + off, 0x10)) continue;
      std::vector<TexAnimTable> tables;
      std::unordered_set<uint32_t> seen;
      collect_texanims(mnslchr_view_, mnslchr_view_.u32(root + off + 8), 0, tables, seen);
      for (auto& t : tables) {
        if (t.n_images >= 100 && t.n_tluts >= 100) {
          const uint32_t img0 = mnslchr_view_.u32(t.imagetbl_off);
          if (img0 && mnslchr_view_.ok(img0, 0x18) && mnslchr_view_.u16(img0 + 4) >= 100) {
            csp_table_ = std::move(t);
            return;
          }
        }
      }
    }
  }

  void ensure_mnslmap() {
    if (mnslmap_loaded_) return;
    mnslmap_loaded_ = true;
    mnslmap_bytes_ = read_disc_file("MnSlMap.usd");
    uint32_t root = 0;
    if (!find_dat_root(mnslmap_bytes_, "MnSelectStageDataTable", &mnslmap_view_, &root)) return;

    auto first_ta_from_maj = [&](uint32_t maj, TexAnimTable* dst) {
      std::vector<TexAnimTable> tables;
      std::unordered_set<uint32_t> seen;
      collect_texanims(mnslmap_view_, maj, 0, tables, seen);
      if (!tables.empty()) *dst = std::move(tables[0]);
    };

    // icon_large (+0x10): 4 images
    if (mnslmap_view_.ok(root + 0x10, 0x10)) {
      first_ta_from_maj(mnslmap_view_.u32(root + 0x10 + 8), &stage_large_);
    }
    // icon_special (+0x30): 7 images (Battlefield, Final Destination, Dream Land 64, YI64, KJ64)
    if (mnslmap_view_.ok(root + 0x30, 0x10)) {
      first_ta_from_maj(mnslmap_view_.u32(root + 0x30 + 8), &stage_special_);
    }
    // icon_stacked (+0x50): child = odd (2*i+1), child->next = even (2*i)
    if (mnslmap_view_.ok(root + 0x50, 0x10)) {
      const uint32_t maj = mnslmap_view_.u32(root + 0x50 + 8);
      if (maj && mnslmap_view_.ok(maj, 0x10)) {
        const uint32_t child = mnslmap_view_.u32(maj + 0);
        const uint32_t child_next = (child && mnslmap_view_.ok(child, 0x10))
                                        ? mnslmap_view_.u32(child + 4)
                                        : 0;
        auto pick_stacked = [&](uint32_t node, TexAnimTable* dst) {
          if (!node || !mnslmap_view_.ok(node, 0x10)) return;
          uint32_t ma = mnslmap_view_.u32(node + 8);
          int mg = 0;
          while (ma && mnslmap_view_.ok(ma, 0x10) && mg++ < 64) {
            uint32_t ta = mnslmap_view_.u32(ma + 8);
            int tg = 0;
            while (ta && mnslmap_view_.ok(ta, 0x18) && tg++ < 32) {
              TexAnimTable cand;
              if (parse_texanim_node(mnslmap_view_, ta, &cand) && cand.n_images >= 10) {
                *dst = std::move(cand);
                return;
              }
              ta = mnslmap_view_.u32(ta + 0);
            }
            ma = mnslmap_view_.u32(ma + 0);
          }
        };
        pick_stacked(child, &stage_stacked_odd_);
        pick_stacked(child_next, &stage_stacked_even_);
      }
    }
  }

  std::string iso_path_;
  gx::redesigned_ui::DiscFileReader disc_reader_;
  uint64_t reader_generation_ = 0;
  bool ifall_loaded_ = false, mnslchr_loaded_ = false, mnslmap_loaded_ = false;
  std::vector<uint8_t> ifall_bytes_, mnslchr_bytes_, mnslmap_bytes_;
  DatView ifall_view_, mnslchr_view_, mnslmap_view_;
  TexAnimTable stock_table_, csp_table_;
  std::unordered_map<int, std::pair<uint32_t, uint32_t>> css_joint_imgs_;
  TexAnimTable stage_stacked_odd_, stage_stacked_even_, stage_large_, stage_special_;
  struct CachedSwatch {
    bool attempted = false;
    bool valid = false;
    uint8_t rgb[3] = {0, 0, 0};
    std::shared_ptr<HdAssetJob> job;
  };
  std::unordered_map<int, CachedTex> stock_textures_, css_icon_textures_, sheik_portrait_textures_;
  std::unordered_map<int, CachedTex> csp_textures_, anim_portrait_textures_, stage_textures_;
  std::unordered_map<int, CachedTex> title_stage_textures_;   // start screen E: 1920 x 1080 stage renders
  std::unordered_map<int, host::hsd_render::StageSchematic> stage_schematics_;
  std::unordered_map<int, CachedSwatch> costume_swatches_;
  std::unordered_map<int, uint64_t> anim_last_use_;
  uint64_t anim_use_clock_ = 0;
  std::unordered_set<int> prefetched_fighters_;
  std::vector<RetiredTex> retired_;
  // Upload budget (poll_pending): HD swaps per frame and their CPU time.
  int budget_frame_ = -1;
  int uploads_left_ = 0;
  double upload_us_left_ = 0.0;
  int hd_rendered_ = 0;   // Tier 2 renders this bank received (a disk cache hit is not one)
  // Art prewarm
  enum class PrewarmKind : uint8_t { Bust, Still, Stock, Strip };
  struct PrewarmTask {
    PrewarmKind kind;
    int ckind;
    int costume;
  };
  ArtPrewarmInfo prewarm_;
  std::vector<PrewarmTask> prewarm_tasks_;
  size_t prewarm_next_ = 0;
  std::vector<CachedTex*> prewarm_pending_;   // unordered_map nodes: stable until clear()
  std::vector<std::shared_ptr<HdAssetJob>> prewarm_strips_;
  int prewarm_rendered0_ = 0;
  std::chrono::steady_clock::time_point prewarm_t0_{};
};

// Draws a sub-region [src_u0..src_u1, src_v0..src_v1] of a texture into [a, b] with cover crop.
inline void draw_image_cover_sub(ImDrawList* dl, ImTextureData* tex, ImVec2 a, ImVec2 b,
                                 ImU32 tint, float src_v0, float src_v1, float anchor_y = 0.5f) {
  if (!tex || tex->Width <= 0 || tex->Height <= 0) return;
  ImTextureData* from = nullptr;
  const float fade = art_fade(tex, &from);
  if (fade < 1.0f) {   // new art cross-fading in over its fallback
    if (from) draw_image_cover_sub(dl, from, a, b, art_tint(tint, 1.0f - fade), src_v0, src_v1, anchor_y);
    tint = art_tint(tint, fade);
  }
  const float rw = b.x - a.x, rh = b.y - a.y;
  if (rw <= 1.0f || rh <= 1.0f) return;
  const float sub_h = (float)tex->Height * std::max(0.1f, src_v1 - src_v0);
  const float ta = (float)tex->Width / sub_h;
  const float ra = rw / rh;
  ImVec2 uv0(0.0f, src_v0), uv1(1.0f, src_v1);
  if (ta > ra) {
    const float keep = ra / ta;
    const float pad = (1.0f - keep) * 0.5f;
    uv0.x = pad;
    uv1.x = 1.0f - pad;
  } else if (ta < ra) {
    const float keep = (ta / ra) * (src_v1 - src_v0);
    const float excess = (src_v1 - src_v0) - keep;
    uv0.y = src_v0 + excess * anchor_y;
    uv1.y = uv0.y + keep;
  }
  dl->AddImage(tex->GetTexRef(), a, b, uv0, uv1, tint);
}

inline void draw_image_cover(ImDrawList* dl, ImTextureData* tex, ImVec2 a, ImVec2 b,
                             ImU32 tint, float anchor_y = 0.5f) {
  draw_image_cover_sub(dl, tex, a, b, tint, 0.0f, 1.0f, anchor_y);
}

// Draws a texture (or sprite-sheet UV sub-rect) fitted inside [a, b] preserving exact aspect ratio.
inline void draw_image_contain(ImDrawList* dl, ImTextureData* tex, ImVec2 a, ImVec2 b,
                               ImU32 tint, float anchor_y = 0.35f,
                               ImVec2 uv0 = ImVec2(0.0f, 0.0f), ImVec2 uv1 = ImVec2(1.0f, 1.0f)) {
  if (!tex || tex->Width <= 0 || tex->Height <= 0) return;
  ImTextureData* from = nullptr;
  const float fade = art_fade(tex, &from);
  if (fade < 1.0f) {   // new art cross-fading in over its fallback (stills only: full UVs)
    if (from) draw_image_contain(dl, from, a, b, art_tint(tint, 1.0f - fade), anchor_y);
    tint = art_tint(tint, fade);
  }
  const float rw = b.x - a.x, rh = b.y - a.y;
  if (rw <= 1.0f || rh <= 1.0f) return;
  const float sub_w = std::max(1.0f, (float)tex->Width * std::fabs(uv1.x - uv0.x));
  const float sub_h = std::max(1.0f, (float)tex->Height * std::fabs(uv1.y - uv0.y));
  const float ta = sub_w / sub_h;
  const float ra = rw / rh;
  float dw = rw, dh = rh;
  if (ta > ra) dh = rw / ta;
  else dw = rh * ta;
  const float ox = a.x + (rw - dw) * 0.5f;
  const float oy = a.y + (rh - dh) * anchor_y;
  dl->AddImage(tex->GetTexRef(), ImVec2(ox, oy), ImVec2(ox + dw, oy + dh), uv0, uv1, tint);
}

// Draws a borderless floating hero fighter CSP or animated sprite-sheet cell (no legacy_theme.inl deps).
inline void draw_hero_fighter_floating(ImDrawList* dl, ImFont* font, ImVec2 a, ImVec2 b,
                                       int ckind, int costume, ImTextureData* tex,
                                       ImU32 aura_col, float alpha = 1.0f, bool locked = false,
                                       ImVec2 uv0 = ImVec2(0.0f, 0.0f), ImVec2 uv1 = ImVec2(1.0f, 1.0f)) {
  const float w = b.x - a.x, h = b.y - a.y;
  const ImVec2 c((a.x + b.x) * 0.5f, a.y + h * 0.48f);
  const float aura_a = (locked ? 0.24f : 0.14f) * alpha;
  const float r0 = std::min(w, h) * 0.48f;
  const ImU32 aura_fill = (aura_col & 0x00FFFFFFu) | ((ImU32)(std::clamp(aura_a, 0.0f, 1.0f) * 255.0f) << 24);
  dl->AddCircleFilled(c, r0, aura_fill, 44);
  if (tex) {
    draw_image_contain(dl, tex, a, b, IM_COL32(255, 255, 255, (int)(255.0f * std::clamp(alpha, 0.0f, 1.0f))), 0.22f, uv0, uv1);
    return;
  }
  // Clean borderless procedural emblem fallback when no disc is mounted
  const auto& fi = theme::fighter_info(ckind);
  (void)costume;
  const float rad = std::min(w, h) * 0.32f;
  dl->AddCircle(c, rad, theme::rgba(fi.r, fi.g, fi.b, 0.32f * alpha), 48, 2.0f);
  const float fsz = std::clamp(rad * 0.90f, 28.0f, 96.0f);
  ImFont* f = theme::pick_font(font);
  const ImVec2 ts = f->CalcTextSizeA(fsz, FLT_MAX, 0.0f, fi.abbr);
  dl->AddText(f, fsz, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f),
              theme::rgba(246, 249, 253, 0.28f * alpha), fi.abbr);
}

// Crisp fighter portrait card (real disc texture or procedural vector emblem fallback).
inline void draw_fighter_portrait_card(ImDrawList* dl, ImFont* font, ImVec2 a, ImVec2 b,
                                       int ckind, int costume, ImTextureData* tex,
                                       float alpha = 1.0f, bool hero_mode = false) {
  const auto& fi = theme::fighter_info(ckind);
  const float shift = (float)(costume % 6) * 0.08f;
  const int r = std::clamp((int)(fi.r * (0.95f - shift * 0.3f)), 24, 240);
  const int g = std::clamp((int)(fi.g * (0.95f + shift * 0.2f)), 24, 240);
  const int bl = std::clamp((int)(fi.b * (0.95f + shift * 0.1f)), 24, 240);

  if (tex) {
    if (hero_mode) {
      const ImU32 top_col = theme::rgba(r / 2 + 10, g / 2 + 12, bl / 2 + 18, 0.32f * alpha);
      const ImU32 bot_col = theme::rgba(8, 12, 20, 0.0f);
      dl->AddRectFilledMultiColor(a, b, top_col, top_col, bot_col, bot_col);
      draw_image_contain(dl, tex, ImVec2(a.x + 6.0f, a.y + 4.0f), ImVec2(b.x - 6.0f, b.y - 2.0f),
                         IM_COL32(255, 255, 255, (int)(255.0f * std::clamp(alpha, 0.0f, 1.0f))), 0.30f);
    } else if (tex->Width * 56 == tex->Height * 64 && tex->Width <= 256) {   // 64x56 disc icon (native or Lanczos 4x)
      // Compact 64x56 CSS head icon: trim top edge and bottom baked retro name bar (v >= 0.66)
      // so zero stray text letters (e.g. IGGLY / CE / r. GAM) appear on CSS tiles or HUD portraits.
      draw_image_cover_sub(dl, tex, a, b, IM_COL32(255, 255, 255, (int)(255.0f * std::clamp(alpha, 0.0f, 1.0f))),
                           0.03f, 0.65f, 0.35f);
    } else {
      // HD 256x256 3D bust icon, Sheik HUD portrait, or user HD override: full-bleed cover crop
      draw_image_cover(dl, tex, a, b, IM_COL32(255, 255, 255, (int)(255.0f * std::clamp(alpha, 0.0f, 1.0f))), 0.5f);
    }
    return;
  }

  // Procedural dark-tinted portrait tile with signature character hue & subtle costume accent
  const ImU32 top_col = theme::rgba(r / 2 + 12, g / 2 + 14, bl / 2 + 20, (hero_mode ? 0.55f : 0.92f) * alpha);
  const ImU32 bot_col = theme::rgba(10, 14, 22, (hero_mode ? 0.0f : 0.96f) * alpha);
  dl->AddRectFilledMultiColor(a, b, top_col, top_col, bot_col, bot_col);

  const float w = b.x - a.x, h = b.y - a.y;
  const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
  ImFont* f = theme::pick_font(font);
  if (hero_mode) {
    const float rad = std::min(w, h) * 0.36f;
    dl->AddCircleFilled(ImVec2(c.x, c.y - h * 0.06f), rad * 1.15f,
                        theme::rgba(r, g, bl, 0.16f * alpha), 40);
    dl->AddCircle(ImVec2(c.x, c.y - h * 0.06f), rad,
                  theme::rgba(r, g, bl, 0.34f * alpha), 48, 2.0f);
    dl->AddLine(ImVec2(c.x - rad * 1.1f, c.y - h * 0.06f + rad * 0.22f),
                ImVec2(c.x + rad * 1.1f, c.y - h * 0.06f + rad * 0.22f),
                theme::rgba(255, 255, 255, 0.14f * alpha), 3.0f);
    dl->AddLine(ImVec2(c.x - rad * 0.26f, c.y - h * 0.06f - rad * 1.1f),
                ImVec2(c.x - rad * 0.26f, c.y - h * 0.06f + rad * 1.1f),
                theme::rgba(255, 255, 255, 0.14f * alpha), 5.0f);
    const float fsz = std::clamp(rad * 0.95f, 28.0f, 96.0f);
    const ImVec2 ts = f->CalcTextSizeA(fsz, FLT_MAX, 0.0f, fi.abbr);
    dl->AddText(f, fsz, ImVec2(c.x - ts.x * 0.5f, c.y - h * 0.06f - ts.y * 0.5f),
                theme::rgba(246, 249, 253, 0.24f * alpha), fi.abbr);
  } else {
    dl->AddTriangleFilled(ImVec2(a.x, b.y), ImVec2(b.x, a.y + h * 0.35f), b,
                          theme::rgba(r, g, bl, 0.28f * alpha));
    const float fsz = std::clamp(h * 0.44f, 11.0f, 34.0f);
    const ImVec2 ts = f->CalcTextSizeA(fsz, FLT_MAX, 0.0f, fi.abbr);
    dl->AddText(f, fsz, ImVec2(c.x - ts.x * 0.5f + 1.0f, c.y - ts.y * 0.5f + 1.0f),
                theme::rgba(6, 10, 18, 0.72f * alpha), fi.abbr);
    dl->AddText(f, fsz, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f),
                theme::tok::paper(0.95f * alpha), fi.abbr);
  }
}

// Crisp stock icon (costume-matched ISO 24x24 texture or glowing Smash pip fallback).
inline void draw_stock_pip(ImDrawList* dl, ImVec2 center, float radius, int ckind, int costume,
                           ImU32 port_col, ImTextureData* tex, float alpha = 1.0f) {
  (void)ckind; (void)costume;
  if (tex) {
    const float r = radius * 1.18f;
    const ImVec2 a(center.x - r, center.y - r), b(center.x + r, center.y + r);
    dl->AddImage(tex->GetTexRef(), a, b, ImVec2(0, 0), ImVec2(1, 1),
                 IM_COL32(255, 255, 255, (int)(255.0f * std::clamp(alpha, 0.0f, 1.0f))));
    return;
  }
  dl->AddCircleFilled(ImVec2(center.x + 0.8f, center.y + 1.0f), radius,
                      theme::rgba(0, 0, 0, 0.55f * alpha), 18);
  dl->AddCircleFilled(center, radius, port_col, 18);
  dl->AddCircle(center, radius, theme::tok::paper(0.88f * alpha), 18, std::max(1.0f, radius * 0.16f));
  dl->AddLine(ImVec2(center.x - radius * 0.72f, center.y + radius * 0.24f),
              ImVec2(center.x + radius * 0.72f, center.y + radius * 0.24f),
              theme::rgba(10, 14, 22, 0.72f * alpha), std::max(1.0f, radius * 0.18f));
  dl->AddLine(ImVec2(center.x - radius * 0.24f, center.y - radius * 0.72f),
              ImVec2(center.x - radius * 0.24f, center.y + radius * 0.72f),
              theme::rgba(10, 14, 22, 0.72f * alpha), std::max(1.2f, radius * 0.26f));
}

// Crisp stage preview card (aspect-preserving ISO 64x56 thumbnail or stylized platform fallback).
inline void draw_stage_card_art(ImDrawList* dl, ImVec2 a, ImVec2 b, int stage_icon_idx,
                                ImTextureData* tex, float alpha = 1.0f, bool full_bg = false) {
  const auto& st = theme::stage_info_by_icon(stage_icon_idx);
  if (tex) {
    const float img_a = full_bg ? std::clamp(0.55f * alpha, 0.0f, 1.0f) : std::clamp(alpha, 0.0f, 1.0f);
    draw_image_cover(dl, tex, a, b, IM_COL32(255, 255, 255, (int)(255.0f * img_a)), 0.5f);
    return;
  }
  const ImU32 c1 = theme::rgba(st.r1, st.g1, st.b1, (full_bg ? 0.38f : 0.92f) * alpha);
  const ImU32 c2 = theme::rgba(st.r2, st.g2, st.b2, (full_bg ? 0.65f : 0.96f) * alpha);
  dl->AddRectFilledMultiColor(a, b, c1, c1, c2, c2);

  if (stage_icon_idx == 29) return;
  const float w = b.x - a.x, h = b.y - a.y;
  const float cx = (a.x + b.x) * 0.5f;
  const float floor_y = a.y + h * 0.68f;
  const float main_w = w * 0.56f;
  const float deck_h = std::max(2.0f, h * 0.08f);
  const ImU32 plat = theme::rgba(235, 244, 255, (full_bg ? 0.22f : 0.78f) * alpha);
  const ImU32 base = theme::rgba(14, 20, 34, (full_bg ? 0.30f : 0.62f) * alpha);
  const ImVec2 body[4] = {
    ImVec2(cx - main_w * 0.5f, floor_y),
    ImVec2(cx + main_w * 0.5f, floor_y),
    ImVec2(cx + main_w * 0.34f, floor_y + h * 0.22f),
    ImVec2(cx - main_w * 0.34f, floor_y + h * 0.22f)
  };
  dl->AddConvexPolyFilled(body, 4, base);
  dl->AddRectFilled(ImVec2(cx - main_w * 0.5f, floor_y - deck_h * 0.5f),
                    ImVec2(cx + main_w * 0.5f, floor_y + deck_h * 0.5f), plat, 1.0f);

  const bool tri_plats = (stage_icon_idx == 24 || stage_icon_idx == 8 || stage_icon_idx == 26 || stage_icon_idx == 6);
  const bool bi_plats = (stage_icon_idx == 18);
  if (tri_plats || bi_plats) {
    const float pw = w * 0.16f, ph = std::max(1.5f, h * 0.045f);
    dl->AddRectFilled(ImVec2(cx - main_w * 0.42f, floor_y - h * 0.17f),
                      ImVec2(cx - main_w * 0.42f + pw, floor_y - h * 0.17f + ph), plat);
    dl->AddRectFilled(ImVec2(cx + main_w * 0.42f - pw, floor_y - h * 0.17f),
                      ImVec2(cx + main_w * 0.42f, floor_y - h * 0.17f + ph), plat);
    if (tri_plats) {
      dl->AddRectFilled(ImVec2(cx - pw * 0.5f, floor_y - h * 0.33f),
                        ImVec2(cx + pw * 0.5f, floor_y - h * 0.33f + ph), plat);
    }
  }
}

}  // namespace gx::redesigned::assets
