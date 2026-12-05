// The Redesigned UI's live GPU fighters on Direct3D 11 and Vulkan against the CPU rasterizer they
// replace (live_fighter_gpu_test.cpp does the same for Direct3D 12).
// Usage: port_live_fighter_backends_test --backend=d3d11|vulkan [<melee.iso> [out_dir]]
// For every fighter (and Jigglypuff's bow, a second Ice Climbers costume, Samus's visor): the live
// fighter drawn by the backend at frame 0 against the CPU's still of the same pose and size
// (render_cpu), compared on coverage (IoU) and colour, laid side by side in
// <out_dir>/live_<backend>_vs_cpu.png (CPU | GPU | difference). Then the cost of four CSS doors at
// 1080p and 4K (render thread: pose + recording; GPU: timestamps), targets made off the render
// thread (request), and target churn. Without an ISO it only checks that the pipelines build. Skips
// (exit 0) when the backend has no device.
// MELEE_TEST_LIVE_COMPARE_DIR=<dir>: the game's own dumps (MELEE_RUI_LIVE_GPU_DUMP with
// MELEE_RUI_LIVE_GPU_FREEZE=1) against the CPU still of the same size, then exits.
// SPDX-License-Identifier: GPL-2.0-or-later
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <dxcapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "hsd_model_renderer.h"
#include "live_fighter_d3d11.h"
#include "live_fighter_vulkan.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"

using Microsoft::WRL::ComPtr;
namespace lf = gx::live_fighter;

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

std::vector<uint8_t> g_dump;
int g_dump_w = 0, g_dump_h = 0;
bool capture_writer(const char*, int w, int h, const uint8_t* rgba) {
  g_dump.assign(rgba, rgba + (size_t)w * h * 4u);
  g_dump_w = w;
  g_dump_h = h;
  return true;
}
bool png_writer(const char* path, int w, int h, const uint8_t* rgba) { return stbi_write_png(path, w, h, 4, rgba, w * 4) != 0; }

void blit_over(std::vector<uint8_t>& dst, int dw, int dh, const std::vector<uint8_t>& src, int sw, int sh, int ox, int oy) {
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
  double iou = 0.0, mean_diff = 0.0, p95_diff = 0.0, cov_cpu = 0.0, cov_gpu = 0.0;
};
Compare compare(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int w, int h, std::vector<uint8_t>* diff_img) {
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
      d[0] = ia ? 255 : 0;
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

// ---- the backends under test, behind one face ----

struct Runner {
  virtual ~Runner() = default;
  virtual const char* name() const = 0;
  virtual std::string adapter() const = 0;
  virtual bool ready() const = 0;
  virtual std::string error() const = 0;
  virtual std::shared_ptr<void> prepare(const lf::Asset& a) = 0;
  virtual bool ensure_target(int slot, int w, int h) = 0;
  // request() as the game calls it, once a frame: true when the target is ready
  virtual bool request(int slot, int w, int h) = 0;
  virtual void drop_target(int slot) = 0;
  virtual int targets_live() const = 0;
  // One frame: draws, submit, wait; dumps and timers read
  virtual void frame(const lf::SlotDraw* d, int n) = 0;
  virtual void dump_next(int slot, const char* path, lf::D3D11Renderer::PngWriter w) = 0;
  virtual double render_us() const = 0;
  virtual double gpu_us() const = 0;
  // The resolve over the posed figure's box only (true) or the whole target (false)
  virtual void set_resolve_bounds(bool on) = 0;
  virtual int debug_errors() { return 0; }
};

struct D3D11Runner : Runner {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> ctx;
  std::string adapter_name;
  lf::D3D11Renderer r;
  bool debug = false;
  bool init() {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    ComPtr<IDXGIAdapter1> ad, chosen;
    for (UINT i = 0; factory->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
      DXGI_ADAPTER_DESC1 d{};
      ad->GetDesc1(&d);
      if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
      chosen = ad;
      char nm[128];
      WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, nm, sizeof nm, nullptr, nullptr);
      adapter_name = nm;
      break;
    }
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    UINT flags = 0;
    if (const char* v = std::getenv("MELEE_TEST_D3D11_DEBUG"); v && *v == '1') flags |= D3D11_CREATE_DEVICE_DEBUG;
    HRESULT hr = D3D11CreateDevice(chosen.Get(), chosen ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   levels, 2, D3D11_SDK_VERSION, &device, nullptr, &ctx);
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG)) {
      flags = 0;
      hr = D3D11CreateDevice(chosen.Get(), chosen ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels,
                             2, D3D11_SDK_VERSION, &device, nullptr, &ctx);
    }
    if (FAILED(hr)) return false;
    debug = (flags & D3D11_CREATE_DEVICE_DEBUG) != 0;
    // As the game: the renderer starts on a thread of its own
    const auto t0 = std::chrono::steady_clock::now();
    r.start_init(device.Get());
    while (!r.init_done()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::printf("d3d11 renderer: ready after %.0f ms on its own thread (%s)\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                r.ready() ? "ok" : r.error().c_str());
    return true;
  }
  const char* name() const override { return "d3d11"; }
  std::string adapter() const override { return adapter_name; }
  bool ready() const override { return r.ready(); }
  std::string error() const override { return r.error() + " " + r.shader_error(); }
  std::shared_ptr<void> prepare(const lf::Asset& a) override { return r.prepare(a); }
  bool ensure_target(int s, int w, int h) override { return r.ensure_target(s, w, h) != nullptr; }
  bool request(int s, int w, int h) override { return r.request(s, w, h) != nullptr; }
  void drop_target(int s) override { r.drop_target(s); }
  int targets_live() const override { return r.targets_live(); }
  void frame(const lf::SlotDraw* d, int n) override {
    r.render(ctx.Get(), d, n);
    r.finish(ctx.Get());
  }
  void dump_next(int s, const char* p, lf::D3D11Renderer::PngWriter w) override { r.dump_next(s, p, w); }
  double render_us() const override { return r.render_us(); }
  double gpu_us() const override { return r.gpu_us(); }
  void set_resolve_bounds(bool on) override { r.set_resolve_bounds(on); }
  int debug_errors() override {
    if (!debug) return 0;
    ComPtr<ID3D11InfoQueue> q;
    if (FAILED(device.As(&q))) return 0;
    int errors = 0;
    const UINT64 n = q->GetNumStoredMessages();
    for (UINT64 i = 0; i < n; ++i) {
      SIZE_T len = 0;
      q->GetMessage(i, nullptr, &len);
      std::vector<char> buf(len);
      auto* m = (D3D11_MESSAGE*)buf.data();
      if (FAILED(q->GetMessage(i, m, &len))) continue;
      if (m->Severity <= D3D11_MESSAGE_SEVERITY_ERROR) {
        if (++errors <= 10) std::printf("d3d11 debug: %s\n", m->pDescription);
      }
    }
    std::printf("d3d11 debug layer: %d errors over the run\n", errors);
    return errors;
  }
};

// HLSL to SPIR-V with the DXC beside the test (the game's arguments, without its register shifts).
struct Dxc {
  ComPtr<IDxcCompiler3> compiler;
  bool init() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::filesystem::path p = std::filesystem::path(exe).parent_path() / L"dxcompiler.dll";
    HMODULE m = LoadLibraryW(p.c_str());
    if (!m) m = LoadLibraryW(L"dxcompiler.dll");
    if (!m) return false;
    auto create = (DxcCreateInstanceProc)(void*)GetProcAddress(m, "DxcCreateInstance");
    return create && SUCCEEDED(create(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler)));
  }
  std::vector<uint32_t> compile(const std::string& hlsl, bool vertex, const char* entry, std::string* error) {
    DxcBuffer src{hlsl.data(), hlsl.size(), DXC_CP_UTF8};
    const std::wstring we(entry, entry + std::strlen(entry));
    const wchar_t* args[] = {L"-spirv", L"-E", we.c_str(), L"-T", vertex ? L"vs_6_0" : L"ps_6_0",
                             L"-fspv-target-env=vulkan1.3", L"-O3"};
    ComPtr<IDxcResult> res;
    if (FAILED(compiler->Compile(&src, args, (UINT32)(sizeof args / sizeof args[0]), nullptr, IID_PPV_ARGS(&res)))) {
      *error = "compile call failed";
      return {};
    }
    HRESULT st = E_FAIL;
    res->GetStatus(&st);
    if (FAILED(st)) {
      ComPtr<IDxcBlobUtf8> e;
      res->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&e), nullptr);
      *error = e && e->GetStringLength() ? std::string(e->GetStringPointer(), e->GetStringLength()) : "unknown";
      return {};
    }
    ComPtr<IDxcBlob> obj;
    res->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&obj), nullptr);
    if (!obj || obj->GetBufferSize() % 4) return {};
    std::vector<uint32_t> w(obj->GetBufferSize() / 4);
    std::memcpy(w.data(), obj->GetBufferPointer(), obj->GetBufferSize());
    return w;
  }
};

struct VulkanRunner : Runner {
  HMODULE lib = nullptr;
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  PFN_vkGetDeviceProcAddr gdpa = nullptr;
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  std::string adapter_name;
  uint32_t ts_bits = 0;
  VkPhysicalDeviceMemoryProperties mem{};
  VkPhysicalDeviceLimits limits{};
  Dxc dxc;
  lf::VulkanRenderer r;
  PFN_vkBeginCommandBuffer begin_cb = nullptr;
  PFN_vkEndCommandBuffer end_cb = nullptr;
  PFN_vkQueueSubmit submit = nullptr;
  PFN_vkWaitForFences wait = nullptr;
  PFN_vkResetFences reset_fences = nullptr;
  PFN_vkResetCommandPool reset_pool = nullptr;
  PFN_vkDeviceWaitIdle wait_idle = nullptr;
  bool in_cmd = false;

  ~VulkanRunner() override {
    if (device) {
      if (wait_idle) wait_idle(device);
      r.shutdown(true);
      auto destroy_fence = (PFN_vkDestroyFence)gdpa(device, "vkDestroyFence");
      auto destroy_pool = (PFN_vkDestroyCommandPool)gdpa(device, "vkDestroyCommandPool");
      if (fence) destroy_fence(device, fence, nullptr);
      if (pool) destroy_pool(device, pool, nullptr);
      ((PFN_vkDestroyDevice)gdpa(device, "vkDestroyDevice"))(device, nullptr);
    }
    if (instance) ((PFN_vkDestroyInstance)gipa(instance, "vkDestroyInstance"))(instance, nullptr);
  }
  bool init() {
    lib = LoadLibraryW(L"vulkan-1.dll");
    if (!lib) return false;
    gipa = (PFN_vkGetInstanceProcAddr)(void*)GetProcAddress(lib, "vkGetInstanceProcAddr");
    if (!gipa) return false;
    auto create_instance = (PFN_vkCreateInstance)gipa(nullptr, "vkCreateInstance");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    app.pApplicationName = "live_fighter_backends_test";
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo = &app;
    const char* layer = "VK_LAYER_KHRONOS_validation";
    const char* v = std::getenv("MELEE_TEST_VULKAN_VALIDATION");
    if (v && *v == '1') {
      ii.enabledLayerCount = 1;
      ii.ppEnabledLayerNames = &layer;
    }
    if (!create_instance || create_instance(&ii, nullptr, &instance) != VK_SUCCESS) {
      ii.enabledLayerCount = 0;
      if (!create_instance || create_instance(&ii, nullptr, &instance) != VK_SUCCESS) return false;
    }
    auto enum_pd = (PFN_vkEnumeratePhysicalDevices)gipa(instance, "vkEnumeratePhysicalDevices");
    auto props = (PFN_vkGetPhysicalDeviceProperties)gipa(instance, "vkGetPhysicalDeviceProperties");
    auto qprops = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    auto mprops = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties");
    auto feats2 = (PFN_vkGetPhysicalDeviceFeatures2)gipa(instance, "vkGetPhysicalDeviceFeatures2");
    auto create_device = (PFN_vkCreateDevice)gipa(instance, "vkCreateDevice");
    gdpa = (PFN_vkGetDeviceProcAddr)gipa(instance, "vkGetDeviceProcAddr");
    uint32_t n = 0;
    enum_pd(instance, &n, nullptr);
    std::vector<VkPhysicalDevice> pds(n);
    enum_pd(instance, &n, pds.data());
    int best = -1;
    uint32_t family = 0;
    for (VkPhysicalDevice d : pds) {
      VkPhysicalDeviceProperties p;
      props(d, &p);
      if (p.apiVersion < VK_API_VERSION_1_3) continue;
      uint32_t qn = 0;
      qprops(d, &qn, nullptr);
      std::vector<VkQueueFamilyProperties> qs(qn);
      qprops(d, &qn, qs.data());
      for (uint32_t q = 0; q < qn; ++q) {
        if (!(qs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
        const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if (score > best) {
          best = score;
          physical = d;
          family = q;
          adapter_name = p.deviceName;
          limits = p.limits;
          ts_bits = qs[q].timestampValidBits;
        }
        break;
      }
    }
    if (!physical) return false;
    mprops(physical, &mem);
    VkPhysicalDeviceVulkan13Features have13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &have13;
    feats2(physical, &f2);
    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    v13.dynamicRendering = VK_TRUE;
    v13.shaderDemoteToHelperInvocation = have13.shaderDemoteToHelperInvocation;
    VkPhysicalDeviceFeatures features{};
    features.robustBufferAccess = f2.features.robustBufferAccess;   // as the game
    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pNext = &v13;
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.pEnabledFeatures = &features;
    if (create_device(physical, &di, nullptr, &device) != VK_SUCCESS) return false;
    ((PFN_vkGetDeviceQueue)gdpa(device, "vkGetDeviceQueue"))(device, family, 0, &queue);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.queueFamilyIndex = family;
    if (((PFN_vkCreateCommandPool)gdpa(device, "vkCreateCommandPool"))(device, &pi, nullptr, &pool) != VK_SUCCESS) return false;
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (((PFN_vkAllocateCommandBuffers)gdpa(device, "vkAllocateCommandBuffers"))(device, &ai, &cmd) != VK_SUCCESS) return false;
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (((PFN_vkCreateFence)gdpa(device, "vkCreateFence"))(device, &fi, nullptr, &fence) != VK_SUCCESS) return false;
    begin_cb = (PFN_vkBeginCommandBuffer)gdpa(device, "vkBeginCommandBuffer");
    end_cb = (PFN_vkEndCommandBuffer)gdpa(device, "vkEndCommandBuffer");
    submit = (PFN_vkQueueSubmit)gdpa(device, "vkQueueSubmit");
    wait = (PFN_vkWaitForFences)gdpa(device, "vkWaitForFences");
    reset_fences = (PFN_vkResetFences)gdpa(device, "vkResetFences");
    reset_pool = (PFN_vkResetCommandPool)gdpa(device, "vkResetCommandPool");
    wait_idle = (PFN_vkDeviceWaitIdle)gdpa(device, "vkDeviceWaitIdle");
    if (!dxc.init()) {
      std::printf("vulkan: no dxcompiler.dll beside the test\n");
      return false;
    }
    lf::VulkanContext c;
    c.device = device;
    c.get_device_proc = gdpa;
    c.memory = mem;
    c.limits = limits;
    c.timestamp_bits = ts_bits;
    c.frames = 1;
    c.compile = [this](const std::string& hlsl, bool vertex, const char* entry, std::string* err) {
      return dxc.compile(hlsl, vertex, entry, err);
    };
    const auto t0 = std::chrono::steady_clock::now();
    r.start_init(c);
    while (!r.init_done()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::printf("vulkan renderer: ready after %.0f ms on its own thread (%s)\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                r.ready() ? "ok" : (r.error() + " " + r.shader_error()).c_str());
    return true;
  }
  void open() {
    if (in_cmd) return;
    reset_pool(device, pool, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    begin_cb(cmd, &bi);
    in_cmd = true;
    r.begin(cmd, 0);
  }
  void close_and_wait() {
    if (!in_cmd) return;
    end_cb(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    submit(queue, 1, &si, fence);
    wait(device, 1, &fence, VK_TRUE, UINT64_MAX);
    reset_fences(device, 1, &fence);
    in_cmd = false;
    r.flush(0);
  }
  const char* name() const override { return "vulkan"; }
  std::string adapter() const override { return adapter_name; }
  bool ready() const override { return r.ready(); }
  std::string error() const override { return r.error() + " " + r.shader_error(); }
  std::shared_ptr<void> prepare(const lf::Asset& a) override { return r.prepare(a); }
  bool ensure_target(int s, int w, int h) override {
    open();
    const bool ok = r.ensure_target(cmd, s, w, h) != VK_NULL_HANDLE;
    close_and_wait();
    return ok;
  }
  bool request(int s, int w, int h) override {
    open();
    const bool ok = r.request(cmd, s, w, h) != VK_NULL_HANDLE;
    close_and_wait();
    return ok;
  }
  void drop_target(int s) override { r.drop_target(s); }
  int targets_live() const override { return r.targets_live(); }
  void frame(const lf::SlotDraw* d, int n) override {
    open();
    r.render(cmd, d, n);
    close_and_wait();
  }
  void dump_next(int s, const char* p, lf::D3D11Renderer::PngWriter w) override { r.dump_next(s, p, w); }
  double render_us() const override { return r.render_us(); }
  double gpu_us() const override { return r.gpu_us(); }
  void set_resolve_bounds(bool on) override { r.set_resolve_bounds(on); }
};

struct Dats {
  std::vector<uint8_t> cost, ftd, anim, nana_cost, nana_ftd;
};

std::shared_ptr<lf::AssetEntry> make_entry(IsoReader& iso, Runner& r, int ckind, int costume) {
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
  auto e = std::make_shared<lf::AssetEntry>();
  e->asset = LiveFighterAsset::build(d.cost.data(), d.cost.size(), d.ftd.data(), d.ftd.size(), d.anim.data(), d.anim.size(), o,
                                     256, 320);
  if (!e->asset) return nullptr;
  e->backend = r.prepare(*e->asset);
  return e->backend ? e : nullptr;
}

lf::SlotDraw one(int slot, const std::shared_ptr<lf::AssetEntry>& e, int w, int h, double tau, int ck) {
  lf::SlotDraw d;
  d.slot = slot;
  d.entry = e;
  d.w = w;
  d.h = h;
  d.tau = tau;
  d.ckind = ck;
  return d;
}

int run(Runner& r, const char* iso_path, const std::string& out_dir) {
  using namespace host::hsd_render;
  std::printf("[%s] adapter: %s\n", r.name(), r.adapter().c_str());
  CHECK(r.ready());
  if (!r.ready()) {
    std::printf("[%s] renderer: %s\n", r.name(), r.error().c_str());
    return 1;
  }
  if (!iso_path) {
    std::printf("[%s] pipelines ok (no ISO)\n", r.name());
    return g_failures ? 1 : 0;
  }
  IsoReader iso;
  if (!iso.open(iso_path)) {
    std::printf("cannot open ISO\n");
    return 1;
  }
  if (!out_dir.empty()) std::filesystem::create_directories(std::filesystem::u8path(out_dir));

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
      std::printf("[%s] in game %-16s c%d %dx%d: IoU %.3f, colour mean |d| %.1f p95 %.1f\n", r.name(), fighter_slug(ck), co, w, h,
                  c.iou, c.mean_diff, c.p95_diff);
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
    std::printf("[%s] in-game dumps compared: %d\n", r.name(), n);
    return g_failures ? 1 : 0;
  }

  // 1. Frame 0 against the CPU still, every fighter
  std::vector<std::pair<int, int>> list;
  for (int k = 0; k < 26; ++k) list.push_back({k, 0});
  list.push_back({15, 1});
  list.push_back({14, 2});
  list.push_back({16, 3});
  const int W = 256, H = 320, pad = 6, cols = 3;
  const int cell_w = 3 * W + 2 * pad, cell_h = H;
  const int rows = ((int)list.size() + cols - 1) / cols;
  const int sheet_w = cols * (cell_w + 3 * pad) + pad, sheet_h = rows * (cell_h + pad) + pad;
  std::vector<uint8_t> sheet((size_t)sheet_w * sheet_h * 4u);
  for (size_t i = 0; i < sheet.size(); i += 4) { sheet[i] = 26; sheet[i + 1] = 30; sheet[i + 2] = 52; sheet[i + 3] = 255; }
  double worst_iou = 1.0, worst_diff = 0.0, best_iou = 0.0, best_diff = 1e9;
  std::vector<std::shared_ptr<lf::AssetEntry>> keep;
  CHECK(r.ensure_target(0, W, H));
  for (size_t n = 0; n < list.size(); ++n) {
    const int ck = list[n].first, co = list[n].second;
    auto e = make_entry(iso, r, ck, co);
    CHECK(e != nullptr);
    if (!e) continue;
    lf::SlotDraw d = one(0, e, W, H, 0.0, ck);
    r.dump_next(0, "mem", capture_writer);
    g_dump.clear();
    r.frame(&d, 1);
    CHECK(g_dump_w == W && g_dump_h == H && !g_dump.empty());
    if (g_dump.empty()) continue;
    {
      // The resolve over the posed figure's box only is the resolve over the whole target, at frame
      // 0 and mid-loop
      const std::vector<uint8_t> frame0 = g_dump;
      for (double tau : {0.0, e->asset->loop_ticks() * 0.5}) {
        std::vector<uint8_t> part, whole;
        for (int pass = 0; pass < 2; ++pass) {
          r.set_resolve_bounds(pass == 0);
          lf::SlotDraw dt = one(0, e, W, H, tau, ck);
          r.dump_next(0, "mem", capture_writer);
          g_dump.clear();
          r.frame(&dt, 1);
          (pass == 0 ? part : whole) = g_dump;
        }
        r.set_resolve_bounds(true);
        CHECK(!part.empty() && part == whole);
        if (part != whole) std::printf("[%s] %s: the bounded resolve differs at tau %.1f\n", r.name(), fighter_slug(ck), tau);
      }
      g_dump = frame0;
    }
    std::vector<uint8_t> cpu;
    CHECK(e->asset->render_cpu(0.0, W, H, 2, &cpu));
    std::vector<uint8_t> diff;
    const Compare c = compare(cpu, g_dump, W, H, &diff);
    worst_iou = std::min(worst_iou, c.iou);
    worst_diff = std::max(worst_diff, c.mean_diff);
    best_iou = std::max(best_iou, c.iou);
    best_diff = std::min(best_diff, c.mean_diff);
    std::printf("[%s] %-16s c%d: coverage cpu %.1f%% gpu %.1f%% IoU %.3f | colour mean |d| %.1f p95 %.1f (of 255)\n", r.name(),
                fighter_slug(ck), co, c.cov_cpu * 100, c.cov_gpu * 100, c.iou, c.mean_diff, c.p95_diff);
    CHECK(c.iou > 0.93);
    CHECK(c.mean_diff < 12.0);
    const int cx = pad + (int)(n % cols) * (cell_w + 3 * pad), cy = pad + (int)(n / cols) * (cell_h + pad);
    blit_over(sheet, sheet_w, sheet_h, cpu, W, H, cx, cy);
    blit_over(sheet, sheet_w, sheet_h, g_dump, W, H, cx + W + pad, cy);
    blit_over(sheet, sheet_w, sheet_h, diff, W, H, cx + 2 * (W + pad), cy);
    if (n < 4 || ck == 14 || ck == 15) keep.push_back(e);
  }
  std::printf("[%s] frame 0: IoU %.3f..%.3f, mean colour difference %.1f..%.1f\n", r.name(), worst_iou, best_iou, best_diff,
              worst_diff);
  if (!out_dir.empty()) {
    const std::string p = out_dir + "/live_" + r.name() + "_vs_cpu.png";
    stbi_write_png(p.c_str(), sheet_w, sheet_h, 4, sheet.data(), sheet_w * 4);
    std::printf("[%s] wrote %s (CPU still | GPU frame 0 | |difference| x4, red CPU-only, blue GPU-only)\n", r.name(), p.c_str());
  }

  // 2. Cost: four CSS doors at 1080p (243 x 304 px each) and 4K (486 x 608)
  if (keep.size() >= 4) {
    const int sizes[2][2] = {{243, 304}, {486, 608}};
    for (int si = 0; si < 2; ++si) {
      const int dw = sizes[si][0], dh = sizes[si][1];
      for (int s = 0; s < 4; ++s) CHECK(r.ensure_target(s, dw, dh));
      double rt_sum = 0.0, gpu_sum = 0.0, rt_max = 0.0;
      int gpu_n = 0;
      const int frames = si == 0 ? 200 : 60;
      for (int f = 0; f < frames; ++f) {
        lf::SlotDraw d[4];
        for (int s = 0; s < 4; ++s) d[s] = one(s, keep[(size_t)s], dw, dh, f * 0.25, -1);
        r.frame(d, 4);
        if (f >= 10) {
          rt_sum += r.render_us();
          rt_max = std::max(rt_max, r.render_us());
          if (r.gpu_us() > 0.0) { gpu_sum += r.gpu_us(); ++gpu_n; }
        }
      }
      std::printf("[%s] 4 doors at %s (%dx%d each): render thread %.1f us/frame (max %.1f), GPU %.1f us/frame\n", r.name(),
                  si == 0 ? "1080p" : "4K", dw, dh, rt_sum / (frames - 10), rt_max, gpu_n ? gpu_sum / gpu_n : -1.0);
    }
    // 3. Targets as the game asks for them: made off the render thread, ready a call or two later
    {
      r.drop_target(1);
      const auto t0 = std::chrono::steady_clock::now();
      double worst_call = 0.0;
      int calls = 0;
      bool ok = false;
      while (!ok && calls < 5000) {
        const auto c0 = std::chrono::steady_clock::now();
        ok = r.request(1, 300, 375);
        worst_call = std::max(worst_call, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - c0).count());
        ++calls;
        if (!ok) std::this_thread::sleep_for(std::chrono::microseconds(200));
      }
      CHECK(ok);
      std::printf("[%s] a new target (300x375) made on a thread: ready after %d asks, %.1f ms; worst ask %.1f us\n", r.name(),
                  calls, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), worst_call);
    }
    // 4. Target churn (window resizes, costume changes): made and dropped, nothing left over
    for (int i = 0; i < 50; ++i) CHECK(r.ensure_target(i % 4, 100 + i, 125 + i));
    for (int s = 0; s < 4; ++s) r.drop_target(s);
    CHECK(r.targets_live() == 0);
    std::printf("[%s] target churn: 50 made, %d live after\n", r.name(), r.targets_live());
  }
  if (!out_dir.empty() && !keep.empty()) {
    r.ensure_target(0, W, H);
    for (int k = 0; k < 4; ++k) {
      lf::SlotDraw d = one(0, keep[0], W, H, k * keep[0]->asset->loop_ticks() / 4.0, 0);
      char path[512];
      std::snprintf(path, sizeof path, "%s/live_%s_%s_q%d.png", out_dir.c_str(), r.name(), fighter_slug(0), k);
      r.dump_next(0, path, png_writer);
      r.frame(&d, 1);
    }
  }
  CHECK(r.debug_errors() == 0);
  return g_failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::string backend = "d3d11";
  std::vector<const char*> pos;
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--backend=", 10) == 0) backend = argv[i] + 10;
    else pos.push_back(argv[i]);
  }
  const char* iso = pos.size() > 0 && *pos[0] ? pos[0] : nullptr;
  const std::string out = pos.size() > 1 ? pos[1] : "";
  int rc = 0;
  if (backend == "d3d11") {
    D3D11Runner r;
    if (!r.init()) {
      std::printf("live_fighter_backends_test: no Direct3D 11 device, skipped\n");
      return 0;
    }
    rc = run(r, iso, out);
  } else if (backend == "vulkan") {
    auto r = std::make_unique<VulkanRunner>();
    if (!r->init()) {
      std::printf("live_fighter_backends_test: no Vulkan 1.3 device, skipped\n");
      return 0;
    }
    rc = run(*r, iso, out);
  } else {
    std::printf("unknown backend %s\n", backend.c_str());
    return 2;
  }
  std::printf("%s\n", rc || g_failures ? "live_fighter_backends_test: FAILED" : "live_fighter_backends_test: ok");
  return rc || g_failures ? 1 : 0;
}
