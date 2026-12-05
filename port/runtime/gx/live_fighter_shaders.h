// The Redesigned UI's live GPU fighters (live_fighter.h): the shaders and constant blocks the
// Direct3D 11 and Vulkan renderers share (live_fighter_d3d11.h, live_fighter_vulkan.h). The HLSL is
// the Direct3D 12 renderer's (live_fighter_d3d12.h) line for line (the CPU rasterizer's
// cel_lite_broadcast look, then the resolve with the contact AO and G&W's edge), with three changes
// that let one source compile for Direct3D 11 (fxc, shader model 5) and for SPIR-V (DXC):
//   - a vertex is read as four float4s (a float3 member would be laid out with 16-byte alignment in
//     a Vulkan storage buffer without the scalar layout feature);
//   - SPIR-V bindings are explicit ([[vk::binding]] under __spirv__): set 0, binding 0 the mesh
//     constants, 1 the palette, 2..5 vertices, materials, textures, texels; the resolve reads its
//     two multisampled targets at 0 and 1 and its constants as push constants;
//   - the resolve's constants sit in one struct (a cbuffer for Direct3D, push constants for Vulkan).
// Keep the lighting in step with live_fighter_d3d12.h: port_live_fighter_gpu_test compares every
// backend's frame 0 with the CPU still.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../host/hsd_model_renderer.h"

namespace gx::live_fighter::shaders {

inline const char* kMesh = R"(
#ifdef __spirv__
#define VKB(n) [[vk::binding(n, 0)]]
#else
#define VKB(n)
#endif
VKB(0) cbuffer C : register(b0) {
  float4 eye; float4 right_; float4 up_; float4 fwd;
  float4 proj;      // sx, sy, A, B
  float4 key_v;     // view space; w rim_strength
  float4 fill_v;    // w spec_strength
  float4 rim_v;     // w exposure
  float4 up_v;      // w vertex base
  float4 key_rgb; float4 fill_rgb; float4 rim_rgb; float4 sky_amb; float4 gnd_amb;
};
struct Mat { float4 rgba; float4 spec; int tex0; int tex1; uint f0; uint f1; float blend; uint uvslot; uint flags; uint pad; };
struct Tex { int w; int h; uint off; uint wrap; float4 xf; };
VKB(1) StructuredBuffer<float4> Pal : register(t0);
VKB(2) StructuredBuffer<float4> Verts : register(t1);   // 4 per vertex: pos nrm.x | nrm.yz uv0 | uv1 rgba.xy | rgba.zw skin material
VKB(3) StructuredBuffer<Mat> Mats : register(t2);
VKB(4) StructuredBuffer<Tex> Texs : register(t3);
VKB(5) StructuredBuffer<uint> Texels : register(t4);

struct VO {
  float4 pos : SV_Position;
  float3 vp : VPOS;
  float3 vn : VNRM;
  float2 uv0 : UVA;
  float2 uv1 : UVB;
  float4 col : COLOR0;
  nointerpolation uint mat : MATID;
};

VO VS(uint vid : SV_VertexID) {
  uint vi = (vid + (uint)up_v.w) * 4;
  float4 a = Verts[vi], b4 = Verts[vi + 1], c = Verts[vi + 2], e = Verts[vi + 3];
  float3 vpos = a.xyz;
  float3 vnrm = float3(a.w, b4.x, b4.y);
  uint skin = asuint(e.z), material = asuint(e.w);
  uint b = skin * 6;
  float4 p4 = float4(vpos, 1.0);
  float3 wp = float3(dot(Pal[b], p4), dot(Pal[b + 1], p4), dot(Pal[b + 2], p4));
  float3 wn = float3(dot(Pal[b + 3].xyz, vnrm), dot(Pal[b + 4].xyz, vnrm), dot(Pal[b + 5].xyz, vnrm));
  float3 d = wp - eye.xyz;
  VO o;
  o.vp = float3(dot(d, right_.xyz), dot(d, up_.xyz), dot(d, fwd.xyz));
  float3 vn = float3(dot(wn, right_.xyz), dot(wn, up_.xyz), dot(wn, fwd.xyz));
  o.vn = vn * rsqrt(max(dot(vn, vn), 1e-20));
  o.pos = float4(o.vp.x * proj.x, o.vp.y * proj.y, o.vp.z * proj.z + proj.w, o.vp.z);
  o.uv0 = b4.zw;
  o.uv1 = c.xy;
  o.col = float4(c.zw, e.xy);
  o.mat = material;
  return o;
}

float wrap_coord(float t, uint mode) {
  if (mode == 1) return t - floor(t);
  if (mode == 2) { float p = t - 2.0 * floor(t * 0.5); return p > 1.0 ? 2.0 - p : p; }
  return saturate(t);
}
int idx_coord(int i, int n, uint mode) {
  if (mode == 1) { int r = i % n; return r < 0 ? r + n : r; }
  if (mode == 2) { int p = i % (2 * n); if (p < 0) p += 2 * n; return p >= n ? (2 * n - 1 - p) : p; }
  return clamp(i, 0, n - 1);
}
float4 texel(Tex t, int x, int y) {
  uint c = Texels[t.off + (uint)(y * t.w + x)];
  return float4(c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24) * (1.0 / 255.0);
}
// The rasterizer's sample_bilinear: premultiplied bilinear, straight result
float4 sample_tex(int ti, float2 uv) {
  Tex t = Texs[ti];
  uint wu_m = t.wrap & 255, wv_m = (t.wrap >> 8) & 255;
  float wu = wrap_coord(uv.x * t.xf.x + t.xf.z, wu_m);
  float wv = wrap_coord(uv.y * t.xf.y + t.xf.w, wv_m);
  float fx = wu * t.w - 0.5, fy = wv * t.h - 0.5;
  int ix0 = (int)floor(fx), iy0 = (int)floor(fy);
  float tx = fx - ix0, ty = fy - iy0;
  int x0 = idx_coord(ix0, t.w, wu_m), x1 = idx_coord(ix0 + 1, t.w, wu_m);
  int y0 = idx_coord(iy0, t.h, wv_m), y1 = idx_coord(iy0 + 1, t.h, wv_m);
  float4 p00 = texel(t, x0, y0), p10 = texel(t, x1, y0), p01 = texel(t, x0, y1), p11 = texel(t, x1, y1);
  float w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty), w01 = (1 - tx) * ty, w11 = tx * ty;
  float a = w00 * p00.a + w10 * p10.a + w01 * p01.a + w11 * p11.a;
  float3 pm = w00 * p00.rgb * p00.a + w10 * p10.rgb * p10.a + w01 * p01.rgb * p01.a + w11 * p11.rgb * p11.a;
  return a > 1e-4 ? float4(saturate(pm / a), a) : float4(0, 0, 0, a);
}
float soft_shoulder(float c) { return c <= 0.82 ? max(0.0, c) : 0.82 + 0.18 * tanh((c - 0.82) / 0.34); }

float4 shade(VO i, bool trans_pass) {
  uint mid = i.mat & 0x7FFFFFFF;
  Mat m = Mats[mid];
  bool unlit = (m.flags & 1) != 0, emissive = (m.flags & 2) != 0;
  bool refl0 = (m.f0 & 15) == 1, refl1 = (m.f1 & 15) == 1;
  float3 N = float3(0, 0, 1), V = float3(0, 0, 1);
  if (!unlit || refl0 || refl1 || emissive) {
    if (i.mat & 0x80000000) N = normalize(cross(ddx(i.vp), ddy(i.vp)));   // no vertex normals: the face's
    else N = normalize(i.vn);
    V = normalize(-i.vp);
    if (dot(N, V) < 0.0) N = -N;
  }
  float3 base = m.rgba.rgb * i.col.rgb;
  float alpha = m.rgba.a * i.col.a;
  if (m.tex0 >= 0) {
    float2 uv = refl0 ? float2(0.5 + 0.48 * N.x, 0.5 - 0.48 * N.y) : i.uv0;
    float4 ts = sample_tex(m.tex0, uv);
    alpha *= ts.a;
    base *= ts.rgb;
  }
  if (!trans_pass) { if (alpha < 0.45) discard; alpha = 1.0; }
  else if (alpha < 0.02) discard;

  float multi_spec_boost = 0.0;
  float3 multi_env = 0;
  if (m.tex1 >= 0) {
    float2 uv2 = refl1 ? float2(0.5 + 0.48 * N.x, 0.5 - 0.48 * N.y) : (m.uvslot == 1 ? i.uv1 : i.uv0);
    float4 ts2 = sample_tex(m.tex1, uv2);
    uint lm = m.f1 & 0xF0, cm = (m.f1 >> 16) & 15;
    float bl = m.blend;
    if ((lm & 0x20) || (lm & 0x80) || refl1) {
      float luma2 = dot(ts2.rgb, float3(0.299, 0.587, 0.114));
      float ndv2 = saturate(dot(N, V));
      float fr2 = 0.30 + 0.70 * pow(1.0 - ndv2, 2.0);
      if (refl1 || cm == 7) multi_env = ts2.rgb * bl * 0.45 * fr2;
      else { multi_spec_boost = luma2 * bl * 0.42; multi_env = ts2.rgb * bl * 0.16 * fr2; }
    } else if (lm & 0x10) {
      if (cm == 3) { float k = bl * ts2.a; base = base * (1.0 - k) + ts2.rgb * k; }
      else if (cm == 7) base = min(1.0, base + ts2.rgb * bl);
      else if (cm == 4) base *= (1.0 - bl) + ts2.rgb * bl;
    }
  }
  float3 outc = base;
  if (unlit) {
    if (emissive) {
      float ndv_e = saturate(dot(N, V));
      float sheen = 0.96 + 0.34 * pow(1.0 - ndv_e, 1.4);
      outc = saturate(base * sheen + multi_env);
    }
  } else {
    float hemi = saturate(0.5 + 0.5 * dot(N, up_v.xyz));
    float3 l = gnd_amb.rgb + (sky_amb.rgb - gnd_amb.rgb) * hemi;
    float ndl_k = dot(N, key_v.xyz);
    float u_cel = saturate((ndl_k + 0.14) / 0.42);
    float cel_step = u_cel * u_cel * (3.0 - 2.0 * u_cel);
    float hl = saturate(ndl_k * 0.50 + 0.50);
    l += key_rgb.rgb * (0.58 * cel_step + 0.42 * hl * hl);
    l += fill_rgb.rgb * saturate(dot(N, fill_v.xyz) * 0.55 + 0.45);
    float ndv = saturate(dot(N, V));
    float rim = pow(1.0 - ndv, 2.3) * saturate(dot(N, rim_v.xyz) * 0.55 + 0.58) * key_v.w;
    float3 spec = 0;
    float spec_luma = dot(m.spec.rgb, float3(0.299, 0.587, 0.114));
    if (spec_luma > 0.02 || multi_spec_boost > 0.01) {
      float3 H = normalize(key_v.xyz + V);
      float exp_s = clamp(m.spec.w * 0.45, 12.0, 72.0);
      float spec_raw = pow(max(0.0, dot(N, H)), exp_s);
      float spec_cel = 0.55 * spec_raw + 0.45 * saturate((spec_raw - 0.18) * 2.2);
      float3 sc = spec_luma > 0.02 ? m.spec.rgb : float3(0.85, 0.88, 0.95);
      spec = spec_cel * sc * (fill_v.w + multi_spec_boost);
    }
    float bluma = dot(base, float3(0.299, 0.587, 0.114));
    float3 vib = saturate(bluma + (base - bluma) * 1.12);
    outc = (vib * l + rim_rgb.rgb * rim * (0.45 + 0.55 * vib) + spec + multi_env) * rim_v.w;
    outc = float3(soft_shoulder(outc.r), soft_shoulder(outc.g), soft_shoulder(outc.b));
  }
  // 8-bit, as the rasterizer stores each pass
  outc = saturate(outc);
  return float4(outc * alpha, alpha);   // premultiplied
}

float4 PS_Opaque(VO i) : SV_Target { return shade(i, false); }
// Triangles whose alpha can never fall under the cutout (order_vertices): depth tested and written
// before the shading, so hidden fragments are never shaded
[earlydepthstencil] float4 PS_OpaqueEarly(VO i) : SV_Target { return shade(i, false); }
float4 PS_Trans(VO i) : SV_Target { return shade(i, true); }
)";

inline const char* kResolve = R"(
#ifdef __spirv__
#define VKB(n) [[vk::binding(n, 0)]]
#else
#define VKB(n)
#endif
struct RC {
  float w, h, ao_strength, ao_rad;
  float zn, zf, outline_px, outline_on;
  float orr, org, orb, samples;
  float translucent, pad0, pad1, pad2;
};
VKB(0) Texture2DMS<float4> Col : register(t0);
VKB(1) Texture2DMS<float> Dep : register(t1);
VKB(2) Texture2D<float2> Aux : register(t2);   // per pixel: the nearest sample's depth, the coverage (AuxPS)
#ifdef __spirv__
[[vk::push_constant]] RC P;
#else
cbuffer PB : register(b0) { RC P; };
#endif
#define NS 4
static const float2 kVogel[12] = {
  float2( 0.2041,  0.0000), float2(-0.2602,  0.2389), float2( 0.0394, -0.4547),
  float2( 0.3694,  0.3917), float2(-0.5944, -0.0684), float2( 0.4272, -0.5179),
  float2(-0.0029,  0.7360), float2(-0.5439, -0.5797), float2( 0.8180,  0.1945),
  float2(-0.6331,  0.6085), float2( 0.0970, -0.9222), float2( 0.6299,  0.7286)};
float viewz(float d) { return P.zn * P.zf / (P.zf - d * (P.zf - P.zn)); }
float4 VS(uint id : SV_VertexID) : SV_Position {
  float2 t = float2((id << 1) & 2, id & 2);
  return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
// First pass: each pixel's samples read once, for the taps of the second (the AO's neighbours'
// nearest depth, the G&W edge's neighbours' coverage)
float2 AuxPS(float4 pos : SV_Position) : SV_Target {
  int2 p = int2(pos.xy);
  float dmin = 1.0, fg = 0.0;
  [unroll] for (int s = 0; s < NS; ++s) {
    float d = Dep.Load(p, s);
    dmin = min(dmin, d);
    fg += d < 1.0 ? 1.0 : 0.0;
  }
  return float2(dmin, fg * (1.0 / NS));
}
float4 PS(float4 pos : SV_Position) : SV_Target {
  int2 p = int2(pos.xy);
  // Each sample's depth once: which samples are the figure's
  float dep[NS];
  float dmin = 1.0, fg = 0.0;
  [unroll] for (int s = 0; s < NS; ++s) {
    dep[s] = Dep.Load(p, s);
    dmin = min(dmin, dep[s]);
    fg += dep[s] < 1.0 ? 1.0 : 0.0;
  }
  // Nothing drawn here (no opaque sample, no translucent layer, no edge to draw): empty
  if (fg == 0.0 && P.translucent < 0.5 && P.outline_on < 0.5) return float4(0, 0, 0, 0);
  // Contact AO from the nearest foreground sample's depth (the rasterizer's 12 Vogel taps)
  float ao = 1.0;
  if (dmin < 1.0 && P.ao_strength > 0.001) {
    float z = viewz(dmin);
    float bias = z * 0.0045, range = z * 0.085;
    uint hh = ((uint)p.x * 73856093u) ^ ((uint)p.y * 19349663u);
    float ang = (float)(hh & 255u) * (6.28318530718 / 256.0);
    float ca = cos(ang), sa = sin(ang);
    float occ = 0.0;
    [unroll] for (int k = 0; k < 12; ++k) {
      float2 o = float2(kVogel[k].x * ca - kVogel[k].y * sa, kVogel[k].x * sa + kVogel[k].y * ca) * P.ao_rad;
      int2 q = p + int2(round(o));
      if (q.x < 0 || q.y < 0 || q.x >= (int)P.w || q.y >= (int)P.h) continue;
      float nd = Aux.Load(int3(q, 0)).x;
      if (nd >= 1.0) continue;
      float dz = z - viewz(nd);
      if (dz > bias && dz < range) { float wq = 1.0 - dz / range; occ += wq * wq; }
    }
    ao = clamp(1.0 - P.ao_strength * (occ / 7.5), 0.68, 1.0);
  }
  float4 acc = 0;
  [unroll] for (int s3 = 0; s3 < NS; ++s3) {
    float4 c = Col.Load(p, s3);
    if (dep[s3] < 1.0) c.rgb *= ao;
    acc += c;
  }
  acc *= (1.0 / NS);
  float3 rgb = acc.a > 1e-4 ? acc.rgb / acc.a : float3(0, 0, 0);
  float a = acc.a;
  float self_c = fg * (1.0 / NS);
  if (P.outline_on > 0.5 && self_c < 0.99) {
    // The rasterizer's silhouette edge (G&W): coverage dilated outwards (up to 4.65 px: the 11 x 11
    // pixels around, one tap each from the first pass), composited under the figure
    float rad = clamp(P.outline_px, 0.5, 4.0);
    float reach = rad + 0.65;
    float max_cov = 0.0;
    for (int dy = -5; dy <= 5; ++dy) {
      for (int dx = -5; dx <= 5; ++dx) {
        float d = sqrt((float)(dx * dx + dy * dy));
        if (d > reach) continue;
        int2 q = p + int2(dx, dy);
        if (q.x < 0 || q.y < 0 || q.x >= (int)P.w || q.y >= (int)P.h) continue;
        float nc = Aux.Load(int3(q, 0)).y;
        max_cov = max(max_cov, nc * saturate((reach - d) / 0.85));
      }
    }
    float ring = saturate(max_cov * (1.0 - self_c));
    if (ring > 0.01) {
      float tot = a + ring * (1.0 - a);
      if (tot > 1e-4) { rgb = (rgb * a + float3(P.orr, P.org, P.orb) * ring * (1.0 - a)) / tot; a = tot; }
    }
  }
  return float4(rgb, a);
}
)";

struct alignas(16) MeshConstants {
  float eye[4], right[4], up[4], fwd[4];
  float proj[4];
  float key_v[4], fill_v[4], rim_v[4], up_v[4];
  float key_rgb[4], fill_rgb[4], rim_rgb[4], sky_amb[4], gnd_amb[4];
};
static_assert(sizeof(MeshConstants) == 14 * 16, "mesh constants");

struct ResolveConstants {
  float w, h, ao_strength, ao_rad;
  float zn, zf, outline_px, outline_on;
  float orr, org, orb, samples;
  float translucent, pad0, pad1, pad2;   // the figure has translucent triangles (no early out for empty pixels)
};
static_assert(sizeof(ResolveConstants) == 64, "resolve constants");

inline void set3(float* d, const float* s, float w = 0.0f) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = w; }
inline void dir_to_view(const host::hsd_render::LiveFighterShading& sh, const float* d, float* out, float w) {
  float v[3] = {d[0] * sh.right[0] + d[1] * sh.right[1] + d[2] * sh.right[2],
                d[0] * sh.up[0] + d[1] * sh.up[1] + d[2] * sh.up[2],
                d[0] * sh.forward[0] + d[1] * sh.forward[1] + d[2] * sh.forward[2]};
  const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (l > 1e-12f) { v[0] /= l; v[1] /= l; v[2] /= l; }
  out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; out[3] = w;
}

// The camera and lights for a w x h target (the opaque pass; the translucent pass sets up_v[3], the
// first vertex it draws).
inline MeshConstants mesh_constants(const host::hsd_render::LiveFighterShading& sh, int w, int h) {
  MeshConstants mc{};
  set3(mc.eye, sh.eye);
  set3(mc.right, sh.right);
  set3(mc.up, sh.up);
  set3(mc.fwd, sh.forward);
  const float th = std::tan(sh.fov_y_deg * 0.5f * 3.14159265f / 180.0f);
  const float aspect = (float)w / (float)h;
  mc.proj[0] = 1.0f / (th * aspect);
  mc.proj[1] = 1.0f / th;
  mc.proj[2] = sh.far_z / (sh.far_z - sh.near_z);
  mc.proj[3] = -sh.near_z * sh.far_z / (sh.far_z - sh.near_z);
  dir_to_view(sh, sh.key_dir, mc.key_v, sh.rim_strength);
  dir_to_view(sh, sh.fill_dir, mc.fill_v, sh.spec_strength);
  dir_to_view(sh, sh.rim_dir, mc.rim_v, sh.exposure);
  const float world_up[3] = {0.0f, 1.0f, 0.0f};
  dir_to_view(sh, world_up, mc.up_v, 0.0f);
  set3(mc.key_rgb, sh.key_rgb);
  set3(mc.fill_rgb, sh.fill_rgb);
  set3(mc.rim_rgb, sh.rim_rgb);
  set3(mc.sky_amb, sh.sky_amb);
  set3(mc.gnd_amb, sh.gnd_amb);
  return mc;
}

inline ResolveConstants resolve_constants(const host::hsd_render::LiveFighterShading& sh, int w, int h, int samples,
                                          bool translucent = true) {
  ResolveConstants rc{};
  rc.w = (float)w;
  rc.h = (float)h;
  rc.ao_strength = sh.ao_strength;
  rc.ao_rad = std::max(2.0f, 0.022f * (float)std::min(w, h));
  rc.zn = sh.near_z;
  rc.zf = sh.far_z;
  // G&W's edge: about 4 px on a 640 px tall portrait (the rasterizer's fh / 160, 2..4 px)
  rc.outline_px = std::clamp((float)h / 160.0f, 2.0f, 4.0f);
  rc.outline_on = sh.outline ? 1.0f : 0.0f;
  rc.orr = sh.outline_rgb[0] / 255.0f;
  rc.org = sh.outline_rgb[1] / 255.0f;
  rc.orb = sh.outline_rgb[2] / 255.0f;
  rc.samples = (float)samples;
  rc.translucent = translucent ? 1.0f : 0.0f;
  return rc;
}

// The asset's vertices as the renderers draw them: the opaque triangles in two runs, first those
// whose alpha (material x vertex x the first texture's lowest texel) stays over the 0.45 cutout
// everywhere (drawn with early depth: PS_OpaqueEarly), then those a cutout may discard; then the
// translucent ones as built. `out` holds a.vertices().size(); returns the first run's vertex count.
// (live_fighter_d3d12.h does the same in its prepare.)
inline uint32_t order_vertices(const host::hsd_render::LiveFighterAsset& a, host::hsd_render::LiveFighterVertex* out) {
  const auto& vs = a.vertices();
  const auto& mats = a.materials();
  const auto& texs = a.textures();
  const auto& texels = a.texels();
  std::vector<float> tex_min(texs.size(), 1.0f);
  for (size_t t = 0; t < texs.size(); ++t) {
    uint32_t lo = 255;
    const size_t n = (size_t)std::max(0, texs[t].w) * (size_t)std::max(0, texs[t].h);
    for (size_t k = 0; k < n && texs[t].texel_offset + k < texels.size() && lo; ++k)
      lo = std::min(lo, texels[texs[t].texel_offset + k] >> 24);
    tex_min[t] = (float)lo / 255.0f;
  }
  auto solid = [&](size_t v0) {
    const uint32_t mid = vs[v0].material & 0x7FFFFFFFu;
    if (mid >= mats.size()) return false;
    const auto& m = mats[mid];
    float va = 1.0f;
    for (int c = 0; c < 3; ++c) va = std::min(va, vs[v0 + c].rgba[3]);
    const float ta = m.tex0 >= 0 && (size_t)m.tex0 < tex_min.size() ? tex_min[(size_t)m.tex0] : 1.0f;
    return m.mat_rgba[3] * va * ta >= 0.46f;
  };
  const size_t opaque = std::min<size_t>(a.opaque_vertex_count(), vs.size()) / 3u * 3u;
  size_t at = 0;
  uint32_t solid_n = 0;
  for (int pass = 0; pass < 2; ++pass) {
    for (size_t v = 0; v < opaque; v += 3) {
      if (solid(v) != (pass == 0)) continue;
      std::memcpy(out + at, &vs[v], 3 * sizeof(host::hsd_render::LiveFighterVertex));
      at += 3;
    }
    if (pass == 0) solid_n = (uint32_t)at;
  }
  std::memcpy(out + at, vs.data() + at, (vs.size() - at) * sizeof(host::hsd_render::LiveFighterVertex));
  return solid_n;
}

// Per skinning matrix, the box of the vertices it moves (min xyz, max xyz; empty: min > max). Empty
// when a vertex lies outside the palette (no bounds: the whole target is resolved).
inline std::vector<float> skin_boxes(const host::hsd_render::LiveFighterAsset& a) {
  std::vector<float> boxes((size_t)std::max(0, a.palette_size()) * 6u, 0.0f);
  for (size_t s = 0; s < boxes.size(); s += 6) {
    boxes[s + 0] = boxes[s + 1] = boxes[s + 2] = 1e30f;
    boxes[s + 3] = boxes[s + 4] = boxes[s + 5] = -1e30f;
  }
  for (const auto& v : a.vertices()) {
    if ((size_t)v.skin * 6u + 6u > boxes.size()) return {};
    float* b = &boxes[(size_t)v.skin * 6u];
    for (int c = 0; c < 3; ++c) {
      b[c] = std::min(b[c], v.pos[c]);
      b[3 + c] = std::max(b[3 + c], v.pos[c]);
    }
  }
  return boxes;
}

struct Rect {
  int left = 0, top = 0, right = 0, bottom = 0;
  bool partial(int w, int h) const { return left > 0 || top > 0 || right < w || bottom < h; }
};

// The pixels of a w x h picture the posed figure can cover: each skinning matrix's vertex box moved by
// its matrix (`pal`, 24 floats each) and projected as the vertex shader does, all eight corners,
// joined and widened by `margin` (rows top-down, as Direct3D's viewport and the Vulkan renderer's
// flipped one both put them). False when there are no bounds (no boxes, a corner at or behind the
// eye): the whole picture then.
inline bool figure_rect(const std::vector<float>& boxes, const float* pal, int np, const MeshConstants& mc, int w, int h,
                        int margin, Rect* out) {
  if (boxes.size() < (size_t)np * 6u || np <= 0) return false;
  float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
  bool any = false;
  for (int s = 0; s < np; ++s) {
    const float* b = &boxes[(size_t)s * 6u];
    if (b[0] > b[3]) continue;   // no vertex uses this matrix
    const float* m = pal + (size_t)s * 24u;
    for (int c = 0; c < 8; ++c) {
      const float p[3] = {(c & 1) ? b[3] : b[0], (c & 2) ? b[4] : b[1], (c & 4) ? b[5] : b[2]};
      float d[3];
      for (int r = 0; r < 3; ++r) d[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3] - mc.eye[r];
      const float vx = d[0] * mc.right[0] + d[1] * mc.right[1] + d[2] * mc.right[2];
      const float vy = d[0] * mc.up[0] + d[1] * mc.up[1] + d[2] * mc.up[2];
      const float vz = d[0] * mc.fwd[0] + d[1] * mc.fwd[1] + d[2] * mc.fwd[2];
      if (!(vz > 1e-3f)) return false;
      const float px = (vx * mc.proj[0] / vz * 0.5f + 0.5f) * (float)w;
      const float py = (0.5f - vy * mc.proj[1] / vz * 0.5f) * (float)h;
      x0 = std::min(x0, px); x1 = std::max(x1, px);
      y0 = std::min(y0, py); y1 = std::max(y1, py);
      any = true;
    }
  }
  if (!any) {
    *out = Rect{};
    return true;
  }
  out->left = std::clamp((int)std::floor(x0) - margin, 0, w);
  out->top = std::clamp((int)std::floor(y0) - margin, 0, h);
  out->right = std::clamp((int)std::ceil(x1) + margin, 0, w);
  out->bottom = std::clamp((int)std::ceil(y1) + margin, 0, h);
  return true;
}

// The resolve's margin around the figure: G&W's edge and a little.
inline int resolve_margin(const host::hsd_render::LiveFighterShading& sh, int h) {
  return 3 + (sh.outline ? (int)std::ceil(std::clamp((float)h / 160.0f, 2.0f, 4.0f) + 0.65f) : 0);
}

// Cost readings shared by the renderers: render thread per drawing frame (average, worst) and GPU.
struct CostMeter {
  double rt_us = 0.0, gpu_us = 0.0;
  double rt_acc = 0.0, rt_max = 0.0, gpu_acc = 0.0;
  int rt_n = 0, gpu_n = 0;
  void add_rt(double us) { rt_us = us; rt_acc += us; rt_max = std::max(rt_max, us); ++rt_n; }
  void add_gpu(double us) { gpu_us = us; gpu_acc += us; ++gpu_n; }
  void take(double* rt, double* worst, double* gpu, int* frames) {
    *rt = rt_n ? rt_acc / rt_n : 0.0;
    *worst = rt_max;
    *gpu = gpu_n ? gpu_acc / gpu_n : -1.0;
    *frames = rt_n;
    rt_acc = gpu_acc = rt_max = 0.0;
    rt_n = gpu_n = 0;
  }
};

}  // namespace gx::live_fighter::shaders
