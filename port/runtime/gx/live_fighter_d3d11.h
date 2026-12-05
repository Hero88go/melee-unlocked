// Direct3D 11 drawing of the Redesigned UI's live GPU fighters (live_fighter.h), the same look and
// behaviour as the Direct3D 12 renderer (live_fighter_d3d12.h): each slot draws its fighter into a
// 4x MSAA RGBA8 + depth target (the mesh pulled from structured buffers by vertex id, skinned by the
// frame's palette, lit by the CPU rasterizer's cel_lite_broadcast look), then a resolve pass averages
// the samples, darkens the contact creases, draws G&W's edge and writes straight alpha into the
// slot's texture, which the overlay draws through its shader resource view (the D3D11 overlay's
// ImTextureID). Shaders: live_fighter_shaders.h.
//
// Off the render thread: the shaders compile and every state object is made on a thread of its own
// (start_init), a fighter's buffers are made with their contents on the asset worker (prepare: an
// immutable buffer needs no copy later), and a slot's targets are made on a thread when the overlay
// first asks for a size (request): the still portrait shows for the frame or two that takes. The
// render thread only maps the palette and constants and records the draws. The caller's pipeline
// state is saved and put back around render().
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "live_fighter.h"
#include "live_fighter_shaders.h"

namespace gx::live_fighter {

// One fighter's buffers, made with their contents on the worker.
struct D3D11Asset {
  Microsoft::WRL::ComPtr<ID3D11Buffer> buffers[4];   // vertices (as float4s), materials, textures, texels
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> views[4];
  uint32_t opaque_vertices = 0, vertices = 0;
  uint32_t solid_vertices = 0;    // of the opaque ones, first: those no cutout can discard (early depth)
  std::vector<float> skin_boxes;  // shaders::skin_boxes: the posed figure's bounds (the resolve's box)
};

class D3D11Renderer {
 public:
  static constexpr int kSamples = 4;
  static constexpr int kTimerRing = 6;
  static constexpr UINT kPaletteFloat4s = 1024u * 6u;   // 1024 skinning matrices a slot
  static constexpr int kFailCooldownFrames = 120;       // a target that could not be made: asked again two seconds later

  ~D3D11Renderer() { shutdown(); }

  // Everything made from the device alone (any thread: the device is free-threaded).
  bool init(ID3D11Device* device) {
    using Microsoft::WRL::ComPtr;
    device_ = device;
    if (!device_) return fail("no device");
    ComPtr<ID3DBlob> vs, ps_o, ps_oe, ps_t, rvs, rps, aps;
    if (!compile(shaders::kMesh, "VS", "vs_5_0", &vs) || !compile(shaders::kMesh, "PS_Opaque", "ps_5_0", &ps_o) ||
        !compile(shaders::kMesh, "PS_OpaqueEarly", "ps_5_0", &ps_oe) ||
        !compile(shaders::kMesh, "PS_Trans", "ps_5_0", &ps_t) || !compile(shaders::kResolve, "VS", "vs_5_0", &rvs) ||
        !compile(shaders::kResolve, "PS", "ps_5_0", &rps) || !compile(shaders::kResolve, "AuxPS", "ps_5_0", &aps)) {
      return fail("shader compile");
    }
    if (FAILED(device_->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &mesh_vs_)) ||
        FAILED(device_->CreatePixelShader(ps_o->GetBufferPointer(), ps_o->GetBufferSize(), nullptr, &ps_opaque_)) ||
        FAILED(device_->CreatePixelShader(ps_oe->GetBufferPointer(), ps_oe->GetBufferSize(), nullptr, &ps_opaque_early_)) ||
        FAILED(device_->CreatePixelShader(ps_t->GetBufferPointer(), ps_t->GetBufferSize(), nullptr, &ps_trans_)) ||
        FAILED(device_->CreateVertexShader(rvs->GetBufferPointer(), rvs->GetBufferSize(), nullptr, &resolve_vs_)) ||
        FAILED(device_->CreatePixelShader(rps->GetBufferPointer(), rps->GetBufferSize(), nullptr, &resolve_ps_)) ||
        FAILED(device_->CreatePixelShader(aps->GetBufferPointer(), aps->GetBufferSize(), nullptr, &aux_ps_))) {
      return fail("shaders");
    }
    UINT q = 0;
    if (FAILED(device_->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, kSamples, &q)) || !q ||
        FAILED(device_->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, kSamples, &q)) || !q) {
      return fail("4x MSAA targets");
    }
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    if (FAILED(device_->CreateRasterizerState(&rd, &raster_ms_))) return fail("rasterizer");
    rd.MultisampleEnable = FALSE;
    rd.ScissorEnable = TRUE;   // the resolve covers only the figure's box
    if (FAILED(device_->CreateRasterizerState(&rd, &raster_1x_))) return fail("rasterizer");
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS;
    if (FAILED(device_->CreateDepthStencilState(&dd, &depth_write_))) return fail("depth state");
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(device_->CreateDepthStencilState(&dd, &depth_test_))) return fail("depth state");
    dd.DepthEnable = FALSE;
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device_->CreateDepthStencilState(&dd, &depth_off_))) return fail("depth state");
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device_->CreateBlendState(&bd, &blend_off_))) return fail("blend state");
    auto& bt = bd.RenderTarget[0];
    bt.BlendEnable = TRUE;
    bt.SrcBlend = D3D11_BLEND_ONE;
    bt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bt.BlendOp = D3D11_BLEND_OP_ADD;
    bt.SrcBlendAlpha = D3D11_BLEND_ONE;
    bt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    if (FAILED(device_->CreateBlendState(&bd, &blend_premul_))) return fail("blend state");
    // The palette (dynamic, renamed by each map) and the constant blocks
    D3D11_BUFFER_DESC b{};
    b.ByteWidth = kPaletteFloat4s * 16u;
    b.Usage = D3D11_USAGE_DYNAMIC;
    b.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    b.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    b.StructureByteStride = 16;
    if (FAILED(device_->CreateBuffer(&b, nullptr, &palette_))) return fail("palette buffer");
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_UNKNOWN;
    sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sv.Buffer.FirstElement = 0;
    sv.Buffer.NumElements = kPaletteFloat4s;
    if (FAILED(device_->CreateShaderResourceView(palette_.Get(), &sv, &palette_srv_))) return fail("palette view");
    b = {};
    b.ByteWidth = sizeof(shaders::MeshConstants);
    b.Usage = D3D11_USAGE_DYNAMIC;
    b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&b, nullptr, &cb_opaque_)) || FAILED(device_->CreateBuffer(&b, nullptr, &cb_trans_)) ||
        FAILED(device_->CreateBuffer(&b, nullptr, &cb_cut_)))
      return fail("constant buffers");
    b.ByteWidth = sizeof(shaders::ResolveConstants);
    if (FAILED(device_->CreateBuffer(&b, nullptr, &cb_resolve_))) return fail("constant buffers");
    // GPU time of the whole live pass
    for (auto& t : timers_) {
      D3D11_QUERY_DESC qd{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
      if (FAILED(device_->CreateQuery(&qd, &t.disjoint))) { timers_ok_ = false; break; }
      qd.Query = D3D11_QUERY_TIMESTAMP;
      if (FAILED(device_->CreateQuery(&qd, &t.begin)) || FAILED(device_->CreateQuery(&qd, &t.end))) { timers_ok_ = false; break; }
    }
    ready_.store(true, std::memory_order_release);
    return true;
  }

  // init() on a thread of its own (the shader compile takes a while); ready() turns true when done.
  void start_init(ID3D11Device* device) {
    if (init_thread_.joinable()) return;
    device_ = device;
    init_thread_ = std::thread([this, dev = Microsoft::WRL::ComPtr<ID3D11Device>(device)] {
      const auto t0 = std::chrono::steady_clock::now();
      init(dev.Get());
      init_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      init_done_.store(true, std::memory_order_release);
    });
  }
  bool init_done() const { return init_done_.load(std::memory_order_acquire); }
  double init_ms() const { return init_ms_; }
  bool ready() const { return ready_.load(std::memory_order_acquire) && !lost_; }
  bool lost() const { return lost_; }
  // Tests: the resolve covers the whole target (false) or only the posed figure's bounds (true).
  void set_resolve_bounds(bool on) { resolve_bounds_ = on; }

  // The threads this renderer started are finished (the backend goes).
  void shutdown() {
    if (init_thread_.joinable()) init_thread_.join();
    // A worker build under way (prepare) or asked for later makes nothing more on this device
    ready_.store(false, std::memory_order_release);
    for (auto& t : targets_) if (t.pending.valid()) t.pending.wait();
  }

  // The worker's preparation of an asset (any thread).
  std::shared_ptr<void> prepare(const Asset& a) const {
    if (!ready() || a.vertices().empty() || a.palette_size() > (int)(kPaletteFloat4s / 6u)) return nullptr;
    auto g = std::make_shared<D3D11Asset>();
    g->vertices = (uint32_t)a.vertices().size();
    g->opaque_vertices = a.opaque_vertex_count();
    using host::hsd_render::LiveFighterMaterial;
    using host::hsd_render::LiveFighterTexture;
    using host::hsd_render::LiveFighterVertex;
    static const LiveFighterMaterial no_material{};
    static const LiveFighterTexture no_texture{};
    static const uint32_t no_texel = 0;
    // The opaque triangles that no cutout discards first (drawn with early depth), then the rest
    std::vector<LiveFighterVertex> ordered(a.vertices().size());
    g->solid_vertices = shaders::order_vertices(a, ordered.data());
    g->skin_boxes = shaders::skin_boxes(a);
    const void* data[4] = {ordered.data(), a.materials().empty() ? (const void*)&no_material : a.materials().data(),
                           a.textures().empty() ? (const void*)&no_texture : a.textures().data(),
                           a.texels().empty() ? (const void*)&no_texel : a.texels().data()};
    const UINT stride[4] = {16, sizeof(LiveFighterMaterial), sizeof(LiveFighterTexture), 4};
    const UINT count[4] = {(UINT)a.vertices().size() * (UINT)(sizeof(LiveFighterVertex) / 16),
                           (UINT)std::max<size_t>(1, a.materials().size()), (UINT)std::max<size_t>(1, a.textures().size()),
                           (UINT)std::max<size_t>(1, a.texels().size())};
    for (int i = 0; i < 4; ++i) {
      D3D11_BUFFER_DESC bd{};
      bd.ByteWidth = stride[i] * count[i];
      bd.Usage = D3D11_USAGE_IMMUTABLE;
      bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
      bd.StructureByteStride = stride[i];
      D3D11_SUBRESOURCE_DATA init{data[i], 0, 0};
      if (FAILED(device_->CreateBuffer(&bd, &init, &g->buffers[i]))) return nullptr;
      D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
      sv.Format = DXGI_FORMAT_UNKNOWN;
      sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
      sv.Buffer.NumElements = count[i];
      if (FAILED(device_->CreateShaderResourceView(g->buffers[i].Get(), &sv, &g->views[i]))) return nullptr;
      if (!ready()) return nullptr;   // shut down meanwhile: nothing more on this device
    }
    return g;
  }

  // ---- slot targets ----

  // Slot i's texture at w x h for the overlay: the view when a target of that size is ready, else
  // null while one is made on a thread (the still portrait shows meanwhile). Render thread.
  ID3D11ShaderResourceView* request(int i, int w, int h) {
    if (!ready() || i < 0 || i >= kSlots || w < 1 || h < 1) return nullptr;
    Slot& s = targets_[i];
    if (s.pending.valid() && s.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      std::shared_ptr<Target> t = s.pending.get();
      if (t) {
        if (s.cur) ++targets_dropped_;
        s.cur = std::move(t);
        ++targets_made_;
      } else {
        s.fail_cooldown = kFailCooldownFrames;   // no room in video memory: asked again in a while
      }
    }
    if (s.cur && s.cur->w == w && s.cur->h == h) return s.cur->final_srv.Get();
    if (!s.pending.valid()) {
      if (s.fail_cooldown > 0) {
        --s.fail_cooldown;
        return nullptr;
      }
      s.pending_w = w;
      s.pending_h = h;
      Microsoft::WRL::ComPtr<ID3D11Device> dev = device_;
      s.pending = std::async(std::launch::async, [dev, w, h] { return make_target(dev.Get(), w, h); });
    }
    return nullptr;
  }
  // The same, made now (tests).
  ID3D11ShaderResourceView* ensure_target(int i, int w, int h) {
    if (!ready() || i < 0 || i >= kSlots) return nullptr;
    Slot& s = targets_[i];
    if (s.pending.valid()) s.pending.wait();
    if (s.cur && s.cur->w == w && s.cur->h == h) return s.cur->final_srv.Get();
    auto t = make_target(device_.Get(), w, h);
    if (!t) return nullptr;
    if (s.cur) ++targets_dropped_;
    s.cur = std::move(t);
    ++targets_made_;
    return s.cur->final_srv.Get();
  }
  void drop_target(int i) {
    if (i < 0 || i >= kSlots) return;
    if (targets_[i].cur) ++targets_dropped_;
    targets_[i].cur.reset();
  }
  bool has_target(int i) const { return i >= 0 && i < kSlots && targets_[i].cur; }
  int targets_live() const {
    int n = 0;
    for (const Slot& s : targets_) n += s.cur ? 1 : 0;
    return n;
  }
  uint64_t targets_made() const { return targets_made_; }

  // ---- drawing ----

  // Draws the frame's slots on `ctx` (immediate context, render thread), the caller's state kept.
  // Every slot's mesh first, then every slot's first resolve pass (each pixel's samples once), then
  // the resolves, each only over the posed figure's box (the rest of the picture is cleared).
  void render(ID3D11DeviceContext* ctx, const SlotDraw* draws, int n) {
    const auto t0 = std::chrono::steady_clock::now();
    if (!ready() || !ctx) return;
    read_timers(ctx, false);
    finish_dumps(ctx, false);
    last_slots_ = 0;
    if (n <= 0) return;
    if (device_->GetDeviceRemovedReason() != S_OK) {
      lost_ = true;
      return;
    }
    struct Job {
      const SlotDraw* d;
      D3D11Asset* g;
      Target* t;
      shaders::Rect box;   // the part of the target the resolve covers
      bool drawn;
    } jobs[kSlots];
    int nj = 0;
    for (int k = 0; k < n && nj < kSlots; ++k) {
      const SlotDraw& d = draws[k];
      if (d.slot < 0 || d.slot >= kSlots || !d.entry || !d.entry->asset || !d.entry->backend) continue;
      Target* t = targets_[d.slot].cur.get();
      if (!t || t->w != d.w || t->h != d.h) continue;
      if (d.entry->asset->palette_size() > (int)(kPaletteFloat4s / 6u)) continue;
      jobs[nj++] = {&d, static_cast<D3D11Asset*>(d.entry->backend.get()), t, shaders::Rect{0, 0, t->w, t->h}, false};
    }
    if (!nj) return;
    StateGuard guard(ctx);
    Timer* tm = nullptr;
    if (timers_ok_) {
      tm = &timers_[timer_at_ % kTimerRing];
      if (tm->pending) tm = nullptr;   // the GPU is far behind: this frame goes untimed
    }
    if (tm) {
      ctx->Begin(tm->disjoint.Get());
      ctx->End(tm->begin.Get());
    }
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11Buffer* no_vb = nullptr;
    UINT zero = 0;
    ctx->IASetVertexBuffers(0, 1, &no_vb, &zero, &zero);
    const float blend_factor[4] = {0, 0, 0, 0};
    const float clear[4] = {0, 0, 0, 0};
    ID3D11ShaderResourceView* nil5[5] = {};
    ctx->PSSetShaderResources(0, 5, nil5);   // the caller's, which may be one of the targets
    std::vector<float>& pal = palette_scratch_;
    // 1. Each slot's mesh into its multisampled targets
    ctx->RSSetState(raster_ms_.Get());
    ctx->VSSetShader(mesh_vs_.Get(), nullptr, 0);
    for (int k = 0; k < nj; ++k) {
      const SlotDraw& d = *jobs[k].d;
      D3D11Asset* g = jobs[k].g;
      Target& t = *jobs[k].t;
      const Asset& a = *d.entry->asset;
      // The pose and the constants
      pal.resize((size_t)std::max(1, a.palette_size()) * 24u);
      a.evaluate_skin_matrices(d.tau, pal.data());
      D3D11_MAPPED_SUBRESOURCE m{};
      if (FAILED(ctx->Map(palette_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) continue;
      std::memcpy(m.pData, pal.data(), (size_t)a.palette_size() * 96u);
      ctx->Unmap(palette_.Get(), 0);
      shaders::MeshConstants mc = shaders::mesh_constants(a.shading(), t.w, t.h);
      if (resolve_bounds_) {
        shaders::Rect box;
        const int np = std::min(a.palette_size(), (int)(kPaletteFloat4s / 6u));
        if (shaders::figure_rect(g->skin_boxes, pal.data(), np, mc, t.w, t.h, shaders::resolve_margin(a.shading(), t.h), &box))
          jobs[k].box = box;
      }
      ID3D11Buffer* const cbs[3] = {cb_opaque_.Get(), cb_cut_.Get(), cb_trans_.Get()};
      const uint32_t bases[3] = {0u, g->solid_vertices, g->opaque_vertices};
      bool mapped = true;
      for (int c = 0; c < 3; ++c) {
        mc.up_v[3] = (float)bases[c];
        if (FAILED(ctx->Map(cbs[c], 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
          mapped = false;
          break;
        }
        std::memcpy(m.pData, &mc, sizeof mc);
        ctx->Unmap(cbs[c], 0);
      }
      if (!mapped) continue;
      ctx->ClearRenderTargetView(t.color_rtv.Get(), clear);
      ctx->ClearDepthStencilView(t.depth_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
      ID3D11RenderTargetView* rtv = t.color_rtv.Get();
      ctx->OMSetRenderTargets(1, &rtv, t.depth_dsv.Get());
      D3D11_VIEWPORT vp{0, 0, (float)t.w, (float)t.h, 0, 1};
      ctx->RSSetViewports(1, &vp);
      ID3D11ShaderResourceView* srv[5] = {palette_srv_.Get(), g->views[0].Get(), g->views[1].Get(), g->views[2].Get(),
                                          g->views[3].Get()};
      ctx->VSSetShaderResources(0, 5, srv);
      ctx->PSSetShaderResources(0, 5, srv);
      auto pass = [&](ID3D11Buffer* cb, ID3D11PixelShader* ps, ID3D11BlendState* blend, ID3D11DepthStencilState* depth,
                      uint32_t count) {
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->OMSetBlendState(blend, blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth, 0);
        ctx->Draw(count, 0);
      };
      if (g->solid_vertices) pass(cbs[0], ps_opaque_early_.Get(), blend_off_.Get(), depth_write_.Get(), g->solid_vertices);
      if (g->opaque_vertices > g->solid_vertices)
        pass(cbs[1], ps_opaque_.Get(), blend_off_.Get(), depth_write_.Get(), g->opaque_vertices - g->solid_vertices);
      if (g->vertices > g->opaque_vertices)
        pass(cbs[2], ps_trans_.Get(), blend_premul_.Get(), depth_test_.Get(), g->vertices - g->opaque_vertices);
      jobs[k].drawn = true;
    }
    ctx->VSSetShaderResources(0, 5, nil5);
    ctx->PSSetShaderResources(0, 5, nil5);
    // 2. Each pixel's samples once (nearest depth, coverage) for the resolve's neighbour taps: the
    // AO's 12 and G&W's edge's 121 read one texel each instead of every sample
    ctx->RSSetState(raster_1x_.Get());
    ctx->OMSetBlendState(blend_off_.Get(), blend_factor, 0xFFFFFFFFu);
    ctx->OMSetDepthStencilState(depth_off_.Get(), 0);
    ctx->VSSetShader(resolve_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(aux_ps_.Get(), nullptr, 0);
    const float far_empty[4] = {1, 0, 0, 0};
    for (int k = 0; k < nj; ++k) {
      if (!jobs[k].drawn) continue;
      Target& t = *jobs[k].t;
      ID3D11ShaderResourceView* none[2] = {};
      ctx->PSSetShaderResources(0, 2, none);
      ctx->ClearRenderTargetView(t.aux_rtv.Get(), far_empty);
      ID3D11RenderTargetView* rtv = t.aux_rtv.Get();
      ctx->OMSetRenderTargets(1, &rtv, nullptr);
      ID3D11ShaderResourceView* in[2] = {nullptr, t.depth_srv.Get()};
      ctx->PSSetShaderResources(0, 2, in);
      D3D11_VIEWPORT vp{0, 0, (float)t.w, (float)t.h, 0, 1};
      const D3D11_RECT sc{jobs[k].box.left, jobs[k].box.top, jobs[k].box.right, jobs[k].box.bottom};
      ctx->RSSetViewports(1, &vp);
      ctx->RSSetScissorRects(1, &sc);
      ctx->Draw(3, 0);
    }
    // 3. The resolves into the slots' textures
    ctx->PSSetShader(resolve_ps_.Get(), nullptr, 0);
    ID3D11Buffer* rcb = cb_resolve_.Get();
    ctx->PSSetConstantBuffers(0, 1, &rcb);
    for (int k = 0; k < nj; ++k) {
      if (!jobs[k].drawn) continue;
      const SlotDraw& d = *jobs[k].d;
      Target& t = *jobs[k].t;
      const Asset& a = *d.entry->asset;
      ID3D11ShaderResourceView* nil3[3] = {};
      ctx->PSSetShaderResources(0, 3, nil3);
      ID3D11RenderTargetView* rtv = t.final_rtv.Get();
      ctx->OMSetRenderTargets(1, &rtv, nullptr);   // the aux target is unbound before it is read
      if (jobs[k].box.partial(t.w, t.h)) ctx->ClearRenderTargetView(t.final_rtv.Get(), clear);   // outside the figure: empty
      const shaders::ResolveConstants rc =
          shaders::resolve_constants(a.shading(), t.w, t.h, kSamples, jobs[k].g->vertices > jobs[k].g->opaque_vertices);
      D3D11_MAPPED_SUBRESOURCE m{};
      if (FAILED(ctx->Map(cb_resolve_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) continue;
      std::memcpy(m.pData, &rc, sizeof rc);
      ctx->Unmap(cb_resolve_.Get(), 0);
      ID3D11ShaderResourceView* in[3] = {t.color_srv.Get(), t.depth_srv.Get(), t.aux_srv.Get()};
      ctx->PSSetShaderResources(0, 3, in);
      D3D11_VIEWPORT vp{0, 0, (float)t.w, (float)t.h, 0, 1};
      const D3D11_RECT sc{jobs[k].box.left, jobs[k].box.top, jobs[k].box.right, jobs[k].box.bottom};
      ctx->RSSetViewports(1, &vp);
      ctx->RSSetScissorRects(1, &sc);
      ctx->Draw(3, 0);
      ++last_slots_;
      note_drawn(d);   // the overlay may show this texture (a slot skipped shows the still portrait)
    }
    ID3D11ShaderResourceView* nil3[3] = {};
    ctx->PSSetShaderResources(0, 3, nil3);
    ID3D11RenderTargetView* no_rtv = nullptr;
    ctx->OMSetRenderTargets(1, &no_rtv, nullptr);
    for (int k = 0; k < nj; ++k) if (jobs[k].drawn) record_dump(ctx, *jobs[k].d, *jobs[k].t);
    if (tm) {
      ctx->End(tm->end.Get());
      ctx->End(tm->disjoint.Get());
      tm->pending = true;
      ++timer_at_;
    }
    meter_.add_rt(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
  }

  // Averages since the last call (frames that drew at least one slot): render thread, its worst, GPU.
  void take_averages(double* rt, double* rt_max, double* gpu, int* frames) { meter_.take(rt, rt_max, gpu, frames); }
  double render_us() const { return meter_.rt_us; }
  double gpu_us() const { return meter_.gpu_us; }
  int slots_drawn() const { return last_slots_; }

  // Tests: waits for the GPU and reads every timer and dump still out.
  void finish(ID3D11DeviceContext* ctx) {
    read_timers(ctx, true);
    finish_dumps(ctx, true);
  }

  using PngWriter = bool (*)(const char* path, int w, int h, const uint8_t* rgba);
  void dump_next(int slot, const std::string& path, PngWriter writer) {
    if (slot < 0 || slot >= kSlots) return;
    dump_want_[slot] = path;
    writer_ = writer;
  }
  const std::string& error() const { return error_; }
  const std::string& shader_error() const { return shader_error_; }
  void (*log_)(const char*) = nullptr;   // the host's log (a GUI build has no stderr)

 private:
  struct Target {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> color, depth, final;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> aux;   // single sample: nearest depth and coverage (the resolve's taps)
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> color_rtv, final_rtv, aux_rtv;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> depth_dsv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> color_srv, depth_srv, final_srv, aux_srv;
    int w = 0, h = 0;
  };
  struct Slot {
    std::shared_ptr<Target> cur;
    std::future<std::shared_ptr<Target>> pending;
    int pending_w = 0, pending_h = 0;
    int fail_cooldown = 0;   // frames (requests) left before a target is asked for again after a failure
  };
  struct Timer {
    Microsoft::WRL::ComPtr<ID3D11Query> disjoint, begin, end;
    bool pending = false;
  };
  struct Dump {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    std::string path;
    int w = 0, h = 0;
  };
  // Saves the pipeline state render() changes and puts it back.
  struct StateGuard {
    ID3D11DeviceContext* c;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> layout;
    D3D11_PRIMITIVE_TOPOLOGY topo{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> vb, ib;
    UINT vb_stride = 0, vb_offset = 0, ib_offset = 0;
    DXGI_FORMAT ib_format{};
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vs_cb, ps_cb;
    ID3D11ShaderResourceView* vs_srv[5] = {};
    ID3D11ShaderResourceView* ps_srv[5] = {};
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster;
    D3D11_VIEWPORT vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    UINT nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_RECT scs[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    UINT nsc = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend;
    float bf[4] = {};
    UINT mask = 0;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth;
    UINT stencil_ref = 0;
    explicit StateGuard(ID3D11DeviceContext* ctx) : c(ctx) {
      c->IAGetInputLayout(&layout);
      c->IAGetPrimitiveTopology(&topo);
      c->IAGetVertexBuffers(0, 1, &vb, &vb_stride, &vb_offset);
      c->IAGetIndexBuffer(&ib, &ib_format, &ib_offset);
      c->VSGetShader(&vs, nullptr, nullptr);
      c->PSGetShader(&ps, nullptr, nullptr);
      c->VSGetConstantBuffers(0, 1, &vs_cb);
      c->PSGetConstantBuffers(0, 1, &ps_cb);
      c->VSGetShaderResources(0, 5, vs_srv);
      c->PSGetShaderResources(0, 5, ps_srv);
      c->RSGetState(&raster);
      c->RSGetViewports(&nvp, vps);
      c->RSGetScissorRects(&nsc, scs);
      c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
      c->OMGetBlendState(&blend, bf, &mask);
      c->OMGetDepthStencilState(&depth, &stencil_ref);
    }
    ~StateGuard() {
      c->IASetInputLayout(layout.Get());
      c->IASetPrimitiveTopology(topo);
      ID3D11Buffer* b = vb.Get();
      c->IASetVertexBuffers(0, 1, &b, &vb_stride, &vb_offset);
      c->IASetIndexBuffer(ib.Get(), ib_format, ib_offset);
      c->VSSetShader(vs.Get(), nullptr, 0);
      c->PSSetShader(ps.Get(), nullptr, 0);
      b = vs_cb.Get();
      c->VSSetConstantBuffers(0, 1, &b);
      b = ps_cb.Get();
      c->PSSetConstantBuffers(0, 1, &b);
      c->RSSetState(raster.Get());
      c->RSSetViewports(nvp, vps);
      c->RSSetScissorRects(nsc, scs);
      c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv.Get());
      c->OMSetBlendState(blend.Get(), bf, mask);
      c->OMSetDepthStencilState(depth.Get(), stencil_ref);
      c->VSSetShaderResources(0, 5, vs_srv);
      c->PSSetShaderResources(0, 5, ps_srv);
      for (auto* p : vs_srv) if (p) p->Release();
      for (auto* p : ps_srv) if (p) p->Release();
      for (auto* p : rtv) if (p) p->Release();
    }
  };

  static std::shared_ptr<Target> make_target(ID3D11Device* dev, int w, int h) {
    auto t = std::make_shared<Target>();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = kSamples;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &t->color))) return nullptr;
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &t->depth))) return nullptr;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &t->final))) return nullptr;
    td.Format = DXGI_FORMAT_R32G32_FLOAT;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &t->aux))) return nullptr;
    if (FAILED(dev->CreateRenderTargetView(t->color.Get(), nullptr, &t->color_rtv)) ||
        FAILED(dev->CreateRenderTargetView(t->final.Get(), nullptr, &t->final_rtv)) ||
        FAILED(dev->CreateRenderTargetView(t->aux.Get(), nullptr, &t->aux_rtv)) ||
        FAILED(dev->CreateShaderResourceView(t->color.Get(), nullptr, &t->color_srv)) ||
        FAILED(dev->CreateShaderResourceView(t->final.Get(), nullptr, &t->final_srv)) ||
        FAILED(dev->CreateShaderResourceView(t->aux.Get(), nullptr, &t->aux_srv))) {
      return nullptr;
    }
    D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMS;
    if (FAILED(dev->CreateDepthStencilView(t->depth.Get(), &dv, &t->depth_dsv))) return nullptr;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
    if (FAILED(dev->CreateShaderResourceView(t->depth.Get(), &sv, &t->depth_srv))) return nullptr;
    t->w = w;
    t->h = h;
    return t;
  }

  void say(const char* fmt, ...) const {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (log_) log_(buf);
    else std::fprintf(stderr, "%s\n", buf);
  }
  bool fail(const char* what) {
    error_ = what;
    ready_.store(false, std::memory_order_release);
    return false;
  }
  bool compile(const char* src, const char* entry, const char* profile, Microsoft::WRL::ComPtr<ID3DBlob>* out) {
    Microsoft::WRL::ComPtr<ID3DBlob> err;
    const HRESULT hr = D3DCompile(src, std::strlen(src), "live_fighter", nullptr, nullptr, entry, profile,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out->GetAddressOf(), &err);
    if (FAILED(hr)) {
      if (err) shader_error_ = std::string(entry) + ": " + (const char*)err->GetBufferPointer();
      return false;
    }
    return true;
  }
  void read_timers(ID3D11DeviceContext* ctx, bool wait) {
    if (!timers_ok_) return;
    for (int k = 0; k < kTimerRing; ++k) {
      Timer& t = timers_[(timer_at_ + k) % kTimerRing];   // oldest first
      if (!t.pending) continue;
      D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
      const UINT flags = wait ? 0 : D3D11_ASYNC_GETDATA_DONOTFLUSH;
      HRESULT hr;
      while ((hr = ctx->GetData(t.disjoint.Get(), &dj, sizeof dj, flags)) == S_FALSE && wait) std::this_thread::yield();
      if (hr != S_OK) continue;
      UINT64 a = 0, e = 0;
      while ((hr = ctx->GetData(t.begin.Get(), &a, sizeof a, flags)) == S_FALSE && wait) std::this_thread::yield();
      if (hr != S_OK) continue;
      while ((hr = ctx->GetData(t.end.Get(), &e, sizeof e, flags)) == S_FALSE && wait) std::this_thread::yield();
      if (hr != S_OK) continue;
      t.pending = false;
      if (!dj.Disjoint && dj.Frequency && e > a) meter_.add_gpu((double)(e - a) * 1.0e6 / (double)dj.Frequency);
    }
  }
  void record_dump(ID3D11DeviceContext* ctx, const SlotDraw& d, Target& t) {
    std::string& want = dump_want_[d.slot];
    if (want.empty() || !writer_) return;
    D3D11_TEXTURE2D_DESC td{};
    t.final->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Dump dump;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &dump.staging))) {
      say("live fighter d3d11: no readback texture for %s", want.c_str());
      want.clear();
      return;
    }
    ctx->CopyResource(dump.staging.Get(), t.final.Get());
    dump.path = want;
    dump.w = t.w;
    dump.h = t.h;
    dumps_.push_back(std::move(dump));
    want.clear();
  }
  void finish_dumps(ID3D11DeviceContext* ctx, bool wait) {
    for (auto it = dumps_.begin(); it != dumps_.end();) {
      D3D11_MAPPED_SUBRESOURCE m{};
      const HRESULT hr = ctx->Map(it->staging.Get(), 0, D3D11_MAP_READ, wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
      if (hr == DXGI_ERROR_WAS_STILL_DRAWING) { ++it; continue; }
      if (SUCCEEDED(hr)) {
        std::vector<uint8_t> rgba((size_t)it->w * (size_t)it->h * 4u);
        for (int y = 0; y < it->h; ++y)
          std::memcpy(&rgba[(size_t)y * it->w * 4u], (const uint8_t*)m.pData + (size_t)y * m.RowPitch, (size_t)it->w * 4u);
        ctx->Unmap(it->staging.Get(), 0);
        if (writer_) writer_(it->path.c_str(), it->w, it->h, rgba.data());
      }
      it = dumps_.erase(it);
    }
  }

  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  std::thread init_thread_;
  std::atomic<bool> init_done_{false}, ready_{false};
  double init_ms_ = 0.0;
  bool lost_ = false;
  std::string error_, shader_error_;
  Microsoft::WRL::ComPtr<ID3D11VertexShader> mesh_vs_, resolve_vs_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_opaque_, ps_opaque_early_, ps_trans_, resolve_ps_, aux_ps_;
  Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_ms_, raster_1x_;
  Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_write_, depth_test_, depth_off_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blend_off_, blend_premul_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> palette_, cb_opaque_, cb_cut_, cb_trans_, cb_resolve_;
  bool resolve_bounds_ = true;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> palette_srv_;
  Timer timers_[kTimerRing];
  bool timers_ok_ = true;
  uint64_t timer_at_ = 0;
  Slot targets_[kSlots];
  std::vector<Dump> dumps_;
  std::string dump_want_[kSlots];
  PngWriter writer_ = nullptr;
  std::vector<float> palette_scratch_;
  shaders::CostMeter meter_;
  int last_slots_ = 0;
  uint64_t targets_made_ = 0, targets_dropped_ = 0;
};

}  // namespace gx::live_fighter
