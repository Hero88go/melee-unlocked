// The Redesigned UI's live GPU fighters on Direct3D 12 against the CPU rasterizer they replace.
// Usage: port_live_fighter_gpu_test <melee.iso> [out_dir]
// For every fighter (and Jigglypuff's bow, a second Ice Climbers costume): the live fighter drawn by
// the GPU at frame 0 against the CPU's still of the same pose and size (render_cpu), compared on
// coverage and colour, and laid side by side in <out_dir>/live_gpu_vs_cpu.png (CPU | GPU | difference).
// Then the cost of four CSS doors at 1080p (render thread: pose + recording; GPU: timestamps), the
// pose's smoothness over a second of 240 Hz frames, and target churn. Without an ISO it only checks
// that the pipelines build. Skips (exit 0) when no Direct3D 12 device exists.
// SPDX-License-Identifier: GPL-2.0-or-later
#include <d3d12.h>
#include <dxgi1_4.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "hsd_model_renderer.h"
#include "live_fighter_d3d12.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"

using Microsoft::WRL::ComPtr;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

uint32_t be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

struct IsoReader {
  std::ifstream file;
  std::unordered_map<std::string, std::pair<uint32_t, uint32_t>> entries;
  bool open(const char* path) {
    file.open(std::filesystem::u8path(path), std::ios::binary);
    if (!file) return false;
    uint8_t head[0x440];
    if (!file.read((char*)head, sizeof head)) return false;
    const uint32_t fst_off = be32(head + 0x424), fst_sz = be32(head + 0x428);
    if (fst_sz < 12 || fst_sz > 16u * 1024 * 1024) return false;
    std::vector<uint8_t> fst(fst_sz);
    file.seekg(fst_off);
    if (!file.read((char*)fst.data(), fst_sz)) return false;
    const uint32_t count = be32(fst.data() + 8);
    for (uint32_t i = 1; i < count && (size_t)i * 12 + 12 <= fst.size(); ++i) {
      const uint32_t w = be32(fst.data() + (size_t)i * 12);
      if (w >> 24) continue;
      const size_t name_at = (size_t)count * 12 + (w & 0xFFFFFFu);
      if (name_at >= fst.size()) continue;
      std::string name((const char*)fst.data() + name_at);
      for (char& c : name) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      entries[name] = {be32(fst.data() + (size_t)i * 12 + 4), be32(fst.data() + (size_t)i * 12 + 8)};
    }
    return !entries.empty();
  }
  std::vector<uint8_t> read(const std::string& filename) {
    std::string key = filename;
    for (char& c : key) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    const auto it = entries.find(key);
    if (it == entries.end()) return {};
    std::vector<uint8_t> out(it->second.second);
    file.clear();
    file.seekg(it->second.first);
    if (!file.read((char*)out.data(), out.size())) return {};
    return out;
  }
};

struct Gpu {
  ComPtr<ID3D12Device> device;
  ComPtr<ID3D12CommandQueue> queue;
  ComPtr<ID3D12CommandAllocator> alloc;
  ComPtr<ID3D12GraphicsCommandList> list;
  ComPtr<ID3D12Fence> fence;
  HANDLE event = nullptr;
  uint64_t fence_value = 0;
  uint64_t timer_hz = 0;
  std::string adapter;

  bool debug = false;
  bool init() {
    // MELEE_TEST_D3D12_DEBUG=1: the debug layer (Graphics Tools), its messages counted at the end
    if (const char* d = std::getenv("MELEE_TEST_D3D12_DEBUG"); d && *d == '1') {
      ComPtr<ID3D12Debug> dbg;
      if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)))) {
        dbg->EnableDebugLayer();
        debug = true;
      }
    }
    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    ComPtr<IDXGIAdapter1> ad;
    for (UINT i = 0; factory->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
      DXGI_ADAPTER_DESC1 d{};
      ad->GetDesc1(&d);
      if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
      if (SUCCEEDED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
        char name[128];
        WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, nullptr, nullptr);
        adapter = name;
        break;
      }
    }
    if (!device) {
      if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&ad))) ||
          FAILED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
        return false;
      }
      adapter = "WARP";
    }
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) return false;
    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc)))) return false;
    if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&list))))
      return false;
    list->Close();
    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;
    event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    UINT64 hz = 0;
    if (SUCCEEDED(queue->GetTimestampFrequency(&hz))) timer_hz = hz;
    return true;
  }
  void begin() {
    alloc->Reset();
    list->Reset(alloc.Get(), nullptr);
  }
  void submit_and_wait() {
    list->Close();
    ID3D12CommandList* l[] = {list.Get()};
    queue->ExecuteCommandLists(1, l);
    queue->Signal(fence.Get(), ++fence_value);
    if (fence->GetCompletedValue() < fence_value) {
      fence->SetEventOnCompletion(fence_value, event);
      WaitForSingleObject(event, INFINITE);
    }
  }
};

std::vector<uint8_t> g_dump;
int g_dump_w = 0, g_dump_h = 0;
bool capture_writer(const char*, int w, int h, const uint8_t* rgba) {
  g_dump.assign(rgba, rgba + (size_t)w * h * 4u);
  g_dump_w = w;
  g_dump_h = h;
  return true;
}
bool png_writer(const char* path, int w, int h, const uint8_t* rgba) {
  return stbi_write_png(path, w, h, 4, rgba, w * 4) != 0;
}

void blit_over(std::vector<uint8_t>& dst, int dw, int dh, const std::vector<uint8_t>& src, int sw, int sh, int ox,
               int oy) {
  for (int y = 0; y < sh; ++y) {
    for (int x = 0; x < sw; ++x) {
      const int tx = ox + x, ty = oy + y;
      if (tx < 0 || ty < 0 || tx >= dw || ty >= dh) continue;
      const uint8_t* s = &src[((size_t)y * sw + x) * 4u];
      uint8_t* d = &dst[((size_t)ty * dw + tx) * 4u];
      const float a = s[3] / 255.0f;
      for (int c = 0; c < 3; ++c) d[c] = (uint8_t)std::lround(s[c] * a + d[c] * (1.0f - a));
      d[3] = 255;
    }
  }
}

struct Compare {
  double iou = 0.0;        // coverage (alpha > 0.5) intersection over union
  double mean_diff = 0.0;  // mean |RGB| difference where both are covered (0..255)
  double p95_diff = 0.0;
  double cov_cpu = 0.0, cov_gpu = 0.0;
};

Compare compare(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int w, int h,
                std::vector<uint8_t>* diff_img) {
  Compare r;
  size_t inter = 0, uni = 0, ca = 0, cb = 0;
  std::vector<float> diffs;
  diff_img->assign((size_t)w * h * 4u, 0);
  for (size_t i = 0; i < (size_t)w * h; ++i) {
    const bool ia = a[i * 4 + 3] > 127, ib = b[i * 4 + 3] > 127;
    ca += ia;
    cb += ib;
    inter += ia && ib;
    uni += ia || ib;
    uint8_t* d = &(*diff_img)[i * 4];
    d[3] = 255;
    if (ia && ib) {
      float s = 0.0f;
      for (int c = 0; c < 3; ++c) s += std::fabs((float)a[i * 4 + c] - (float)b[i * 4 + c]);
      s /= 3.0f;
      diffs.push_back(s);
      const uint8_t v = (uint8_t)std::min(255.0f, s * 4.0f);
      d[0] = d[1] = d[2] = v;
    } else if (ia != ib) {
      d[0] = ia ? 255 : 0;   // red: only the CPU covers it, blue: only the GPU
      d[2] = ib ? 255 : 0;
    }
  }
  r.iou = uni ? (double)inter / (double)uni : 1.0;
  r.cov_cpu = (double)ca / (double)(w * h);
  r.cov_gpu = (double)cb / (double)(w * h);
  if (!diffs.empty()) {
    double s = 0.0;
    for (float d : diffs) s += d;
    r.mean_diff = s / (double)diffs.size();
    std::nth_element(diffs.begin(), diffs.begin() + (ptrdiff_t)(diffs.size() * 95 / 100), diffs.end());
    r.p95_diff = diffs[diffs.size() * 95 / 100];
  }
  return r;
}

struct Dats {
  std::vector<uint8_t> cost, ftd, anim, nana_cost, nana_ftd;
};

std::shared_ptr<gx::live_fighter::AssetEntry> make_entry(IsoReader& iso, gx::live_fighter::D3D12Renderer& r, int ckind,
                                                         int costume) {
  using namespace host::hsd_render;
  Dats d;
  d.cost = iso.read(fighter_costume_filename(ckind, costume));
  d.ftd = iso.read(fighter_data_filename(ckind));
  d.anim = iso.read(fighter_result_anim_filename(ckind));
  if (d.anim.empty()) d.anim = iso.read(fighter_wait_anim_filename(ckind));
  if (ckind == 14) {
    d.nana_cost = iso.read(fighter_nana_costume_filename(costume));
    d.nana_ftd = iso.read("PlNn.dat");
  }
  if (d.cost.empty()) return nullptr;
  FighterRenderOptions o{};
  o.preset = FighterPreset::HeroPortrait;
  o.backdrop = BackdropMode::Transparent;
  o.ckind = ckind;
  o.costume = costume;
  o.ssaa = 2;
  if (!d.nana_cost.empty()) {
    o.partner_costume_dat = d.nana_cost.data();
    o.partner_costume_size = d.nana_cost.size();
    o.partner_fighter_dat = d.nana_ftd.empty() ? nullptr : d.nana_ftd.data();
    o.partner_fighter_size = d.nana_ftd.size();
  }
  auto e = std::make_shared<gx::live_fighter::AssetEntry>();
  e->asset = LiveFighterAsset::build(d.cost.data(), d.cost.size(), d.ftd.data(), d.ftd.size(), d.anim.data(),
                                     d.anim.size(), o, 256, 320);
  if (!e->asset) return nullptr;
  e->backend = r.prepare(*e->asset);
  return e->backend ? e : nullptr;
}

// The live fighters' bookkeeping (live_fighter.h) as the overlay and the game's backend drive it, on
// this renderer: a fighter shows only once its texture has been drawn; a draw the backend skips, a
// failed preparation (no buffers) and a build or preparation that throws all leave the still
// portrait (acquire false) instead of a texture that holds nothing or another fighter; a failed
// preparation is tried again; the worker's copy queue gives up after a copy that never finishes.
void core_tests(IsoReader& iso, gx::live_fighter::D3D12Renderer& r, Gpu& gpu) {
  namespace lf = gx::live_fighter;
  auto proto = make_entry(iso, r, 2, 0);   // Captain Falcon, built here (the ISO reader is not shared)
  CHECK(proto != nullptr);
  if (!proto) return;
  const std::shared_ptr<lf::Asset> asset = proto->asset;
  static std::atomic<int> mode{0};   // the backend's preparation: 0 real, 1 fails (no buffers), 2 throws
  static std::atomic<int> prepared{0};
  lf::set_backend(
      [&r](const lf::Asset& a) -> std::shared_ptr<void> {
        ++prepared;
        if (mode == 1) return nullptr;
        if (mode == 2) throw std::runtime_error("prepare");
        return r.prepare(a);
      },
      (1ull << 60) + 1);
  lf::set_supported(true);
  CHECK(lf::supported());
  const int W = 200, H = 250;
  const lf::AssetLoader good = [asset] { return asset; };
  const lf::AssetLoader throws = []() -> std::shared_ptr<lf::Asset> { throw std::runtime_error("load"); };
  // One frame as the game runs it: the targets and textures for the slots asked for, the overlay's
  // ask, then the slots' draws (`draw` false: the backend skips them). The overlay's answer.
  double now = 1.0;
  auto frame = [&](int ckind, const lf::AssetLoader& load, bool draw) {
    lf::begin_frame();
    for (int i = 0; i < lf::kSlots; ++i) {
      int w = 0, h = 0;
      lf::wanted_size(i, &w, &h);
      if (w <= 0) {
        lf::set_texture(i, 0, 0, 0);
        continue;
      }
      CHECK(r.ensure_target(i, w, h, nullptr, nullptr) != nullptr);
      lf::set_texture(i, 0x1000u + (uint64_t)i, w, h);
    }
    lf::View view;
    now += 1.0 / 60.0;
    const bool shown = lf::acquire(0, ckind, 0, W, H, now, load, &view);
    lf::SlotDraw draws[lf::kSlots];
    const int n = lf::take_draws(draws);
    if (draw) {
      gpu.begin();
      r.render(gpu.list.Get(), draws, n, 0, gpu.timer_hz);
      gpu.submit_and_wait();
    }
    return shown;
  };
  auto settle = [&] {   // the worker is done with everything queued
    for (int k = 0; k < 3000 && lf::stats().building > 0; ++k) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  };

  // A fighter shows once built and drawn: never before, so its texture never shows nothing
  CHECK(!frame(2, good, true));   // queued
  settle();
  CHECK(!frame(2, good, true));   // built: drawn for the first time, the still portrait shows
  CHECK(frame(2, good, true));    // drawn: shown
  CHECK(frame(2, good, true));
  // A draw the backend skipped: the next frame shows the still portrait, then the fighter again
  CHECK(frame(2, good, false));   // shown (its texture holds last frame's pose); this frame's draw skipped
  CHECK(!frame(2, good, true));   // not drawn last frame: the still portrait
  CHECK(frame(2, good, true));
  std::printf("core: shown only once drawn; a skipped draw falls back to the still portrait for a frame\n");

  // A preparation that fails (no buffers: out of video memory, a lost device): the still portrait,
  // never the slot's previous fighter, and tried again a while later
  const uint64_t fails0 = lf::stats().build_fails;
  mode = 1;
  CHECK(!frame(5, good, true));
  settle();
  bool any = false;
  for (int k = 0; k < 10; ++k) any = frame(5, good, true) || any;
  CHECK(!any);
  CHECK(lf::stats().build_fails == fails0 + 1);
  mode = 0;
  const int prepared0 = prepared;
  const auto t0 = std::chrono::steady_clock::now();
  bool back = false;
  while (!back && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10)) {
    back = frame(5, good, true);
    if (!back) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  CHECK(back);
  CHECK(prepared > prepared0);
  std::printf("core: a failed preparation shows the still portrait, tried again: shown after %.1f s\n",
              std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());

  // A build or a preparation that throws: a failed build, the still portrait, the worker lives on
  CHECK(!frame(7, throws, true));
  settle();
  any = false;
  for (int k = 0; k < 5; ++k) any = frame(7, throws, true) || any;
  CHECK(!any);
  mode = 2;
  CHECK(!frame(8, good, true));
  settle();
  any = false;
  for (int k = 0; k < 5; ++k) any = frame(8, good, true) || any;
  CHECK(!any);
  mode = 0;
  CHECK(!frame(2, good, true));   // the worker still builds: back to the first fighter (built, drawn now)
  CHECK(frame(2, good, true));
  std::printf("core: a throwing build or preparation is a failed build (%llu failed in all)\n",
              (unsigned long long)lf::stats().build_fails);
  lf::set_supported(false);
  lf::set_backend(nullptr, (1ull << 60) + 2);

  // The worker's copy into video memory never finishing (a hung device): no asset is handed out
  // whose buffers the copy may still write, and the copy queue is not used again (its list and
  // allocator are never reset); later fighters copy on their first draw
  CHECK(r.copy_queue_ready());
  r.simulate_copy_timeout();
  CHECK(r.prepare(*asset) == nullptr);
  CHECK(!r.copy_queue_ready());
  CHECK(r.copy_timeouts() == 1);
  auto e = std::make_shared<lf::AssetEntry>();
  e->asset = asset;
  e->backend = r.prepare(*asset);
  CHECK(e->backend != nullptr);
  if (e->backend) {
    CHECK(r.ensure_target(0, W, H, nullptr, nullptr) != nullptr);
    const uint64_t copies0 = r.copies_on_draw();
    lf::SlotDraw d;
    d.slot = 0;
    d.entry = e;
    d.w = W;
    d.h = H;
    r.dump_next(0, "mem", capture_writer);
    gpu.begin();
    r.render(gpu.list.Get(), &d, 1, 0, gpu.timer_hz);
    gpu.submit_and_wait();
    g_dump.clear();
    r.flush_dumps(0);
    CHECK(r.copies_on_draw() == copies0 + 1);
    size_t covered = 0;
    for (size_t i = 3; i < g_dump.size(); i += 4) covered += g_dump[i] > 127;
    CHECK(covered > 1000);
    std::printf("core: copy queue given up after a copy that never finished; next fighter copied on its draw (%zu px)\n",
                covered);
  }
}

}  // namespace

int main(int argc, char** argv) {
  using namespace host::hsd_render;
  using Clock = std::chrono::steady_clock;
  Gpu gpu;
  if (!gpu.init()) {
    std::printf("live_fighter_gpu_test: no Direct3D 12 device, skipped\n");
    return 0;
  }
  std::printf("adapter: %s\n", gpu.adapter.c_str());
  gx::live_fighter::D3D12Renderer r;
  CHECK(r.init(gpu.device.Get(), 1));
  if (!r.ready()) {
    std::printf("renderer: %s\n%s\n", r.error().c_str(), r.shader_error().c_str());
    return 1;
  }
  if (argc < 2) {
    std::printf("live_fighter_gpu_test: pipelines ok (no ISO)\n");
    return g_failures ? 1 : 0;
  }
  IsoReader iso;
  if (!iso.open(argv[1])) {
    std::printf("cannot open ISO\n");
    return 1;
  }
  const std::string out_dir = argc > 2 ? argv[2] : "";
  if (!out_dir.empty()) std::filesystem::create_directories(std::filesystem::u8path(out_dir));

  // MELEE_TEST_LIVE_COMPARE_DIR=<dir>: the game's own dumps (MELEE_RUI_LIVE_GPU_DUMP with
  // MELEE_RUI_LIVE_GPU_FREEZE=1: live_<ckind>_c<costume>_<w>x<h>.png, frame 0) against the CPU still
  // of the same size, then exits.
  if (const char* cmp = std::getenv("MELEE_TEST_LIVE_COMPARE_DIR"); cmp && *cmp) {
    int n = 0;
    for (const auto& de : std::filesystem::directory_iterator(std::filesystem::u8path(cmp))) {
      int ck = -1, co = 0, w = 0, h = 0;
      if (std::sscanf(de.path().filename().string().c_str(), "live_%d_c%d_%dx%d.png", &ck, &co, &w, &h) != 4) continue;
      int iw = 0, ih = 0, ic = 0;
      uint8_t* px = stbi_load(de.path().string().c_str(), &iw, &ih, &ic, 4);
      if (!px) continue;
      std::vector<uint8_t> game(px, px + (size_t)iw * ih * 4u);
      stbi_image_free(px);
      auto e = make_entry(iso, r, ck, co);
      std::vector<uint8_t> cpu, diff;
      if (!e || iw != w || ih != h || !e->asset->render_cpu(0.0, w, h, 2, &cpu)) {
        CHECK(false);
        continue;
      }
      const Compare c = compare(cpu, game, w, h, &diff);
      std::printf("in game %-16s c%d %dx%d: IoU %.3f, colour mean |d| %.1f p95 %.1f\n", fighter_slug(ck), co, w, h, c.iou,
                  c.mean_diff, c.p95_diff);
      CHECK(c.iou > 0.93 && c.mean_diff < 12.0);
      if (!out_dir.empty()) {
        std::vector<uint8_t> row((size_t)(3 * w + 12) * h * 4u, 255);
        for (size_t i = 0; i < row.size(); i += 4) { row[i] = 26; row[i + 1] = 30; row[i + 2] = 52; }
        blit_over(row, 3 * w + 12, h, cpu, w, h, 0, 0);
        blit_over(row, 3 * w + 12, h, game, w, h, w + 6, 0);
        blit_over(row, 3 * w + 12, h, diff, w, h, 2 * w + 12, 0);
        const std::string p = out_dir + "/ingame_vs_cpu_" + de.path().stem().string() + ".png";
        stbi_write_png(p.c_str(), 3 * w + 12, h, 4, row.data(), (3 * w + 12) * 4);
      }
      ++n;
    }
    std::printf("in-game dumps compared: %d\n", n);
    std::printf("%s\n", g_failures ? "live_fighter_gpu_test: FAILED" : "live_fighter_gpu_test: ok");
    return g_failures ? 1 : 0;
  }

  // 1. Frame 0 on the GPU against the CPU still, every fighter
  std::vector<std::pair<int, int>> list;
  for (int k = 0; k < 26; ++k) list.push_back({k, 0});
  list.push_back({15, 1});
  list.push_back({14, 2});
  list.push_back({16, 3});   // Samus in another costume (visor)
  const int W = 256, H = 320, pad = 6;
  const int cols = 3;   // pairs per row: (CPU, GPU, diff) each
  const int cell_w = 3 * W + 2 * pad, cell_h = H;
  const int rows = ((int)list.size() + cols - 1) / cols;
  const int sheet_w = cols * (cell_w + 3 * pad) + pad, sheet_h = rows * (cell_h + pad) + pad;
  std::vector<uint8_t> sheet((size_t)sheet_w * sheet_h * 4u);
  for (size_t i = 0; i < sheet.size(); i += 4) { sheet[i] = 26; sheet[i + 1] = 30; sheet[i + 2] = 52; sheet[i + 3] = 255; }
  double worst_iou = 1.0, worst_diff = 0.0;
  std::vector<std::shared_ptr<gx::live_fighter::AssetEntry>> keep;
  for (size_t n = 0; n < list.size(); ++n) {
    const int ck = list[n].first, co = list[n].second;
    auto e = make_entry(iso, r, ck, co);
    CHECK(e != nullptr);
    if (!e) continue;
    bool made = false;
    CHECK(r.ensure_target(0, W, H, &made, nullptr) != nullptr);
    gx::live_fighter::SlotDraw d;
    d.slot = 0;
    d.entry = e;
    d.w = W;
    d.h = H;
    d.tau = 0.0;
    d.ckind = ck;
    r.dump_next(0, "mem", capture_writer);
    gpu.begin();
    r.render(gpu.list.Get(), &d, 1, 0, gpu.timer_hz);
    gpu.submit_and_wait();
    g_dump.clear();
    r.flush_dumps(0);
    CHECK(g_dump_w == W && g_dump_h == H && !g_dump.empty());
    if (g_dump.empty()) continue;
    {
      // The resolve over the posed figure's bounds only is the resolve over the whole target, at
      // frame 0 and mid-loop
      for (double tau : {0.0, e->asset->loop_ticks() * 0.5}) {
        std::vector<uint8_t> part, whole;
        for (int pass = 0; pass < 2; ++pass) {
          r.set_resolve_bounds(pass == 0);
          d.tau = tau;
          r.dump_next(0, "mem", capture_writer);
          gpu.begin();
          r.render(gpu.list.Get(), &d, 1, 0, gpu.timer_hz);
          gpu.submit_and_wait();
          g_dump.clear();
          r.flush_dumps(0);
          (pass == 0 ? part : whole) = g_dump;
        }
        r.set_resolve_bounds(true);
        CHECK(!part.empty() && part == whole);
        if (part != whole) std::printf("%s: the bounded resolve differs at tau %.1f\n", fighter_slug(ck), tau);
      }
      d.tau = 0.0;
      r.dump_next(0, "mem", capture_writer);
      gpu.begin();
      r.render(gpu.list.Get(), &d, 1, 0, gpu.timer_hz);
      gpu.submit_and_wait();
      g_dump.clear();
      r.flush_dumps(0);
    }
    std::vector<uint8_t> cpu;
    CHECK(e->asset->render_cpu(0.0, W, H, 2, &cpu));
    std::vector<uint8_t> diff;
    const Compare c = compare(cpu, g_dump, W, H, &diff);
    worst_iou = std::min(worst_iou, c.iou);
    worst_diff = std::max(worst_diff, c.mean_diff);
    std::printf("%-16s c%d: coverage cpu %.1f%% gpu %.1f%% IoU %.3f | colour mean |d| %.1f p95 %.1f (of 255)\n",
                fighter_slug(ck), co, c.cov_cpu * 100, c.cov_gpu * 100, c.iou, c.mean_diff, c.p95_diff);
    CHECK(c.iou > 0.93);
    CHECK(c.mean_diff < 12.0);
    const int cx = pad + (int)(n % cols) * (cell_w + 3 * pad), cy = pad + (int)(n / cols) * (cell_h + pad);
    blit_over(sheet, sheet_w, sheet_h, cpu, W, H, cx, cy);
    blit_over(sheet, sheet_w, sheet_h, g_dump, W, H, cx + W + pad, cy);
    blit_over(sheet, sheet_w, sheet_h, diff, W, H, cx + 2 * (W + pad), cy);
    if (n < 4 || ck == 14 || ck == 15) keep.push_back(e);
  }
  std::printf("frame 0: worst IoU %.3f, worst mean colour difference %.1f\n", worst_iou, worst_diff);
  if (!out_dir.empty()) {
    const std::string p = out_dir + "/live_gpu_vs_cpu.png";
    stbi_write_png(p.c_str(), sheet_w, sheet_h, 4, sheet.data(), sheet_w * 4);
    std::printf("wrote %s (per fighter: CPU still | GPU frame 0 | |difference| x4, red CPU-only, blue GPU-only)\n",
                p.c_str());
  }

  // 2. Cost: four CSS doors at 1080p (243 x 304 px each), 200 frames, poses advancing at 240 Hz
  if (keep.size() >= 4) {
    const int dw = 243, dh = 304;
    for (int s = 0; s < 4; ++s) CHECK(r.ensure_target(s, dw, dh, nullptr, nullptr) != nullptr);
    double rt_sum = 0.0, gpu_sum = 0.0, rt_max = 0.0, mesh_sum = 0.0;
    int gpu_n = 0;
    const int frames = 200;
    for (int f = 0; f < frames; ++f) {
      gx::live_fighter::SlotDraw d[4];
      for (int s = 0; s < 4; ++s) {
        d[s].slot = s;
        d[s].entry = keep[(size_t)s];
        d[s].w = dw;
        d[s].h = dh;
        d[s].tau = f * 0.25;
      }
      gpu.begin();
      r.render(gpu.list.Get(), d, 4, 0, gpu.timer_hz);
      gpu.submit_and_wait();
      if (f >= 10) {
        rt_sum += r.render_us();
        rt_max = std::max(rt_max, r.render_us());
        if (r.gpu_us() > 0.0) { gpu_sum += r.gpu_us(); mesh_sum += r.gpu_mesh_us(); ++gpu_n; }
      }
    }
    const double rt = rt_sum / (frames - 10), g = gpu_n ? gpu_sum / gpu_n : -1.0;
    std::printf("4 doors at 1080p (%dx%d each): render thread %.1f us/frame (max %.1f), GPU %.1f us/frame (mesh %.1f, "
                "resolve %.1f)\n", dw, dh, rt, rt_max, g, gpu_n ? mesh_sum / gpu_n : -1.0,
                gpu_n ? (gpu_sum - mesh_sum) / gpu_n : -1.0);
    // the same at 4K (486 x 608)
    for (int s = 0; s < 4; ++s) CHECK(r.ensure_target(s, 486, 608, nullptr, nullptr) != nullptr);
    gpu_sum = 0.0;
    mesh_sum = 0.0;
    gpu_n = 0;
    rt_sum = 0.0;
    for (int f = 0; f < 60; ++f) {
      gx::live_fighter::SlotDraw d[4];
      for (int s = 0; s < 4; ++s) {
        d[s].slot = s;
        d[s].entry = keep[(size_t)s];
        d[s].w = 486;
        d[s].h = 608;
        d[s].tau = f * 0.25;
      }
      gpu.begin();
      r.render(gpu.list.Get(), d, 4, 0, gpu.timer_hz);
      gpu.submit_and_wait();
      if (f >= 10) {
        rt_sum += r.render_us();
        if (r.gpu_us() > 0.0) { gpu_sum += r.gpu_us(); mesh_sum += r.gpu_mesh_us(); ++gpu_n; }
      }
    }
    const double g4k = gpu_n ? gpu_sum / gpu_n : -1.0;
    std::printf("4 doors at 4K (486x608 each): render thread %.1f us/frame, GPU %.1f us/frame (mesh %.1f, resolve %.1f)\n",
                rt_sum / 50.0, g4k, gpu_n ? mesh_sum / gpu_n : -1.0, gpu_n ? (gpu_sum - mesh_sum) / gpu_n : -1.0);
    // Each of the four alone at 4K (where the time goes)
    for (int s = 0; s < 4; ++s) {
      double gs = 0.0, ms = 0.0;
      int gn = 0;
      for (int f = 0; f < 40; ++f) {
        gx::live_fighter::SlotDraw d;
        d.slot = s;
        d.entry = keep[(size_t)s];
        d.w = 486;
        d.h = 608;
        d.tau = f * 0.25;
        gpu.begin();
        r.render(gpu.list.Get(), &d, 1, 0, gpu.timer_hz);
        gpu.submit_and_wait();
        if (f >= 10 && r.gpu_us() > 0.0) { gs += r.gpu_us(); ms += r.gpu_mesh_us(); ++gn; }
      }
      if (gn) std::printf("  %s alone at 4K: GPU %.1f us (mesh %.1f, resolve %.1f)\n", fighter_slug(s),
                          gs / gn, ms / gn, (gs - ms) / gn);
    }
    // The budget (MELEE_TEST_LIVE_GPU_BUDGET_US, default 100 us; 0 skips: a slow or shared adapter)
    {
      const char* b = std::getenv("MELEE_TEST_LIVE_GPU_BUDGET_US");
      const double budget = b && *b ? std::atof(b) : 100.0;
      if (budget > 0.0 && g4k > 0.0) CHECK(g4k <= budget);
    }

    // 3. Smoothness: one second at 240 Hz, the palette changes every frame by an even step
    {
      const auto& a = *keep[0]->asset;
      std::vector<float> p0((size_t)a.palette_size() * 24u), p1(p0.size());
      double dmin = 1e9, dmax = 0.0;
      int still = 0;
      a.evaluate_skin_matrices(0.0, p0.data());
      for (int f = 1; f <= 240; ++f) {
        a.evaluate_skin_matrices(f * 0.25, p1.data());
        double d = 0.0;
        for (size_t i = 0; i < p0.size(); ++i)
          if (i % 24u < 12u) d = std::max(d, (double)std::fabs(p1[i] - p0[i]));
        if (d < 1e-6) ++still;
        dmin = std::min(dmin, d);
        dmax = std::max(dmax, d);
        p0.swap(p1);
      }
      std::printf("%s at 240 Hz: 240 frames, %d without a new pose; per-frame pose step %.4f..%.4f\n",
                  fighter_slug(0), still, dmin, dmax);
      CHECK(still == 0);
    }
    // 3b. First appearance: a fighter never drawn before into a slot whose targets are asked for
    // the way the game asks (made on the background thread, the still portrait meanwhile). Nothing
    // on the render thread may cost much more than a steady frame: target requests, the first draw
    // (the fighter is already in video memory: the worker copied it) and the frames after it.
    {
      auto fresh = make_entry(iso, r, 9, 1);   // Marth in his second costume: not drawn yet
      CHECK(fresh != nullptr);
      if (fresh) {
        auto us_since = [](Clock::time_point a) {
          return std::chrono::duration<double, std::micro>(Clock::now() - a).count();
        };
        double req_worst = 0.0;
        int waited = 0;
        bool installed = false;
        ID3D12Resource* res = nullptr;
        for (int f = 0; f < 2000 && !res; ++f) {
          const auto a = Clock::now();
          res = r.request_target(1, 301, 377, true, &installed);
          req_worst = std::max(req_worst, us_since(a));
          if (!res) { ++waited; Sleep(1); }
        }
        CHECK(res != nullptr && installed);
        double first = 0.0, after_worst = 0.0;
        for (int f = 0; f < 6; ++f) {
          gx::live_fighter::SlotDraw d;
          d.slot = 1;
          d.entry = fresh;
          d.w = 301;
          d.h = 377;
          d.tau = f * 0.25;
          const auto a = Clock::now();
          res = r.request_target(1, 301, 377, true, &installed);
          gpu.begin();
          r.render(gpu.list.Get(), &d, 1, 0, gpu.timer_hz);
          const double t = us_since(a);
          gpu.submit_and_wait();
          if (f == 0) first = t;
          else after_worst = std::max(after_worst, t);
        }
        std::printf("first appearance: targets made off the thread in %d polls (worst poll %.1f us), first draw %.1f us, "
                    "next frames worst %.1f us, copies on a draw %llu\n", waited, req_worst, first, after_worst,
                    (unsigned long long)r.copies_on_draw());
        CHECK(req_worst < 500.0);
        CHECK(first < 500.0);
        CHECK(after_worst < 500.0);
        CHECK(r.copies_on_draw() == 0);
        // A size asked for while another is being made: only the last one is put in place
        r.request_target(1, 280, 350, true, &installed);
        res = nullptr;
        for (int f = 0; f < 2000 && !res; ++f) {
          res = r.request_target(1, 260, 325, f > 3, &installed);
          if (!res) Sleep(1);
        }
        CHECK(res != nullptr && res->GetDesc().Width == 260);
        r.retire_target(1);
      }
    }
    // 4. Target churn (window resizes, costume changes): made and dropped, nothing left over
    std::vector<ComPtr<ID3D12Resource>> garbage;
    for (int i = 0; i < 50; ++i) r.ensure_target(i % 4, 100 + i, 125 + i, nullptr, &garbage);
    for (int s = 0; s < 4; ++s) r.drop_target(s, &garbage);
    CHECK(r.targets_live() == 0);
    const size_t held = garbage.size();
    garbage.clear();
    std::printf("target churn: %llu made, %zu resources released, %d live\n", (unsigned long long)r.targets_made(), held,
                r.targets_live());
  }

  if (out_dir.size() && keep.size()) {
    // A few frames of one loop for the eye
    r.ensure_target(0, W, H, nullptr, nullptr);
    for (int k = 0; k < 4; ++k) {
      gx::live_fighter::SlotDraw d;
      d.slot = 0;
      d.entry = keep[0];
      d.w = W;
      d.h = H;
      d.tau = k * keep[0]->asset->loop_ticks() / 4.0;
      char path[512];
      std::snprintf(path, sizeof path, "%s/live_gpu_%s_q%d.png", out_dir.c_str(), fighter_slug(0), k);
      r.dump_next(0, path, png_writer);
      gpu.begin();
      r.render(gpu.list.Get(), &d, 1, 0, gpu.timer_hz);
      gpu.submit_and_wait();
      r.flush_dumps(0);
    }
  }
  // 6. The bookkeeping between the overlay and the backend (last: it gives the copy queue up)
  core_tests(iso, r, gpu);

  if (gpu.debug) {
    ComPtr<ID3D12InfoQueue> q;
    if (SUCCEEDED(gpu.device.As(&q))) {
      int errors = 0, warnings = 0;
      const UINT64 n = q->GetNumStoredMessages();
      for (UINT64 i = 0; i < n; ++i) {
        SIZE_T len = 0;
        q->GetMessage(i, nullptr, &len);
        std::vector<char> buf(len);
        auto* m = (D3D12_MESSAGE*)buf.data();
        if (FAILED(q->GetMessage(i, m, &len))) continue;
        if (m->Severity <= D3D12_MESSAGE_SEVERITY_ERROR) ++errors;
        else if (m->Severity == D3D12_MESSAGE_SEVERITY_WARNING) ++warnings;
        if (m->Severity <= D3D12_MESSAGE_SEVERITY_WARNING && errors + warnings <= 10) std::printf("d3d12 debug: %s\n", m->pDescription);
      }
      std::printf("d3d12 debug layer: %d errors, %d warnings over the run\n", errors, warnings);
      CHECK(errors == 0);
    } else {
      std::printf("d3d12 debug layer: no info queue\n");
    }
  }
  std::printf("%s\n", g_failures ? "live_fighter_gpu_test: FAILED" : "live_fighter_gpu_test: ok");
  return g_failures ? 1 : 0;
}
